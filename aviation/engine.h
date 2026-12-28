#define FIRING_ORDER_NO_APP
// =============================================================================
//  FIRING ORDER  -  a physically based engine sound simulator in pure C++17
//  SPDX-License-Identifier: MIT
// =============================================================================
//
//  There are no audio samples and no third-party libraries in here. Every sound
//  is the by-product of a small engine simulation that runs 96,000 times a second:
//
//    * each cylinder has a real volume, pressure, temperature and gas mass
//    * valves / ports open by crank angle and let gas flow through them
//    * fuel burns over a range of crank angle, which pushes the piston
//    * pressure waves travel along headers, collectors, mufflers and tailpipes,
//      reflect at every joint, and steepen into the "rasp" of a loud exhaust
//    * engine torque and propeller load set the shaft speed
//    * flight.h supplies the cockpit flight path and runway/turn sounds
//
//  BUILD
//    Linux     g++ -O2 -std=c++17 firing-order.cpp -o firing-order -pthread -ldl
//    macOS     clang++ -O2 -std=c++17 firing-order.cpp -o firing-order -framework AudioToolbox
//    Windows   cl /O2 /std:c++17 /EHsc /utf-8 firing-order.cpp           (Visual Studio)
//              g++ -O2 -std=c++17 firing-order.cpp -o firing-order.exe -static -lwinmm   (MinGW)
//    (always build with optimisation on; a debug build may be too slow for live audio)
//
//  RUN
//    firing-order                              interactive, live sound
//    firing-order --list                       list the engines
//    firing-order --render 3 out.wav 30        render engine 3 to a WAV, 30 seconds
//    firing-order --render-all folder 30       render every engine
//
//    firing-order --test                       check every engine on this computer
//
//  ADD YOUR OWN ENGINE: see makeEngines(), section 5. Loudness is set automatically.
// =============================================================================

// Define FIRING_ORDER_NO_APP to include the simulation in another program: no audio output, screen, keys or main().
// Call flushDenormals() once on its audio thread, or engines that are switched off use 2 to 3 times more CPU.
#ifndef FIRING_ORDER_NO_APP
#if defined(_WIN32)
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #include <mmsystem.h>
  #ifdef _MSC_VER
    #pragma comment(lib, "winmm.lib")
    #pragma comment(lib, "user32.lib")
  #endif
#else
  #include <dlfcn.h>
  #include <fcntl.h>
  #include <signal.h>
  #include <termios.h>
  #include <unistd.h>
  #if defined(__APPLE__)
    #include <AudioToolbox/AudioToolbox.h>
  #endif
#endif
#endif
#if defined(__SSE2__) || defined(_M_X64)
  #include <xmmintrin.h>
  #define HAS_SSE 1
#endif

#include <algorithm>
#include <array>
#include <atomic>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <functional>
#include <memory>

#include <string>

#include <vector>

// =============================================================================
//  1. CONSTANTS AND SMALL HELPERS
// =============================================================================

constexpr double PI   = 3.14159265358979323846;
constexpr int    RATE = 48000;            // output sample rate
static double SR = RATE * 2.0;       // simulation rate (2x oversampled)
static double DT = 1.0 / (RATE*2.0);
// The engine may be built on the console thread and rendered on the audio thread.
struct SimulationClock {
    double previous=SR;
    explicit SimulationClock(double rate){SR=rate;DT=1/rate;}
    ~SimulationClock(){SR=previous;DT=1/previous;}
};

constexpr double PATM = 101325.0;         // Pa
constexpr double RGAS = 287.0;            // J/(kg K)
constexpr double GAM  = 1.33;             // heat capacity ratio (hot-gas average)

static double clampd(double x, double lo, double hi) { return x < lo ? lo : (x > hi ? hi : x); }
static double smooth01(double x) { x = clampd(x, 0, 1); return x * x * (3 - 2 * x); }
static double lpCoef(double fc, double sr = SR) { return 1.0 - std::exp(-2 * PI * fc / sr); }

// Very small numbers make CPUs crawl; tell the CPU to round them to zero.
[[maybe_unused]] static void flushDenormals() {
#ifdef HAS_SSE
    _mm_setcsr(_mm_getcsr() | 0x8040);
#endif
}

struct Rng {
    uint32_t s = 0x9E3779B9u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    double uni()   { return next() * (1.0 / 4294967296.0); }       // 0..1
    double bi()    { return uni() * 2.0 - 1.0; }                    // -1..1
    double gauss() { return (uni() + uni() + uni() + uni() - 2.0) * 1.732; }
};

// Wasm has no hardware flush-to-zero switch. Clear inaudible tails before
// feedback in double precision or storage in float delay lines goes subnormal.
static inline double quietTail(double x, double floor = 1e-100) {
#ifdef __wasm__
    if (std::abs(x) < floor) return 0;
#endif
    return x;
}

struct OnePole {                                                    // 6 dB/oct low-pass
    double a = 1, z = 0;
    void   set(double fc, double sr = SR) { a = lpCoef(fc, sr); }
    double lp(double x) { z = quietTail(z + a * (x - z)); return z; }
    double hp(double x) { z = quietTail(z + a * (x - z)); return x - z; }
};

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void bandpass(double f, double q, double sr) {
        double w = 2 * PI * f / sr, al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b1 = 0; b2 = -b0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0;
    }
    void lowpass(double f, double q, double sr) {
        double w = 2 * PI * f / sr, al = std::sin(w) / (2 * q), a0 = 1 + al, c = std::cos(w);
        b1 = (1 - c) / a0; b0 = b2 = b1 / 2; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    double run(double x) {
        double y = quietTail(b0 * x + z1);
        z1 = quietTail(b1 * x - a1 * y + z2);
        z2 = b2 * x - a2 * y;
        return y;
    }
};

struct Delay {
    std::vector<float> buf;
    size_t mask = 0, w = 0;
    void init(double maxSamples) {
        size_t n = 16;
        while (n < static_cast<size_t>(maxSamples) + 8) n <<= 1;
        buf.assign(n, 0.0f); mask = n - 1; w = 0;
    }
    void write(double x) { buf[w & mask] = static_cast<float>(quietTail(x, 1e-30)); ++w; }
    double read(double d) const {                                   // d >= 1
        size_t i = static_cast<size_t>(d);
        double f = d - static_cast<double>(i);
        return buf[(w - i) & mask] * (1 - f) + buf[(w - i - 1) & mask] * f;
    }
};

// =============================================================================
//  2. PIPES: one-dimensional pressure waves running in both directions
// =============================================================================

struct Pipe {
    Delay fwd, bwd;                 // fwd runs away from the engine, bwd runs back
    OnePole lossF, lossB;           // wall friction eats the high frequencies
    double D = 10;                  // travel time in samples
    double S = 1e-3, Z = 1, Y = 1;  // area, impedance, admittance
    double g = 1;                   // broadband loss
    double steep = 0, shF = 0;      // wave steepening (loud peaks travel faster)
    double outF = 0, outB = 0;      // what arrives at the far end / the engine end

    void init(double len, double area, double c, double rho, double lossHz, double gain, double steepness) {
        S = area; Z = rho * c / S; Y = 1 / Z;
        D = std::max(3.0, len / c * SR);
        fwd.init(D * 1.5 + 8); bwd.init(D * 1.5 + 8);
        lossF.set(lossHz); lossB.set(lossHz);
        g = gain; steep = steepness;
    }
    void arrive(double speed) {     // speed: relative speed of sound (hot gas is faster)
        double d = D / speed;
        // Finite-amplitude waves: crests catch up with troughs and form shock fronts.
        double k = clampd(outF * 8.9e-6 * steep, -0.14, 0.14);
        shF += 0.25 * (k - shF);
        outF = lossF.lp(fwd.read(std::max(1.0, d * (1 - shF)))) * g;
        outB = lossB.lp(bwd.read(std::max(1.0, d))) * g;
    }
    void send(double inF, double inB) { fwd.write(inF); bwd.write(inB); }
};

// Gas flow through a valve between a volume (cylinder) and the end of a pipe.
// Solved implicitly, so it stays stable no matter how far the valve is open.
// Returns mass flow out of the volume in kg/s; Upipe is the flow entering the pipe.
static inline double valveFlow(double Pc, double Tc, double V, double Pp, double Tp,
                               double Z, double A, double& Upipe) {
    if (Pp < 0.1 * PATM) Pp = 0.1 * PATM;
    const double d    = Pc - Pp;
    const bool   out  = d >= 0;
    const double Pu   = out ? Pc : Pp, Pd = out ? Pp : Pc, Tu = out ? Tc : Tp;
    const double rho  = Pu / (RGAS * Tu);
    // Volume change on the way through: the gas expands, and takes on the pipe's temperature.
    const double rat  = std::min(6.0, Pu / Pd) * (out ? Tp / Tc : 1.0);
    const double comp = GAM * Pc * DT / V;
    const double Zt   = out ? Z * rat + comp : Z + comp * rat;
    const double k    = 2 * A * A / rho;
    double U = 0.5 * (-k * Zt + std::sqrt(k * k * Zt * Zt + 4 * k * std::fabs(d)));
    U = std::min(U, 0.67 * A * std::sqrt(RGAS * Tu));               // choked at sonic speed
    if (!out) {                                                     // density at the actual port pressure
        Upipe = -U;
        return -U * std::max(0.1 * PATM, Pp - Z * U) / (RGAS * Tp);
    }
    Upipe = U * rat;
    return U * rho;
}

// =============================================================================
//  3. ENGINE DESCRIPTION
// =============================================================================

enum class Kind  { FourStroke, TwoStroke, Rotary };
enum class Blown { None, Turbo, Roots, Centrifugal };
struct Compressor {
    double low=0, high=0, upM=0, downM=0;
    int stages=1, blades=0; // effective blade count for the synthetic tone
};
enum class Valve { None, BlowOff, Flutter };

struct CylSpec  { double fireDeg; int bank; double headerLen; int header; }; // header -1 = its own
struct PipeSpec { double len, dia, lossHz, gain; };                          // metres, metres, Hz, 0..1

// Acoustic estimates, not measured starter hardware or changes to shaft torque.
// Zero mesh selects the original sound. Mesh is tooth events per crank turn.
struct StartVoice {
    double mesh=0, pitch=1, pulse=0, whine=0, settle=0, gain=1;
};

struct EngineSpec {
    StartVoice voice;
    int aircraftId=0; bool mobile=false;
    double simRate=RATE*2.0;
    double wetBoost = 0; // part of maximum boost reserved for water-methanol, bar
    bool tandem = false, wingTwin = false, four = false, six = false, contra = false, pusher = false, pressurized = false;
    int combiningTeeth=0;
    double fanOrder = 0; // effective fan pulses per crank revolution
    // Signed direction for the propeller only. Zero keeps the original axial model.
    int propHand=0, wingSide=-1;
    double shellScale=1, cabinScale=1, panelHz=620; // preset acoustic transfer
    bool openCockpit=false;
    bool innerCollectors=false; // VK-107: inner six-into-one acoustic paths
    double propSwish = 1.6;
    bool helicalProp = false; // Opt in only for tuned aircraft.
    double propDiameter = 0; // metres, zero keeps the original RPM model
    std::string name, blurb;
    Kind   kind = Kind::FourStroke;
    bool   diesel = false;
    bool   pumpInjector = false;                 // the camshaft drives the injectors, so they knock
    std::vector<CylSpec> cyl;

    double litres = 2, boreStroke = 1.0, compression = 10.5, rodRatio = 1.7;
    double idle = 850, redline = 6500, inertia = 0.12;
    double breath = 1.0;                         // valve area multiplier
    double evo = 128, evc = 374, ivo = 346, ivc = 588;   // valve timing, deg after firing TDC
    double friction = 1.0;
    double burnVar = 0.03;                       // how much each combustion differs
    double burnDur = 52;
    bool   flap = false;                         // the sound comes from a loose flap, see flapSound()

    double headerDia = 0.042;
    std::vector<PipeSpec> exhaust;               // per bank, collector to tip
    int    crossAfter = -1;                      // X-pipe after this exhaust section
    double crossMix = 0;
    double steep = 1.0;                          // exhaust rasp
    double exNoise = 1.0;                        // turbulence hiss
    double airHz = 11000;                        // distance to the listener dulls the exhaust

    double runnerLen = 0.32, plenum = 3.0;       // metres, litres
    double ductLen = 0.45;

    Compressor compressor;
    Blown  blown = Blown::None;
    double boostBar = 0, spool = 1.0, whistle = 1.0;
    Valve  bov = Valve::None;

    bool   plain = false;                        // the plain mix: steady hiss and wind, no extra knock or variation
    double bare = 0;                             // 1 = open headers: full gas lets all the hiss and wind through
    double crackle = 0.0;                        // pops on the overrun, 0..1
    double catalyst = 0.0;                       // catalytic converters burn up stray fuel before it can pop, 0..1
    double exLevel = 1, inLevel = 0.35, mechLevel = 0.18, gearWhine = 0;
    std::array<double, 3> block{{850, 1900, 3600}};      // structure resonances, Hz

    double mass = 1400, vmax = 260;              // vehicle
    int    gears = 6;
    double spread = 4.2, shiftTime = 0.22;       // first-to-top ratio spread; under 0.1 s = quick-shift
    double grip = 0.9;                           // tyre grip through the driven wheels, in g
    double squeal = 1.0;                         // tyre noise (0 on dirt)
    double pedalTime = 0.20;                     // seconds for the foot to push the gas right down
    bool   propeller = false;                    // propeller load instead of a car
    double propGear = 1.0; int propBlades = 3; double propLevel = 0.5;
};

// =============================================================================
//  4. THE ENGINE SIMULATION
// =============================================================================

struct Telemetry {
    double injection = 0;
    double rearRpm = 0, innerL = 0, innerR = 0, midL = 0, midR = 0;
    double rpm = 0, throttle = 0, pedal = 0, brake = 0, clutch = 1, map = 1, boost = 0, kmh = 0, kw = 0, nm = 0, slip = 0, g = 0;
    int  gear = 0;
    unsigned cuts=0, rearCuts=0;
    bool running = false, limiter = false, shifting = false, clutchSlip = false, traction = false, launch = false;
    bool automatic = false, tcOn = true;
};

enum class Condition { Normal, Worn, Hit, FrontHit };
static const char* conditionLabel(Condition mode, bool twin) {
    if (mode == Condition::Worn) return twin ? "WORN BOTH" : "WORN";
    if (mode == Condition::Hit) return twin ? "REAR HIT" : "HIT";
    if (mode == Condition::FrontHit) return "FRONT HIT";
    return "NORMAL";
}

class Engine {
public:
    EngineSpec spec;
    bool common80=false, estimated80=false;
    template<typename F> void eachMotor(const F& f){
        f(*this);
        if(inner) inner->eachMotor(f);
        if(rear) rear->eachMotor(f);
    }
    // Match init() at nominal diameter. Keep waves in flight while editing.
    bool collectors97=false; double paths88=0,event87=0,mean87=0,n87=0,cap87=0,sum87=0,sq87=0,asum87=0,asq87=0;
    // Project estimated outlet positions on the listener axis.
    // Paired stacks use the midpoint of each pair. Collector banks stay grouped.
    bool paths90=false;
    double lastAngle90=-1;
    void place88(double angle,bool radial){
        if(spec.mobile || angle==lastAngle90)return;
        const int n=int(banks.size());
        if(n<2)return;
        const double bore=std::sqrt(4*pistonA/PI),rad=angle*PI/180.;
        const double along=angle==0?0:std::sin(rad),across=angle==90?0:std::cos(rad);
        for(int k=0;k<n;k++){
            auto& b=banks[k];
            if(!paths90)b.ray88.init(spec.simRate*.008);
            if(radial){
                // Coplanar stacks around an estimated cowl. Two collectors sit opposite each other.
                const double radius=4.1*bore;
                const double distance=radius*(1-std::cos(2*PI*k/n))*across;
                b.lag88=distance*spec.simRate/343.;
                continue;
            }
            const int perSide=n/2;
            const double x=n>=6?(perSide-1-k%perSide)*(6/perSide)*1.15*bore:0.;
            const double y=n>=6?(k>=perSide?4.*bore:0.):4.*bore*k/(n-1);
            b.lag88=(x*along+y*across)*spec.simRate/343.;
        }
        lastAngle90=angle;paths90=true;
    }
    double header86=1,tail86=1;
    void bore86(double hd,double td){
        const double cEx=575,rhoEx=.40;
        auto resize=[](Pipe& p,double d,double c,double rho){
            p.S=PI*d*d/4;p.Z=rho*c/p.S;p.Y=1/p.Z;
        };
        if(header86!=hd){
            for(auto& h:headers)resize(h.pipe,spec.headerDia*hd,cEx*1.06,rhoEx);
            header86=hd;
        }
        if(tail86!=td){
            for(auto& b:banks){
                size_t k=0;
                for(auto& p:b.pipes)resize(p,spec.exhaust[k++].dia*td,cEx*.95,rhoEx);
                b.tip.set(clampd(.18*cEx/(spec.exhaust.back().dia*td/2),800,9000));
                if(b.sources97>1)b.weight96=1-std::exp(-cEx/(spec.simRate*spec.exhaust.back().dia*td));
            }
            tail86=td;
        }
    }
    double flow57=0,side57=0; double time56=.0038, wallHz56=0, coupling56=0, wall56=0, scale56=0, idle56=1;
    void tube56(double E,double density,double thick,double span,double quality){
        // Equivalent free span, Euler-Bernoulli cantilever. One-way radiation only.
        const double d=spec.exhaust.back().dia, D=d+2*thick;
        const double area=PI*(D*D-d*d)/4;
        const double I=PI*(D*D*D*D-d*d*d*d)/64;
        wallHz56=clampd(1.875104*1.875104/(2*PI*span*span)*std::sqrt(E*I/(density*area)),30.,8000.);
        coupling56=clampd(.12*quality*(d/.07)*(d/.07)*.75/(density*area*span),.015,2.);
        // Characteristic gas residence time, not a solved valve lift curve.
        time56=clampd(2.5*Vd/(575.*std::max(1e-7,Aex)),.001,.014);
        for(auto &b:banks){
            b.puff57.set(1.0/time56);b.mean57.set(.22/time56);b.bend56.bandpass(wallHz56,quality,SR);
            b.jet56.set(clampd(2.2/time56,130.,3000.));
        }
    }
    double intake85=1,blower85=1,mech83=1,hold82=0; bool trim55=true; double jet55=1,starter55=.501187,prop55=1,ex55=1,air55=1,block55=1; int lab53=0; int mix52=0; int bladeTest=0; int tap50=0; double outletGain=1; double propGoal=0,loadTrim=0; double crankAngle()const{return thetaDeg;} double torquePulse()const{return ripple;}
    double edgeBank[2]{},prevFlow[12]{}, heatPulse=0;

    // Approximate axial speed by scene TAS. No induced flow or incidence correction.
    void setPropFlight(double kmh, double altitude) {
        if (!spec.helicalProp && !common80) return;
        const double axial = kmh / 3.6;
        axialSquared = axial * axial;
        const double kelvin = 288.15 - 0.0065 * clampd(altitude, 0, 11000);
        soundSpeedSquared = 1.4 * 287.05 * kelvin;
    }
    double tipMach(double angularSpeed) const {
        const double u = angularSpeed * spec.propGear * spec.propDiameter * 0.5;
        return std::sqrt((u*u + axialSquared) / soundSpeedSquared);
    }

    // Scene altitude controls the simulated pilot/automatic selector, independently
    // of observer height. Hysteresis prevents repeated shifts near the boundary.
    void setCompressorAltitude(double metres) {
        if (spec.blown != Blown::Centrifugal) return;
        const auto& c = spec.compressor;
        const bool next = highGear ? metres > c.downM : metres >= c.upM;
        if (next != highGear) {
            shiftFromGear = gearMix;
            highGear = next;
            shiftRemaining = shiftSeconds;
        }
        // ISA inlet pressure only. Exhaust back pressure remains unchanged.
        inletRatio = std::pow(1 - clampd(metres,0,11000)/44330,5.255);
    }
    int compressorGear() const {
        return spec.blown == Blown::Centrifugal ? (highGear ? 2 : 1) : 0;
    }
    double compressorRatio() const {
        const auto& c = spec.compressor;
        return c.low + (c.high-c.low)*gearMix;
    }

    explicit Engine(const EngineSpec& s, bool calibrate = true) : spec(s) {
        SimulationClock clock(s.simRate);
        build();
        pressureBand.bandpass(65, 0.95, RATE);
        pressureNoise.s ^= uint32_t(spec.litres * 10000);
        if (calibrate && !s.mobile) calibrateLevels();
        if ((s.tandem || s.wingTwin) && calibrate) {
            EngineSpec aft = s;
            aft.tandem = aft.wingTwin = aft.four = aft.six = false;
            if (s.tandem) {
                if(s.aircraftId==105){
                    aft.propHand=-s.propHand; // long shaft to forward disc
                    aft.propSwish=.97;
                }
                aft.inertia *= 1.12;  // extension shaft
                aft.propLevel *= 0.92;
                aft.pedalTime += 0.08;
                aft.exhaust[0].len *= 1.12;
            } else {
                aft.wingSide=1;
                if(s.combiningTeeth){
                    aft.propGear=31./75;
                    aft.combiningTeeth=31;
                }
                aft.propHand=-s.propHand;
                aft.friction *= 1.008;
                aft.pedalTime += 0.018;
            }
            rear = std::make_unique<Engine>(aft);
            rear->pressureNoise.s ^= 0x348a72u;
            rear->faults.s ^= 0x7813u;
            rear->rng.s ^= 0x412fa3u;
            rear->grit.s ^= 0xa35118u;
            if (s.four) {
                // One wing pair inside the other. Each engine has its own gas and crank state.
                EngineSpec pair = s;
                // Six engines: outer pair + nested middle and inner pairs.
                pair.four = s.six; pair.six = false; pair.friction *= 0.989; pair.pedalTime += 0.036;
                inner = std::make_unique<Engine>(pair);
                for (Engine* engine : {inner.get(), inner->rear.get()}) {
                    engine->rng.s ^= s.six ? 0xd352312bu : 0x832ab21u; engine->grit.s ^= s.six ? 0x795f41u : 0x263179u;
                    engine->pressureNoise.s ^= s.six ? 0xd7c4a9u : 0x317464u; engine->faults.s ^= s.six ? 0xa5246du : 0x89ad05u;
                }
            }
        }
    }

    // ---- controls ------------------------------------------------------------
    // The pedals are targets: a foot needs a moment to travel, see pedals().
    void setInjection(bool armed) { if (inner) inner->setInjection(armed); if (rear) rear->setInjection(armed); injectArmed = armed && spec.wetBoost > 0; }
    void setCondition(Condition mode) {
        if (!spec.propeller) return;
        if (inner) inner->setCondition(mode == Condition::Worn ? mode : Condition::Normal);
        if (rear) rear->setCondition(mode == Condition::FrontHit ? Condition::Normal : mode);
        condition = mode == Condition::FrontHit ? Condition::Hit :
                    (rear && mode == Condition::Hit ? Condition::Normal : mode);
    }
    void setThrottle(double t) { gasTarget = clampd(t, 0, 1); if (inner) inner->setThrottle(t); if (rear) rear->setThrottle(t); }
    void setBrake(double b)    { brakeTarget = clampd(b, 0, 1); }
    void setClutch(double c)   { clutchTarget = clampd(c, 0, 1); }              // 1 = pedal pushed down
    void setAutomatic(bool on) { automatic = on && !spec.propeller; }
    void setTraction(bool on)  { tcOn = on; }
    void toggleIgnition() {
        if (!ignition) { start(); return; }
        stopGroup();
    }
    void stopGroup(){
#ifdef __wasm__
        stopRequested = true;
#endif
        ignition=false;rearDelay=innerDelay=coolT=starter=0;
        if(rear)rear->stopGroup();
        if(inner)inner->stopGroup();
    }
    void setCold(double c)     { cold = c; if (inner) inner->setCold(c); if (rear) rear->setCold(c); }                                    // 0 = warmed up, 1 = stood overnight
    void coldStart(double delay=0.4) {
        neutral();ignition=false;coolT=delay;rearDelay=innerDelay=0;
        if(rear)rear->coldStart(delay+.85);
        if(inner)inner->coldStart(delay+1.70);
    }
    void start() { if (rear) rearDelay = 0.85; if (inner) innerDelay = 1.70; startLocal(); }
    void startLocal()          {
#ifdef __wasm__
        stopRequested = false;
#endif
                                 ignition = true; starter = 5.0; startT = kickT = coolT = 0;
                                 catchT = motor.kick ? (cold > 0.5 ? KICK : 0) + 0.06 : 0.35 + motor.wait * cold + 0.30 * grit.uni(); }
    void warmStart()           { innerDelay = rearDelay = 0; if (inner) inner->warmStart(); if (rear) rear->warmStart(); ignition = true; catchT = cold = 0; omega = spec.idle * 2 * PI / 60; }

    // For another program that has its own car: speed, gas and spark cut stay as set until the next call.
    void hold(double rpm, double gas, bool cut = false, bool on = true) {
        if (inner) inner->hold(rpm*1.003, gas, cut, on);
        if (rear) rear->hold(spec.wingTwin ? rpm * 0.998 : rpm, gas, cut, on);
        holdRpm = true; ignition = on; limiting = cut;
        omega = std::max(0.0, rpm) * 2 * PI / 60;
        gasTarget = pedal = clampd(gas, 0, 1);
    }
    void release()                  { if (inner) inner->release(); if (rear) rear->release(); holdRpm = false; }                 // back to finding its own speed
    void click(double strength = 9) { clunk = strength; }                // the sound of a gear going in

    enum class Shift { Ok, AtEnd, TooFast };
    Shift shift(int dir) {
        if (spec.propeller) return Shift::AtEnd;
        const int from = shifting ? shiftTo : gear;
        int to = std::max(0, std::min(spec.gears, from + dir));
        if (to == from) return Shift::AtEnd;
        // From neutral while rolling, pick the gear that suits the speed.
        if (from == 0) while (to < spec.gears && gearRpm(to) > spec.redline * 0.85) ++to;
        if (dir < 0 && to > 0 && gearRpm(to) > spec.redline * 1.02) return Shift::TooFast;   // would over-rev
        if (shifting && swapped) { queued = dir; return Shift::Ok; }                       // finish this one first
        if (shifting) { shiftTo = to; return Shift::Ok; }
        beginShift(to);
        return Shift::Ok;
    }
    Shift userShift(int dir) { userHold = 2.5; return shift(dir); }     // the automatic leaves the driver's choice alone for a bit
    void neutral() { if (gear || shifting) { queued = 0; beginShift(0); } }
    double gearRpm(int g) const { return wheel * ratio(g) * 60 / (2 * PI); }              // rpm the wheels would ask for

    Telemetry telemetry() const {
        Telemetry t;
        t.injection = injection; t.rpm = rpm(); t.throttle = thr; t.pedal = pedal; t.brake = brake; t.clutch = 1 - clutchPedal;
        t.map = pPlenum / PATM; t.boost = boost / 1e5;
        t.kmh = vel * 3.6; t.nm = showT; t.kw = std::max(0.0, showT * omega / 1000);
        t.gear = shifting && swapped ? shiftTo : gear;
        t.running = ignition && rpm() > spec.idle * 0.5; t.limiter = limiting; t.cuts=limitEvents;
        t.shifting = shifting; t.clutchSlip = gear > 0 && !shifting && !locked && pedal > 0.03 && ignition;
        t.slip = slip; t.g = accel / 9.81; t.traction = tcCut > 0.08; t.launch = launchHold; t.automatic = automatic; t.tcOn = tcOn;
        if (rear) {
            auto aft = rear->telemetry();
            t.rearCuts=aft.cuts; t.rearRpm = aft.rpm; t.kw += aft.kw; t.nm += aft.nm;
            t.running = t.running || aft.running;
            if (inner) {
                auto pair = inner->telemetry();
                if(spec.six){
                    t.midL=pair.rpm; t.midR=pair.rearRpm;
                    t.innerL=pair.innerL; t.innerR=pair.innerR;
                }else {t.innerL = pair.rpm; t.innerR = pair.rearRpm;}
                t.kw += pair.kw; t.nm += pair.nm; t.running = t.running || pair.running;
            }
        }
        return t;
    }
    unsigned allLimitEvents() const {
        return limitEvents + (rear ? rear->allLimitEvents() : 0) + (inner ? inner->allLimitEvents() : 0);
    }
    double rpm() const { return omega * 60 / (2 * PI); }

    // Listening approximation for a single tractor propeller. Keep the
    // shaft and blade orders distinct even on two-blade installations.
    double aftBeat() const {
        const double turn=2*PI*phHub;
        const double twice=spec.propBlades==2 ? 0 : .12*std::cos(2*turn);
        return .43*std::cos(turn)+twice+.13*std::cos(2*PI*phProp);
    }

    // Reaction at the mounts, normalized by the engine's reference torque.
    double mountForce() const {
        const double n = clampd(rpm()/spec.redline,0,1.08);
        const double shaft = thetaDeg*(PI/180);
        const double blade = 2*PI*phProp;
        // Opposite gearbox reactions affect wing twist, not crank firing order.
        const double reaction=spec.propHand*0.075*n*n*thr*std::cos(blade);
        return reaction+0.63*clampd(ripple,-2.2,2.2) +
            n*n*(0.19*std::sin(shaft+0.6) + (0.13+0.15*thr)*std::sin(blade)
                 + 0.06*std::sin(blade*2+0.3));
    }
    void mountPair(double& common, double& twist) const {
        const double a=mountForce();
        if (!rear) { common=a; twist=spec.pusher ? -0.15*a : 0.12*a; return; }
        const double b=rear->mountForce();
        common=0.70*(a+b); twist=(spec.tandem ? 0.22 : 0.70)*(a-b);
        if (inner) {
            double c,d; inner->mountPair(c,d);
            common=0.70*(common+c); twist=0.80*twist+0.36*d;
        }
    }

    // Optional acoustic layer. Sample once per output frame, independently of combustion RNG.
    // Coherent excitation. Preserve the actual relative phases, even at nearly equal RPM.
    double cabinSource() const {
        const double n=clampd(rpm()/spec.redline,0,1.04);
        const double load=n*n*(0.32+0.68*thr);
        return load*(0.42*std::sin(2*PI*phHub)+0.85*std::sin(thetaDeg*PI/180)
                     +0.66*std::sin(2*PI*phProp+0.4));
    }
    double cabinSum() const {
        double x=cabinSource();
        if (rear) x=0.70*(x+rear->cabinSource());
        if (inner) x=0.70*(x+inner->cabinSum());
        return x;
    }
    double pressurePulse() {
        const double n = clampd(rpm()/spec.redline, 0, 1.05);
        const double drive = n*n*(0.40+0.60*thr);
        const double crank = thetaDeg*(PI/180), blade = 2*PI*phProp;
        const double shaft = std::sin(crank) + 0.31*std::sin(2*crank + 0.9);
        const double pulse = std::sin(blade + 0.4) + 0.38*std::sin(2*blade - 0.7);
        const double air = pressureBand.run(pressureNoise.bi());
        return drive * (0.135*shaft + 0.14*pulse + 1.45*air);
    }
    void pressureStereo(double& left, double& right) {
        const double a = pressurePulse();
        if (!rear) { left = right = a; return; }
        const double b = rear->pressurePulse();
        const double pan = spec.wingTwin ? 0.23 : 0.07;
        left = (0.65+pan)*a + (0.65-pan)*b;
        right = (0.65-pan)*a + (0.65+pan)*b;
        if (inner) {
            double l,r; inner->pressureStereo(l,r);
            left = 0.68*left + 0.49*l + 0.19*r;
            right = 0.68*right + 0.49*r + 0.19*l;
        }
    }
    // Parallel mono stem. Keep the original stereo sum for every existing mic.
    double propMono=0;
    double road = 0;             // tyres and wind, a fifth microphone signal written by step()
    bool   inCabin = false;      // set by the microphone: inside a car the hiss stays steady at any load

    // Phone profile. A pulse per ignition with a resonating exhaust and independent crank.
    double firingPhase=0, pulseLevel=0, pipeTone=0, combustionLP=0, imbalance=0;
    int firingIndex=0;
    void pulseStep(double& l,double& r,double& intake,double& mech){
        const double n=rpm()/spec.redline;
        const bool hit=condition==Condition::Hit, worn=condition==Condition::Worn;
        double target=ignition ? (catchT>0?90:spec.idle*goal+(spec.redline*.97-spec.idle)*std::sqrt(thr)) : 0;
        if(spec.blown==Blown::Centrifugal) target*=1-.035*unload-.008*gearMix;
        target*= (hit?.72:worn?.94:1.0)*(1+imbalance*.025)*(1.0+(1-spec.friction)*.27);
        if(spec.wetBoost>0)target*=1-.045*(1-injection)*thr;
        omega+=(target*PI/30-omega)*DT*(catchT>0?14:ignition?3.7/spec.pedalTime:1.32);
        const double fire=rpm()*spec.cyl.size()/120;
        firingPhase+=fire*DT;
        const double interval=spec.aircraftId==86?((firingIndex&1)?2./3:4./3):1.;
        if(firingPhase>=interval){
            firingPhase-=interval;
            firingIndex=(firingIndex+1)%int(spec.cyl.size());
            imbalance=rng.bi();
            const bool skip=hit?(firingIndex%4==0||faults.uni()<.13):worn&&faults.uni()<.055;
            pulseLevel=skip?0:(1+imbalance*spec.burnVar*1.8)*(1+.12*std::sin(firingIndex*2.41));
        }
        const double t=firingPhase;
        const double pressure=ignition && catchT<=0 ? pulseLevel*catching*(.24+thr*.76):0;
        const double edge=(std::exp(-t*15)-.55*std::exp(-t*4)) * pressure;
        ripple=edge*3;
        const double rumble=std::sin(thetaDeg*PI/180);
        const double fireTone=edge*2.7+.11*pressure*rumble;
        combustionLP=quietTail(combustionLP+.24*(fireTone-combustionLP));
        const double air=rng.bi();
        pipeTone=quietTail(pipeTone+(fireTone-pipeTone)*clampd(.32/spec.exhaust.front().len,.14,.82));
        const double exhaust=.85*pipeTone+.33*combustionLP+air*pressure*spec.exNoise*(.18+std::abs(edge));
        l=r=exhaust;
        intake=spec.inLevel*(.36*rumble+.43*air)*n*intake85+blower85*blowerSound();
        mech=starterSound()*1.45+spec.mechLevel*(res[0].run(edge)*4+.16*air*n+.18*n*rumble);
        showT=peakTorque*n*n;exFlow=exFlowRef*thr;
        road=0;
    }
#ifdef __wasm__
    // Only an explicit shutdown can park the group. During staggered startup
    // some engines are silent but must keep counting down their start delays.
    bool stopRequested = false;
    bool canPark() const {
        return !ignition && still == 0 && omega < 0.05 && coolT <= 0 &&
               rearDelay <= 0 && innerDelay <= 0 &&
               (!rear || rear->canPark()) && (!inner || inner->canPark());
    }
    void parkedStep() {
        omega = ripple = showT = road = propMono = 0;
        cold += (1 - cold) * DT / 60;
        if (rear) rear->parkedStep();
        if (inner) inner->parkedStep();
    }
#endif

    // One simulation step. Fills the exhaust (stereo), intake and mechanical signals.
    void step(double& exL, double& exR, double& in, double& mech) {
#ifdef __wasm__
        if (stopRequested && canPark()) {
            // Leave observer delays, filters and flight ambience to Studio.
            parkedStep();
            exL = exR = in = mech = 0;
            return;
        }
#endif
        pedals();
        gearbox();
        controls();
        edgeBank[0]=edgeBank[1]=heatPulse=0;const double dTheta = omega * DT;                               // crank radians this step
        thetaDeg += dTheta * (180 / PI);
        if (thetaDeg >= cycle) thetaDeg -= cycle;

        if(spec.mobile){pulseStep(exL,exR,in,mech);}else{
        const double gasSpeed = 0.86 + 0.18 * heat;
        for (auto& h : headers) { h.pipe.arrive(gasSpeed); h.U = 0; }
        for (auto& b : banks) for (auto& p : b.pipes) p.arrive(gasSpeed);

        double torque = 0, knock = 0, runnerFlow = 0;
        for (auto& c : cyls) {
            if (spec.kind == Kind::TwoStroke) stepTwoStroke(c, dTheta, torque, knock, runnerFlow);
            else                              stepFourStroke(c, dTheta, torque, knock, runnerFlow);
        }

        if (spec.pumpInjector) running += ((starter > 0 || catchT > 0 ? 0.0 : 1.0) - running) * DT * 24;
        stepIntake(runnerFlow, in);
        stepExhaust(exL, exR);
        if (spec.flap) exL = exR = flapSound();
        stepCrank(torque);
        stepMechanical(knock, mech);
        road = roadSound();

        breath += catchT > 0 && cranking() ? (1 - breath) * DT * 5 : -breath * DT * 60;      // huffing through the pipes before it fires
        exL *= 1 + 1.5 * breath; exR *= 1 + 1.5 * breath;
        hush += ((overrun && !plain ? 0.3 : 1) - hush) * DT * (thrLP > 0.05 ? 30 : 2);       // an engine coasting with the gas shut is quiet
        exL *= hush * gEx * spec.exLevel; exR *= hush * gEx * spec.exLevel;
        in = in * gIn * spec.inLevel * intake85 + blower85 * blowerSound();
        }
        // Accentuate the uneven first exhaust beats before mixing the prop.
        // A four-stroke cylinder fires once per two crank revolutions.
        if (spec.voice.mesh && ignition && catchT <= 0 && startT >= 0 && startT < spec.voice.settle) {
            const double phase = thetaDeg * PI / 360;
            const double depth = spec.voice.pulse * (1 - smooth01(startT / spec.voice.settle));
            const double beat = 1 + depth * (.45 * std::sin(phase * spec.cyl.size()) + .29 * std::sin(phase * 3));
            exL *= beat; exR *= beat;
        }
        exL*=outletGain; exR*=outletGain;
        propMono=spec.propeller ? propSound() : 0;
        exL+=propMono;exR+=propMono;
        if(spec.combiningTeeth && !muteExtras){
            // Crank pinion whine. The two nacelles use opposite-handed gear trains.
            phGear+=omega*spec.combiningTeeth*DT;
            if(phGear>=2*PI)phGear-=2*PI;
            double speed=clampd(rpm()/spec.redline,0,1);
            mech+=.018*speed*speed*(.3+.7*thr)*std::sin(phGear);
        }
        if (spec.fanOrder && !muteExtras) {
            const double speed = clampd(rpm()/spec.redline, 0, 1.1);
            fanPhase += omega * spec.fanOrder * DT;
            if (fanPhase >= 2*PI) fanPhase -= 2*PI;
            fanAir += 0.16 * (fanNoise.bi() - fanAir);
            const double tone = std::sin(fanPhase) + 0.32*std::sin(2*fanPhase);
            in += intake85 * speed*speed * (0.058*tone + (0.24 + 0.055*tone)*fanAir);
        }
        // Switched off and stopped: leftover pressure waves and the wind of a rolling car fade out.
        still = clampd(still + DT * (ignition || omega > 1 ? 10 : -1), 0, 1);
        propMono*=still;
        exL *= still; exR *= still; in *= still; mech *= still; road *= still;
        if (rear) {
            if (rearDelay > 0 && (rearDelay -= DT) <= 0) rear->start();
            rear->inCabin = inCabin;
            double l, r, intake, mechanical;
            rear->step(l, r, intake, mechanical);
            propMono=(spec.wingTwin?.56:.60)*(propMono+rear->propMono);
            if (spec.wingTwin) {
                const double left = (exL + exR)*0.5, right = (l + r)*0.5;
                exL = 0.90*left + 0.22*right;
                exR = 0.22*left + 0.90*right;
            } else {
                exL = 0.72 * exL + 0.48 * l;
                exR = 0.48 * exR + 0.72 * r;
                if(spec.aircraftId==105 && !muteExtras){
                    // Independent counter-rotating discs: interaction follows summed blade phases.
                    const double speed=clampd(rpm()*rear->rpm()/(spec.redline*spec.redline),0,1.12);
                    const double beat=.095*speed*std::sin(2*PI*(phProp+rear->phProp)+.64);
                    exL+=beat;exR+=beat;propMono+=beat;
                }
            }
            in = 0.60 * (in + intake);
            mech = 0.60 * (mech + mechanical);
            if (inner) {
                if (innerDelay > 0 && (innerDelay -= DT) <= 0) inner->start();
                inner->inCabin = inCabin;
                inner->step(l,r,intake,mechanical);
                propMono=.68*(propMono+inner->propMono);
                exL = 0.68*exL + 0.49*l + 0.19*r;
                exR = 0.68*exR + 0.49*r + 0.19*l;
                in = 0.65*(in + intake); mech = 0.65*(mech + mechanical);
            }
        }
    }

private:
    std::unique_ptr<Engine> rear, inner;
    double innerDelay = 0;
    double ripple = 0;
    double fanPhase = 0, fanAir = 0;
    Rng fanNoise, pressureNoise;
    Biquad pressureBand;
    double rearDelay = 0, injection = 0;
    bool injectArmed = false;
    Condition condition = Condition::Normal;
    Rng faults;
    struct Cylinder { bool fired53=false;
        CylSpec s{};
        int slot = 0;
        int header = 0;
        double V = 0, P = PATM, T = 400, m = 0, mf = 0;   // volume, pressure, temp, mass, fresh mass
        double back = 0;                                   // burnt gas pushed back into the intake
        double Q = 0, xb = 0, burnStart = 0, burnDur = 50; // heat release
        bool   armed = true, burning = false;
        double Ux = 0;                                     // last exhaust flow
        double trim = 1;                                   // each cylinder is a little different
        double Pcc = PATM;                                 // crankcase pressure (two-stroke)
        double lastPh = 0;
        Pipe   runner;
    };
    struct Header { Pipe pipe; int bank = 0; double U = 0, Ulast = 0; };
    struct Bank { int sources97=0; double burst96=0,weight96=0,amp96=0,gainRate96=0; Delay ray88; double lag88=0; OnePole puff57,mean57; Biquad bend56; OnePole jet56;
        std::vector<Pipe> pipes;
        std::vector<int>  heads;
        OnePole tip, n1, n2, air, jetLP,jetBase, jetEdge,jetDC;
        double flow = 0, fuel = 0, popEnv = 0, popTail = 0, popAmp = 0, popRise = 0, popTau = 0.002, panL = 0.7, panR = 0.7;
        double time53=1,amp53=0,prev53=0, pj = 0, fIn = 0;
    };

    std::vector<Cylinder> cyls;
    std::vector<Header>   headers;
    std::vector<Bank>     banks;
    Pipe duct;
    OnePole ductTip, inNoise;
    Rng rng;
    Rng camNoise{0x94ac3721u}, grit;
    double cam = 0, seat = 0;                     // injector knock: cam load, needle closing
    Biquad head, needle;

    double cycle = 720, norm = 1;             // shaft degrees per cycle; scale to 4-stroke degrees
    double Vd = 0, Vc = 0, crankR = 0, rodL = 0, pistonA = 0;
    double Aex = 0, Ain = 0, Athr = 0, Vpl = 0;

    double omega = 0, thetaDeg = 0;
    double pedal = 0, thr = 0, thrLP = 0, idleTrim = 0.02, idleAir = 0, idleSpark = 1, rateLP = 0, lastRpm = 0, brake = 0;
    double gasTarget = 0, brakeTarget = 0, clutchTarget = 0, clutchPedal = 0, want = 0, alpha = 0, lastOmega = 0;
    double pPlenum = PATM, boost = 0, turbo = 0, exFlow = 0, exFlowRef = 1, throttleFlow = 0;
    bool   plain = spec.flap || spec.plain;
    double loose = spec.plain ? 1 : 0;                             // how much of spec.bare is heard now
    double running = 0;                           // pump injectors: silent (0) while cranking, else 1
    double ease = 1;                              // ease: 0 lets a diesel knock and hiss in full, see stepExhaust()
    double fresh = 0;                             // 1 = the plain mix while cranking, gone 1.5 s after the engine runs
    double still = 1;                             // 0 once the engine is off and has stopped
    double air = 1, hush = 1, warm = 1, calm = 0.2, rush = 0, rushRef = 1, exDull = 1, exBright = 1, inDull = 1, inBright = 1;     // flow noise, see stepExhaust()
    double heat = 0.4, torqueLP = 0, peakTorque = 100;
    bool   ignition = false;
    bool   firstFuel = false;
    double plate = 1;                             // eases the throttle open after a restart, 0 while switched off
    double cold = 1, startT = -1, catching = 1, goal = 1;              // see warmUp()
    double catchT = 0, starter = 0, kickT = 0, coolT = 0, coasting = 0, fuelCut = 0, limitHold = 0;
    bool   settling = false;                      // from cranking until the revs are down or the gas is touched
    unsigned limitEvents=0;
    bool   limiting = false, overrun = false, cutSpark = false;
    bool   holdRpm = false;
    // gearbox and clutch
    int    gear = 0, shiftFrom = 0, shiftTo = 0, queued = 0;
    bool   shifting = false, swapped = false, quick = false, locked = false, automatic = false, launchHold = false;
    double shiftT = 0, bite = 1, twist = 0, shaftT = 0, autoWait = 0, userHold = 0, matchedT = 0;
    // car
    double vel = 0, accel = 0, wheel = 0, slip = 0, tyreF = 0, gTop = 1, tcCut = 0, tcHeld = 0, showT = 0;
    bool   tcOn = true;
    double bovPhase = 0, bovT = 0, bovAmp = 0, lastThr = 0;
    double axialSquared = 0, soundSpeedSquared = 1.4 * 287.05 * 288.15, tipEdge = 0;
    bool highGear = false;
    static constexpr double shiftSeconds = 0.36;
    double inletRatio=1, gearMix=0, shiftFromGear=0, shiftRemaining=0;
    double unload=0, impellerSpeed=0;
    Rng compressorNoise{0x7a38d563u};
    double phTurbo = 0, phBlower = 0, phGear = 0, phTooth = 0, phProp = 0, phHub = 0;
    OnePole bovLp, bovHp, propLp, propHp, whLp, roadLp, windLp, windHp, scrubLp;
    Biquad sq1, sq2;
    double sqEnv = 0, clunk = 0;
    double wob = 0;

    // loose flap
    double push = 0, gut = 0, tank = 1, flapX = -1, flapV = 0, flowWas = 0, leak = 0, grip = 1;
    OnePole sway, soft, wet;
    Biquad cheeks;

    Biquad res[3], cog[3];
    double meshPhase = 0, toothLevel = 1;
    double grind = 0, pullAvg = 8, tooth = 0, thud = 0, breath = 0; OnePole cogLp;     // see starterSound()
    double tick = 0, ringing = 0; OnePole tickLp, knockHp, mechLp, ringLp1, ringLp2;

    // Branch delays operate on the acoustic signal only, without duplicating mass flow.
    struct InnerCollector {
        Delay bus;
        OnePole loss;
        void setup(){bus.init(320);loss.set(2450,SR);}
        double sample(double x){
            double y=loss.lp(x-0.29*bus.read(216.7));
            bus.write(y);
            return bus.read(104.2);
        }
    } innerExhaust[2];
    double gEx = 1, gIn = 1, gMech = 1;

    // ---- construction --------------------------------------------------------
    void build() {
        const int n = static_cast<int>(spec.cyl.size());
        cycle = spec.kind == Kind::Rotary ? 1080 : (spec.kind == Kind::TwoStroke ? 360 : 720);
        norm  = spec.kind == Kind::Rotary ? 720.0 / 1080.0 : 1.0;
        Vd = spec.litres * 1e-3 / n;
        if (spec.kind == Kind::Rotary) Vd = spec.litres * 1e-3 / (n / 3.0);     // three faces per rotor
        Vc = Vd / (spec.compression - 1);
        const double bore = std::cbrt(4 * Vd * spec.boreStroke / PI);
        pistonA = PI * bore * bore / 4;
        crankR = Vd / pistonA / 2;
        rodL = crankR * 2 * spec.rodRatio;
        Aex = 0.120 * pistonA * spec.breath;
        Ain = 0.155 * pistonA * spec.breath;
        const int breathers = spec.kind == Kind::Rotary ? n / 3 : n;
        // Few cylinders share a throttle poorly (their intake strokes do not overlap), so it must be larger.
        Athr = 0.085 * pistonA * breathers * spec.breath * std::pow(std::max(1.0, 4.0 / breathers), 0.7);
        if (spec.kind == Kind::TwoStroke) Athr *= 1.4;
        Vpl = spec.plenum * 1e-3;

        const double cEx = 575, rhoEx = 0.40, cIn = 345, rhoIn = 1.19;

        int nb = 0;
        for (auto& c : spec.cyl) nb = std::max(nb, c.bank + 1);
        banks.resize(nb);
        if(spec.innerCollectors) for(auto& pipe:innerExhaust)pipe.setup();
        const double Sh = PI * spec.headerDia * spec.headerDia / 4;

        cyls.resize(n);
        for (int i = 0; i < n; ++i) {
            Cylinder& c = cyls[i];
            c.slot = i; c.s = spec.cyl[i];
            ++banks[c.s.bank].sources97;
            c.trim = 1 + 0.012 * rng.bi();
            c.V = volume((cycle - c.s.fireDeg) * norm); c.m = PATM * c.V / (RGAS * 400);   // where the first step finds it
            const double Sr = 0.28 * pistonA * spec.breath;
            c.runner.init(spec.runnerLen * (1 + 0.008 * rng.bi()), Sr, cIn, rhoIn, 6500, 1.0, 0);   // no broadband loss: it would act as an air leak
            int h = c.s.header;
            if (h < 0) h = static_cast<int>(headers.size());
            if (h >= static_cast<int>(headers.size())) {
                headers.resize(h + 1);
                headers[h].bank = c.s.bank;
                headers[h].pipe.init(c.s.headerLen * (1 + 0.004 * rng.bi()), Sh, cEx * 1.06, rhoEx, 14000, 0.985, spec.steep);
                banks[c.s.bank].heads.push_back(h);
            }
            c.header = h;
        }
        for (int b = 0; b < nb; ++b) {
            Bank& bk = banks[b];
            for (auto& p : spec.exhaust) {
                bk.pipes.emplace_back();
                // small left/right length differences keep the two tips from sounding cloned
                bk.pipes.back().init(p.len * (1 + 0.035 * b / std::max(1, nb)), PI * p.dia * p.dia / 4,
                                     cEx * 0.95, rhoEx, p.lossHz, p.gain, spec.steep);
            }
            const double rTip = spec.exhaust.back().dia / 2;
            bk.tip.set(clampd(0.18 * cEx / rTip, 800, 9000));
            // Model finite rise across the XP-47J collector outlet.
            if(bk.sources97>1)bk.weight96=1-std::exp(-575*DT/(2*rTip));
            bk.jetLP.set(3100); bk.jetBase.set(135);
            bk.jetEdge.set(980); bk.jetDC.set(48);
            bk.n2.set(260); bk.air.set(spec.airHz);
            const double pan = nb == 1 ? 0 : (2.0 * b / (nb - 1) - 1) * 0.55;
            bk.panL = std::cos((pan + 1) * PI / 4); bk.panR = std::sin((pan + 1) * PI / 4);
        }

        duct.init(spec.ductLen, Athr * 1.7, cIn, rhoIn, 7000, 0.97, 0);
        ductTip.set(clampd(0.18 * cIn / std::sqrt(Athr * 1.7 / PI), 500, 6000));
        exDull = inDull = lpCoef(1200); exBright = lpCoef(3200); inBright = lpCoef(3500);

        for (int i = 0; i < 3; ++i) res[i].bandpass(spec.block[i], i == 0 ? 2.2 : 3.0, SR);
        if (spec.pumpInjector) { head.bandpass(690, 1.1, SR); needle.bandpass(2150, 1.4, SR); }
        grit.s ^= static_cast<uint32_t>(spec.redline * 977 + spec.litres * 1e5);       // no two starters share their noise
        motor = pickStarter();
        const double mp = motor.pitch;
        cog[0].bandpass(620 * mp, 0.9, SR); cog[1].bandpass(1350 * mp, 0.8, SR); cog[2].bandpass(2800 * mp, 0.8, SR); cogLp.set(2200 * mp);
        tickLp.set(5500); knockHp.set(700); mechLp.set(9000); ringLp1.set(1000); ringLp2.set(1000);
        kOpen = lpCoef(25); kClose = lpCoef(spec.shiftTime < 0.1 ? 18 : 11);
        bovLp.set(5200); bovHp.set(900); propLp.set(700); propHp.set(60); whLp.set(9000);
        roadLp.set(260); windLp.set(900); windHp.set(250); scrubLp.set(2600);
        sway.set(2.5); soft.set(2600); wet.set(3500); cheeks.bandpass(250, 1.1, SR);
        sq1.bandpass(815, 14, SR); sq2.bandpass(1240, 11, SR);

        const double perCycle = spec.kind == Kind::TwoStroke ? 2 : 1;
        const double shown = spec.litres * (spec.kind == Kind::Rotary ? 2 : 1);
        peakTorque = 95 * shown * perCycle * (1 + 0.8 * spec.boostBar);
        exFlowRef = shown * 1e-3 * perCycle * 1.1 * spec.redline / 120 * 0.42;
        rushRef = exFlowRef / 0.42 * 0.7 * (1 + spec.boostBar);
        calm = plain ? 1 : 0.20;
        gTop = spec.redline * 2 * PI / 60 / (spec.vmax / 3.6);
    }

    // Run on a virtual dyno for a moment and set each microphone to the same level,
    // so exLevel / inLevel / mechLevel mean the same thing for every engine.
    void calibrateLevels() {
        Engine t(spec, false);
        t.ignition = true; t.holdRpm = true; t.gasTarget = t.pedal = 1; t.heat = 1; t.turbo = 1; t.cold = 0;
        t.omega = spec.redline * 0.7 * 2 * PI / 60;
        double e = 0, i = 0, m = 0; int k = 0;
        OnePole hL, hR, hI; hL.set(35); hR.set(35); hI.set(35);
        const int warm = static_cast<int>(SR * 0.45), total = static_cast<int>(SR * 0.85);
        t.spec.exLevel = t.spec.inLevel = t.spec.mechLevel = 1; t.muteExtras = true;
        for (int s = 0; s < total; ++s) {
            double a, b, c, d; t.step(a, b, c, d);
            a = hL.hp(a); b = hR.hp(b); c = hI.hp(c);
            if (s > warm) { e += a * a + b * b; i += c * c; m += d * d; ++k; }
        }
        gEx = 1 / std::sqrt(e / k + 1e-12);
        gIn = 1 / std::sqrt(i / k + 1e-12);
        gMech = 1 / std::sqrt(m / k + 1e-12);
    }
    bool muteExtras = false;

    // ---- geometry ------------------------------------------------------------
    double volume(double deg) const {
        const double a = deg * PI / 180;
        if (spec.kind == Kind::Rotary) return Vc + Vd * 0.5 * (1 - std::cos(a));
        const double s = crankR * std::sin(a);
        return Vc + pistonA * (crankR + rodL - crankR * std::cos(a) - std::sqrt(rodL * rodL - s * s));
    }
    // Opening of a valve (smooth cam) or port (quick, square-ish) at an angle, 0..1.
    double opening(double ph, double open, double close) const {
        double u = (ph - open) / (close - open);
        if (u <= 0 || u >= 1) return 0;
        double s = std::sin(PI * u);
        return spec.kind == Kind::FourStroke ? s * s * (1.35 - 0.35 * s * s) : std::sqrt(s);
    }

    // ---- the driver's feet ----------------------------------------------------------
    static double travel(double now, double to, double secondsUp, double secondsDown) {
        return now + clampd(to - now, -DT / secondsDown, DT / secondsUp);
    }
    void pedals() {
        pedal       = travel(pedal, gasTarget, spec.pedalTime, spec.pedalTime * 0.55);
        brake       = travel(brake, brakeTarget, 0.25, 0.12);
        clutchPedal = travel(clutchPedal, clutchTarget, 0.09, 0.11);
    }

    // ---- gearbox: what the driver's hand, foot and the gearbox do during a shift ----------
    void beginShift(int to) {
        shiftFrom = gear; shiftTo = to; shifting = true; swapped = false; shiftT = matchedT = 0;
        quick = spec.shiftTime < 0.1 && gear > 0 && to > gear;
        if (gear == 0) { bite = 0; locked = false; }
    }
    void swapGear() {
        gear = shiftTo; swapped = true; twist = 0;
        clunk = 6.0 + 9.0 * clampd(std::fabs(shaftT) / peakTorque, 0, 1);              // dogs / synchros engaging
    }
    void finishShift() {
        shifting = false; autoWait = std::max(0.30, userHold); userHold = 0;
        if (queued) { const int q = queued; queued = 0; shift(q); }
    }
    void gearbox() {
        alpha += ((omega - lastOmega) / DT - alpha) * DT * 70; lastOmega = omega;          // crank acceleration
        want = pedal; cutSpark = false;
        double biteTo = 1, open = 0.045, close = 0.12;
        launchHold = spec.crackle >= 0.3 && !spec.diesel && ignition && gear == 1 && !shifting
                     && brake > 0.35 && pedal > 0.75 && vel < 0.7;

        if (shifting) {
            shiftT += DT;
            const double S = spec.shiftTime, idleW = spec.idle * 2 * PI / 60, redW = spec.redline * 2 * PI / 60;
            const double wt = std::max(wheel * ratio(shiftTo), idleW);                     // crank speed the new gear needs
            if (shiftTo == 0) {                                                            // out of gear
                biteTo = 0; open = 0.025;
                if (bite < 0.05 || gear == 0) { swapGear(); bite = 1; locked = false; finishShift(); }
            } else if (quick) {                                                            // sequential / dual clutch, foot stays down
                cutSpark = !(swapped && omega < wt * 1.05) && shiftT < S * 1.2 + 0.15;
                open = S * 0.3; close = S * 0.6;
                biteTo = swapped ? 1 : 0;
                if (!swapped && bite < 0.1 && shiftT > S * 0.5) { swapGear(); locked = true; }
                if (swapped && bite > 0.99 && !cutSpark) finishShift();
            } else if (shiftTo > shiftFrom && shiftFrom > 0) {                              // foot lifts, clutch, lever, clutch, foot down
                want = swapped ? pedal * smooth01((bite - 0.25) / 0.6) : 0;
                biteTo = swapped || shiftT < 0.03 ? 1 : 0;
                close = S * 0.8;
                if (!swapped && bite < 0.05 && shiftT > S * 0.6) { swapGear(); locked = wt > idleW * 1.1; }
                if (swapped && bite > 0.99) finishShift();
            } else {                                                                       // down: blip the gas to match revs
                if (!swapped && bite < 0.05 && shiftT > S * 0.5) { swapGear(); locked = wt > idleW * 1.1; bite = 0; }
                const double ahead = omega + alpha * 0.050;                                 // where the revs are heading
                if (std::fabs(omega - wt) < 0.030 * redW) matchedT += DT;
                const bool ready = swapped && (matchedT > 0.012 || shiftT > S + 0.50);
                biteTo = ready ? 1 : 0; close = 0.10;
                const double blip = clampd(9.0 * (wt * 1.01 - ahead) / redW + 0.05, 0, 0.95);
                want = ready ? std::max(pedal * smooth01((bite - 0.2) / 0.6), blip * (1 - bite) * 0.4) : blip;
                if (ready && bite > 0.99) finishShift();
            }
        } else if (automatic) automaticShifts();
        bite = travel(bite, biteTo, close, open);

        // Traction control: closes the throttle a little and drops the odd spark.
        if (tcOn && gear > 0 && !launchHold && pedal > 0.03) {
            const double over = slip - 0.17;                                            // aim for the peak of the tyre's grip
            tcHeld = clampd(tcHeld + over * DT * (over > 0 ? 9 : 14), 0, 0.8);
            tcCut = clampd(tcHeld + 0.6 * over, 0, 0.9) * (tcHeld > 0 ? 1 : 0);
        } else tcHeld = tcCut = 0;
        want *= 1 - 0.8 * tcCut;
    }
    void automaticShifts() {
        if (autoWait > 0) { autoWait -= DT; return; }
        const double red = spec.redline, r = rpm();
        if (!ignition || r < spec.idle * 0.7) return;
        if (gear == 0) { if (pedal > 0.03) shift(+1); return; }
        const double up = std::max(spec.idle * 1.8, red * (0.29 + 0.685 * pedal));
        const double down = red * std::max(0.17 + 0.55 * pedal, brake > 0.1 ? 0.32 + 0.34 * brake : 0.0);
        if (gear < spec.gears && locked && pedal > 0.02 && r > up && std::fabs(slip) < 0.25) shift(+1);
        else if (gear > 1 && gearRpm(gear - 1) < down) shift(-1);
    }

    // ---- idle control, limiter, turbo --------------------------------------------------
    // A cold engine catches a few cylinders at a time, flares up, then falls to a fast idle that
    // eases down as it warms. Engines with little room above idle flare less.
    void warmUp() {
        if (coolT > 0 && omega < 1 && (coolT -= DT) <= 0) { cold = 1; startLocal(); }          // stood still for a moment
        cold += ignition && catchT <= 0 ? -cold * DT / 3.5 : (1 - cold) * DT / 60;
        const double room = clampd((spec.redline / spec.idle - 2) / 7, 0.2, 1);
        catching = goal = 1;
        if (holdRpm) return;
        goal += 0.25 * room * cold;                                     // fast idle
        if (startT < 0) return;
        if (catchT <= 0) startT += DT;
        const double rise = lab53==5?3.1:0.20, t = startT - rise - 0.25;
        catching = smooth01(startT / rise);
        goal += (0.45 + 0.95 * cold) * room * (t > 0 ? std::exp(-t / 0.80) : 1);
        goal = 0.8 + (goal - 0.8) * catching;
        if (startT > 5) startT = -1;
    }
    void controls() {
        warmUp();
        const double r = rpm(), red = spec.redline;
        thrLP += (want > thrLP ? kOpen : kClose) * (want - thrLP);

        // Idle governor: bleeds in just enough air (diesel: fuel) to keep the engine turning.
        const double err = clampd((spec.idle * goal * (startT<0?idle56:1.) - r) / spec.idle, -1, 1);
        rateLP += ((r - lastRpm) / (DT * spec.idle) - rateLP) * DT * 12;    // idle speeds gained per second
        lastRpm = r;
        if (ignition && !holdRpm && r < spec.idle * 2.2 && thrLP < 0.03 && catchT <= 0 && !(gear > 0 && locked))
            idleTrim = clampd(idleTrim + clampd(err, -0.3, 0.4) * DT * (startT >= 0 ? 3 : 1) * (spec.diesel ? 0.35 : 0.014), 0.0005, spec.diesel ? 0.45 : 0.08);
        // A cold diesel gets a rich shot of fuel until it first reaches idle.
        if (starter > 0) firstFuel = spec.diesel && !plain;
        if (firstFuel && r > spec.idle * 0.97) { firstFuel = false; idleTrim = std::max(idleTrim, 0.16); }
        if (spec.diesel) { thr = clampd(std::max(thrLP, clampd(idleTrim + 0.30 * err, 0, 0.5)), 0, 1); idleAir = 0; }
        else             { thr = clampd(thrLP, 0, 1); idleAir = clampd(idleTrim + 0.012 * err - 0.002 * rateLP, 0, 0.12); }
        if (firstFuel) thr = std::max(thr, clampd(1.3 - 1.17 * r / spec.idle, 0.16, 0.7));      // full fuel first, eased down on the way to idle
        idleSpark = (r < spec.idle * 1.5 || settling) && thr < 0.05 ? clampd(1 + 2.5 * err, startT >= 0 ? 0.15 : 0.45, 1.25) : 1;
        plate = ignition ? std::min(1.0, plate + DT / 0.15) : 0;        // opening it in one step clicks
        thr *= plate; idleAir *= plate;

        // Rev limiter: cuts the spark until the revs have dropped a little. Holding the brake
        // and the gas in first gear uses it as launch control, at a lower speed.
        const double lim = launchHold ? spec.idle + 0.42 * (red - spec.idle) : red;
        if (limiting) { limitHold -= DT; if (!holdRpm && limitHold <= 0 && r < lim * 0.978) limiting = false; }
        else if (r > lim && !holdRpm) { limiting = true; ++limitEvents; limitHold = 0.012; }

        // Overrun: most injected engines stop fuelling when you lift off, and ease it back in near idle.
        settling = starter > 0 || catchT > 0 || (settling && want < 0.02 && (warm < 1 || r > spec.idle * 1.5));
        overrun = !settling && want < 0.02 && thrLP < 0.08 && !spec.diesel && r > spec.idle * (overrun ? 1.5 : 2.0);
        fuelCut = clampd(fuelCut + DT * (overrun ? 7.0 : (want > 0.02 ? -40.0 : -4.0)), 0, 1);
        coasting = plain ? 0 : overrun || fuelCut > 0 ? coasting + DT : 0;
        if (catchT > 0) catchT -= DT;                                   // still cranking, not caught yet
        spark = ignition && !cutSpark && !limiting && catchT <= 0;

        if (starter > 0) { starter -= DT; kickT += DT; if (r > spec.idle * 0.7) starter = 0; }
        else if (ignition && !holdRpm && r < spec.idle * 0.35) starter = 2.0;          // about to stall: crank it again

        // Forced induction
        if (spec.blown == Blown::Turbo) {
            double drive = clampd(exFlow / exFlowRef, 0, 1.6);
            double target = std::min(1.0, std::pow(drive, 0.8) * (0.25 + 0.75 * thr));
            double tau = (target > turbo ? 0.55 : 0.85) * spec.spool;
            turbo += (target - turbo) * DT / tau;
            double allowed=spec.boostBar;
            if(spec.wetBoost>0){
                double demand=smooth01((thr-.62)/.18)*smooth01((r/red-.4)/.25);
                double request=ignition && injectArmed?demand:0;
                injection+=(request-injection)*DT/(request>injection?.33:.20);
                allowed-=spec.wetBoost*(1-injection);
            }
            boost = allowed * 1e5 * turbo * turbo;
            if (lastThr - thrLP > 0.35 && boost > 0.22e5 && bovT <= 0 && spec.bov != Valve::None) {
                bovT = spec.bov == Valve::BlowOff ? 0.55 : 0.95;
                bovAmp = clampd(boost / (spec.boostBar * 1e5), 0, 1); bovPhase = 0;
                if (spec.bov == Valve::BlowOff) turbo *= 0.8;
            }
            lastThr += (thrLP - lastThr) * DT * 9;
        } else if (spec.blown == Blown::Centrifugal) {
            const auto& c = spec.compressor;
            shiftRemaining = std::max(0.0,shiftRemaining-DT);
            const double f = smooth01(1-shiftRemaining/shiftSeconds);
            gearMix = shiftFromGear + ((highGear ? 1.0 : 0.0)-shiftFromGear)*f;
            unload = 4*f*(1-f);
            // Normalized shaft speed, referenced to low gear at rated RPM.
            impellerSpeed = (r/red)*compressorRatio()/c.low;
            const double speed2 = impellerSpeed*impellerSpeed;
            // Approximate stage pressure rise proportional to speed squared.
            // Reserve headroom for altitude, then limit to the preset boost.
            const double stageRise = (c.stages==2 ? 1.24 : 0.92)*speed2;
            double pr = 1+stageRise;
            if (c.stages==2) pr *= pr;
            const double available = PATM*inletRatio*(pr-1);
            const double ceiling = PATM*(1-inletRatio)+spec.boostBar*1e5;
            const double rise = std::min(available,ceiling)*smooth01(thr*1.3)*(1-0.32*unload);
            // boost is relative to the existing sea-level reference in stepIntake.
            boost = PATM*(inletRatio-1)+rise;
        } else if (spec.blown == Blown::Roots) {
            double allowed = spec.boostBar;
            if (spec.wetBoost > 0) {
                // Approximate high-load boost clearance, not pump or fluid acoustics.
                const double demand = smooth01((thr - 0.62) / 0.18) * smooth01((r / red - 0.40) / 0.25);
                const double target = ignition && injectArmed ? demand : 0;
                injection += (target - injection) * DT / (target > injection ? 0.33 : 0.20);
                allowed -= spec.wetBoost * (1 - injection);
            }
            boost = allowed * 1e5 * smooth01(thr * 1.3) * clampd(r / red * 1.8, 0, 1);
        }
        double load = clampd(exFlow / exFlowRef, 0, 1);
        heat += (load - heat) * DT * 1.2;
    }
    bool spark = false;
    double kOpen = 0, kClose = 0;                                       // throttle plate speed

    // ---- combustion ------------------------------------------------------------
    // Called once per cycle: decides how much heat this charge will release and when.
    void armCombustion(Cylinder& c) {
        const double n = clampd(rpm() / spec.redline, 0, 1);
        const double fresh = clampd(c.mf / std::max(c.m, 1e-9), 0, 1), residual = 1 - fresh;
        const double fuelMix = 2.55e6;                                   // J per kg of mixture
        double eff = 1, late = 0;
        c.fired53=false;c.burning = false;

        if (spec.diesel) {
            if (!ignition || limiting || catchT > 0) return;
            double full = c.mf * 1.75e6;
            c.Q = full * std::min(1.0, thr) * (1 + spec.burnVar * rng.gauss()) * c.trim;
            if (rpm() > spec.redline * 0.97) c.Q *= clampd((spec.redline * 1.03 - rpm()) / (spec.redline * 0.06), 0, 1);
            c.burnStart = -9 - 7 * n; c.burnDur = 62;
            c.burning = c.Q > 0; c.xb = 0;
            c.mf *= 1 - 0.9 * clampd(c.Q / std::max(full, 1e-9), 0, 1);      // oxygen used up
            return;
        }
        // Exhaust gas left in the cylinder slows and sometimes kills the burn -> lumpy idle.
        double dil = clampd((residual - 0.16) / 0.40, 0, 1);
        // Combustion is steadier at full load than at idle, but no two burns are alike.
        const double steady = 1 - 0.65 * clampd(pPlenum / PATM, 0, 1), luck = clampd(rng.gauss(), -2.5, 2.5), least = plain ? 0 : 1 - loose;
        const double vary = spec.kind == Kind::Rotary ? 0 : 0.14 * least;              // more would stall the Rotary
        eff = 1 - 0.45 * dil + (std::max(vary, spec.burnVar * steady * 1.4) + 0.16 * dil + 0.10 * cold) * luck;
        bool cough = false;                                              // a cold misfire, too weak to pop
        bool fire = spark && !(rng.uni() < (dil - 0.62) * 0.9) && !(rng.uni() < tcCut * 0.5)
                    && !(cough = startT >= 0 && rng.uni() < (lab53==5?.89:.55) * (1 - catching) + 0.05 * cold);

        // Faults act on individual combustion events, before torque and exhaust.
        if (fire && condition == Condition::Worn) {
            const bool weak = c.slot % 4 == 1;
            const double miss = weak ? 0.28 + 0.18 * (1 - thrLP) : 0.018;
            if (faults.uni() < miss) fire = false;
            else if (weak) { eff *= 0.55 + 0.35 * faults.uni(); late += 12 * faults.uni(); }
        } else if (fire && condition == Condition::Hit) {
            // A repeating gap plus an intermittent weak cylinder.
            if (c.slot % 5 == 0 || (c.slot % 5 == 1 && faults.uni() < 0.44)) fire = false;
            else if (c.slot % 5 == 1) { eff *= 0.45; late += 15; }
        }
        if (fire && fuelCut > 0) {
            // For a second after lifting, a crackle tune fires a few cylinders very late, straight into the exhaust.
            const double crackle = spec.crackle * std::max(0.0, 1 - coasting);
            if (rng.uni() < crackle * 0.45 * fuelCut) { late = 48 + 25 * rng.uni(); eff *= 0.95; }
            else if (rng.uni() < fuelCut) { banks[c.s.bank].fuel += c.mf * crackle * 0.6; return; }
        }
        if (!fire) {
            if (startT < 0 || (startT > 0 && thrLP > 0.05 && !cough)) banks[c.s.bank].fuel += c.mf * (0.25 + spec.crackle);        // unburnt mixture leaves
            return;
        }
        c.Q = c.mf * fuelMix * clampd(eff, 0.1, 1.25) * c.trim * idleSpark;
        double adv = 9 + 17 * n + 6 * (1 - clampd(pPlenum / PATM, 0, 1)) - 6 * dil;
        if (spec.boostBar > 0) adv -= 5 * (spec.blown==Blown::Centrifugal ? std::max(0.0,boost) : boost) / (spec.boostBar * 1e5);
        c.burnStart = -adv + late - 7 * least * luck;                                  // a weak burn is also a late one
        c.burnDur = spec.burnDur * (1 + 0.55 * dil) * (1 + 0.08 * steady * rng.gauss());
        c.fired53=true;c.burning = true; c.xb = 0;
        c.mf *= 0.02;                                                    // burnt: no longer fresh mixture
    }

    double burnHeat(Cylinder& c, double ph) {                            // ph: -360..360 around TDC
        if (!c.burning || ph < c.burnStart) return 0;
        double u = (ph - c.burnStart) / c.burnDur, x;
        if (u >= 1) { x = 1; c.burning = false; }
        else {
            x = 1 - std::exp(-6 * u * u * u);
            if (spec.diesel) {                                           // premixed "clack", then the slow burn
                double p = clampd(u / 0.085, 0, 1);
                double share = 0.34 - 0.20 * thr;
                x = share * p * p * (3 - 2 * p) + (1 - share) * (1 - std::exp(-4.6 * u));
            }
        }
        double dq = c.Q * std::max(0.0, x - c.xb);
        c.xb = std::max(c.xb, x);
        return dq;
    }

    // Shared by all engine types: compression/expansion, heat release, wall losses, crank torque.
    void compress(Cylinder& c, double Vn, double ph, double dTheta, double under, double& torque, double& knock) {
        const double P0 = c.P, r = (Vn - c.V) / Vn;
        c.P *= 1 - GAM * r + 0.5 * GAM * (GAM - 1) * r * r;
        double dq = burnHeat(c, ph);heatPulse+=dq;
        c.T = c.P * Vn / (c.m * RGAS);
        const double hA = 1500 * pistonA * (0.25 + c.P * 4e-7) * (0.4 + omega * 2.2e-3);
        dq -= hA * (c.T - 460) * DT * 2.2;
        c.P += (GAM - 1) * dq / Vn;
        if (c.P < 3000) c.P = 3000;
        if (dTheta > 1e-7) torque += (0.5 * (P0 + c.P) - under) * (Vn - c.V) / dTheta;
        knock += c.P - P0;
        c.V = Vn;
    }

    void exhaustFlow(Cylinder& c, double A) {
        Header& h = headers[c.header];
        if (A <= 1e-9) { if(c.slot<12)prevFlow[c.slot]=0; c.Ux = 0; return; }
        double Up;
        const double Pp = PATM + 2 * h.pipe.outB + h.pipe.Z * (h.Ulast - c.Ux);
        const double md = valveFlow(c.P, c.T, c.V, Pp, 850, h.pipe.Z, A, Up);
        if(spec.aircraftId==1 && c.slot<12){
            const double positive=std::max(0.,md);
            edgeBank[c.s.bank&1]+=std::max(0.,positive-prevFlow[c.slot]);
            prevFlow[c.slot]=positive;
        }
        moveMass(c, md, 850, 0);
        Up *= (1 + 0.04 * rush * spec.exNoise * rng.bi());        // turbulent jet at the valve
        c.Ux = Up; h.U += Up;
        exFlow += std::max(0.0, md) * DT * 6;
    }

    // Move mass across a cylinder boundary (md > 0 leaves). fresh: share of incoming gas that can burn.
    void moveMass(Cylinder& c, double md, double Tin, double fresh) {
        const double dm = md * DT;
        if (dm >= 0) {
            double f = std::min(0.5, dm / c.m);
            c.P -= GAM * RGAS * c.T * dm / c.V;
            // Two-stroke ports aim the fresh charge away from the exhaust, so mostly burnt gas leaves first.
            const double lost = spec.kind == Kind::TwoStroke ? 0.3 : 1.0;
            c.m *= 1 - f; c.mf = std::min(c.mf * (1 - f * lost), c.m * 0.97);
        } else {
            c.P -= GAM * RGAS * Tin * dm / c.V;
            c.m -= dm; c.mf -= dm * fresh;
        }
        c.P = std::max(c.P, 3000.0);
        c.T = c.P * c.V / (c.m * RGAS);
    }

    // ---- four-stroke piston and rotary -------------------------------------------
    void stepFourStroke(Cylinder& c, double dTheta, double& torque, double& knock, double& runnerFlow) {
        double sh = thetaDeg - c.s.fireDeg;
        if (sh < 0) sh += cycle;
        const double a = sh * norm;                                      // 0..720, 0 = firing TDC
        const double ph = a > 360 ? a - 720 : a;
        if (c.lastPh < -75 && ph >= -75) armCombustion(c);
        if (spec.pumpInjector && running > 0 && !muteExtras) {
            // Injector follower load, then needle closure.
            if (c.lastPh < -14 && ph >= -14)
                cam += running * c.trim * (0.8 + 0.3 * camNoise.bi());
            if (c.lastPh < 8 && ph >= 8 && c.Q > 0 && c.burning)
                seat += running * (0.6 + 0.8 * thr) * (1 + 0.25 * camNoise.bi());
        }
        valveTicks(c, a);
        c.lastPh = ph;

        compress(c, volume(a), ph, dTheta, PATM, torque, knock);
        if(lab53>=2 && c.fired53 && a>=spec.evo && a<spec.evo+10){
            c.fired53=false;
            Bank& bank=banks[c.s.bank];
            if(collectors97 && bank.sources97>1){
                double travel=headers[c.header].pipe.D;
                for(const auto& segment:bank.pipes)travel+=segment.D;
                bank.time53=-DT*travel/(.86+.18*heat);bank.gainRate96=1-std::exp(3*DT/bank.time53);
            }else bank.time53=-DT*(headers[c.header].pipe.D+bank.pipes.front().D);
            // Recover the relative energy of each firing at high loads.
            // Follow the recent engine-wide mean over roughly one crank cycle.
            const double q=c.Q/1100.;
            mean87=mean87>0?mean87+(q-mean87)/spec.cyl.size():q;
            const double base=clampd(q,.18,1.8);
            const double relative=clampd(q/std::max(1.8,mean87),.5,1.5);
            const double weight=smooth01((mean87-1.8)/.55);
            bank.amp53=base+event87*weight*(1.8*relative-base);
            ++n87;cap87+=q>=1.8;sum87+=q;sq87+=q*q;asum87+=bank.amp53;asq87+=bank.amp53*bank.amp53;
        }
        exhaustFlow(c, Aex * opening(a, spec.evo, spec.evc));

        c.runner.arrive(1.0);
        double Up = 0;
        const double Aiv = Ain * opening(a, spec.ivo, spec.ivc);
        if (Aiv > 1e-9) {
            const double Pp = PATM + 2 * c.runner.outB;
            const double md = valveFlow(c.P, c.T, c.V, Pp, 315, c.runner.Z, Aiv, Up);
            intakeMass(c, md);
        }
        finishRunner(c, Up, runnerFlow);
    }

    void intakeMass(Cylinder& c, double md) {
        if (md >= 0) { c.back += md * DT * (1 - c.mf / c.m); moveMass(c, md, 315, 1); }
        else {
            double burnt = std::min(c.back, -md * DT);                    // re-breathes its own exhaust first
            c.back -= burnt;
            moveMass(c, md, 315 + 250 * burnt / std::max(1e-12, -md * DT), 1 - burnt / std::max(1e-12, -md * DT));
        }
    }
    void finishRunner(Cylinder& c, double Up, double& runnerFlow) {
        const double plen = pPlenum - PATM;
        const double inF = c.runner.outB + c.runner.Z * Up;
        const double inB = plen - c.runner.outF;
        runnerFlow += (c.runner.outF - inB) * c.runner.Y;
        c.runner.send(inF, inB);
    }

    // ---- two-stroke: ports plus crankcase pumping ----------------------------------
    void stepTwoStroke(Cylinder& c, double dTheta, double& torque, double& knock, double& runnerFlow) {
        double a = thetaDeg - c.s.fireDeg;
        if (a < 0) a += 360;
        const double ph = a > 180 ? a - 360 : a;
        if (c.lastPh < -75 && ph >= -75) armCombustion(c);
        c.lastPh = ph;

        const double Vn = volume(a);
        const double Vcc = 2.5 * Vd - (Vn - Vc), VccOld = 2.5 * Vd - (c.V - Vc);
        c.Pcc *= std::pow(VccOld / Vcc, 1.35);
        compress(c, Vn, ph, dTheta, c.Pcc, torque, knock);
        exhaustFlow(c, Aex * 2.3 * opening(a, spec.evo, 360 - spec.evo));

        // transfer ports: crankcase -> cylinder
        const double At = Ain * 1.9 * opening(a, spec.ivo, 360 - spec.ivo);
        if (At > 1e-9) {
            double U;
            const double md = valveFlow(c.P, c.T, c.V, c.Pcc, 330, GAM * c.Pcc * DT / Vcc, At, U);
            intakeMass(c, md);
            c.Pcc += GAM * RGAS * 330 * md * DT / Vcc;
        }
        // reed valve: intake -> crankcase, one way only
        c.runner.arrive(1.0);
        double Up = 0;
        const double Pp = PATM + 2 * c.runner.outB;
        if (Pp > c.Pcc) {
            const double md = valveFlow(c.Pcc, 330, Vcc, Pp, 305, c.runner.Z, Ain * 1.1, Up);
            c.Pcc -= GAM * RGAS * 305 * md * DT / Vcc;
        }
        finishRunner(c, Up, runnerFlow);
    }

    // ---- intake manifold, throttle and air inlet -------------------------------------
    void stepIntake(double runnerFlow, double& in) {
        duct.arrive(1.0);
        // The duct's engine end is at the throttle, its far end is the open inlet.
        const double open = spec.diesel ? 1.0 : std::min(1.0, 0.0004 + idleAir + std::pow(thr, 1.7));
        double Ud = 0;
        const double md = valveFlow(pPlenum, 320, Vpl, PATM + boost + 2 * duct.outB, 310, duct.Z, Athr * open, Ud);
        const double Pup = md >= 0 ? pPlenum : PATM + boost + 2 * duct.outB;
        pPlenum += 1.4 * DT / Vpl * (runnerFlow * pPlenum - md / std::max(1e-3, Pup) * RGAS * 312 * Pup);
        if (omega < 5) pPlenum += (PATM - pPlenum) * DT * 3;
        pPlenum = clampd(pPlenum, 0.12 * PATM, 6 * PATM);
        throttleFlow += 0.02 * (-md - throttleFlow);

        inNoise.a = inDull + (inBright - inDull) * rush;
        const double hiss = inNoise.lp(rng.bi()) * std::fabs(Ud) * duct.Z * 0.05 * rush;
        const double back = -ductTip.lp(duct.outF) * 0.96;
        const double inside = muteExtras || plain ? 0 : ease * (1 - loose);          // levels are set with the plain hiss
        in = duct.outF + back + hiss * (1 - inside);
        duct.send(duct.outB + duct.Z * Ud + hiss * inside, back);
    }

    // ---- exhaust system ----------------------------------------------------------------
    void stepExhaust(double& exL, double& exR) {
        double innerInput[2]{};
        exL = exR = 0;
        exFlow -= exFlow * DT * 6;
        // 0 with no flow, 1 from about 70% of the redline at full load.
        fresh = plain || spec.diesel ? 0 : starter > 0 || catchT > 0 ? 1 : std::max(0.0, fresh - DT / 1.5);
        const double pull = clampd(exFlow / rushRef, 0, 1), load = inCabin || plain ? 1 : std::max(pull, fresh);
        if (!plain) loose += (spec.bare * clampd(2 * pull - 1, 0, 1) - loose) * DT / 0.4;
        // A diesel knocks and hisses in full, except rolling along with little gas.
        ease = plain ? 0 : !spec.diesel ? 1 - fresh : inCabin ? 0 : clampd(vel / 5, 0, 1) * clampd(2 - 2 * load, 0, 1);
        // Turbulence grows faster than the flow and gets brighter with it. Some is always left,
        // but it takes 2 s to build up after a start.
        warm = plain ? 1 : starter > 0 || catchT > 0 ? 0 : std::min(1.0, warm + DT / 2);
        const double least = 0.20 + 0.24 * warm;
        calm += (least + (1 - least) * load * load - calm) * DT / 0.15;
        rush = load + ease * (calm - load);
        if (spec.pumpInjector && !muteExtras) rush += running * (0.09 + 0.59 * pull - rush);
        air += ((catchT > 0 ? 0.3 : 1) - air) * DT * 20;                         // only a little air moves before the first burn
        rush *= air;
        const double bright = exDull + (exBright - exDull) * rush;
        // An open pipe end sends the lowest notes back in. The faster the gas, the more of them escape.
        const double held = (0.12 - 0.064 * ease) * (1 - load), burble = 1 + ease * (1 - load) * (1 - load);      // burble: the pulses stand out more at low load
        for (auto& b : banks) {                                            // headers meet at the collector
            Pipe& p0 = b.pipes[0];
            double num = p0.Y * p0.outB, den = p0.Y;
            for (int h : b.heads) { num += headers[h].pipe.Y * headers[h].pipe.outF; den += headers[h].pipe.Y; }
            b.pj = (2 * num + afterfire(b)) / den;
        }
        const size_t np = banks[0].pipes.size();
        for (auto& b : banks) for (int h : b.heads) {
            Header& H = headers[h];
            H.pipe.send(H.pipe.outB + H.pipe.Z * H.U, b.pj - H.pipe.outF);
            H.Ulast = H.U;
        }
        for (auto& b : banks) b.fIn = b.pj - b.pipes[0].outB;

        for (size_t k = 0; k < np; ++k) {
            if (k + 1 < np) {
                double avg = 0;
                for (auto& b : banks) {
                    Pipe &p = b.pipes[k], &q = b.pipes[k + 1];
                    b.pj = 2 * (p.Y * p.outF + q.Y * q.outB) / (p.Y + q.Y);
                    avg += b.pj;
                }
                avg /= static_cast<double>(banks.size());
                const double mix = static_cast<int>(k) == spec.crossAfter ? spec.crossMix : 0;
                for (auto& b : banks) {
                    Pipe &p = b.pipes[k], &q = b.pipes[k + 1];
                    const double pj = b.pj + mix * (avg - b.pj);
                    const double nextIn = pj - q.outB;
                    p.send(b.fIn, pj - p.outF);
                    b.fIn = nextIn;
                }
            } else {
                for (auto& b : banks) {                                    // the tailpipe tip
                    Pipe& p = b.pipes[k];
                    const double low = b.tip.lp(p.outF), back = -low * 0.88;
                    double rad = (p.outF - low) * burble + (0.12 - held) * low;
                    const double flow = std::fabs(p.outF - back);
                    b.flow += (flow - b.flow) * DT * 6;
                    const double gust = 0.8 * ease * (1 - load), puff = 1 - gust + gust * std::min(flow / (b.flow + 1e-9), 4.0);   // at low load it hisses in puffs
                    b.n1.a = bright;
                    double nz = b.n1.lp(rng.bi()); nz -= b.n2.lp(nz);
                    nz *= flow * puff * 0.022 * rush * spec.exNoise;
                    const double inside = muteExtras || plain ? 0 : ease * (1 - loose);
                    rad += nz * (1 - inside); b.fIn += nz * inside / burble;      // hiss from inside the tailpipe takes on its sound
                    p.send(b.fIn, back);
                    rad = b.air.lp(rad);
                    if(!muteExtras && wallHz56>0)
                        rad+=wall56*coupling56*b.bend56.run(p.outF+back);
                    // Extra radiation from a positive pressure front at each outlet.
                    // Based on the incident pressure after cylinder/header propagation.
                    // No change to pipe reflection, RNG sequence, or gain calibration.
                    if(!muteExtras && (lab53>=2 || spec.aircraftId==66 || spec.aircraftId==140)){
                        const double front=b.jetLP.lp(std::max(0.,p.outF));
                        const double body=b.jetBase.hp(front);
                        const double edge=b.jetEdge.hp(front);
                        const double pulse=b.jetDC.hp(.24*body+1.65*edge);
                        const double strength=1-(1-hold82)*smooth01(clampd((rpm()/spec.redline-.32)/.37,0,1));
                        if(lab53>=2){
                            double dp=std::max(0.,front-b.prev53);b.prev53=front;
                            double snap=std::min(1600.,dp*45.);
                            b.time53+=DT;
                            const double u=b.time53/(.0038+(time56-.0038)*scale56);
                            const double window=u>0&&u<6 ? u*std::exp(1-u):0;
                            const double original=2*pulse+13*snap;
                            const double spread=b.jet56.lp(2*pulse+7*snap);
                            // Outgoing volume velocity at tip, relative to a 70 mm reference port.
                            const double areaRef=PI*.035*.035;
                            const double outward=std::max(0.,p.outF-back)*p.Y;
                            const double puff=b.puff57.lp(outward)*(.4*575/areaRef);
                            const double change=b.mean57.hp(puff);
                            const double old=original+scale56*(spread-original);
                            const double burst=window*old*(1-.92*flow57)+flow57*1.9*change;
                            if(collectors97 && b.sources97>1){
                                // Slew the event gain over the valve-to-outlet travel time.
                                // Applying a new cylinder's gain instantly can step a live collector wave.
                                b.amp96+=b.gainRate96*(b.amp53-b.amp96);
                                b.burst96+=b.weight96*(b.amp96*burst-b.burst96);
                                rad+=jet55*(lab53==5?.14:.075)*strength*b.burst96;
                            }else rad+=jet55*(lab53==5?.14:.075)*strength*b.amp53*burst;
                        }else rad+=strength*pulse;
                    }
                    if(spec.innerCollectors) {
                        const size_t i=size_t(&b-banks.data());
                        innerInput[i<6?0:1]+=rad;
                    }
                    // Alternate banks only for the single-stack V12 layouts in this lab.
                    if(banks.size()==12 && spec.cyl.size()==12){
                        const auto index=&b-banks.data();
                        const bool near=index<6;
                        rad*=1.+side57*(near?.68:-.68);
                    }
                    if (side57>0 && banks.size()>1 && !(banks.size()==12 && spec.cyl.size()==12)){
                        // Use the existing pan order; no change to gas flow or ignition.
                        const double pos=1.-2.*double(&b-banks.data())/double(banks.size()-1);
                        rad*=1.+.68*side57*pos;
                    }
                    if(paths90){
                        b.ray88.write(rad);
                        if(paths88>0 && b.lag88>0)rad+=paths88*(b.ray88.read(1+b.lag88)-rad);
                    }
                    exL += rad * b.panL; exR += rad * b.panR;
                }
            }
        }
        if(spec.innerCollectors) {
            const double left=innerExhaust[0].sample(innerInput[0]);
            const double right=innerExhaust[1].sample(innerInput[1]);
            exL=.68*exL+.30*left+.11*right;
            exR=.68*exR+.30*right+.11*left;
        }
    }

    // Unburnt mixture lighting up in the hot exhaust: the pops and bangs.
    double afterfire(Bank& b) {
        b.fuel -= b.fuel * DT * (1.6 + 40 * spec.catalyst);
        if (b.popEnv < 0.02) {
            const double unit = Vd * 1.2;
            const double f = b.fuel / unit;
            if (f > 0.15 && heat > 0.12 && rng.uni() < DT * std::min(f, 6.0) * 7.0 * (0.15 + spec.crackle)) {
                b.popAmp = std::min(f, 4.0) * (0.25 + rng.uni()) * unit * 55000;
                b.popEnv = b.popTail = 1; b.popRise = 0; b.popTau = 0.0010 + 0.0022 * rng.uni();
                b.fuel *= 0.35;
            }
        }
        if (b.popTail <= 1e-4) return 0;
        b.popEnv  -= b.popEnv * DT / b.popTau;
        b.popTail -= b.popTail * DT / (b.popTau * 4);
        b.popRise += (1 - b.popRise) * DT / 0.00012;
        // The burning pocket swells, then shrinks again as it cools: a crack, not a thud.
        // Limited so it never exceeds a strong blowdown pulse.
        const double swell = (b.popEnv - 0.25 * b.popTail) * b.popRise;
        return clampd(b.popAmp * 1.25 * swell, -0.25, 0.60) * (1 + 0.5 * rng.bi()) * (0.25 + 0.75 * warm) * (plain || spec.kind == Kind::Rotary ? 1 : clampd(rpm() / spec.idle - 1, 0.3, 1));     // softer right after a start and near idle
    }

    // ---- a loose flap ---------------------------------------------------------------------
    // Gas pressure pushes the flap open, the pressure drops, the flap slaps shut, and again.
    // Nothing times it: the pitch comes from its tension, which is never steady.
    double flapSound() {
        const double n = clampd(rpm() / spec.redline, 0, 1);
        tank += DT * (thr > 0.05 ? (0.25 - tank) / 3.0 : (1 - tank) / 1.2);               // a long one runs out of pressure
        if (leak > 0) leak -= DT; else if (thr < 0.05 && rng.uni() < DT * 0.35) leak = 0.05 + 0.15 * rng.uni();
        const double to = std::sqrt(thr) * (1.3 + 1.7 * tank) * (spark ? 1 : 0.3) + (leak > 0 ? 1.25 : 0);
        push += (to - push) * DT / (to > push ? 0.02 : 0.25);

        const double tune = (50 + 45 * n) * (0.45 + 0.35 * std::min(push, 3.0)) * std::exp(30 * sway.lp(rng.bi()));      // Hz
        const double w = 2 * PI * tune, open = 0.1 * std::tanh(25 * std::max(0.0, flapX)), flow = open * std::sqrt(gut);
        gut = std::max(0.0, gut + DT * (90 * (push - gut) - 3500 * flow));
        const bool shut = flapX < 0;
        flapV += DT * (w * w * (gut - grip - flapX * (shut ? 4 : 1)) - w * (shut ? 1.6 : 0.25) * flapV);
        flapX += DT * flapV;
        if (!shut && flapX < 0) grip = 1 + 0.22 * rng.uni() * (rng.uni() < 0.12 * (1.6 - tank) ? 2 : 1);                  // sticks a little differently each time

        const double jet = flow * (1 + 0.10 * wet.lp(rng.bi()));                           // the air is turbulent
        const double y = soft.lp((jet - flowWas) * SR / 2000); flowWas = jet;
        return y + 0.7 * cheeks.run(y);
    }

    // ---- crankshaft, clutch, gearbox, car -----------------------------------------------
    double ratio(int g) const {
        if (g <= 0) return 0;
        if (spec.gears == 1) return gTop;
        double u = static_cast<double>(spec.gears - g) / (spec.gears - 1);
        return gTop * std::pow(spec.spread, std::pow(u, 1.12));
    }
    void stepCrank(double gasTorque) {
        const double n = omega * 60 / (2 * PI) / spec.redline;
        const double vol = spec.litres * 1e-3 * (spec.kind == Kind::Rotary ? 2 : 1);
        const double fmep = (0.55 + 0.45 * n + 0.75 * n * n) * 1e5 * spec.friction;
        const double strokes = spec.kind == Kind::TwoStroke ? 2 * PI : 4 * PI;
        double T = gasTorque;
        double drag = fmep * vol / strokes;
        if (spec.blown == Blown::Roots) drag += 0.10 * boost * vol / strokes * 4;
        if (spec.blown == Blown::Centrifugal) {
            const double rise = boost + PATM*(1-inletRatio);
            drag += vol/strokes * (0.35*rise + 3000*impellerSpeed*impellerSpeed);
        }
        T -= omega > 0.5 ? drag : drag * omega * 2;

        if (cranking()) T += std::max(0.0, starterFree() - omega) * peakTorque * (0.09 - 0.022 * cold) / motor.turn;
        torqueLP += (T - torqueLP) * DT * 14;
        showT += (T - showT) * DT * 5;
        if (spec.propeller) ripple = (T-torqueLP)/peakTorque;

        double load = 0;
        if (spec.propeller) {
            const double wr = spec.redline * 0.97 * 2 * PI / 60;
            load = peakTorque * 0.92 * (omega / wr) * (omega / wr);
            // Listening trial: PI adjustment of the propeller load coefficient.
            if(propGoal>0 && spec.aircraftId==1){
                const double err=(rpm()-propGoal)/propGoal;
                loadTrim=clampd(loadTrim+DT*3.5*err,-.4,1.6);
                load*=clampd(1.+loadTrim+1.4*err,.6,2.8);
            }
            // Approximate increased blade pitch near rated speed. Keep the hard cut as backup.
            if(spec.aircraftId==129){
                // Watts fixed pitch: quadratic static load without governor.
                load*=1.09;
            } else if(spec.aircraftId==105){
                // Front engine drives fixed-pitch aft disc, rear drives variable forward disc.
                if(spec.tandem) load*=1.055;
                else load+=peakTorque*.27*smooth01((omega/wr-.998)/.03);
            } else if(spec.aircraftId==17 || spec.aircraftId==18 || spec.aircraftId==24 || spec.aircraftId==74){
                // Smooth governor response before the spark cut, independent on each shaft.
                const double gain=spec.aircraftId==24 ? .24 : .18;
                load += peakTorque*gain*smooth01((omega/wr-.994)/.035);
            } else if(spec.aircraftId==14 || spec.aircraftId==69 || spec.aircraftId==71 || spec.aircraftId==86 || spec.aircraftId==87 || spec.aircraftId==90 || (spec.aircraftId>=91 && spec.aircraftId<=94))
                load += peakTorque*(spec.aircraftId==14?.16:.32)*smooth01((omega/wr-1.0)/.03);
            else if(omega>wr)
                load += peakTorque*.42*smooth01((omega/wr-1.0)/.028);
        } else {
            load = clutchTorque();
            stepCar(load * ratio(gear) * 0.94);
        }
        if (!holdRpm) omega = std::max(0.0, omega + (T - load) / spec.inertia * DT);
    }

    // The clutch is a friction plate in series with a springy driveline. It locks once both
    // sides turn together, and slips when asked for more torque than it is clamped for.
    double clutchTorque() {
        if (gear == 0) { twist = shaftT = 0; locked = false; return 0; }
        const double idleW = spec.idle * 2 * PI / 60, redW = spec.redline * 2 * PI / 60;
        const double wg = wheel * ratio(gear), d = omega - wg;
        double engage = bite * (1 - smooth01(clutchPedal * 1.15));
        if (locked && !shifting && (wg < idleW * 0.90 || (pedal < 0.03 && wg < idleW * 1.12))) locked = false;
        if (!locked) {                                                    // pulling away: hold the revs up and let it slip
            const double lift = std::pow(pedal, 1.3);
            const double bitePoint = idleW * 1.42 * (1 - lift) + (idleW + 0.34 * (redW - idleW)) * lift;
            engage *= launchHold ? 0 : smooth01((omega - 0.82 * bitePoint) / (0.55 * bitePoint));
            if (std::fabs(d) < 0.012 * redW && wg > idleW * 1.15 && bite > 0.9 && clutchPedal < 0.1) locked = true;
        }
        const double cap = peakTorque * 2.3 * engage * std::sqrt(engage);
        if (cap < 1e-6) { twist = shaftT = 0; return 0; }
        const double wn = 2 * PI * (3.6 + 0.9 * gear), K = spec.inertia * wn * wn, C = 2 * 0.24 * spec.inertia * wn;
        twist += d * DT;
        double Ts = K * twist + C * d;
        if (std::fabs(Ts) > cap) { Ts = Ts > 0 ? cap : -cap; twist = (Ts - C * d) / K; }
        shaftT = Ts;
        return Ts;
    }

    // Driven wheels and car are separate, joined by tyre grip, so the wheels can spin or lock.
    void stepCar(double drive) {
        const double m = spec.mass, mw = m * 0.05;
        slip = (wheel - vel) / std::max(1.5, std::max(wheel, vel));
        tyreF = m * 9.81 * spec.grip * std::sin(1.5 * std::atan(8.5 * slip));
        const double stop = brake * std::min(9.0, spec.grip * 10.5) * m;
        const double top = spec.vmax / 3.6, dragK = peakTorque * 0.85 * gTop / (top * top);
        const double before = vel;
        wheel += DT / mw * (drive - tyreF - 0.35 * stop * clampd(wheel * 8, 0, 1));
        vel   += DT / m * (tyreF - 0.65 * stop * clampd(vel * 8, 0, 1) - 0.12 * m * clampd(vel * 4, 0, 1) - dragK * vel * vel);
        if (wheel < 0) wheel = 0;
        if (vel < 0) vel = 0;
        accel += ((vel - before) / DT - accel) * DT * 12;                  // smoothed for the g-meter
    }

    // ---- valve train, block, starter, gears -----------------------------------------------
    void valveTicks(Cylinder& c, double a) {
        const double prev = c.lastPh < 0 ? c.lastPh + 720 : c.lastPh;
        if (spec.kind != Kind::FourStroke) return;
        const double n = 0.25 + rpm() / spec.redline, loud = spec.diesel || spec.propeller || spec.plain ? n * n : n * (1 + 0.2 * n);
        if (prev < spec.ivc && a >= spec.ivc) tick += loud * (0.7 + 0.5 * rng.uni());
        if (prev < spec.evc && a >= spec.evc && prev > 90) tick += loud * (0.5 + 0.5 * rng.uni());
    }
    void stepMechanical(double knock, double& mech) {
        const double k = knockHp.hp(knock) * 2.2e-4;
        clunk -= clunk * DT * 420;
        // A diesel knocks almost as hard at idle as under load, and the whole block rings with it.
        double low = 1, knocks = k, ring = 0;
        if (spec.diesel && !plain) {
            const double top = 0.7 * spec.redline;
            low = 1 + (std::max(1.0, top / std::max(rpm(), 0.9 * spec.idle)) - 1) * (1 - ease * (0.2 + 0.8 * thrLP));
            const double f = inCabin ? 0 : clampd((low - 1) / (top / spec.idle - 1), 0, 1);      // 1 at idle, 0 at high revs
            knocks *= 1 + 3 * f;
            ringing = std::max(ringing * (1 - DT / 0.014), std::fabs(k));
            ring = ringLp2.lp(ringLp1.lp(rng.bi())) * ringing * 3 * f * (1 + 3 * f) * low;
        }
        const double ex = (knocks + tickLp.lp(tick * (0.6 + rng.bi())) * 2.0) * low + clunk * (0.7 + 0.6 * rng.bi());
        tick -= tick * DT * 2600;
        double input50=mix52?knocks*low+.354813389*(ex-knocks*low):ex;
        double y = ring + res[0].run(input50) * 1.2 + res[1].run(input50) + res[2].run(input50) * 0.8;
        mech = mechLp.lp(y) * gMech * spec.mechLevel;
        if (muteExtras) return;
        if (spec.pumpInjector) {
            cam -= cam * DT / 0.007;
            seat -= seat * DT / 0.0016;
            const double rattle = head.run(camNoise.bi() * cam);
            const double tap = needle.run(camNoise.bi() * seat);
            const double speed = rpm() / spec.redline;
            mech *= 1 - running * (0.48 + 0.33 * turbo);
            mech += (0.30 + 1.65 * speed + 0.45 * turbo) * (2.5 * rattle + 1.16 * tap);
        }

        const double release55=trim55 && lab53==5 && startT>=0 && catchT<=0 ? 1-smooth01(clampd(startT/.32,0.,1.)) : (lab53==5 && catchT<=0?.22:1.);
        mech *= mech83;
        mech += release55*starter55*starterSound();
        if (spec.gearWhine > 0 && gear > 0 && !spec.propeller) {            // straight-cut gears
            phGear += wheel * gTop * (1.6 + 0.12 * gear) * 7.0 * DT;
            if (phGear > 2 * PI) phGear -= 2 * PI * std::floor(phGear / (2 * PI));
            const double l = 0.3 + clampd(std::fabs(shaftT) / peakTorque, 0, 1);
            mech += (std::sin(phGear) + 0.4 * std::sin(2 * phGear)) * spec.gearWhine * l * 0.05 * clampd(vel / 25, 0, 1);
        }
    }
    // Four kinds of starter, then fitted to the engine. Wait: extra seconds of cold cranking. Pitch: how
    // bright the gears are. Lug: how much each compression slows it. Kick: no motor, a boot on a lever.
    struct Starter { double turn = 1, wait = 0.35, pitch = 1, lug = 0.6; bool kick = false; double teeth = 130, tone = 0.4; };
    Starter motor;
    static constexpr double KICK = 0.80;                                   // seconds from one kick to the next
    Starter pickStarter() const {
        Starter m;
        const double each = spec.litres / static_cast<double>(spec.cyl.size());
        if (spec.flap)                           m.wait = 0;
        else if (spec.propeller)                 m = {0.42, 1.00, 1.15};                   // inertia starter, very slow
        else if (spec.diesel && spec.litres > 6) m = {0.72, 0.55, 1.20, 0.3};              // big geared starter
        else if (spec.kind == Kind::TwoStroke)   m = {1.70, 0.00, 0.60, 0.6, true};
        else {
            if (spec.mass < 450)                 m = {1.20, 0.05, 1.20};                   // motorbike
            // High compression and big cylinders are harder to turn.
            m.turn *= clampd(1 - 0.022 * (spec.compression - 10) - 0.25 * (each - 0.55), 0.78, 1.15);
        }
        // A bigger engine has more flywheel teeth, and it rings lower, like the rest of its block.
        m.teeth = clampd(110 + 9.5 * spec.litres, 110, 176);
        m.pitch = clampd(m.pitch * std::pow(3 / spec.litres, 0.30) * std::sqrt(spec.block[0] / 850)
                         * clampd(std::pow(0.05 * spec.litres / spec.inertia, 0.35), 0.8, 1.25), 0.60, 1.75);
        // Lightly loaded teeth whine, heavily loaded ones grind.
        m.tone = clampd(2.4 / (each * spec.compression), 0.2, 0.9);
        if (spec.voice.mesh) m.pitch = spec.voice.pitch;
        return m;
    }
    bool cranking() const { return starter > 0 && (!motor.kick || std::fmod(kickT, KICK) < 0.28); }
    // The starter pinion grinds on the flywheel teeth. Each tooth hits a little differently, and
    // the motor strains into every compression, then runs on until the next one.
    double starterSound() {
        const bool on = cranking() && !spec.flap;
        if (on && grind < 1e-3) { thud = 1; pullAvg = 45 * motor.turn; }                                 // the pinion slams into mesh
        grind += ((on ? 1 : 0) - grind) * DT * (on ? 40 : 25);
        if (grind < 1e-3) return 0;
        const double pull = std::max(0.0, starterFree() - omega);
        pullAvg += (pull - pullAvg) * DT * 5;
        const double wobble = 1 + 0.22 * std::cos(thetaDeg * PI / 180);     // the flywheel never runs quite true
        const double strain = clampd(1 - motor.lug + motor.lug * pull / (pullAvg + 0.3), 0.3, 1.6) * wobble;
        // grit also sets the next start delay. Keep its draws on the old
        // clock even when the audible gear has a different effective ratio.
        phTooth += omega * motor.teeth / (2 * PI) * DT;
        if (phTooth >= 1) {
            phTooth -= 1;
            toothLevel = 0.45 + 0.8 * grit.uni();
            if (!spec.voice.mesh) tooth = toothLevel;
        }
        if (spec.voice.mesh) {
            meshPhase += omega * spec.voice.mesh / (2 * PI) * DT;
            if (meshPhase >= 1) { meshPhase -= 1; tooth = toothLevel; }
        }
        tooth -= tooth * DT * 1100;
        thud -= thud * DT * 45;
        const double x = cogLp.lp((tooth * (motor.tone + grit.bi()) + 0.55 * grit.bi()) * strain + 0.15 * thud * grit.bi());
        const double y = cog[0].run(x) + cog[1].run(x) * 0.9 + cog[2].run(x) * 0.7;
        if (spec.voice.mesh) {
            // Compression strokes load the gear train. Fade the pitched
            // component in as the crank moves and out as the drive releases.
            const double phase = thetaDeg * PI / 360 * spec.cyl.size();
            const double pulse = .5 + .5 * std::cos(phase);
            const double load = 1 + spec.voice.pulse * (2 * pulse * pulse - .75);
            const double gear = 2 * PI * meshPhase;
            const double ring = std::sin(gear) + .34 * std::sin(2 * gear + .4);
            const double whine = spec.voice.whine * smooth01(omega / 7) * ring;
            return spec.voice.gain * grind * load * (.40 * y + whine);
        }
        return grind * 0.46 * y;
    }
    double starterFree() const { return motor.turn * (33.75 - 10.5 * cold); }           // rad/s, slower when cold
    double roadSound() {
        if (muteExtras || spec.propeller) return 0;
        const double n = rng.bi(), sp = vel / 40;
        double y = roadLp.lp(n) * (0.6 + 2.4 * loose) * std::min(1.5, sp) + windHp.hp(windLp.lp(n)) * (0.2 + 0.75 * loose) * sp * sp;
        // Tyres past their grip: scrub plus a wavering squeal.
        const double over = clampd((std::fabs(slip) - 0.16) * 4, 0, 1) * clampd(std::fabs(wheel - vel) / 2.0, 0, 1);
        sqEnv += (over - sqEnv) * DT * (over > sqEnv ? 25 : 12);
        if (sqEnv > 0.002) y += sqEnv * ((sq1.run(n) * 17.0 + sq2.run(n) * 9.0) * spec.squeal + scrubLp.lp(n) * 1.3);
        return y;
    }

    // ---- turbo, blow-off valve, supercharger, propeller ----------------------------------------
    double blowerSound() {
        if (muteExtras || spec.blown == Blown::None) return 0;
        wob += 0.0006 * (rng.bi() - wob);
        double y = 0;
        if (spec.blown == Blown::Turbo) {
            const double rps = (250 + 2150 * turbo) / std::sqrt(spec.spool);      // turbo shaft speed
            phTurbo += rps * (1 + 0.05 * wob) * DT; phTurbo -= std::floor(phTurbo);
            const double lvl = std::pow(turbo, 1.6) * (0.35 + 0.65 * thr);
            y += (std::sin(2 * PI * phTurbo) * 0.55 + 0.30 * std::sin(4 * PI * phTurbo)) * lvl * 0.075 * spec.whistle;
            y += whLp.lp(rng.bi()) * lvl * turbo * 0.045 * spec.whistle;            // compressor rush
            if (bovT > 0) {
                bovT -= DT;
                double nz = bovLp.lp(rng.bi()); nz = bovHp.hp(nz);
                if (spec.bov == Valve::BlowOff) {
                    const double t = 0.55 - bovT;
                    y += nz * bovAmp * std::exp(-t * 8.5) * (1 - std::exp(-t * 220)) * 0.95;
                } else {                                                            // compressor surge: "stu-tu-tu"
                    const double t = 0.95 - bovT;
                    bovPhase += (27 - 15 * t) * DT; bovPhase -= std::floor(bovPhase);
                    const double chop = std::exp(-bovPhase * 5.5) * (1 - std::exp(-bovPhase * 60));
                    y += nz * bovAmp * chop * std::exp(-t * 2.6) * 1.5;
                    y += std::sin(2 * PI * phTurbo * 0.5) * chop * bovAmp * std::exp(-t * 3) * 0.10;
                }
            }
        } else if (spec.blown == Blown::Centrifugal) {
            const double hz = rpm()/60 * compressorRatio()*spec.compressor.blades;
            phBlower += hz*DT;
            phBlower -= std::floor(phBlower);
            const double level = impellerSpeed*(0.10+0.90*thr)*spec.whistle;
            const double air = whLp.lp(compressorNoise.bi());
            const double tone = std::sin(2*PI*phBlower)*(1-smooth01((hz*DT-.35)/.12));
            y = level * (air*(.47+.58*unload) + .076*tone*(1-unload));
        } else {
            // Meshing rotors: pitch locked to the crank, loudness follows boost.
            phBlower += omega / (2 * PI) * 2.15 * 6 * (1 + 0.004 * wob) * DT; phBlower -= std::floor(phBlower);
            const double p = 2 * PI * phBlower;
            const double lvl = (0.10 + 0.9 * boost / (spec.boostBar * 1e5)) * clampd(rpm() / spec.redline * 1.5, 0, 1);
            y += (std::sin(p) + 0.55 * std::sin(2 * p + 0.7) + 0.32 * std::sin(3 * p + 1.9) + 0.15 * std::sin(4 * p)) * lvl * 0.13 * spec.whistle;
        }
        return y;
    }
public: int directionMode=0;
    double broadside=0,active70=0,focus70=0;
private: double eddy[3]{};
    double propSound() {
        if (muteExtras) return 0;
        // Approximate pulse width and level from static tip speed.
        // Blade passage frequency still depends only on RPM, gearing and blade count.
        const double n = spec.propDiameter > 0
            ? omega * spec.propGear * spec.propDiameter / (2 * 250.0)
            : rpm() / spec.redline;
        phHub += omega / (2 * PI) * spec.propGear * DT;
        if (phHub >= 1) phHub -= std::floor(phHub);
        phProp += omega / (2 * PI) * spec.propGear * spec.propBlades * DT;
        if (phProp >= 1) { phProp -= std::floor(phProp); wob = 0.18 * rng.bi(); }
        const double w = (spec.helicalProp || common80) ? 0.11 - 0.065*n/(0.30+n) : 0.11 - 0.05 * clampd(n, 0, 1);
        // A small signed azimuthal component of blade loading at the wing root.
        // Keep axial pulse polarity and the blade passage frequency unchanged.
        const double tangential=spec.propHand ? 0.12*spec.propHand*spec.wingSide*std::sin(2*PI*phProp) : 0;
        const double x = (phProp - 0.5) / w; double bump = -x * std::exp(-0.5 * x * x);
        const double rawWind=rng.bi();
        double swish = propHp.hp(propLp.lp(rawWind)) * (0.35 + 1.4 * std::exp(-0.5 * x * x));
        // Static taxi experiment. Projected disc radius varies with listener angle.
        // Same shaft clock and turbulence as the baseline. No independent oscillator.
        if((common80 || spec.aircraftId==140 || spec.aircraftId==2 || spec.aircraftId==5 || spec.aircraftId==85) && (directionMode || active70>1e-6)){
            active70+=(double(directionMode!=0)-active70)*DT*65;
            focus70+=(double(directionMode==2)-focus70)*DT*65;
            const double side2=broadside*broadside;
            const double side4=side2*side2;
            const double projection=.50+(1.70+4.80*focus70)*side4;
            const double q=x/(1-.72*side4);
            const double edge=-q*std::exp(-.5*q*q);
            const double pulse=bump+.75*focus70*(edge-bump);
            // Shape only the broad blade pulse. Keep the T-6 tip Mach term independent.
            bump+=active70*(projection*pulse-bump);
            swish*=1+active70*.22*(side2-1);
        }
        if(bladeTest && (spec.aircraftId==1 || spec.aircraftId==44)){
            // Three radial stations. Approximate chord and wake width, not measured geometry.
            const double R=spec.aircraftId==1?1.7018:spec.propDiameter*.5;
            const double tip=omega*spec.propGear*R;
            const double theta=(phProp-.5)*2*PI/spec.propBlades;
            const double r[]={.46,.70,.90},chord[]={.14,.125,.082},weight[]={.14,.42,.44};
            double pulse=0;
            for(int j=0;j<3;j++){
                const double width=(chord[j]+.055)/r[j];
                const double ax=theta/width;
                const double tau=chord[j]*R/std::max(1.,tip*r[j]);
                eddy[j]+=DT/(DT+.38*tau)*(rawWind-eddy[j]);
                const double env=std::exp(-.5*ax*ax);
                const double load=-ax*env*(1+.60*wob);
                const double flow=(eddy[j]*2.8)*(.15+1.45*env);
                pulse+=weight[j]*(load+flow);
            }
            return (.80*pulse+.20*swish*spec.propSwish)*std::pow(clampd(tip/250.,0,1.1),2.1)*spec.propLevel*1.3;
        }
        if (spec.helicalProp || common80) {
            // The broad pulse preserves the low orders. A narrow, zero-mean
            // pulse adds upper harmonics near transonic speeds. Empirical
            // voicing, not calibrated SPL or a shock-wave solution.
            const double m = tipMach(omega);
            const double excess = std::max(0.0, m - 0.78);
            const double target = excess*excess / (0.0144 + excess*excess);
            tipEdge += (target - tipEdge) * (DT * 40.0);
            const double z = (phProp - 0.5) / (0.021 - 0.014 * tipEdge);
            const double sharp = -z * std::exp(-0.5*z*z);
            bump += 2.6 * tipEdge * sharp;
            if(spec.contra){
                double rearPhase=phProp+.37;
                rearPhase-=std::floor(rearPhase);
                const double zr=(rearPhase-.5)/(1.13*(.021-.014*tipEdge));
                bump-=.63/.76*2.6*tipEdge*zr*std::exp(-.5*zr*zr);
            }
        }
        const double bladeLevel=(spec.helicalProp || common80)
            ? 1.55*n*n/(.60+n*n) : std::pow(clampd(n,0,1.1),2.1);
        // Additional broadband wake as the pusher blades cross the disturbed flow.
        const double wake = spec.pusher ? 0.45 * (1.0 + std::cos(4 * PI * phProp)) : 0;
        // Counter-rotating three-blade discs: delayed rear pulse and twice-BPF interaction.
        if(spec.contra){
            double q=phProp+.37;
            q-=std::floor(q);
            double x2=(q-.5)/(1.13*w);
            double aft=-x2*std::exp(-.5*x2*x2);
            double cross=.12*std::sin(4*PI*phProp+.64);
            return (.76*bump*(1+wob)+.63*aft+cross+swish*spec.propSwish)*bladeLevel*spec.propLevel*1.3;
        }
        return (bump * (1 + wob) + swish * (spec.propSwish + wake + tangential)) * bladeLevel * spec.propLevel * 1.3;
    }
};

// =============================================================================
//  5. THE ENGINES       (add your own at the end of the list)
// =============================================================================

// Evenly or unevenly spaced firing: angles in crank degrees, one bank index per cylinder.
static std::vector<CylSpec> layout(const std::vector<double>& deg, const std::vector<int>& bank,
                                   const std::vector<double>& headerLen) {
    std::vector<CylSpec> v;
    for (size_t i = 0; i < deg.size(); ++i)
        v.push_back({deg[i], bank[i % bank.size()], headerLen[i % headerLen.size()], -1});
    return v;
}
static std::vector<double> even(int n, double cycle = 720) {
    std::vector<double> d;
    for (int i = 0; i < n; ++i) d.push_back(i * cycle / n);
    return d;
}

// Stable CLI ids are independent of the chronological display order.
static constexpr int aircraftOrder[]={
    2,66,68,84,5,109,31,110,87,32,88,1,85,140,67,69,70,111,89,90,71,72,7,86,107,73,108,112,113,
    124,125,127,41,122,42,123,126,43,128,116,119,117,114,115,118,120,11,10,15,13,12,14,
    38,39,40,36,35,37,
    129,44,130,134,135,45,131,121,46,136,132,137,133,6,138,8,34,139,9,94,65,
    52,51,55,56,100,53,83,29,54,57,58,59,60,98,104,19,16,106,79,105,80,23,63,64,101,25,17,97,61,81,99,22,103,77,33,62,26,30,24,20,18,21,28,75,82,74,102,27,76,78,95,96,
    91,47,48,50,93,49,92,
};
static constexpr int aircraftCount=sizeof(aircraftOrder)/sizeof(int);
static constexpr int positionOf(int id){
    for(int i=0;i<aircraftCount;++i)if(aircraftOrder[i]==id)return i;
    return -1;
}
static std::vector<EngineSpec> makeEngines() {
    std::vector<EngineSpec> list;
    auto add = [&](int id, const std::string& name, const std::string& blurb, const std::function<void(EngineSpec&)>& f, Compressor drive = {}, StartVoice voice = {}) {
        EngineSpec s; s.aircraftId=id; s.name = name; s.blurb = blurb; f(s);
        // Apply after family copies. A drive specification belongs to one installation.
        s.compressor=drive;
        s.voice=voice; // family copies must not opt other aircraft in
        if (drive.low>0) s.blown=Blown::Centrifugal;
        else if (s.blown==Blown::Centrifugal) s.blown=Blown::Roots;
        list.push_back(s);
    };

    add(1,"P-51D Mustang", "Packard V-1650-7 Merlin, four blades", [](EngineSpec& s) {
        s.cyl = layout(even(12), {0, 11, 4, 7, 2, 9, 5, 6, 1, 10, 3, 8}, {0.22, 0.20, 0.18});
        s.litres = 27; s.boreStroke = 5.4 / 6.0; s.compression = 6.0; s.idle = 600; s.redline = 3000; s.inertia = 8;
        s.evo = 114; s.evc = 384; s.ivo = 340; s.ivc = 598; s.burnVar = 0.10;
        s.headerDia = 0.059;
        s.exhaust = {{0.16, 0.066, 14000, 0.99}};
        s.steep = 1.3; s.crackle = 0.35; s.exNoise = 0.41; s.airHz = 1600; s.plenum = 14; s.runnerLen = 0.4;
        s.blown = Blown::Roots; s.boostBar = 1.04; s.whistle = 0.49;
        s.inLevel = 0.25; s.mechLevel = 0.20; s.propeller = true; s.propGear = 0.479; s.propBlades = 4; s.propLevel = 0.59;
        s.block = {{600, 1300, 2600}};
        s.pedalTime = 0.8;
    });

    add(2,"T-6 Texan", "R-1340-AN-1 Wasp, direct drive, two blades", [](EngineSpec& s) {
        s.cyl = layout(even(9), {0}, {0.46, 0.76, 1.06, 1.36, 0.31, 0.61, 0.91, 1.21, 1.51});
        s.blown = Blown::Roots; s.boostBar = 0.21; s.whistle = 0.12;
        s.litres = 21.96; s.boreStroke = 1.0; s.compression = 6.0; s.idle = 520; s.redline = 2250; s.inertia = 7;
        s.evo = 112; s.evc = 390; s.ivo = 338; s.ivc = 600; s.burnVar = 0.105;
        s.headerDia = 0.063;
        s.exhaust = {{0.60, 0.120, 9000, 0.98}, {0.40, 0.120, 9000, 0.98}};
        s.steep = 1.1; s.crackle = 0.3; s.exNoise = 0.7; s.airHz = 3200; s.plenum = 10; s.runnerLen = 0.6;
        s.inLevel = 0.2; s.mechLevel = 0.22; s.propeller = true; s.propGear = 1.0; s.propBlades = 2; s.propLevel = 1.12;
        // FAA A-2-575, Hamilton Standard 12D40 maximum diameter, 109 inches.
        s.propDiameter = 2.7686; s.helicalProp = true;
        s.block = {{520, 1200, 2400}};
        s.pedalTime = 0.9;                            // a big lever, moved with care
    });

    add(5,"F4U-1 Corsair", "R-2800-8W Double Wasp, three blades", [](EngineSpec& s) {
        // Alternate rows at 40-degree intervals, grouped into six outlets.
        s.cyl = layout(even(18), {0, 2, 4, 1, 3, 5}, {0.37, 0.54, 0.46, 0.32, 0.51, 0.43, 0.29});
        s.blown = Blown::Roots; s.boostBar = 0.81; s.whistle = 0.26;
        s.litres = 45.96; s.boreStroke = 5.75 / 6.0; s.compression = 6.65; s.idle = 520; s.redline = 2700; s.inertia = 15;
        s.evo = 112; s.evc = 390; s.ivo = 338; s.ivc = 600; s.burnVar = 0.09;
        s.headerDia = 0.061;
        s.exhaust = {{0.60, 0.120, 9000, 0.98}, {0.40, 0.120, 9000, 0.98}};
        s.steep = 1.1; s.crackle = 0.3; s.exNoise = 0.56; s.airHz = 3200; s.plenum = 22; s.runnerLen = 0.49;
        s.inLevel = 0.2; s.mechLevel = 0.22; s.propeller = true; s.propGear = 0.5; s.propBlades = 3; s.propLevel = 0.88;
        s.block = {{520, 1200, 2400}};
        s.pedalTime = 0.9;                            // a big lever, moved with care
    });

    add(6,"Tempest Mk V", "Napier Sabre IIB, paired H-24 firing", [](EngineSpec& s) {
        // Top and bottom cranks fire together. Vertical neighbours share a stack.
        const int top[] = {1,9,5,12,3,8,6,10,2,7,4,11};
        const int bottom[] = {6,10,2,7,4,11,1,9,5,12,3,8};
        s.cyl.clear();
        for (int i = 0; i < 12; ++i) {
            s.cyl.push_back({60.0*i, top[i]-1, 0.19, -1});
            s.cyl.push_back({60.0*i, bottom[i]-1, 0.23, -1});
        }
        s.litres = 36.65; s.boreStroke = 5.0/4.75; s.compression = 7; s.idle = 790; s.redline = 3850; s.inertia = 9;
        s.evo = 116; s.evc = 390; s.ivo = 330; s.ivc = 600; s.burnVar = 0.065;
        s.headerDia = 0.055; s.exhaust = {{0.19, 0.080, 13800, 0.99}};
        s.steep = 1.4; s.crackle = 0.25; s.exNoise = 0.35; s.airHz = 4200; s.plenum = 18; s.runnerLen = 0.33;
        s.blown = Blown::Roots; s.boostBar = 0.76; s.whistle = 0.42;
        s.inLevel = 0.24; s.mechLevel = 0.14; s.propeller = true; s.propGear = 17.0/62; s.propBlades = 4; s.propLevel = 0.64;
        s.block = {{720, 1560, 3100}}; s.pedalTime = 0.75;
    });

    add(7,"F2G-1 Super Corsair", "R-4360-4 Wasp Major, four rows of seven", [](EngineSpec& s) {
        // Approximate seven groups of exhausts with staggered lengths across rows.
        s.cyl = layout(even(28), {0, 3, 6, 2, 5, 1, 4}, {0.40, 0.64, 0.482, 0.563});
        s.litres = 71.49; s.boreStroke = 5.75/6.0; s.compression = 6.7; s.idle = 550; s.redline = 2700; s.inertia = 23;
        s.evo = 112; s.evc = 390; s.ivo = 338; s.ivc = 600; s.burnVar = 0.095;
        s.headerDia = 0.062; s.exhaust = {{0.36, 0.135, 9300, 0.98}, {0.27, 0.140, 9500, 0.98}};
        s.steep = 1.15; s.crackle = 0.32; s.exNoise = 0.41; s.airHz = 2900; s.plenum = 35; s.runnerLen = 0.55;
        s.blown = Blown::Roots; s.boostBar = 0.63; s.whistle = 0.21;
        s.inLevel = 0.20; s.mechLevel = 0.22; s.propeller = true; s.propGear = 11.0/40; s.propBlades = 4; s.propLevel = 1.03; s.propSwish = 0.94;
        s.block = {{395, 970, 2080}}; s.pedalTime = 1.05;
    });


    add(8,"Tempest Mk II", "Bristol Centaurus V, two rows of nine, four blades", [](EngineSpec& s) {
        s.cyl = layout(even(18), {0, 2, 4, 1, 3, 5}, {0.26, 0.48, 0.39, 0.57, 0.31, 0.51, 0.42});
        s.litres = 53.6; s.boreStroke = 5.75/7.0; s.compression = 7.2; s.idle = 580; s.redline = 2700; s.inertia = 17;
        s.evo = 115; s.evc = 386; s.ivo = 336; s.ivc = 598; s.burnVar = 0.085;
        s.headerDia = 0.068; s.exhaust = {{0.33, 0.122, 11000, 0.98}};
        s.steep = 1.18; s.crackle = 0.24; s.exNoise = 0.47; s.airHz = 3150; s.plenum = 27; s.runnerLen = 0.51;
        s.blown = Blown::Roots; s.boostBar = 0.55; s.whistle = 0.20;
        s.inLevel = 0.24; s.mechLevel = 0.15; s.propeller = true; s.propGear = 0.4; s.propBlades = 4; s.propLevel = 0.93;
        s.block = {{455, 1080, 2230}}; s.pedalTime = 0.87;
    });

    add(9,"Spitfire F Mk 24", "Rolls-Royce Griffon 61, five blades", [](EngineSpec& s) {
        s.cyl = layout(even(12), {0, 11, 4, 7, 2, 9, 5, 6, 1, 10, 3, 8}, {0.19, 0.17, 0.21});
        s.litres = 36.7; s.boreStroke = 6.0/6.6; s.compression = 6; s.idle = 620; s.redline = 2750; s.inertia = 10;
        s.evo = 114; s.evc = 390; s.ivo = 338; s.ivc = 600; s.burnVar = 0.09;
        s.headerDia = 0.068; s.exhaust = {{0.15, 0.074, 14100, 0.99}};
        s.steep = 1.34; s.crackle = 0.4; s.exNoise = 0.44; s.airHz = 3750; s.plenum = 18; s.runnerLen = 0.43;
        s.blown = Blown::Roots; s.boostBar = 1.24; s.whistle = 0.52;
        s.inLevel = 0.25; s.mechLevel = 0.21; s.propeller = true; s.propGear = 0.451; s.propBlades = 5; s.propLevel = 0.77;
        s.block = {{545, 1130, 2320}}; s.pedalTime = 0.79;
    });

    // German aircraft. Shared inverted V12 model with individual exhaust stacks.
    auto inverted = [](EngineSpec& s, double litres, double boreStroke, double compression,
                       int rpm, double gear, double boost, double length, double whine) {
        s.cyl = layout(even(12), {0,7,4,9,2,6,5,10,1,8,3,11}, {length, length*1.1, length*0.94});
        s.litres = litres; s.boreStroke = boreStroke; s.compression = compression;
        s.idle = rpm > 3000 ? 680 : 600; s.redline = rpm; s.inertia = litres * 0.27;
        s.evo = 113; s.evc = 388; s.ivo = 336; s.ivc = 597; s.burnVar = 0.085;
        s.headerDia = litres > 40 ? 0.073 : 0.065;
        s.exhaust = {{length, s.headerDia * 1.1, 13500, 0.99}};
        s.steep = 1.25; s.crackle = 0.34; s.exNoise = 0.42; s.airHz = 3600;
        s.plenum = litres * 0.48; s.runnerLen = 0.43;
        s.blown = Blown::Roots; s.boostBar = boost; s.whistle = whine;
        s.inLevel = 0.26; s.mechLevel = 0.21; s.propeller = true;
        s.propGear = gear; s.propBlades = 3; s.propLevel = 0.78;
        s.block = {{530, 1190, 2340}}; s.pedalTime = 0.78;
    };
    add(10,"Bf 109 K-4", "DB 605 DC, inverted V12", [&](EngineSpec& s) {
        inverted(s, 35.7, 154.0/160, 8.4, 2800, 1/1.685, 0.94, 0.155, 0.66); s.wetBoost = 0.4;
        s.block = {{615, 1340, 2680}}; s.propLevel = 0.64;
    });
    add(11,"Fw 190 A-8", "BMW 801 D-2, two rows of seven", [](EngineSpec& s) {
        s.cyl = layout(even(14), {0, 3, 6, 2, 5, 1, 4}, {0.32, 0.53, 0.40, 0.62, 0.45, 0.57});
        s.litres = 41.8; s.boreStroke = 1; s.compression = 7.2; s.idle = 590; s.redline = 2700; s.inertia = 13;
        s.evo = 112; s.evc = 390; s.ivo = 336; s.ivc = 600; s.burnVar = 0.10;
        s.headerDia = 0.067; s.exhaust = {{0.28, 0.100, 11500, 0.98}};
        s.steep = 1.20; s.crackle = 0.32; s.exNoise = 0.56; s.airHz = 3100; s.plenum = 21; s.runnerLen = 0.54;
        s.blown = Blown::Roots; s.boostBar = 0.56; s.whistle = 0.24;
        s.inLevel = 0.25; s.mechLevel = 0.29; s.propeller = true; s.propGear = 0.54; s.propBlades = 3; s.propLevel = 0.86;
        s.block = {{470, 1080, 2120}}; s.pedalTime = 0.82;
    });
    add(12,"Fw 190 D-13", "Jumo 213 F-1, inverted V12", [&](EngineSpec& s) {
        inverted(s, 35, 150.0/165, 6.5, 3250, 1/2.4, 0.95, 0.175, 0.41); s.wetBoost = 0.32;
        s.block = {{625, 1400, 2640}}; s.runnerLen = 0.36;
    });
    add(13,"Ta 152 H-1", "Jumo 213 E-1, high-altitude variant", [&](EngineSpec& s) {
        inverted(s, 35, 150.0/165, 6.5, 3250, 1/2.4, 0.88, 0.205, 0.52); s.wetBoost = 0.32;
        s.plenum = 22; s.runnerLen = 0.51; s.propLevel = 0.89;
    });
    add(14,"Ta 152 C-3", "DB 603 LA, inverted V12", [&](EngineSpec& s) {
        inverted(s, 44.5, 162.0/180, 7.5, 2700, 1/1.93, 0.86, 0.185, 0.49); s.wetBoost = 0.3;
        s.block = {{465, 1030, 2030}}; s.propLevel = 0.87;
    });
    add(15,"Do 335 A-1", "Twin DB 603 series, front tractor and rear pusher", [&](EngineSpec& s) {
        inverted(s, 44.5, 162.0/180, 7.4, 2700, 1/1.93, 0.52, 0.215, 0.33);
        s.tandem = true; s.propLevel = 0.83; s.pedalTime = 0.85;
    });

    // Japanese twin-row radials. Exhaust paths and inertia are estimates.
    add(16,"A6M5 Zero 52", "Sakae 21, 14 cylinders, 3.05 m three-blade prop", [](EngineSpec& s) {
        s.cyl = layout(even(14), {0, 5, 10, 4, 9, 3, 8, 2, 7, 1, 6, 0, 5, 10},
                       {0.23, 0.42, 0.29, 0.47, 0.31, 0.41, 0.27});
        s.litres = 27.86; s.boreStroke = 130.0/150; s.compression = 7.2;
        s.idle = 590; s.redline = 2750; s.inertia = 8.5;
        s.evo = 113; s.evc = 388; s.ivo = 336; s.ivc = 598; s.burnVar = 0.095;
        s.headerDia = 0.055; s.exhaust = {{0.17, 0.067, 12800, 0.99}};
        s.steep = 1.18; s.crackle = 0.29; s.exNoise = 0.46; s.airHz = 3600;
        s.plenum = 14; s.runnerLen = 0.44; s.blown = Blown::Roots; s.boostBar = 0.33; s.whistle = 0.20;
        s.inLevel = 0.24; s.mechLevel = 0.23; s.propeller = true; s.propGear = 7.0/12;
        s.propBlades = 3; s.propDiameter = 3.05; s.propLevel = 0.80;
        s.block = {{560, 1280, 2520}}; s.pedalTime = 0.77;
    }, {}, {158, .79, .53, .024, .64, .92});

    auto homare = [](EngineSpec& s, double diameter) {
        s.cyl = layout(even(18), {0, 5, 10, 15, 2, 7, 12, 17, 4, 9, 14, 1, 6, 11, 16, 3, 8, 13},
                       {0.25, 0.44, 0.33, 0.50, 0.28, 0.41});
        s.litres = 35.8; s.boreStroke = 130.0/150; s.compression = 8;
        s.idle = 630; s.redline = 3000; s.inertia = 11.0 + 2.0 * std::pow(diameter/3.05, 2);
        s.evo = 112; s.evc = 390; s.ivo = 334; s.ivc = 598; s.burnVar = 0.085;
        s.headerDia = 0.056; s.exhaust = {{0.18, 0.064, 13000, 0.99}};
        s.steep = 1.24; s.crackle = 0.32; s.exNoise = 0.44; s.airHz = 3650;
        s.plenum = 18; s.runnerLen = 0.45; s.blown = Blown::Roots; s.boostBar = 0.67; s.whistle = 0.32; s.wetBoost = 0.25;
        s.inLevel = 0.25; s.mechLevel = 0.22; s.propeller = true; s.propGear = 0.5;
        s.propBlades = 4; s.propDiameter = diameter; s.propLevel = 0.92;
        s.block = {{525, 1220, 2460}}; s.pedalTime = 0.8;
    };
    add(17,"Ki-84-I Hayate", "Ha-45-21 Homare, 3.05 m four-blade prop", [&](EngineSpec& s) {
        homare(s, 3.05);
    });
    add(18,"N1K2-J Shiden-Kai", "Homare 21, 3.30 m four-blade prop", [&](EngineSpec& s) {
        homare(s, 3.30);
    });

    add(19,"Ki-61-I Hien", "Ha-40, inverted V12, 3 blades", [&](EngineSpec& s) {
        inverted(s, 33.93, 150.0/160, 7.0, 2500, 0.646, 0.33, 0.18, 0.28);
        s.block = {{570, 1220, 2410}}; s.propLevel = 0.73;
    });
    add(20,"Ki-61-II Kai Hien", "Ha-140, inverted V12, 3 blades", [&](EngineSpec& s) {
        inverted(s, 33.93, 150.0/160, 7.5, 2750, 0.594, 0.59, 0.19, 0.37);
        s.wetBoost = 0.23; s.block = {{565, 1240, 2460}};
    });
    add(21,"Ki-100-I Goshiki", "Ha-112-II Kinsei 62, two rows of seven", [](EngineSpec& s) {
        s.cyl = layout(even(14), {0, 5, 10, 4, 9, 3, 8, 2, 7, 1, 6, 0, 5, 10},
                       {0.30, 0.48, 0.36, 0.52, 0.31, 0.47, 0.29});
        s.litres = 32.34; s.boreStroke = 140.0/150; s.compression = 7;
        s.idle = 570; s.redline = 2600; s.inertia = 10.5;
        s.evo = 112; s.evc = 389; s.ivo = 336; s.ivc = 599; s.burnVar = 0.095;
        s.headerDia = 0.061; s.exhaust = {{0.19, 0.076, 12600, 0.99}};
        s.steep = 1.19; s.crackle = 0.30; s.exNoise = 0.50; s.airHz = 3400;
        s.plenum = 16; s.runnerLen = 0.46; s.blown = Blown::Roots; s.boostBar = 0.60;
        s.wetBoost = 0.24; s.whistle = 0.26;
        s.inLevel = 0.23; s.mechLevel = 0.24; s.propeller = true; s.propGear = 0.633;
        s.propBlades = 3; s.propLevel = 0.83; s.block = {{510, 1150, 2280}}; s.pedalTime = 0.82;
    });

    add(22,"J2M3 Raiden 21", "Kasei 23a, forced cooling fan and extension shaft", [](EngineSpec& s) {
        s.cyl = layout(even(14), {0, 5, 10, 4, 9, 3, 8, 2, 7, 1, 6, 0, 5, 10},
                       {0.33, 0.57, 0.42, 0.54, 0.32, 0.48, 0.36});
        s.litres = 42.05; s.boreStroke = 150.0/170; s.compression = 6.5;
        s.idle = 560; s.redline = 2600; s.inertia = 15.5; s.fanOrder = 21.6;
        s.evo = 112; s.evc = 391; s.ivo = 335; s.ivc = 597; s.burnVar = 0.094;
        s.headerDia = 0.067; s.exhaust = {{0.21, 0.082, 12300, 0.99}};
        s.steep = 1.21; s.crackle = 0.31; s.exNoise = 0.52; s.airHz = 3300;
        s.plenum = 21; s.runnerLen = 0.52; s.blown = Blown::Roots; s.boostBar = 0.67;
        s.wetBoost = 0.24; s.whistle = 0.28; s.inLevel = 0.25; s.mechLevel = 0.26;
        s.propeller = true; s.propGear = 0.5; s.propBlades = 4; s.propDiameter = 3.3;
        s.propLevel = 0.92; s.block = {{440, 1020, 2110}}; s.pedalTime = 0.89;
    });
    add(23,"Ki-45 Kai Hei Toryu", "Left / right Ha-102 Zuisei, 14 cylinders each", [](EngineSpec& s) {
        s.wingTwin = true;
        s.cyl = layout(even(14), {0,1,0,1,0,1,0}, {0.39, 0.66, 0.49, 0.81, 0.54, 0.72, 0.43});
        s.litres = 28.02; s.boreStroke = 140.0/130; s.compression = 7;
        s.idle = 580; s.redline = 2700; s.inertia = 9.6;
        s.evo = 114; s.evc = 387; s.ivo = 336; s.ivc = 599; s.burnVar = 0.10;
        s.headerDia = 0.056; s.exhaust = {{0.58, 0.128, 8600, 0.97}, {0.31, 0.126, 9600, 0.98}};
        s.steep = 1.12; s.crackle = 0.27; s.exNoise = 0.49; s.airHz = 3200;
        s.plenum = 15; s.runnerLen = 0.43; s.blown = Blown::Roots; s.boostBar = 0.36;
        s.whistle = 0.18; s.inLevel = 0.21; s.mechLevel = 0.23;
        s.propeller = true; s.propGear = 0.625; s.propBlades = 3;
        s.propLevel = 0.75; s.block = {{550, 1220, 2340}}; s.pedalTime = 0.8;
    });
    add(24,"Mitsubishi Ki-83", "Left / right Ha-211-I Ru, turbocharged radials", [](EngineSpec& s) {
        s.wingTwin = true;
        s.cyl = layout(even(18), {0,1}, {0.52, 0.85, 0.61, 0.91, 0.44, 0.72});
        s.litres = 41.55; s.boreStroke = 140.0/150; s.compression = 7;
        s.idle = 610; s.redline = 2900; s.inertia = 15.7;
        s.evo = 112; s.evc = 390; s.ivo = 334; s.ivc = 598; s.burnVar = 0.081;
        s.headerDia = 0.062; s.exhaust = {{0.86, 0.155, 7600, 0.97}, {0.45, 0.170, 6800, 0.94}};
        s.steep = 1.11; s.crackle = 0.24; s.exNoise = 0.45; s.airHz = 3800;
        s.plenum = 22; s.runnerLen = 0.48; s.blown = Blown::Turbo; s.boostBar = 0.76;
        s.spool = 1.12; s.whistle = 0.75; s.inLevel = 0.24; s.mechLevel = 0.21;
        s.propeller = true; s.propGear = 0.472; s.propBlades = 4; s.propDiameter = 3.5;
        s.propLevel = 0.86; s.block = {{490, 1150, 2240}}; s.pedalTime = 0.84;
    });

    // Reppu prototypes. Fan order, pipe dimensions and boost split are estimates.
    add(25,"A7M1 Reppu Ha-45", "Homare 22, fan-cooled, four blades", [&](EngineSpec& s) {
        homare(s, 3.30);
        s.fanOrder = 16.0;
        s.inertia = 14.0; s.runnerLen = 0.48; s.plenum = 19;
        s.exhaust = {{0.215, 0.066, 12400, 0.99}};
        s.block = {{515, 1200, 2380}};
    });
    add(26,"A7M2 Reppu Ha-43", "Mitsubishi Ha-43-11, no cooling fan, four blades", [](EngineSpec& s) {
        s.cyl = layout(even(18), {0,5,10,15,2,7,12,17,4,9,14,1,6,11,16,3,8,13},
                       {0.30,0.49,0.38,0.53,0.32,0.45});
        s.litres = 41.55; s.boreStroke = 140.0/150; s.compression = 7;
        s.idle = 610; s.redline = 2900; s.inertia = 16.2;
        s.evo = 112; s.evc = 390; s.ivo = 334; s.ivc = 598; s.burnVar = 0.081;
        s.headerDia = 0.062; s.exhaust = {{0.20, 0.072, 12700, 0.99}};
        s.steep = 1.23; s.crackle = 0.30; s.exNoise = 0.45; s.airHz = 3500;
        s.plenum = 22; s.runnerLen = 0.48; s.blown = Blown::Roots; s.boostBar = 0.70;
        s.wetBoost = 0.24; s.whistle = 0.33; s.inLevel = 0.24; s.mechLevel = 0.21;
        s.propeller = true; s.propGear = 0.472; s.propBlades = 4; s.propDiameter = 3.60;
        s.propLevel = 0.91; s.block = {{490, 1150, 2240}}; s.pedalTime = 0.84;
    });

    add(27,"J7W1 Shinden", "Ha-43-42, six-blade pusher, 12-blade cooling fan", [](EngineSpec& s) {
        s.cyl = layout(even(18), {0,1,2,3,4,5}, {0.45,0.71,0.52,0.78,0.39,0.63});
        s.litres = 41.55; s.boreStroke = 140.0/150; s.compression = 7;
        s.idle = 620; s.redline = 2900; s.inertia = 18.2;
        s.evo = 112; s.evc = 390; s.ivo = 334; s.ivc = 598; s.burnVar = 0.081;
        s.headerDia = 0.062; s.exhaust = {{0.34,0.102,11000,0.98}};
        s.steep = 1.22; s.crackle = 0.28; s.exNoise = 0.48; s.airHz = 3500;
        s.plenum = 22; s.runnerLen = 0.5; s.blown = Blown::Roots; s.boostBar = 0.67;
        s.whistle = 0.38; s.inLevel = 0.28; s.mechLevel = 0.25; s.fanOrder = 12*1.25;
        s.propeller = true; s.pusher = true; s.propGear = 0.412; s.propBlades = 6; s.propDiameter = 3.4;
        s.propLevel = 1.04; s.block = {{475,1090,2150}}; s.pedalTime = 0.89;
    });
    add(28,"B7A2 Ryusei", "Homare 12, twin-row 18, four-blade propeller", [&](EngineSpec& s) {
        homare(s,3.50);
        s.redline = 2900; s.boostBar = 0.53; s.wetBoost = 0; s.inertia = 14.3;
        s.compression = 7; s.whistle = 0.26; s.pedalTime = 0.85;
        s.exhaust = {{0.22,0.068,12000,0.98}};
    });
    add(29,"G4M1 Model 11", "Two Kasei 11 engines, three blades each", [](EngineSpec& s) {
        s.wingTwin = true;
        s.cyl = layout(even(14), {0,1}, {0.44,0.79,0.58,0.84,0.52,0.73,0.37});
        s.litres = 42.05; s.boreStroke = 150.0/170; s.compression = 6.5;
        s.idle = 530; s.redline = 2450; s.inertia = 15.2;
        s.evo = 112; s.evc = 391; s.ivo = 335; s.ivc = 597; s.burnVar = 0.102;
        s.headerDia = 0.067; s.exhaust = {{0.72,0.145,8100,0.98},{0.43,0.148,9200,0.98}};
        s.steep = 1.14; s.crackle = 0.29; s.exNoise = 0.55; s.airHz = 3000;
        s.plenum = 21; s.runnerLen = 0.54; s.blown = Blown::Roots; s.boostBar = 0.39;
        s.whistle = 0.18; s.inLevel = 0.21; s.mechLevel = 0.24;
        s.propeller = true; s.propGear = 0.684; s.propBlades = 3; s.propLevel = 0.85;
        s.block = {{415,980,2050}}; s.pedalTime = 0.97;
    });
    add(30,"G8N1 Renzan", "Four Homare 24 Ru engines, 72 cylinders total", [&](EngineSpec& s) {
        homare(s,4.0);
        s.wingTwin = true; s.four = true;
        s.cyl = layout(even(18), {0,1}, {0.59,0.91,0.55,0.85,0.61,0.78});
        s.exhaust = {{0.88,0.145,8000,0.98},{0.51,0.153,7200,0.95}};
        s.blown = Blown::Turbo; s.boostBar = 0.72; s.wetBoost = 0; s.spool = 1.08;
        s.whistle = 0.63; s.propGear = 0.42; s.propLevel = 0.88;
        s.inertia = 16; s.pedalTime = 1.03; s.headerDia = 0.06;
    });

    add(31,"B-17G Fortress", "Wright R-1820-97 x4, 9 cyl each, 3 blades, unpressurized", [](EngineSpec& s) {
        s.wingTwin=s.four=s.propeller=true;
        s.cyl=layout(even(9),{0},{0.48,0.89,1.31,1.73,0.34,0.73,1.14,1.55,1.92});
        s.litres=29.87; s.boreStroke=6.125/6.875; s.compression=6.7;
        s.idle=520; s.redline=2500; s.inertia=13.4; s.pedalTime=0.94;
        s.evo=112; s.evc=390; s.ivo=338; s.ivc=600; s.burnVar=0.112;
        s.headerDia=0.071; s.exhaust={{0.93,0.155,7800,0.98},{0.58,0.159,8600,0.98}};
        s.steep=1.13; s.crackle=0.36; s.exNoise=0.62; s.airHz=3250;
        s.plenum=15; s.runnerLen=0.61; s.blown=Blown::Turbo; s.boostBar=0.54;
        s.spool=1.05; s.whistle=0.38; s.inLevel=0.24; s.mechLevel=0.27;
        s.propGear=0.5625; s.propBlades=3; s.propLevel=0.94;
        s.block={{395,910,2020}};
    });
    add(32,"B-29 Superfortress", "R-3350-57 x4, 18 cyl each, 4 blades", [](EngineSpec& s) {
        s.wingTwin=s.four=s.propeller=s.pressurized=true;
        s.cyl=layout(even(18),{0,1},{0.52,0.98,1.36,0.67,1.12,1.53,0.42,0.84,1.28});
        s.litres=54.86; s.boreStroke=6.125/6.3125; s.compression=6.85;
        s.idle=550; s.redline=2800; s.inertia=21.0; s.pedalTime=1.1;
        s.evo=110; s.evc=391; s.ivo=336; s.ivc=598; s.burnVar=0.085;
        s.headerDia=0.071; s.exhaust={{1.03,0.159,7200,0.98},{0.67,0.164,7900,0.98}};
        s.steep=1.09; s.crackle=0.25; s.exNoise=0.52; s.airHz=2850;
        s.plenum=28; s.runnerLen=0.62; s.blown=Blown::Turbo; s.boostBar=0.61;
        s.spool=1.22; s.whistle=0.56; s.inLevel=0.22; s.mechLevel=0.23;
        s.propGear=0.35; s.propBlades=4; s.propLevel=1.02;
        s.block={{345,820,1670}};
    });
    add(33,"J5N1 Tenrai", "Twin Homare 21   2 x 18 radial   4-blade props", [&](EngineSpec& s) {
        homare(s,3.10);
        s.wingTwin=true;
        s.headerDia=0.057; s.exhaust={{0.215,0.067,12300,0.99}};
        s.exNoise=0.40; s.propSwish=1.15; s.propLevel=0.87;
        s.pedalTime=0.87; s.block={{485,1120,2230}};
        s.airHz=3300; s.mechLevel=0.21;
    });
    add(34,"DH.103 Hornet F.3", "Merlin 130 L / 131 R   2 x V12   opposite-handed props", [](EngineSpec& s) {
        s.cyl=layout(even(12),{0,11,4,7,2,9,5,6,1,10,3,8},{0.18,0.21,0.17,0.20});
        s.litres=27.02; s.boreStroke=5.4/6.0; s.compression=6.0;
        s.idle=610; s.redline=3000; s.inertia=10.4;
        s.evo=114; s.evc=384; s.ivo=340; s.ivc=598; s.burnVar=0.086;
        s.headerDia=0.060; s.exhaust={{0.155,0.069,13500,0.99}};
        s.steep=1.24; s.crackle=0.28; s.exNoise=0.37; s.airHz=2700;
        s.plenum=15; s.runnerLen=0.42; s.blown=Blown::Roots; s.boostBar=1.18;
        s.whistle=0.55; s.inLevel=0.25; s.mechLevel=0.18;
        s.wingTwin=s.propeller=true; s.propHand=1;
        s.propGear=0.420; s.propBlades=4; s.propDiameter=3.66;
        s.propLevel=0.72; s.propSwish=1.08;
        s.block={{595,1300,2530}}; s.pedalTime=0.78;
    });
    auto klimov=[](EngineSpec& s,bool vk107){
        s.cyl=layout(even(12),{0,11,4,7,2,9,5,6,1,10,3,8},
                     vk107 ? std::vector<double>{.18,.21,.20,.165,.185,.195} :
                             std::vector<double>{.22,.24,.19,.21,.20,.23});
        s.litres=35.08; s.boreStroke=148.0/170; s.compression=vk107?6.75:7.1;
        s.idle=vk107?630:570; s.redline=vk107?3200:2700; s.inertia=vk107?9.6:10.4;
        s.evo=vk107?110:114; s.evc=388; s.ivo=338; s.ivc=vk107?602:596;
        s.burnVar=vk107?.093:.087; s.headerDia=.061; s.innerCollectors=vk107;
        s.exhaust={{vk107?.15:.18,.068,12800,.99}};
        s.steep=1.22; s.crackle=.30; s.exNoise=vk107?.36:.38; s.airHz=vk107?3450:2950;
        s.plenum=17; s.runnerLen=vk107?.40:.48; s.blown=Blown::Roots;
        s.boostBar=vk107?.60:.48; s.whistle=vk107?.46:.29;
        s.inLevel=.22; s.mechLevel=.20; s.propeller=true; s.propBlades=3;
        s.propGear=vk107?.60:2.0/3; s.propDiameter=vk107?3.10:3.00;
        s.propLevel=vk107?.70:.76; s.propSwish=1.02;
        s.block={{vk107?570.:505.,vk107?1320.:1130.,2410}}; s.pedalTime=vk107?.72:.84;
    };
    add(35,"La-7", "Shvetsov ASh-82FN   14 cyl radial   3 blades", [](EngineSpec& s) {
        s.cyl=layout(even(14),{0,5,10,3,8,1,6,11,4,9,2,7,0,11},
                     {.29,.49,.37,.51,.31,.43,.32});
        s.litres=41.2; s.boreStroke=155.5/155; s.compression=7;
        s.idle=500; s.redline=2400; s.inertia=13.2;
        s.evo=112; s.evc=389; s.ivo=336; s.ivc=599; s.burnVar=.098;
        s.headerDia=.065; s.exhaust={{.20,.078,11900,.99}};
        s.steep=1.18; s.crackle=.34; s.exNoise=.42; s.airHz=3220;
        s.plenum=20; s.runnerLen=.48; s.blown=Blown::Roots; s.boostBar=.56;
        s.whistle=.26; s.inLevel=.21; s.mechLevel=.24;
        s.propeller=true; s.propBlades=3; s.propGear=11.0/16;
        s.propDiameter=3.10; s.propLevel=.91; s.propSwish=1.10;
        s.block={{445,1040,2190}}; s.pedalTime=.91;
    });
    add(36,"Yak-3 VK-105PF2", "Klimov VK-105PF2   35 L V12   3 blades", [&](EngineSpec& s){klimov(s,false);},
        {7.85,10,2000,1800,1,12});
    add(37,"Yak-9U VK-107A", "Klimov VK-107A   35 L V12   outer stacks + inner collectors", [&](EngineSpec& s){klimov(s,true);});
    // Soviet singles: two low-speed Mikulin V12 installations and a direct-drive nine.
    auto mikulin=[](EngineSpec& s,bool armored){
        s.cyl=layout(even(12),{0,11,4,7,2,9,5,6,1,10,3,8},
                     armored ? std::vector<double>{.31,.34,.27,.32} :
                               std::vector<double>{.22,.24,.27,.21});
        s.litres=46.66; s.boreStroke=160.0/193.385; s.compression=armored?6.0:7.0;
        s.idle=490; s.redline=armored?2350:2050; s.inertia=armored?16.0:13.5;
        s.evo=112; s.evc=390; s.ivo=338; s.ivc=598; s.burnVar=.094;
        s.headerDia=.069; s.exhaust={{armored?.26:.19,.079,11900,.99}};
        s.steep=1.18; s.crackle=.31; s.exNoise=armored?.44:.39;
        s.airHz=armored?2200:3300; s.plenum=23; s.runnerLen=armored?.55:.48;
        s.blown=Blown::Roots; s.boostBar=armored?.78:.63; s.whistle=armored?.24:.39;
        s.inLevel=.21; s.mechLevel=armored?.24:.20; s.propeller=true; s.propBlades=3;
        s.propGear=.732; s.propDiameter=armored?3.60:3.00; s.propSwish=1.05;
        s.propLevel=armored?.89:.80; s.pedalTime=armored?1.03:.82;
        s.block={{armored?391.:465.,armored?870.:1080.,2080}};
    };
    add(38,"I-16 Type 24", "Shvetsov M-63   9 cyl radial   2 blades   open cockpit", [](EngineSpec& s){
        s.cyl=layout(even(9),{0,4,1,5,2,6,3,7,0},{.41,.58,.31,.50,.35});
        s.litres=29.87; s.boreStroke=155.5/174.5; s.compression=6.4;
        s.idle=510; s.redline=2300; s.inertia=8.9; s.pedalTime=.65;
        s.evo=112; s.evc=389; s.ivo=336; s.ivc=600; s.burnVar=.12;
        s.headerDia=.070; s.exhaust={{.24,.084,10500,.99}};
        s.steep=1.15; s.crackle=.37; s.exNoise=.43; s.airHz=3300;
        s.plenum=14; s.runnerLen=.55; s.blown=Blown::Roots; s.boostBar=.40;
        s.whistle=.18; s.inLevel=.23; s.mechLevel=.25;
        s.propeller=true; s.propBlades=2; s.propGear=1; s.openCockpit=true;
        s.propDiameter=2.8; s.propLevel=.80; s.propSwish=.83;
        s.block={{430,995,1990}};
    });
    add(39,"MiG-3", "Mikulin AM-35A   46.7 L V12   3 blades", [&](EngineSpec& s){mikulin(s,false);});
    add(40,"Il-2 (1943)", "Mikulin AM-38F   46.7 L V12   3 blades", [&](EngineSpec& s){mikulin(s,true);});
    add(41,"Bf 109 E-4", "DB 601 A   33.9 L inverted V12   3 blades", [&](EngineSpec& s){
        inverted(s,33.93,150.0/160,6.9,2500,1/1.55,.44,.205,.32);
        s.idle=550; s.inertia=9.2; s.propDiameter=3.0; s.propSwish=1.03;
        s.propLevel=.75; s.block={{485,1110,2190}}; s.pedalTime=.86;
    });
    add(42,"Bf 109 F-4", "DB 601 E   33.9 L inverted V12   3 blades", [&](EngineSpec& s){
        inverted(s,33.93,150.0/160,7.0,2700,1/1.685,.42,.176,.44);
        s.propDiameter=3.0; s.propSwish=1.0; s.propLevel=.73;
        s.block={{543,1210,2420}}; s.airHz=3880;
    });
    add(43,"Bf 109 G-6", "DB 605 A   35.7 L inverted V12   3 blades   dry", [&](EngineSpec& s){
        inverted(s,35.7,154.0/160,7.4,2800,1/1.685,.42,.167,.51);
        s.propDiameter=3.0; s.propSwish=1.01; s.propLevel=.71;
        s.block={{582,1280,2520}}; s.mechLevel=.23; s.inertia=10;
    });
    auto earlyMerlin=[](EngineSpec& s,int mark){
        const bool ix=mark==9, first=mark==1;
        // Paired outlets on each side for the early machines. Individual stubs on the IX.
        if(ix) s.cyl=layout(even(12),{0,11,4,7,2,9,5,6,1,10,3,8},{.18,.19,.16,.20});
        else s.cyl=layout(even(12),{0,5,2,3,1,4,2,3,0,5,1,4},
            first?std::vector<double>{.24,.27,.22,.28}:std::vector<double>{.21,.24,.20,.25});
        s.litres=27.02; s.boreStroke=5.4/6; s.compression=6;
        s.idle=first?560:600; s.redline=3000; s.inertia=first?7.6:ix?9.4:8.3;
        s.evo=114; s.evc=384; s.ivo=340; s.ivc=598; s.burnVar=first?.107:.091;
        s.headerDia=.058; s.exhaust={{first?.205:ix?.15:.176,ix?.066:.078,13400,.99}};
        s.steep=1.24; s.crackle=.32; s.exNoise=.38; s.airHz=first?2780:ix?3650:3190;
        s.plenum=14; s.runnerLen=first?.47:ix?.39:.43; s.blown=Blown::Roots;
        s.boostBar=first?.43:ix?1.02:.82; s.whistle=first?.22:ix?.52:.34;
        s.inLevel=ix?.26:.22; s.mechLevel=.20; s.propeller=true; s.propGear=.477;
        s.propBlades=ix?4:3; s.propDiameter=first?3.27:ix?3.28:3.12;
        s.propLevel=ix?.72:.81; s.propSwish=1.0; s.pedalTime=first?.86:.76;
        s.block={{first?514.:ix?592.:550.,ix?1310.:1190.,2490}};
    };
    add(44,"Spitfire Mk Ia", "Merlin III   3 blades   paired exhausts", [&](EngineSpec& s){earlyMerlin(s,1);});
    add(45,"Spitfire Mk Vb", "Merlin 45   3 blades   paired exhausts", [&](EngineSpec& s){earlyMerlin(s,5);});
    add(46,"Spitfire F Mk IX", "Merlin 61   4 blades   individual exhausts", [&](EngineSpec& s){earlyMerlin(s,9);},
        {6.39,8.03,6400.8,5791.2,2,12}, {214, 1.19, .24, .055, .34, .74});
    // Italian DB installations. Keep common combustion, blower and gear ratios for the
    // three 605 derivatives. Stack lengths and transfer functions are estimates.
    add(47,"C.202 Folgore", "Alfa Romeo RA.1000 Monsone   DB 601 family   3 blades", [&](EngineSpec& s){
        inverted(s,33.93,150.0/160,6.9,2500,1/1.55,.44,.192,.32);
        s.idle=550; s.inertia=9.3; s.propDiameter=3.0; s.propSwish=1.01;
        s.propLevel=.74; s.block={{485,1110,2190}}; s.pedalTime=.84;
        s.airHz=3380; s.shellScale=1.035; s.cabinScale=1.04; s.panelHz=665;
    });
    auto serie5=[&](EngineSpec& s,double stack,double shell,double chamber,double panel){
        inverted(s,35.7,154.0/160,7.4,2800,1/1.685,.42,stack,.51);
        s.inertia=10.15; s.propDiameter=3.05; s.propLevel=.72; s.propSwish=1.01;
        s.block={{582,1280,2520}}; s.mechLevel=.23;
        s.shellScale=shell; s.cabinScale=chamber; s.panelHz=panel;
    };
    add(48,"C.205V Veltro", "Fiat RA.1050 Tifone   DB 605 family   3 blades", [&](EngineSpec& s){
        serie5(s,.176,1.02,1.025,650);
    });
    add(49,"G.55 Centauro", "Fiat RA.1050 Tifone   DB 605 family   3 blades", [&](EngineSpec& s){
        serie5(s,.191,.945,.93,555);
    });
    add(50,"Re.2005 Sagittario", "DB 605 A family   Piaggio 3-blade installation", [&](EngineSpec& s){
        serie5(s,.158,1.068,1.06,715);
        s.propSwish=.96; s.propLevel=.75;
    });
    // Japanese airframes. Collector lengths, structural modes and prop transfer are estimates.
    auto radial=[&](EngineSpec& s,int base,int cylinders,double disp,double rpm,double ratio,int blades,double dia,
                    double boost,double path,double panel){
        auto id=s.aircraftId;auto name=s.name,desc=s.blurb;
        s=*std::find_if(list.begin(),list.end(),[&](const auto& a){return a.aircraftId==base;});
        s.aircraftId=id;s.name=name;s.blurb=desc;
        s.helicalProp=false; // Each airframe opts in after its propeller has been tuned.
        s.litres=disp;s.redline=rpm;s.propGear=ratio;s.propBlades=blades;s.propDiameter=dia;
        s.boostBar=boost;s.wetBoost=0;s.panelHz=panel;
        s.cyl=layout(even(cylinders),{0,1},{path*.76,path*1.23,path*.93,path*1.38,path*.83,path*1.14,path});
        double width=cylinders==9?.098:disp>39?.146:.116;
        s.exhaust={{path,width,9100,.98},{path*.54,width,8400,.97}};
        s.block={{panel*.85,panel*1.92,panel*3.85}};
        s.exNoise=.48;s.steep=1.13;
    };
    auto kotobuki=[&](EngineSpec& s,bool navy){
        radial(s,16,9,24.1,navy?2300:2200,navy?.75:1,navy?3:2,navy?2.96:2.9,navy?.31:.23,navy?.49:.58,navy?601:535);
        s.boreStroke=146./160;s.compression=6.3;s.idle=500;s.inertia=7.9;s.burnVar=.126;
        s.cyl=layout(even(9),{0},{.43,.82,1.2,1.55,.28,.66,1.04,1.39,1.78});
        s.headerDia=.067;s.propSwish=navy?1.2:.83;s.propLevel=.75;s.openCockpit=navy;
        s.mechLevel=.29;s.whistle=.13;s.pedalTime=.71;
    };
    add(51,"A5M4 Type 96","Kotobuki 41, single row 9, open cockpit, 3 blades",[&](EngineSpec& s){kotobuki(s,true);});
    add(52,"Ki-27 Otsu","Ha-1b, single row 9, 2 blades",[&](EngineSpec& s){kotobuki(s,false);}, {}, {116, .98, .85, .010, .88});
    add(53,"A6M2 Zero 21","Sakae 12, 14 cylinders, paired collectors",[&](EngineSpec& s){
        radial(s,16,14,27.86,2500,.6875,3,2.9,.25,.62,590);s.whistle=.15;s.propLevel=.76;s.shellScale=.95;
    });
    add(54,"Ki-43-I Hayabusa","Ha-25, twin row 14, 2 blades",[&](EngineSpec& s){
        radial(s,16,14,27.86,2500,.6875,2,2.9,.25,.52,670);s.inertia=7.8;s.propLevel=.86;s.propSwish=1.24;s.pedalTime=.69;
    });
    add(55,"B5N2 Type 97","Sakae 11, 14 cylinders, 3 blades",[&](EngineSpec& s){
        radial(s,16,14,27.86,2500,.6875,3,3.0,.24,.82,467);s.inertia=9.8;s.cabinScale=1.12;s.pedalTime=.93;
    });
    add(56,"D3A1 Type 99","Kinsei 43, 14 cylinders, 3 blades",[&](EngineSpec& s){
        radial(s,21,14,32.34,2400,.667,3,3.1,.28,.68,510);s.whistle=.16;s.propLevel=.84;s.compression=6.6;
    });
    add(57,"A6M3 Zero 32","Sakae 21, 14 cylinders, collector exhaust",[&](EngineSpec& s){
        radial(s,16,14,27.86,2750,7./12,3,3.05,.33,.53,636);s.whistle=.22;s.shellScale=1.06;
    });
    add(58,"Ki-44-II Shoki","Ha-109, 14 cylinders, 3 blades",[&](EngineSpec& s){
        radial(s,16,14,37.5,2700,.5625,3,3.0,.60,.38,494);s.boreStroke=146./160;s.inertia=12.2;
        s.headerDia=.065;s.plenum=19;s.propLevel=.9;s.whistle=.30;s.exNoise=.54;s.steep=1.23;
    });
    add(59,"Ki-43-II Hayabusa","Ha-115, twin row 14, 3 blades",[&](EngineSpec& s){
        radial(s,16,14,27.86,2750,7./12,3,2.9,.35,.46,686);s.pedalTime=.7;s.propSwish=1.38;s.whistle=.24;
    });
    add(60,"H8K2 Emily","4 x Kasei 22, flying boat, hull and spray in Cabin",[&](EngineSpec& s){
        radial(s,29,14,42.05,2600,.5,4,3.5,.62,.95,366);s.four=true;s.inertia=17.8;
        s.cabinScale=1.14;s.propLevel=.89;s.pedalTime=1.12;s.whistle=.24;s.wetBoost=.20;
    });
    add(61,"D4Y2 Suisei","Atsuta 32, inverted V12, 3 blades",[&](EngineSpec& s){
        inverted(s,33.93,150./160,7.5,2800,.594,.55,.205,.36);
        s.propDiameter=3.0;s.panelHz=548;s.cabinScale=1.08;s.block={{532,1180,2310}};
    });
    add(62,"Ki-67-I Hiryu","2 x Ha-104, 18 cylinders each, 4 blades",[&](EngineSpec& s){
        radial(s,29,18,54.08,2500,.5,4,3.5,.49,.78,403);s.inertia=19.5;s.headerDia=.069;s.plenum=27;
        s.propLevel=.93;s.pedalTime=1.02;s.whistle=.24;s.shellScale=1.09;
    });
    // Two design studies. Propeller installation and transfer paths are estimates.
    auto projectZ=[&](EngineSpec& s,bool early){
        radial(s,29,early?36:18,early?96.4:48.2,early?2800:2700,early?.414:.43,
               early?3:4,early?4.5:4.15,early?.80:.68,early?1.13:.96,early?335:382);
        s.simRate=RATE/2.0;s.six=s.four=s.wingTwin=true;s.contra=early;
        s.boreStroke=146./160;s.compression=7.5;s.idle=early?515:545;
        s.inertia=early?34:20;s.pedalTime=early?1.12:1.04;
        s.cyl=layout(even(early?36:18),{0,1,1,0,1,0},{.71,1.01,.58,.89,1.25,.77,.93,.62,1.12});
        s.exhaust={{early?1.06:.87,early?.185:.146,7600,.98},{.54,early?.19:.15,7300,.965}};
        s.headerDia=.068;s.plenum=early?51:26;s.runnerLen=early?.68:.56;
        s.blown=Blown::Turbo;s.spool=early?1.1:.91;s.whistle=early?.43:.37;
        s.fanOrder=early?13.2:0;s.propSwish=early?1.05:1.24;s.propLevel=early?.97:.89;
        s.shellScale=.94;s.cabinScale=early?1.19:1.11;s.burnVar=.092;
    };
    add(63,"Project Z Ha-54","6 x Ha-54 / 216 cyl / 3+3 contra / concept",[&](EngineSpec& s){projectZ(s,true);});
    add(64,"G10N Fugaku Ha-44","6 x Ha-44 / 108 cyl / 4 blades / concept",[&](EngineSpec& s){projectZ(s,false);});
    add(65,"Sea Fury FB.11","Centaurus XVIII / 18 cyl / 5 blades / 3.89 m",[&](EngineSpec& s){
        radial(s,8,18,53.6,2700,.4,5,3.8862,.655,.39,526);
        s.cyl=layout(even(18),{0,3,1,4,2,5},{.27,.42,.33,.48,.31,.46,.38,.51,.29});
        s.exhaust={{.27,.117,11800,.985}};s.pedalTime=.79;s.inertia=17.8;
        s.burnVar=.081;s.steep=1.21;s.whistle=.23;s.propLevel=.88;s.propSwish=1.25;
        s.cabinScale=.96;s.shellScale=1.045;
    });
    // Collection 27. Reuse core engine families, tune the installation independently.
    auto family=[&](EngineSpec& s,int id){
        const auto key=s.aircraftId;auto name=s.name,blurb=s.blurb;
        s=*std::find_if(list.begin(),list.end(),[&](const auto& a){return a.aircraftId==id;});
        s.aircraftId=key;s.name=name;s.blurb=blurb;
        s.helicalProp=false; // Each airframe opts in after its propeller has been tuned.
    };
    add(66,"F2A-3 Buffalo","Wright R-1820-40 Cyclone / 9 cyl / 3 blades",[&](EngineSpec& s){
        radial(s,2,9,29.88,2500,.6875,3,3.12,.46,.58,516);
        s.boreStroke=6.125/6.875;s.compression=6.45;s.inertia=9.6;s.headerDia=.071;
        s.cyl=layout(even(9),{0},{.34,.69,1.08,1.47,1.89,.49,.88,1.25,1.65});
        s.plenum=15;s.propLevel=.86;s.propSwish=1.15;s.burnVar=.119;s.mechLevel=.27;
    });
    auto allison=[&](EngineSpec& s,bool twin){
        family(s,1);s.litres=28.03;s.boreStroke=5.5/6;s.compression=6.65;
        s.cyl=layout(even(12),{0,11,4,7,2,9,5,6,1,10,3,8},{.18,.23,.19,.25,.21,.17});
        s.propBlades=3;s.propGear=.5;s.propDiameter=twin?3.505:3.353;
        s.propLevel=twin?.74:.83;s.propSwish=twin?1.08:1.22;s.inertia=twin?10.6:9.2;
        s.boostBar=twin?1.02:.54;s.whistle=twin?.48:.24;s.pedalTime=twin?.88:.73;
        if(twin){
            s.wingTwin=true;s.propHand=1;s.blown=Blown::Turbo;s.spool=.73;
            s.cyl=layout(even(12),{0,1},{.36,.52,.7,.85,1.04,1.24});
            s.exhaust={{1.22,.124,8000,.97},{.68,.14,7200,.96}};
            s.panelHz=490;s.cabinScale=1.09;s.block={{455,1105,2060}};
        }else{
            s.exhaust={{.208,.071,13300,.99}};s.panelHz=642;s.block={{610,1380,2550}};
        }
    };
    add(67,"P-38L Lightning","V-1710-111 / -113 / twin turbo / opposite rotation",[&](EngineSpec& s){allison(s,true);});
    add(68,"P-40E Warhawk","Allison V-1710-39 / V12 / 3 blades",[&](EngineSpec& s){allison(s,false);});
    add(69,"P-47D-28 Thunderbolt","R-2800-59 / rear turbo / 4 blades",[&](EngineSpec& s){
        radial(s,5,18,45.96,2700,.5,4,3.96,.69,.79,439);
        s.blown=Blown::Turbo;s.spool=1.05;s.whistle=.50;s.wetBoost=.19;
        s.exhaust={{1.79,.153,7900,.98},{1.64,.159,6700,.97},{.65,.157,7450,.96}};
        s.inertia=18;s.propSwish=1.03;s.propLevel=.96;s.cabinScale=1.15;s.shellScale=.96;
    });
    add(70,"P-61B Black Widow","2 x R-2800-65W / 4 blades each",[&](EngineSpec& s){
        radial(s,5,18,45.96,2700,.5,4,3.71,.96,.54,416);
        s.wingTwin=true;s.wetBoost=.20;s.inertia=17.6;s.pedalTime=.99;
        s.cyl=layout(even(18),{0,2,4,1,3,5},{.46,.61,.34,.53,.43,.57});
        s.exhaust={{.48,.113,9650,.98}};s.propLevel=.83;s.propSwish=1.04;s.cabinScale=1.08;
    });
    add(71,"P-51H Mustang","Packard V-1650-9 / water injection / 4 blades",[&](EngineSpec& s){
        family(s,1);s.boostBar=1.55;s.wetBoost=.46;s.whistle=.54;
        s.propDiameter=3.40;s.propLevel=.73;s.propSwish=1.17;s.pedalTime=.69;
        s.exhaust={{.143,.069,13900,.985}};s.panelHz=694;s.shellScale=1.09;s.block={{650,1440,2770}};
    });
    add(72,"F8F-1 Bearcat","R-2800-34W / 4 blades / short stacks",[&](EngineSpec& s){
        radial(s,5,18,45.96,2800,.45,4,3.86,1.07,.34,596);
        s.cyl=layout(even(18),{0,3,6,1,4,7,2,5,8},{.22,.38,.28,.47,.32,.42});
        s.exhaust={{.24,.094,12400,.99}};s.propLevel=.93;s.propSwish=1.17;
        s.wetBoost=.28;s.inertia=15.7;s.pedalTime=.68;s.shellScale=1.11;s.whistle=.32;s.steep=1.24;
    });
    add(73,"AM-1 Mauler","R-4360-4W / 28 cyl / 4 blades / 14 ft 8 in",[&](EngineSpec& s){
        family(s,7);s.propGear=.425;s.propDiameter=4.4704;s.propLevel=.95;s.propSwish=.96;
        s.inertia=26;s.boostBar=.86;s.wetBoost=.21;s.whistle=.28;s.pedalTime=1.07;
        s.exhaust={{.49,.14,9200,.98},{.35,.142,8800,.97}};s.panelHz=424;s.cabinScale=1.15;
    });
    add(74,"R2Y1 Keiun","Ha-70 / 2 coupled Atsuta V12s / 1 six-blade prop",[&](EngineSpec& s){
        inverted(s,67.86,150./160,7.5,2900,.375,.85,.24,.39);
        // Common shaft. Alternate the two V12 sections by 30 crank degrees.
        s.cyl.clear();for(int k=0;k<12;k++){
            s.cyl.push_back({60.*k,k%2,.35+.027*(k%6),-1});
            s.cyl.push_back({60.*k+30,2+k%2,.39+.026*(k%6),-1});
        }
        s.exhaust={{.62,.134,9600,.97},{.32,.135,8700,.97}};s.plenum=35;s.inertia=25;
        s.propBlades=6;s.propDiameter=3.8;s.propLevel=.95;s.propSwish=1.08;
        s.panelHz=477;s.cabinScale=1.18;s.block={{435,958,1930}};s.pedalTime=1.02;
    });
    auto highAlt=[&](EngineSpec& s,bool tachikawa,int blades){
        radial(s,5,18,48.22,2700,.43,blades,tachikawa?3.8:3.6,.84,tachikawa?.81:.61,tachikawa?492:554);
        s.boreStroke=146./160;s.compression=7.5;s.inertia=blades==6?22:19.5;
        s.headerDia=.067;s.plenum=25;s.blown=Blown::Turbo;s.spool=tachikawa?.97:.83;
        s.whistle=tachikawa?.43:.53;s.propLevel=.93;s.propSwish=blades==6?.94:1.15;
        s.fanOrder=tachikawa?11.2:16*1.5*s.propGear;s.pressurized=tachikawa;s.cabinScale=tachikawa?.94:1.07;
    };
    add(75,"Ki-87","Ha-44-11 / turbo / 4 blades / prototype",[&](EngineSpec& s){highAlt(s,false,4);});
    add(76,"Ki-94-II 4-blade","Ha-44-12 / prototype 4-blade",[&](EngineSpec& s){highAlt(s,true,4);});
    add(77,"J6K1 Jinpu","Homare 42 / 4 blades / design study",[&](EngineSpec& s){
        homare(s,3.5);s.boostBar=.84;s.whistle=.43;s.propLevel=.90;s.propSwish=1.17;
        s.inertia=14.7;s.exhaust={{.24,.068,12400,.98}};s.panelHz=573;s.cabinScale=1.07;
    });
    add(78,"Ki-94-II 6-blade","Ha-44-12 / proposed 6-blade",[&](EngineSpec& s){highAlt(s,true,6);});
    // Collection 28. Engine geometry is shared, installation acoustics are estimates.
    auto mamoru=[&](EngineSpec& s,bool four){
        radial(s,29,14,44.49,2600,.5,4,four?3.95:3.5,.57,four?.91:.69,four?386:473);
        s.boreStroke=155./170;s.compression=6.5;s.headerDia=.07;
        s.wingTwin=s.four=four;s.plenum=22;s.runnerLen=.56;
        s.inertia=four?19.3:16.8;s.idle=530;s.burnVar=.106;s.whistle=.21;
        s.pedalTime=four?1.07:.91;s.propSwish=four?1.02:1.27;s.propLevel=four?.84:.91;
        s.shellScale=four?.96:1.06;s.cabinScale=four?1.16:1.08;
    };
    add(79,"B6N1 Tenzan 11","Nakajima Mamoru 11 / 44.49 L / 14 cyl / 4 blades",[&](EngineSpec& s){
        mamoru(s,false);
    });
    add(80,"B6N2 Tenzan 12","Mitsubishi Kasei 25 / 42.05 L / 14 cyl / 4 blades",[&](EngineSpec& s){
        radial(s,29,14,42.05,2600,.5,4,3.5,.62,.48,473);
        s.wingTwin=false;s.inertia=16.2;s.idle=550;s.pedalTime=.89;
        s.propSwish=1.27;s.propLevel=.91;s.whistle=.25;s.wetBoost=.20;
        s.cyl=layout(even(14),{0,3,6,2,5,1,4},{.34,.57,.41,.61,.37,.48,.43});
        s.exhaust={{.32,.096,11200,.985}};s.shellScale=1.06;s.cabinScale=1.08;
    });
    auto kinsei62=[&](EngineSpec& s,bool zero){
        family(s,21);
        s.cyl=layout(even(14),{0,5,10,4,9,3,8,2,7,1,6,0,5,10},
            zero?std::vector<double>{.24,.43,.28,.48,.31,.39,.26}:
                 std::vector<double>{.33,.55,.39,.57,.36,.51,.32});
        s.exhaust={{zero?.16:.235,.076,zero?13200.:11800.,.99}};
        s.panelHz=zero?622:548;s.cabinScale=zero?.99:1.08;
        s.shellScale=zero?1.05:1.0;s.propDiameter=zero?3.05:2.8;
        s.inertia=zero?10.7:10.1;s.pedalTime=zero?.77:.85;
        s.propLevel=zero?.83:.78;s.propSwish=zero?1.36:1.49;
        s.block=zero?std::array<double,3>{{555,1250,2460}}:std::array<double,3>{{532,1180,2310}};
    };
    add(81,"D4Y3 Suisei 33","Kinsei 62 / air-cooled radial / 14 cyl / 3 blades",[&](EngineSpec& s){
        kinsei62(s,false);
    });
    add(82,"A6M8 Zero Kinsei","Kinsei 62 / 14 cyl / 3 blades / prototype",[&](EngineSpec& s){
        kinsei62(s,true);
    });
    add(83,"G5N1 Shinzan","4 x Mamoru 11 / 56 cylinders / 4 blades each",[&](EngineSpec& s){
        mamoru(s,true);
    });
    // Aircraft 29. Manifold lengths, boost response and airframe modes are estimates.
    add(84,"F4F-4 Wildcat","R-1830-86 Twin Wasp / 14 cyl / 3 blades",[&](EngineSpec& s){
        radial(s,16,14,29.98,2700,2./3,3,2.972,.59,.62,575);
        s.boreStroke=1;s.compression=6.7;s.inertia=9.7;s.headerDia=.059;
        s.runnerLen=.49;s.plenum=15.5;s.whistle=.26;s.burnVar=.10;
    });
    // FM-2 dry takeoff setting. Estimated collector paths and reduction.
    add(140,"FM-2 Wildcat","Wright R-1820-56 Cyclone / 9 cyl / 3 blades",[&](EngineSpec& s){
        family(s,66);
        s.redline=2700;s.propGear=2./3;s.propDiameter=3.30;s.boostBar=.57;
        s.cyl=layout(even(9),{0,1,2,3,0,1,2,3,0},{.35,.61,.38,.51,.74,.41,.56,.42,.63});
        s.exhaust={{.34,.098,9800,.98}};s.panelHz=545;
    });
    add(85,"F6F-5 Hellcat","R-2800-10W Double Wasp / 18 cyl / water injection",[&](EngineSpec& s){
        radial(s,5,18,45.96,2700,.5,3,3.9878,1.04,.46,489);
        s.cyl=layout(even(18),{0,3,1,4,2,5},{.31,.48,.42,.34,.51,.39,.28});
        s.exhaust={{.47,.109,10300,.98},{.32,.104,10000,.98}};
        s.wetBoost=.23;s.propLevel=.91;s.propSwish=1.08;s.whistle=.29;
        s.pedalTime=.86;s.inertia=15.4;s.shellScale=1.08;s.cabinScale=1.07;
    });
    // Republic trials. Acoustic lengths, boost and fan orders are estimates.
    add(86,"XP-47H","Chrysler XIV-2220 / inverted V16",[&](EngineSpec& s){
        inverted(s,36.36,5.8/5.25,6.3,3400,.4,.81,.35,.46);
        // Model the 60-degree V with shared pins and alternating 60/30 degree events.
        auto timing=even(16);
        for(int i=1;i<16;i+=2)timing[i]+=15;
        s.cyl=layout(timing,{0,1},{.38,.58,.43,.49,.62,.44,.53,.34});
        s.blown=Blown::Turbo;s.spool=.86;s.propBlades=4;s.propDiameter=3.96;
        s.exhaust={{1.39,.136,9500,.98},{1.26,.14,8800,.97},{.55,.14,9100,.97}};
        s.inertia=13.6;s.runnerLen=.41;s.idle=720;s.burnVar=.074;s.propLevel=.84;
        s.block={{548,1310,2630}};s.panelHz=536;s.cabinScale=1.09;s.pedalTime=.80;
    });
    add(87,"XP-47J Superbolt","R-2800-14W / CH-5 / fan",[&](EngineSpec& s){
        family(s,69);s.fanOrder=11.5;s.spool=.84;s.whistle=.57;
        s.boostBar=1.00;s.wetBoost=.29;s.inertia=16.6;s.pedalTime=.72;
        s.propLevel=.95;s.propSwish=1.19;s.panelHz=523;s.cabinScale=1.04;
        s.exhaust={{1.57,.15,8850,.98},{1.44,.152,7800,.97},{.48,.153,8900,.96}};
        s.block={{462,1070,2310}};s.steep=1.19;
    });
    auto ultrabolt=[&](EngineSpec& s,bool twinDisc){
        family(s,7);s.contra=twinDisc;s.propBlades=twinDisc?3:4;
        s.propDiameter=twinDisc?4.1148:4.318;s.propGear=.375;
        s.boostBar=.46;s.fanOrder=12;s.inertia=twinDisc?26:25;s.pedalTime=1.02;
        s.propLevel=1.01;s.propSwish=twinDisc?1.14:1.03;
        s.cyl=layout(even(28),{0,1,0,1,1,0,1,0},{.39,.54,.67,.48,.62,.51,.44});
        s.exhaust={{.52,.148,8660,.98},{.39,.14,9310,.97}};
        s.whistle=.32;s.panelHz=373;s.shellScale=1.12;s.cabinScale=1.18;
        s.block={{372,883,1920}};
    };
    add(88,"XP-72 No.1","R-4360-13 / 4 blades",[&](EngineSpec& s){ultrabolt(s,false);});
    add(89,"XP-72 No.2","R-4360 / 3+3 contra",[&](EngineSpec& s){ultrabolt(s,true);});
    add(90,"P-47M-1 Thunderbolt","R-2800-57C / CH-5",[&](EngineSpec& s){
        family(s,69);s.boostBar=1.01;s.wetBoost=.30;s.spool=.96;s.whistle=.55;
        s.propLevel=.98;s.propSwish=1.13;s.pedalTime=.83;s.inertia=18.3;
        s.exhaust={{1.81,.157,8310,.98},{1.61,.164,7100,.97},{.62,.16,7970,.96}};
        s.panelHz=431;s.shellScale=1.04;s.block={{429,1010,2140}};
    });
    // Web 07. Prop dimensions, installation resonances and boost response are estimates.
    add(91,"G.50 bis Freccia","Fiat A.74 RC.38 / open cockpit",[&](EngineSpec& s){
        radial(s,16,14,31.25,2520,.625,3,3.0,.18,.58,548);
        s.boreStroke=140./145;s.compression=6.7;s.idle=510;s.inertia=9.8;
        s.openCockpit=true;s.headerDia=.059;s.burnVar=.116;s.plenum=15.6;
        s.propLevel=.82;s.propSwish=1.08;s.whistle=.16;s.pedalTime=.87;
        s.shellScale=.96;s.cabinScale=1.04;
    });
    add(92,"G.56","DB 603 A / VDM 3 blades",[&](EngineSpec& s){
        inverted(s,44.5,162./180,7.5,2700,1./1.93,.48,.208,.44);
        s.propDiameter=3.05;s.inertia=12.6;s.propLevel=.86;s.propSwish=1.09;
        s.block={{481,1060,2140}};s.panelHz=508;s.cabinScale=1.08;s.pedalTime=.87;
    });
    add(93,"Re.2005 VDM","MM.495 / DB 605 AM / VDM (WT model)",[&](EngineSpec& s){
        family(s,50);s.boostBar=.68;s.wetBoost=.17;s.inertia=10.62;s.propDiameter=3.0;
        s.propLevel=.82;s.propSwish=1.19;s.whistle=.54;s.pedalTime=.74;
    });
    add(94,"Seafire FR Mk 47","Griffon 88 / 3+3 contra",[&](EngineSpec& s){
        family(s,9);s.contra=true;s.propBlades=3;s.propDiameter=3.05;s.propGear=.451;
        s.boostBar=1.32;s.inertia=12.5;s.propLevel=.9;s.propSwish=1.09;
        s.whistle=.55;s.shellScale=1.07;s.cabinScale=1.10;s.panelHz=568;
        s.exhaust={{.17,.076,13600,.99}};s.pedalTime=.83;
    });
    // Modern airframes. Engine models per FAA registry. Installation and gearing estimated.
    auto restoredTwinWasp=[&](EngineSpec& s,bool zero){
        radial(s,84,14,29.98,2700,9./16,3,zero?3.05:2.90,.49,zero?.55:.46,zero?636:686);
        s.boreStroke=1;s.compression=6.7;s.headerDia=.059;s.idle=580;
        s.whistle=zero?.23:.20;s.pedalTime=zero?.80:.75;s.inertia=zero?9.7:9.3;
        s.shellScale=zero?1.06:1.;s.cabinScale=zero?1.01:.98;
        s.propLevel=zero?.81:.78;s.propSwish=zero?1.06:1.30;
        if(zero)s.exhaust={{.60,.116,9300,.98},{.32,.116,8600,.97}};
        else s.exhaust={{.46,.113,10100,.98},{.28,.113,8900,.97}};
    };
    add(95,"A6M3 N712Z","Restored Zero / R-1830-75",[&](EngineSpec& s){restoredTwinWasp(s,true);});
    add(96,"Ki-43-IIIa N43JE","Replica Hayabusa / R-1830-92",[&](EngineSpec& s){restoredTwinWasp(s,false);});
    // Ki-44-IIIa is a hypothetical Ha-145 installation, using estimated geometry.
    add(97,"Ki-44-IIIa Shoki","Ha-145 / estimated / 4 blades",[&](EngineSpec& s){
        radial(s,5,18,48.22,2700,.5,4,3.25,.42,.29,547);
        s.boreStroke=146./160;s.compression=7;s.idle=545;s.inertia=15.6;
        s.cyl=layout(even(18),{0,3,1,4,2,5},{.26,.41,.31,.44,.28,.37});
        s.exhaust={{.22,.091,12400,.99}};s.steep=1.23;s.whistle=.41;
        s.propLevel=.88;s.propSwish=1.16;s.pedalTime=.79;s.shellScale=1.09;
    });
    add(98,"Ki-46-III Dinah","2 x Ha-112-II / 3 blades each",[&](EngineSpec& s){
        family(s,21);s.wingTwin=true;s.propDiameter=3.0;s.inertia=11.2;
        s.exhaust={{.26,.078,11200,.98}};s.whistle=.25;s.propLevel=.79;
        s.cabinScale=.91;s.shellScale=.94;s.panelHz=456;s.pedalTime=.91;
    });
    add(99,"C6N1 Saiun","Homare 21 / 3 blades",[&](EngineSpec& s){
        homare(s,3.5);s.propBlades=3;s.propGear=.5;s.propLevel=.94;
        s.propSwish=1.12;s.exhaust={{.21,.067,12500,.99}};
        s.panelHz=524;s.shellScale=.96;s.cabinScale=1.02;s.pedalTime=.86;
    });
    add(100,"Ki-51 Sonia","Ha-26-II / 3 blades",[&](EngineSpec& s){
        radial(s,21,14,32.34,2400,.667,3,3.0,.23,.79,475);
        s.compression=6.6;s.whistle=.14;s.idle=525;s.inertia=9.8;
        s.exNoise=.51;s.propLevel=.82;s.pedalTime=.98;s.cabinScale=1.08;
    });
    add(101,"Ki-74 Prototype 1","2 x Ha-211-I / 4 blades",[&](EngineSpec& s){
        radial(s,24,18,41.55,2900,.472,4,3.6,.59,.68,401);
        s.blown=Blown::Roots;s.whistle=.32;s.inertia=17.1;s.propLevel=.91;
        s.pedalTime=1.17;s.shellScale=1.13;s.cabinScale=.87;
    });
    add(102,"Ki-116","Ha-112-II / Ki-46-III propeller",[&](EngineSpec& s){
        family(s,98);s.wingTwin=false;s.pedalTime=.81;
        s.exhaust={{.20,.076,12300,.99}};s.panelHz=551;s.cabinScale=1.03;
        s.shellScale=1.04;s.propSwish=1.09;s.propLevel=.84;
    });
    add(103,"Ki-108","2 x Ha-112-II Ru / pressure cabin",[&](EngineSpec& s){
        family(s,98);s.pressurized=true;s.blown=Blown::Turbo;s.wetBoost=0;
        s.boostBar=.62;s.spool=1.06;s.whistle=.57;s.panelHz=415;
        s.cyl=layout(even(14),{0,1},{.48,.73,.55,.84,.43,.69,.51});
        s.exhaust={{.78,.135,8100,.97},{.42,.15,7100,.95}};
        s.cabinScale=.84;s.shellScale=.85;s.pedalTime=.96;
    });
    add(104,"Ki-78 Ken III","DB 601 A / methanol injection / 3 blades",[&](EngineSpec& s){
        family(s,41);s.boostBar=.68;s.wetBoost=.24;s.whistle=.43;
        s.propDiameter=2.9;s.propLevel=.82;s.fanOrder=13.4;
        s.exhaust={{.155,.074,12800,.99}};s.panelHz=683;s.shellScale=.91;
        s.inertia=10.9;s.pedalTime=.74;s.propSwish=1.1;
    });
    add(105,"Ki-64","Ha-201 / tandem Ha-40 engines / independent 3+3",[&](EngineSpec& s){
        family(s,19);s.tandem=true;s.propHand=1;s.propDiameter=3.0;
        s.propLevel=.69;s.propSwish=1.18;s.inertia=10.7;s.pedalTime=.84;
        s.panelHz=558;s.cabinScale=1.06;s.shellScale=1.12;
    });
    add(106,"J1N1-S Gekko","2 x Sakae 21 / same rotation",[&](EngineSpec& s){
        radial(s,16,14,27.86,2750,7./12,3,3.05,.33,.64,448);
        s.wingTwin=true;s.propLevel=.78;s.propSwish=1.04;s.inertia=9.1;
        s.cabinScale=.94;s.shellScale=.98;s.whistle=.22;s.pedalTime=.89;
    });
    auto twinMustang=[&](EngineSpec& s,bool late){
        if(late) allison(s,false);else family(s,1);
        s.wingTwin=true;s.propHand=-1;s.propBlades=4;s.propDiameter=3.4;
        s.inertia=late?11.2:10.4;s.propLevel=.67;s.propSwish=1.09;
        s.panelHz=585;s.cabinScale=1.04;s.pedalTime=.85;
        s.boostBar=late?.99:.90;s.whistle=late?.38:.48;
        s.exhaust={{late?.216:.176,.069,13300,.99}};
    };
    add(107,"P-82B Twin Mustang","Packard Merlin V-1650 pair",[&](EngineSpec& s){twinMustang(s,false);});
    add(108,"P-82E Twin Mustang","Allison V-1710-143/145 pair",[&](EngineSpec& s){twinMustang(s,true);});
    add(109,"XP-49","Continental XI-1430-13/15, turbocharged inverted V12 pair",[&](EngineSpec& s){
        inverted(s,23.36,5.5/5.,6.5,3300,.439,.58,.44,.47);
        s.wingTwin=s.pressurized=true;s.propHand=1;s.propDiameter=3.5;
        s.blown=Blown::Turbo;s.spool=.84;s.inertia=9.1;s.propLevel=.75;
        s.exhaust={{.94,.115,8100,.98},{.55,.14,7450,.96}};
        s.cyl=layout(even(12),{0,1},{.41,.56,.72,.87,1.01,1.17});
        s.block={{545,1260,2460}};s.panelHz=511;s.pedalTime=.82;
    });
    add(110,"AT-21 Gunner","Ranger V-770 air-cooled inverted V12 pair",[&](EngineSpec& s){
        inverted(s,12.67,4.25/4.54,6.5,3150,.5,.31,.38,.12);
        s.wingTwin=true;s.idle=715;s.propDiameter=2.65;s.propLevel=.65;
        s.plenum=6.3;s.headerDia=.043;s.runnerLen=.30;s.inertia=4.5;
        s.exhaust={{.42,.071,10700,.98},{.22,.079,9400,.97}};
        s.mechLevel=.29;s.airHz=4060;s.block={{710,1640,3020}};
        s.panelHz=639;s.cabinScale=.89;s.pedalTime=.70;
    });
    add(111,"P-75A Eagle","Allison V-3420-23 geared V12 pair / contra",[&](EngineSpec& s){
        family(s,1);s.litres=56.05;s.boreStroke=5.5/6;s.compression=6.65;
        // Geared crankshafts, alternate sections firing every 30 degrees.
        s.cyl=layout(even(24),{0,2,1,3},{.28,.35,.24,.29,.33,.27});
        s.plenum=29;s.runnerLen=.53;s.inertia=21.3;s.boostBar=.54;
        s.exhaust={{.32,.105,11400,.98},{.19,.111,10100,.97}};
        s.whistle=.45;s.mechLevel=.27;s.pedalTime=.93;
        s.contra=true;s.propGear=.4;s.propBlades=3;s.propDiameter=3.988;
        s.propLevel=.89;s.propSwish=1.08;s.panelHz=508;s.shellScale=1.12;
    });
    auto peacemaker=[&](EngineSpec& s,bool experimental){
        family(s,7);s.simRate=RATE/2;s.wingTwin=s.four=s.six=s.pressurized=s.pusher=true;
        s.propBlades=3;s.propDiameter=5.791;s.propGear=.375;
        s.propLevel=.98;s.propSwish=1.06;s.inertia=33;s.pedalTime=1.18;
        s.cyl=layout(even(28),{0,1,0,1,1,0,1},{.61,.88,1.13,.76,.99,.84,.67});
        s.exhaust={{1.13,.186,7200,.96},{.68,.19,6700,.95}};
        s.blown=Blown::Turbo;s.boostBar=.64;s.spool=1.22;s.whistle=.41;
        s.panelHz=327;s.shellScale=1.01;s.cabinScale=1.03;
        if(experimental){
            // Fictional installation using the XR-7755 single-rotation low gear.
            s.cyl=layout(even(36),{0,1,1,0,1,0,0,1,0},{.67,.83,1.19,.79,1.07,.64,.94,.74,1.14});
            s.litres=127.1;s.boreStroke=6.375/6.75;s.compression=8.5;
            s.idle=490;s.redline=2600;s.propGear=.246;s.inertia=46;
            s.headerDia=.074;s.runnerLen=.65;s.plenum=64;s.blown=Blown::Roots;s.boostBar=.22;s.whistle=.27;
            s.propLevel=1.25;s.block={{318,765,1670}};s.pedalTime=1.30;
        }
    };
    add(112,"B-36B Peacemaker","6 x R-4360-41 / 3 blade pusher",[&](EngineSpec& s){peacemaker(s,false);}, {}, {192, .51, .39, .017, 1.12});
    add(113,"B-36 XR-7755 concept","Fictional 6 x XR-7755-1 installation",[&](EngineSpec& s){peacemaker(s,true);});
    auto bomber801=[&](EngineSpec& s,bool fighterGear,bool four){
        family(s,11);s.wingTwin=true;s.four=four;
        s.propGear=fighterGear?.54:.442;s.fanOrder=12*1.72;
        s.propDiameter=fighterGear?3.5:four?4.1:3.76;s.propLevel=four?.78:.84;
        s.inertia=fighterGear?14.3:16.5;s.pedalTime=four?1.08:.94;
        s.panelHz=four?365:473;s.shellScale=four?1.14:1.03;
        s.exhaust={{four?.49:.37,.117,10100,.97}};
        s.boostBar=.49;s.cabinScale=four?.91:.97;
    };
    add(114,"Ju 188 D-2 engine study","BMW 801 D-2 comparison",[&](EngineSpec& s){bomber801(s,true,false);});
    add(115,"Ju 188 E-1","BMW 801 G-2",[&](EngineSpec& s){bomber801(s,false,false);});
    auto doppel=[&](EngineSpec& s,bool late,bool greif){
        inverted(s,late?71.53:67.86,(late?154.:150.)/160,late?7.4:7.2,
                 late?2800:2700,33./80,late?.44:.42,.29,.34);
        s.wingTwin=true;s.pressurized=!greif;s.propHand=1;s.combiningTeeth=33;
        // One crank speed per coupled unit. Assume interleaved V12s with longer inner ducts.
        s.cyl.clear();
        for(int k=0;k<12;k++){
            const double offset=.018*(k%6);
            s.cyl.push_back({60.*k,k%2,(k%2?.54:.26)+offset,-1});
            s.cyl.push_back({60.*k+30,2+k%2,(k%2?.29:.56)+offset,-1});
        }
        s.exhaust={{greif?.41:.32,.108,11000,.98}};
        s.plenum=35;s.runnerLen=.48;s.idle=570;s.inertia=greif?29:26;
        s.propBlades=4;s.propDiameter=greif?4.52:4.2;s.propLevel=greif?.96:.86;
        s.propSwish=greif?1.13:1.04;s.mechLevel=.27;s.pedalTime=greif?1.1:.95;
        s.panelHz=greif?353:467;s.shellScale=greif?1.16:.98;
        s.block={{445,987,2120}};
    };
    add(116,"Ju 288 C DB 606 study","DB 606 A/B-1 pair",[&](EngineSpec& s){doppel(s,false,false);});
    add(117,"Ju 288 C","DB 610 A/B pair",[&](EngineSpec& s){doppel(s,true,false);});
    add(118,"He 177 A-5 Greif","DB 610 A/B pair",[&](EngineSpec& s){doppel(s,true,true);});
    add(119,"Me 264 V1 Jumo","4 x Jumo 211 J-1",[&](EngineSpec& s){
        inverted(s,35,150./165,6.5,2600,.486,.48,.36,.29);
        s.wingTwin=s.four=true;s.inertia=14.6;s.propDiameter=3.8;
        s.propLevel=.81;s.panelHz=365;s.shellScale=1.14;s.cabinScale=.91;s.pedalTime=1.08;
        s.exhaust={{.29,.084,11000,.98}};s.block={{475,1050,2230}};
    });
    add(120,"Me 264 V1 BMW","4 x BMW 801 G",[&](EngineSpec& s){bomber801(s,false,true);});
    add(121,"Lancaster B Mk I","4 x Merlin XX, three blade Hydromatic",[&](EngineSpec& s){
        family(s,1);s.wingTwin=s.four=true;s.propBlades=3;s.propGear=.42;
        s.propDiameter=3.96;s.propLevel=.82;s.inertia=13.7;s.pedalTime=1.04;
        s.boostBar=.74;s.whistle=.38;s.propSwish=1.1;s.panelHz=382;
        s.cyl=layout(even(12),{0,1,2,3,4,5},{.24,.32,.21,.29,.23,.31});
        s.exhaust={{.34,.088,9900,.97}};s.shellScale=1.1;s.cabinScale=1.03;
    });
    add(122,"Fw 200 C-3 Condor","4 x Bramo 323 R-2 / 3 blade VDM",[&](EngineSpec& s){
        family(s,66);s.wingTwin=s.four=true;s.litres=26.82;
        s.boreStroke=154./160;s.compression=6.4;s.inertia=12.2;
        s.idle=520;s.boostBar=.42;s.whistle=.19;s.propGear=.61;
        s.propDiameter=3.5;s.propSwish=1.14;s.propLevel=.87;
        s.exhaust={{.74,.118,8300,.97},{.38,.126,7800,.96}};
        s.panelHz=359;s.shellScale=1.17;s.pedalTime=1.05;
    });
    add(123,"He 111 H-6","2 x Jumo 211 F-2 / 3 blade VS 11",[&](EngineSpec& s){
        family(s,119);s.four=false;s.inertia=13.8;s.boostBar=.44;
        s.exhaust={{.23,.08,11900,.98}};s.propDiameter=3.5;s.propSwish=1.15;
        s.panelHz=454;s.shellScale=1.07;s.cabinScale=1.04;s.pedalTime=.92;
    });
    add(124,"He 112 B-0","Jumo 210 C / two blades",[&](EngineSpec& s){
        inverted(s,19.7,124./136,6.5,2700,1/1.63,.29,.22,.19);
        s.propBlades=2;s.propDiameter=3.1;s.propLevel=.94;s.propSwish=1.18;
        s.plenum=10;s.runnerLen=.37;s.headerDia=.051;s.inertia=6.2;
        s.exhaust={{.205,.057,12500,.99}};s.panelHz=658;
        s.block={{634,1390,2740}};s.pedalTime=.72;
    });
    add(125,"Ju 87 B-2","Jumo 211 D / VS 5",[&](EngineSpec& s){
        inverted(s,35,150./165,6.5,2300,1/1.55,.35,.28,.24);
        s.propDiameter=3.4;s.propLevel=.83;s.propSwish=1.07;s.inertia=11.1;
        s.exhaust={{.245,.077,12000,.98}};s.panelHz=503;s.pedalTime=.85;
        s.block={{492,1080,2210}};
    });
    add(126,"Ju 87 D-1","Jumo 211 J-2 / 3 blades",[&](EngineSpec& s){
        inverted(s,35,150./165,6.5,2600,36./66,.42,.30,.29);
        s.propDiameter=3.4;s.propLevel=.86;s.propSwish=1.15;s.inertia=11.9;
        s.exhaust={{.26,.08,11600,.98}};s.panelHz=466;s.pedalTime=.89;
        s.block={{480,1060,2250}};
    });
    add(127,"He 100 D-1","DB 601 Aa / 3 blades",[&](EngineSpec& s){
        inverted(s,33.93,150./160,6.9,2500,1/1.55,.45,.185,.35);
        s.idle=550;s.inertia=9.0;s.propDiameter=3.;s.propLevel=.74;s.propSwish=1.04;
        s.block={{517,1170,2310}};s.panelHz=624;s.pedalTime=.79;
    });
    add(128,"HA-1112-M1L Buchon","Merlin 500-45 / Rotol 4 blades",[&](EngineSpec& s){
        earlyMerlin(s,9);s.inertia=8.9;s.boostBar=.84;s.whistle=.36;
        s.propDiameter=3.12;s.propSwish=1.06;s.propLevel=.76;
        s.exhaust={{.19,.067,12800,.98}};s.panelHz=565;s.pedalTime=.80;
        s.block={{574,1250,2460}};
    });
    // Hawker installations. Structure, prop load and exhaust transfer are estimates.
    auto hurricane=[&](EngineSpec& s,bool watts,bool xx){
        earlyMerlin(s,xx?5:1);
        if(xx){
            s.boostBar=.74;s.whistle=.38;s.propGear=.42;
            s.runnerLen=.42;s.plenum=15;s.airHz=3320;
        }
        s.inertia=watts?6.9:xx?8.9:8.1;
        s.propBlades=watts?2:3;s.propDiameter=watts?3.43:3.28;
        s.propLevel=watts?.95:.81;s.propSwish=watts?.89:1.03;
        s.exhaust={{xx?.185:.215,.077,12600,.98}};
        s.shellScale=watts?.88:.92;s.panelHz=xx?548:515;s.cabinScale=1.09;
        s.block={{545,1160,2360}};s.pedalTime=watts?.67:.81;
    };
    add(129,"Hurricane Mk I early","Merlin II / Watts fixed pitch",[&](EngineSpec& s){hurricane(s,true,false);});
    add(130,"Hurricane Mk I late","Merlin III / Rotol",[&](EngineSpec& s){hurricane(s,false,false);});
    add(131,"Hurricane Mk IIC","Merlin XX / Rotol",[&](EngineSpec& s){hurricane(s,false,true);});
    auto typhoon=[&](EngineSpec& s,int blades){
        family(s,6);
        s.redline=3750;s.boostBar=.48;s.whistle=.38;
        s.propBlades=blades;s.propDiameter=4.27;s.propLevel=blades==3?.77:.69;
        s.propSwish=1.04;s.inertia=blades==3?9.3:10.1;
        s.shellScale=blades==3?1.12:1.035;s.panelHz=blades==3?510:540;
        s.cabinScale=1.12;s.exhaust={{.21,.08,13100,.99}};
        s.block={{690,1480,2960}};
    };
    add(132,"Typhoon Mk IB 3-blade","Napier Sabre IIA",[&](EngineSpec& s){typhoon(s,3);});
    add(133,"Typhoon Mk IB 4-blade","Napier Sabre IIA",[&](EngineSpec& s){typhoon(s,4);});
    // AEHS Vulture II/IV order, also assumed for the V. Paired exhausts estimated.
    auto vulture=[&](EngineSpec& s,bool bomber){
        static constexpr char order[]="1A3D2C6B3A5D1C4B5A6D3C2B6A4D5C1B4A2D6C3B2A1D4C5B";
        static_assert(sizeof(order)==49);
        for(int i=0;i<24;++i){
            int pos=order[2*i]-'1',bank=order[2*i+1]-'A';
            double length=(bomber?.34:.215)+.016*(pos%2)+.009*(pos/2)+.006*bank;
            s.cyl.push_back({30.*i,3*bank+pos/2,length,-1});
        }
        s.litres=42.47;s.boreStroke=5./5.5;s.compression=6;s.idle=620;
        s.redline=bomber?2850:3000;s.inertia=bomber?16:12.8;
        s.evo=114;s.evc=384;s.ivo=340;s.ivc=598;s.burnVar=.096;
        s.headerDia=.055;s.exhaust={{bomber?.54:.22,bomber?.089:.076,bomber?9700.:12900.,.98}};
        s.steep=1.29;s.crackle=.34;s.exNoise=.39;s.airHz=3450;s.plenum=22;s.runnerLen=.43;
        s.blown=Blown::Roots;s.boostBar=.62;s.whistle=bomber?.29:.37;
        s.inLevel=.25;s.mechLevel=.20;s.propeller=true;s.propGear=.35;s.propBlades=3;
        s.propDiameter=bomber?4.88:4.04;s.propLevel=bomber?.83:.87;
        s.wingTwin=bomber;s.panelHz=bomber?410:552;s.shellScale=bomber?1.04:.96;
        s.block={{535,1260,2470}};s.pedalTime=bomber?1.02:.82;
    };
    add(134,"Hawker Tornado","Vulture V X24",[&](EngineSpec& s){vulture(s,false);});
    add(135,"Avro Manchester Mk I","2 x Vulture X24",[&](EngineSpec& s){vulture(s,true);});
    add(136,"Martin-Baker MB.3","Sabre II / de Havilland 3 blades",[&](EngineSpec& s){
        family(s,132);s.propDiameter=4.27;s.inertia=9.7;s.propSwish=1.01;
        s.exhaust={{.18,.079,13900,.99}};s.panelHz=588;s.shellScale=.96;
        s.cabinScale=1.01;s.block={{713,1510,3010}};s.pedalTime=.78;
    });
    add(137,"Westland Welkin Mk I","Merlin 77 port / 76 starboard",[&](EngineSpec& s){
        earlyMerlin(s,9);s.wingTwin=s.pressurized=true;
        s.propDiameter=3.66;s.propGear=.42;s.propLevel=.78;s.inertia=10.9;
        s.whistle=.47;s.panelHz=554;s.shellScale=.96;s.cabinScale=.98;
        s.exhaust={{.245,.074,12000,.98}};s.pedalTime=.87;
    });
    add(138,"Martin-Baker MB.5","Griffon 83 / de Havilland 3+3 contra",[&](EngineSpec& s){
        family(s,94);s.propDiameter=3.81;s.inertia=14.1;s.propLevel=.86;
        s.propSwish=1.06;s.shellScale=.94;s.panelHz=527;s.cabinScale=1.06;
        s.exhaust={{.188,.076,13200,.99}};s.block={{530,1180,2380}};s.pedalTime=.87;
    });
    add(139,"Blackburn Firebrand TF.V","Centaurus IX / Rotol 4 blades",[&](EngineSpec& s){
        family(s,8);s.boostBar=.586;s.propDiameter=4.11;s.propSwish=1.09;
        s.propLevel=.88;s.inertia=18.1;s.panelHz=486;s.shellScale=.95;
        s.exhaust={{.39,.124,10400,.98}};s.block={{432,1040,2160}};s.pedalTime=.96;
    });
    std::sort(list.begin(),list.end(),[](const EngineSpec& a,const EngineSpec& b){
        return positionOf(a.aircraftId)<positionOf(b.aircraftId);
    });
    return list;
}

// =============================================================================
//  6. MICROPHONES, SPACE AND MASTERING
// =============================================================================

enum class Mic { Outside = 0, EngineBay = 1, Cabin = 2 };
[[maybe_unused]] static const char* micName(int m) {
    static const char* names[] = {"Outside","Engine bay","Cabin",
        "1500m","3000m","4500m","6000m","Oval 1500m","Oval 3000m","Oval 4500m","Oval 6000m","Rear 10m","Rear 50m","Rear 100m","Rear 500m","Above 100m","Below 100m","Flyby 30m","Flyby 60m","Flyby 100m"};
    return names[m>=0 && m<=19 ? m : 0];
}
[[maybe_unused]] static int changeMic(int m, bool plane, bool ovalKey) {
    if (!plane) return ovalKey ? m : (m+1)%3;
    if(m>=11)return ovalKey?7:(m==19?3:m+1);
    if (ovalKey) return m>=7 ? m-4 : m>=3 ? m+4 : 7;
    return m>=7 ? 7+(m-7+1)%4 : (m+1)%7;
}

// Repeating straight passes. Positions are emission positions, so the varying
// propagation delay also produces the Doppler shift without a pitch shifter.
class FlybyMic {
    static constexpr int block=32, count=2048;
    static constexpr double half=400, c=343, ear=1.5;
    // Maximum image path sqrt(400^2 + 103^2) < 414 m, i.e. < 58k samples.
    static_assert(count*block > 414*RATE/343 + 2*block);
    struct Ray {
        double lag=0, delta=0, left=0, right=0, dl=0, dr=0;
        double prop=0, exhaust=0, dp=0, de=0;
        double offset=0, offsetStep=0;
        OnePole air, shade;
    };
    struct Tap { Ray direct, echo; double weight=0; } taps[3];
    Delay blades, pipes, other, approach, aft;
    OnePole aftBody;
    bool singleTractor=false;
    // Listening approximation: follow the two banks' existing firing
    // harmonics, retaining their envelopes while moving their pitch by 5/6.
    struct Order {
        double i=0,q=0;
        double shift(double x,double a,double gain) {
            const double c=std::cos(a),s=std::sin(a);
            i+=.0011*(x*c-i); q+=.0011*(x*s-q);
            return 2*(gain*(i*std::cos(a*5/6)+q*std::sin(a*5/6))-.88*(i*c+q*s));
        }
    } bank, firing;
    double cycle=0;
    bool corsair=false;
    double travel[count]{},metres=0;
    int head=0,phase=0;
    bool first=true,active=false;
    OnePole dc[3];
    // Travel is unwrapped to avoid interpolation across the end of the course.
    double position(double lag) const {
        const double k=lag/block;
        const int i=int(k);
        const double a=travel[(head-i+count)%count], b=travel[(head-i-1+count)%count];
        const double x=a+(b-a)*(k-i)-300;
        return x-2*half*std::floor((x+half)/(2*half));
    }
    void update(Ray& r,double h,bool echo) {
        // Solve delay = distance(t-delay)/c. Speed is bounded below 0.59 c.
        const bool init=r.lag==0;
        double d=r.lag, x=0, distance=0;
        const double height=h+(echo?2*ear:0);
        for(int k=0;k<(init?28:16);++k){
            x=position(d);
            distance=std::sqrt(height*height+x*x);
            const double next=distance*RATE/c;
            if(std::abs(next-d)<.001){d=next;break;}
            d=next;
        }
        // Blend the two far ends towards centre. Never use the high-altitude
        // 1150/d gain at close range. Directivity is a listening approximation.
        const double edge=smooth01((half-std::abs(x))/85);
        // The blade plane leads the exhaust origin along the flight path.
        double bladeDelay=d;
        if(singleTractor && spacing>0){
            for(int k=0;k<16;++k){
                const double u=position(bladeDelay)+spacing*edge;
                const double next=std::sqrt(height*height+u*u)*RATE/c;
                const double error=next-bladeDelay;
                bladeDelay=next;
                if(std::abs(error)<.001)break;
            }
        }
        if(init)r.offset=bladeDelay-d;
        r.offsetStep=(bladeDelay-d-r.offset)/block;
        const double cosRear=x/distance*edge;
        const double pan=.90*cosRear;
        const double g=(echo?.24:1.0)*(.16+.84*edge)*58/(distance+40);
        const double left=g*std::sqrt(1-pan), right=g*std::sqrt(1+pan);
        const double original=1.75-1.02*cosRear*cosRear-.39*cosRear;
        // Listening hypothesis, not measured directivity. Match C at broadside.
        const double front=smooth01(clampd(-cosRear/.85,0.,1.));
        const double rear=smooth01(clampd(cosRear/.85,0.,1.));
        const double prop=original+mild*(1.1-original)+omni*(1.75-original)+rearBias*(.94*rear-.92*front*original);
        const double exhaust=.83+.53*cosRear;
        if(init){r.lag=d;r.left=left;r.right=right;r.prop=prop;r.exhaust=exhaust;}
        r.delta=(d-r.lag)/block;
        r.dl=(left-r.left)/block;r.dr=(right-r.right)/block;
        r.dp=(prop-r.prop)/block;r.de=(exhaust-r.exhaust)/block;
        const double fc=(echo?4500:13500)/(1+distance/240);
        r.air.set(fc,RATE);r.shade.set(fc,RATE);
    }
    void mixRay(Ray& r,double& l,double& right){
        r.lag+=r.delta;r.left+=r.dl;r.right+=r.dr;
        r.prop+=r.dp;r.exhaust+=r.de;
        const double d=1+r.lag;
        r.offset+=r.offsetStep;
        double sound=r.prop*blades.read(d+r.offset)+r.exhaust*pipes.read(d)+other.read(d);
        // Exhaust gain is .83 at broadside and 1.36 directly aft.
        if(singleTractor && r.exhaust>.83)
            sound+=smooth01(clampd((r.exhaust-.83)/.52,0,1))*aft.read(d);
        if(corsair && r.exhaust<.83)
            sound+=smooth01(clampd((.83-r.exhaust)/.44,0,1))*approach.read(d);
        const double y=r.air.lp(r.shade.lp(sound));
        l+=r.left*y;right+=r.right*y;
    }
public:
    int passMode=0;
    double split=0, rearBias=0, omni=0, mild=0;
    double emissionSide(int mic)const{
        const double h=mic==17?30.:mic==18?60.:100.;
        const double u=metres-300+spacing;
        const double x=u-2*half*std::floor((u+half)/(2*half));
        return h/std::sqrt(h*h+x*x);
    }
    double rangeX=0,delayMs=0,echoMs=0;
    double separation=0, spacing=0;
    FlybyMic(){
        for(auto* p:{&blades,&pipes,&other,&approach,&aft})p->init(60000);
        aftBody.set(480,RATE);
        for(auto& f:dc)f.set(28,RATE);
    }
    void mix(int selected,double speed,const Engine& engine,const double* s,double gain,double bass,double vol,double& l,double& r){
        // Keep source histories warm when a listener switches mics.
        spacing+=clampd(separation-spacing,-.00025,.00025);
        const double scale=1.15*gain;
        split+=.002*((passMode>0?1.:0.)-split);
        mild+=.002*((passMode==5?1.:0.)-mild);
        omni+=.002*((passMode==4?1.:0.)-omni);
        rearBias+=.002*((passMode==3?1.:0.)-rearBias);
        // The main mix already includes the propeller gain. Subtract the same signal.
        const double blade=s[5]*(1+split*(engine.prop55-1));
        blades.write(scale*dc[0].hp(blade));
        pipes.write(scale*dc[1].hp(.5*(s[0]+s[1])-blade));
        other.write(scale*dc[2].hp(.55*s[2]+.8*s[3]+.6*s[4])+bass);
        const auto& spec=engine.spec;
        singleTractor=spec.propeller && !spec.wingTwin && !spec.tandem && !spec.contra && !spec.pusher;
        if(singleTractor){
            // Modulate the aft mix at emission time. Both rays then carry
            // the correct delay and Doppler. Leave most of the bass intact.
            const double v=1.36*pipes.read(1)+.34*blades.read(1)+other.read(1);
            const double high=aftBody.hp(v);
            const double load=smooth01(clampd((engine.rpm()-1200)/950,0,1));
            aft.write(load>0 ? load*(engine.aftBeat()*(.27*v+.73*high)-.035*v) : 0);
        }
        corsair=engine.spec.aircraftId==5;
        if(corsair){
            cycle+=engine.rpm()/(240*RATE);
            cycle-=std::floor(cycle);
            const double x=1.12*blades.read(1)+.30*pipes.read(1)+other.read(1);
            const double a=36*PI*cycle;
            const double load=smooth01(clampd((engine.rpm()-1400)/800,0,1));
            approach.write(load*(bank.shift(x,a,4.8)+firing.shift(x,2*a,.90)));
        }
        metres+=clampd(speed,0,200)/RATE;
        phase=(phase+1)%block;
        if(!phase){head=(head+1)%count;travel[head]=metres;}
        const int which=selected-17;
        if((which<0 || which>=3) && !active){first=false;return;}
        active=false;
        double dry=1,outL=0,outR=0;
        for(int i=0;i<3;++i){
            Tap& t=taps[i];const bool on=i==which;
            if(!on && !t.weight)continue;
            if(!phase || !t.weight){
                const double h=i==0?30:i==1?60:100;
                update(t.direct,h,false);update(t.echo,h,true);
                if(on){
                    rangeX=position(t.direct.lag);
                    delayMs=t.direct.lag*1000/RATE;
                    echoMs=(t.echo.lag-t.direct.lag)*1000/RATE;
                }
            }
            t.weight=first?double(on):t.weight+.00065*(double(on)-t.weight);
            if(!on && t.weight<1e-6){t=Tap{};continue;}
            active=true;dry-=t.weight;
            double a=0,b=0;
            mixRay(t.direct,a,b);mixRay(t.echo,a,b);
            outL+=t.weight*a;outR+=t.weight*b;
        }
        first=false;
        l=l*dry+vol*outL;r=r*dry+vol*outR;
    }
};


// Ground observer: fixed overhead or an ellipse tangent to the observer's vertical.
// Drop the constant h/c delay so the controls respond immediately at closest approach.
class GroundMic {
    struct Path {
        double weight=0, delay=0, step=0, l=0, r=0;
        OnePole air1, air2;
    };
    Path paths[8];
    Delay history;
    int tick=0, samples=0;
    static constexpr int period=72*RATE, segment=64;
    bool first=true;
    void update(int i) {
        Path& p=paths[i];
        const double h=1500.0*(1+i%4);
        const double phase=i<4 ? 0 : 2*PI*tick/period;
        const double x=1650*std::sin(phase), z=1200*(1-std::cos(phase));
        const double distance=std::sqrt(h*h+x*x+z*z);
        const double pan=0.90*x/distance, amplitude=1150/distance;
        p.l=amplitude*std::sqrt(1-pan); p.r=amplitude*std::sqrt(1+pan);
        const double fc=1450/std::sqrt(distance/1000);
        p.air1.set(fc,RATE); p.air2.set(fc,RATE);
        const double d=(distance-h)*RATE/343;
        if (p.weight==0) p.delay=d;
        p.step=(d-p.delay)/segment;
    }
public:
    GroundMic() { history.init(5*RATE); }
    void nearMic() { first=false; }
    bool active() const {
        for(const auto& p:paths) if(p.weight>0) return true;
        return false;
    }
    void reset() {
        samples=tick=0; first=true;
        for (auto& p:paths) p=Path{};
    }
    void process(int m, double& l, double& r) {
        history.write((l+r)*0.5);
        samples=std::min(samples+1,5*RATE);
        double dry=1, left=0, right=0;
        bool moving=false;
        for(int i=0;i<8;++i) {
            Path& p=paths[i];
            const bool selected=(m==i+3);
            if(!selected && p.weight==0) continue;
            if(p.weight==0 || (i>=4 && tick%segment==0)) update(i);
            p.weight=first ? double(selected) : p.weight+(double(selected)-p.weight)*0.00055;
            if(!selected && p.weight<1e-6) {p=Path{}; continue;}
            if(i>=4) moving=true;
            p.delay+=p.step;
            const double d=clampd(p.delay,0,samples-1);
            double y=p.air2.lp(p.air1.lp(history.read(1+d)));
            left+=p.weight*p.l*y; right+=p.weight*p.r*y; dry-=p.weight;
        }
        if(moving) tick=(tick+1)%period; else tick=0;
        first=false;
        l=l*dry+left; r=r*dry+right;
    }
};

// Virtual recorder at a fixed offset in aircraft coordinates. Keep history even
// when listening elsewhere, so a live switch can use sound already in flight.
class FollowMic {
    struct Tap {
        double lag, level, width, machinery, direct, weight=0;
        OnePole air[2], shadow[2];
        void setup(double metres,double gain,double stereo,double mechanical,
                   double cutoff,double shelf,double brightness){
            lag=1+std::round(RATE*metres/343.);level=gain;width=stereo;
            machinery=mechanical;direct=brightness;
            for(auto& f:air) f.set(cutoff,RATE);
            for(auto& f:shadow) f.set(shelf,RATE);
        }
    } tap[6];
    Delay exhaust[2], accessory;
    OnePole low[2];
    bool first=true,active=false;
    double energy=0,agc=.3;
public:
    FollowMic(){
        for(auto& h:exhaust)h.init(1.47*RATE);
        accessory.init(1.47*RATE);
        for(auto& f:low)f.set(30,RATE);
        // Distance gain compressed for listening. Directional shading is estimated.
        tap[0].setup(10, .97,.78,.26,15500,4300,.88);
        tap[1].setup(50, .67,.46,.26, 9500,3900,.85);
        tap[2].setup(100,.52,.32,.26, 6800,3500,.81);
        tap[3].setup(500,.23,.13,.26, 2800,2300,.73);
        tap[4].setup(100,.46,.46,.61, 6800, 880,.32);
        tap[5].setup(100,.55,.46,.38, 6800,2200,.69);
    }
    void mix(int selected,const double* s,double subL,double subR,double vol,double& l,double& r){
        const double a=low[0].hp(s[0]),b=low[1].hp(s[1]);
        const double mech=.58*s[2]+.82*s[3];
        const double pk=.5*(a*a+b*b)+.16*mech*mech;
        energy+=(pk>energy?.0009:.00010)*(pk-energy);
        // Shared gain upstream of all taps keeps the distance contrast intact.
        if((exhaust[0].w&31)==0)
            agc+=.062*(std::min(1.6,.24*std::pow((std::sqrt(energy)+.0001)/.9,-.55))-agc);
        exhaust[0].write(1.15*agc*a+subL);
        exhaust[1].write(1.15*agc*b+subR);
        accessory.write(1.15*agc*mech);
        const int which=selected-11;
        if(which<0 && !active){first=false;return;}
        active=false;
        double dry=1,out[2]={};
        for(int i=0;i<6;i++){
            auto& t=tap[i];const bool on=which==i;
            if(!on && t.weight==0)continue;
            t.weight=first?double(on):t.weight+.00085*(double(on)-t.weight);
            if(!on && t.weight<.000001){t.weight=0;continue;}
            active=true;dry-=t.weight;
            const double x=exhaust[0].read(t.lag),y=exhaust[1].read(t.lag);
            const double mid=.5*(x+y)+t.machinery*accessory.read(t.lag);
            const double side=.5*(x-y)*t.width;
            for(int j=0;j<2;j++){
                const double v=t.air[j].lp(mid+(j?-side:side));
                out[j]+=t.weight*t.level*(t.direct*v+(1-t.direct)*t.shadow[j].lp(v));
            }
        }
        first=false;
        l=l*dry+vol*out[0];r=r*dry+vol*out[1];
    }
};

// Damped structural resonances. Frequencies are listening presets, not measured modes.
class Airframe {
    Biquad mount, body, roll, skin, dashL, dashR;
    OnePole cut;
    double last=0, contact=0, energy=0;
public:
    void setup(const EngineSpec& s) {
        *this=Airframe{};
        const double size = s.four ? 0.70 : (s.wingTwin || s.tandem) ? 0.84 :
            clampd(std::pow(35.8/s.litres,0.18),0.82,1.12);
        mount.bandpass(43*size*s.shellScale,3.1,RATE);
        body.bandpass(83*size*s.shellScale,4.7,RATE);
        roll.bandpass(49*size,3.5,RATE);
        skin.bandpass(174*size*s.shellScale,5.8,RATE);
        dashL.bandpass(820*size,10,RATE);
        dashR.bandpass(1160*size,12,RATE);
        cut.set(23,RATE);
    }
    double level() const { return std::sqrt(energy); }
    void sample(const Engine& e,double& l,double& r) {
        double force, differential;
        e.mountPair(force,differential);
        const double a=mount.run(force), b=body.run(force);
        const double c=roll.run(differential), d=skin.run(force);
        const double motion=a+0.70*b+0.45*c+0.23*d;
        energy += 0.00045*(motion*motion-energy);
        // A loose panel touches its stops only on large excursions.
        const double stop=std::copysign(std::max(0.0,std::fabs(motion)-0.115),motion);
        const double impulse=stop-last;
        last=stop;
        contact += 0.095*(impulse-contact);
        const double drive=clampd(470*contact,-1.0,1.0);
        const double base=cut.hp(0.66*a + 0.43*b + 0.22*d);
        l=0.32*std::tanh((base+0.32*c)/0.32)+0.48*dashL.run(drive);
        r=0.32*std::tanh((base-0.32*c)/0.32)+0.48*dashR.run(drive);
    }
};

// Low-frequency modes of the enclosed air and compliant fuselage.
// Listening presets only. A common low band keeps the beat centered on headphones.
class CabinAir {
    Biquad floor, cavity, reflectionL, reflectionR;
    OnePole rumble;
public:
    void setup(const EngineSpec& s) {
        *this=CabinAir{};
        const double scale=s.cabinScale*(s.pressurized ? 0.72 : s.four && s.propBlades==3 ? 0.86 : s.four ? 0.80 : (s.wingTwin || s.tandem) ? 0.90 :
            clampd(std::pow(36.0/s.litres,0.16),0.90,1.10));
        floor.bandpass(28*scale,2.2,RATE);
        cavity.bandpass(51*scale,5.2,RATE);
        reflectionL.bandpass(83*scale,6.2,RATE);
        reflectionR.bandpass(87*scale,5.7,RATE);
        rumble.set(15,RATE);
    }
    void sample(double source,double& l,double& r) {
        const double x=rumble.hp(source);
        const double center=0.095*x+0.24*floor.run(x)+0.215*cavity.run(x);
        l=0.30*std::tanh((center+0.14*reflectionL.run(x))/0.30);
        r=0.30*std::tanh((center+0.14*reflectionR.run(x))/0.30);
    }
};
// B-29 forward cabin listening preset at 30,000 ft. The transition time
// and acoustic transfer are artistic approximations, independent of engine altitude.
class ForwardCabin {
    Biquad shell[2], duct;
    OnePole hiss;
    Rng air{0x9871abd5u};
    double pressure=75.3,mix=1;
public:
    bool compact=false;
    void setup(bool sealed,double outside,bool single) {
        *this=ForwardCabin{}; compact=single; mix=sealed?1:0;
        pressure=sealed ? std::max(75.3,outside) : outside;
        for(auto& f:shell) f.lowpass(compact?285:360,0.77,RATE);
        duct.bandpass(compact?880:560,compact?1.65:0.78,RATE); hiss.set(2400,RATE);
    }
    double kPa() const { return pressure; }
    void sample(bool sealed,double outside,double drive,double vol,double& l,double& r) {
        const double delta=(sealed ? std::max(75.3,outside) : outside)-pressure;
        pressure+=delta*(sealed ? 0.000011 : 0.000024);
        mix+=((sealed?1.0:0.0)-mix)*(sealed?0.000011:0.000024);
        const double flow=std::abs(delta)/45.2;
        const double noise=air.bi();
        const double vent=vol*(((compact?.057:.032)*drive*mix+0.065*flow)*duct.run(noise)
            +(sealed ? 0.032 : 0.108)*flow*hiss.lp(noise));
        l+=mix*((compact?.55:.72)*shell[0].run(l)-0.88*l)+vent;
        r+=mix*((compact?.55:.72)*shell[1].run(r)-0.88*r)+vent;
    }
};
// Airspeed is a listening control, independent of the ground observer.
class Slipstream {
    Rng rng{0x2e561bc9u};
    OnePole gust, flow, sides[2], edge[2];
    Biquad buffet, frame[2];
    double speed=0, opening=0, width=1;
public:
    void setup(const EngineSpec& s,double kmh,double window) {
        *this=Slipstream{};
        speed=kmh; opening=window;
        width=s.four ? 0.67 : (s.wingTwin || s.tandem) ? 0.82 : 1.0;
        flow.set(530,RATE); gust.set(2.6,RATE);
        buffet.bandpass(58*width,1.45,RATE);
        for(int j=0;j<2;++j) {
            sides[j].set(4500,RATE); edge[j].set(280,RATE);
            frame[j].bandpass((j?1330:1070)*width,1.9,RATE);
        }
    }
    int kmh() const { return int(speed+0.5); }
    double aperture() const { return opening; }
    void advance(double target,double window,bool adaptive) {
        speed+=(target-speed)*(adaptive ? 0.000009 : 0.000063);
        opening+=clampd(window-opening,-1.0/RATE,1.0/RATE);
    }
    void sample(double vol,double& l,double& r) {
        const double g=clampd(1+19*gust.lp(rng.bi()),0.55,1.55);
        const double v=speed/400.0;
        const double a=vol*v*v*g;
        const double n=rng.bi(), body=flow.lp(n), rumble=buffet.run(n);
        const double gap=opening*(2-opening);
        const double common=body*(0.135+0.29*gap)+rumble*(0.21+1.25*gap);
        for(int j=0;j<2;++j) {
            const double raw=0.72*rng.bi()+0.28*n;
            const double high=edge[j].hp(sides[j].lp(raw));
            const double side=gap*(j ? width : 1.0);
            (j?r:l)+=a*(common+(0.055+0.33*side)*high+(0.12+0.22*side)*frame[j].run(raw));
        }
    }
};
#include "flight.h"
template<class T>struct LocalValue{
    T v;
    operator T()const{return v;}
    T load()const{return v;} void store(T x){v=x;}
    T operator=(T x){return v=x;}
};
class Studio {
public:
    LocalValue<int> mic{0};
    Scene scene;
    bool flying=false;
    FlightSound motion;
    FlybyMic flyby;
    float gain50[4096];float stems[4096*6]{};
    bool muteExteriorMechanical=false;
    double exteriorTarget=1, exteriorMech=1;
    // 2: automatic on takeoff and climb, 1: armed at any stage, 0: off.
    int injectionMode=2;
    void drive(Engine& e,const FlightPath& p,double throttle=0){
        e.setInjection(injectionMode==1 || (injectionMode==2 && p.active && !p.starting && p.index<2));
        flying=p.active; scene=flying?p.sample(e.spec):Scene{};
        e.setPropFlight(scene.kmh, scene.altitude);
        e.setCompressorAltitude(scene.altitude);
        e.setThrottle(flying?scene.power:throttle);
        motion.update(scene);
    }
    LocalValue<int> wind{1}, window{0}, airspeed{0}, opened{0};
    LocalValue<bool> sealed{true};
    LocalValue<int> cabinKpa{75}, ambientKpa{30};
    LocalValue<int> airMode{2};
    LocalValue<int> vibration{1}; // 0 off, 1 normal, 2 strong, 3 solo (offline)
    LocalValue<int> shake{0};
    LocalValue<double> volume{0.8};
    LocalValue<int> bass{2}; // 0 classic, 1 mild, 2 deep

    void resetObserver() { halfFrame=false;for(double& x:nowSix)x=0; motion=FlightSound{}; follow=FollowMic{}; flyby=FlybyMic{}; observer.reset(); wasGround=false; frameReady=false; frameMix=0; shake=0; }
    Studio() {
        const double len[4] = {0.0297, 0.0371, 0.0411, 0.0437};
        for (int i = 0; i < 4; ++i) { fdn[i].init(len[i] * RATE); fl[i] = len[i] * RATE; fdLp[i].set(2600, RATE); }
        ground[0].init(400); ground[1].init(400);
        for (int c = 0; c < 2; ++c) {
            subCut[c].set(22, RATE); dcOut[c].set(30, RATE); boom[c].bandpass(95, 0.9, RATE); wall[c].lowpass(620, 0.6, RATE); exLp[c].lowpass(1500, 0.6, RATE);
        }
        inLp.lowpass(1500, 0.6, RATE); meLp.lowpass(1400, 0.6, RATE);
        // half-band low-pass that takes the 96 kHz simulation down to 48 kHz
        double sum = 0;
        for (int i = 0; i < TAPS; ++i) {
            double x = i - (TAPS - 1) / 2.0;
            double h = x == 0 ? 0.46 : std::sin(PI * 0.46 * x) / (PI * x);
            h *= 0.42 - 0.5 * std::cos(2 * PI * i / (TAPS - 1)) + 0.08 * std::cos(4 * PI * i / (TAPS - 1));
            fir[i] = h; sum += h;
        }
        for (double& h : fir) h /= sum;
    }

    // Smoothly reconstruct the six-engine signal at the 48 kHz device rate.
    bool halfFrame=false;
    double prevSix[6]{},nowSix[6]{};
    void render(Engine& e, float* out, int frames, double fade0 = 1, double fade1 = 1) {
        SimulationClock clock(e.spec.simRate);
        const int selected = mic.load();
        const int m = selected >= 3 ? 0 : selected;
        const bool groundMode=selected>=3 && selected<=10;
        if(!groundMode) observer.nearMic();
        const double vol = volume.load();
        const double targetBass = 0.5*bass.load();
        const bool cabin = selected==2 && e.spec.propeller;
        const int vib=vibration.load();
        const double targetFrame = vib==0 ? 0 : vib==2 ? 1.65 : 1;
        const bool press=cabin && e.spec.pressurized, closed=sealed.load();
        const double outside=press && flying ? 101.325*std::pow(1-scene.altitude/44330,5.255) : 30.1;
        if (press && !frameReady) forward.setup(closed,outside,e.spec.aircraftId==103 || e.spec.aircraftId==137);
        const double ventilation=press ? clampd(e.rpm()/1200,0,1) : 0;
        const int air=airMode.load();
        const double airTarget=(vib==3 || !air) ? 0 : air==2 ? 1.55 : 1;
        if (cabin && !frameReady) {
            for(auto& filter:wall) filter.lowpass(e.spec.panelHz,0.6,RATE);
            cabinAir.setup(e.spec); airMix=0; frame.setup(e.spec); frameMix=0;
        }
        const int w=wind.load();
        if(selected>=17 && selected<=19 && flyby.passMode>=2){
            const double side=flyby.emissionSide(selected);
            // Keep the axial blade pulse audible. Restrict the sharpest pulse to the pass.
            const double softSide=.55+.29*side*side*side*side;
            e.broadside=side+flyby.omni*(1.-side)+flyby.mild*(softSide-side);
        }
        const double passSpeed=flying ? scene.kmh/3.6 :
            (e.spec.four?430.:535.)/3.6*clampd((e.rpm()-e.spec.idle)/(e.spec.redline-e.spec.idle),0,1);
        if(e.common80){
            const double kmh=selected>=17&&selected<=19?passSpeed*3.6:scene.kmh;
            e.eachMotor([&](Engine& motor){
                motor.setPropFlight(kmh,scene.altitude);
                motor.broadside=e.broadside;
                motor.directionMode=e.directionMode;
            });
        }
        const double targetSpeed=!cabin || w==0 ? 0 : w==2 ? 350 : w==3 ? 500 : flying ? scene.kmh :
            (e.spec.four ? 430 : 535)*clampd((e.rpm()-e.spec.idle*1.12)/(e.spec.redline-e.spec.idle*1.12),0,1);
        const double windowTarget=e.spec.openCockpit ? 1.0 : press && closed ? 0 : 0.5*window.load();
        if(cabin && !frameReady) breeze.setup(e.spec,targetSpeed,windowTarget);
        frameReady=cabin;
        e.inCabin = m == static_cast<int>(Mic::Cabin);
        for (int n = 0; n < frames; ++n) {
            double s[6] = {};
            if(e.spec.six || e.spec.mobile){
                if(!halfFrame){
                    std::copy(nowSix,nowSix+6,prevSix);
                    e.step(nowSix[0],nowSix[1],nowSix[2],nowSix[3]);nowSix[4]=e.road;nowSix[5]=e.propMono;
                }
                for(int j=0;j<6;++j)s[j]=halfFrame?nowSix[j]:.5*(prevSix[j]+nowSix[j]);
                halfFrame=!halfFrame;
            }else{
            for (int k = 0; k < 2; ++k) {
                double a, b, c, d; e.step(a, b, c, d);
                if(!k)for(int j=0;j<6;++j)stems[6*n+j]=0;
                const double taps[]={e.edgeBank[0],e.edgeBank[1],e.torquePulse(),e.propMono,e.heatPulse,e.crankAngle()};
                for(int j=0;j<6;++j)stems[6*n+j]+=.5*taps[j];
                hist[0][pos] = a; hist[1][pos] = b; hist[2][pos] = c; hist[3][pos] = d; hist[4][pos] = e.road; hist[5][pos] = e.propMono;
                pos = (pos + 1) % TAPS;
            }

            for (int i = 0; i < TAPS; ++i) {
                int j = pos + i; if (j >= TAPS) j -= TAPS;
                for (int q = 0; q < 6; ++q) s[q] += fir[i] * hist[q][j];
            }
            }
            if((e.lab53==3 || e.lab53==4)){
                s[0]-=s[5];s[1]-=s[5];s[5]=0;
                if(e.lab53==4)s[2]=s[3]=s[4]=0;
            }
            if(e.mix52){
                s[2]*=.501187234;
                if(e.mix52==3){s[0]+=.584893*s[5];s[1]+=.584893*s[5];}
            }
            if(e.tap50) {
                if(e.tap50==1){s[0]-=s[5];s[1]-=s[5];}
                else if(e.tap50==2){s[0]=s[1]=s[5];}
                else s[0]=s[1]=0;
                if(e.tap50!=3)s[2]=0;
                if(e.tap50!=4 && e.tap50!=5)s[3]=0;
                if(e.tap50!=6)s[4]=0;
            }
            s[0]=(s[0]-s[5])*e.ex55+s[5]*e.prop55;
            s[1]=(s[1]-s[5])*e.ex55+s[5]*e.prop55;
            s[2]*=e.air55;s[3]*=e.block55;
            if(selected==0 && muteExteriorMechanical)s[3]=0;
            double L, R, wet;
            exteriorMech+=.002*(exteriorTarget-exteriorMech);
            if (m == 0)      { L = s[0] + 0.55 * s[2] + 0.8 * s[3]; R = s[1] + 0.55 * s[2] + 0.8 * s[3]; L += 0.6 * s[4]; R += 0.6 * s[4]; wet = 0.16;
                const double detail=selected==0 ? .8*(exteriorMech-1)*s[3] : 0;
                L+=detail; R+=detail;
            }
            else if (m == 1) { double x = 1.5 * s[2] + 2.6 * s[3] + 0.3 * s[4]; L = 0.45 * exLp[0].run(s[0]) + x; R = 0.45 * exLp[1].run(s[1]) + x; wet = 0.10; }
            else {
                double x = 1.2 * inLp.run(s[2]) + 1.2 * meLp.run(s[3]) + 0.10 * s[2] + 0.8 * s[4];
                const double direct=e.lab53?.32:.05;
                L = wall[0].run(s[0]) * (.90-direct) + direct * s[0] + x; R = wall[1].run(s[1]) * (.90-direct) + direct * s[1] + x;
                const double cabinGain=e.lab53?.35:.9; L += cabinGain * boom[0].run(L); R += cabinGain * boom[1].run(R); wet = 0.05;
                if(cabin) {
                    breeze.advance(targetSpeed,windowTarget,w==1 && !flying);
                    const double f=breeze.aperture()*(e.spec.four ? 0.53 : 0.85);
                    L+=f*(s[0]+0.6*s[3]-L);
                    R+=f*(s[1]+0.6*s[3]-R);
                }
            }
            // reflection off the ground, then a small diffuse space
            ground[0].write(L); ground[1].write(R);
            if (m == 0) { L += 0.30 * ground[0].read(173); R += 0.30 * ground[1].read(191); }
            double f[4], sum = 0;
            for (int i = 0; i < 4; ++i) { f[i] = fdLp[i].lp(fdn[i].read(fl[i])) * 0.80; sum += f[i]; }
            for (int i = 0; i < 4; ++i) fdn[i].write((i & 1 ? R : L) * 0.5 + f[i] - 0.5 * sum);
            L += wet * (f[0] + f[2] - f[3]) * 1.4; R += wet * (f[1] + f[3] - f[2]) * 1.4;
            L = dcOut[0].hp(L); R = dcOut[1].hp(R);

            // A recorder's level control: idle stays audible, full throttle does not clip.
            const double pk = 0.5 * (L * L + R * R);
            env += (pk > env ? 0.0009 : 0.00010) * (pk - env);
            const double lvl = std::sqrt(env) + 1e-4;
            const double g = std::pow(lvl / 0.9, -0.55) * 0.24;
            gain += 0.002 * (std::min(g, 1.6) - gain);
            const double fade = fade0 + (fade1 - fade0) * n / frames;
            const bool remote = e.spec.propeller && (groundMode || wasGround);
            if (remote) {
                L *= gain*1.15; R *= gain*1.15;
            } else {
                L *= .20 * vol * fade * 1.15; R *= .20 * vol * fade * 1.15;
            }
            gain50[n]=gain;
            if(e.tap50){L/=gain;R/=gain;}
            double subL=0,subR=0;
            if (e.spec.propeller) {
                double a, b; e.pressureStereo(a,b);
                bassMix += (targetBass - bassMix) * 0.0007;
                const double strength = (remote ? 1.0 : vol*fade)*bassMix;
                subL=subCut[0].hp(a);subR=subCut[1].hp(b);
                if(!e.tap50 && (e.lab53<3 || e.lab53==5)){ L += e.prop55*strength*subL;
                R += e.prop55*strength*subR;}
                if (remote) {
                    observer.process(selected,L,R);
                    L *= vol*fade; R *= vol*fade;
                    wasGround = groundMode || observer.active();
                }
            }
            if (cabin) {
                breeze.sample(vol*fade,L,R);
                motion.mix(scene,vol*fade,L,R,e.spec.aircraftId==60);
                if (press) forward.sample(closed,outside,ventilation,vol*fade,L,R);
                double x,y; frame.sample(e,x,y);
                frameMix += (targetFrame-frameMix)*0.00065;
                if (vib==3) L=R=0;
                L+=vol*fade*frameMix*x; R+=vol*fade*frameMix*y;
                cabinAir.sample(e.cabinSum(),x,y);
                airMix+=(airTarget-airMix)*0.00032;
                if (air==3) L=R=0;
                L+=vol*fade*airMix*x; R+=vol*fade*airMix*y;
            }
            flyby.mix(selected,passSpeed,e,s,gain,.5*bassMix*(subL+subR),vol*fade,L,R);
            follow.mix(selected,s,bassMix*subL,bassMix*subR,vol*fade,L,R);
            out[2 * n]     = static_cast<float>(L);
            out[2 * n + 1] = static_cast<float>(R);
        }
        if(cabin) { airspeed=breeze.kmh(); opened=int(breeze.aperture()*100+0.5); }
        if(press) {cabinKpa=int(forward.kPa()+0.5); ambientKpa=int(outside+0.5);}
        shake.store(cabin && vib ? int(clampd(frame.level()*55,0,10)) : 0);
    }

private:
    Slipstream breeze;
    ForwardCabin forward;
    CabinAir cabinAir;
    double airMix=0;
    Airframe frame;
    bool frameReady=false;
    double frameMix=0;
    FollowMic follow;
    GroundMic observer;
    bool wasGround=false;
    static constexpr int TAPS = 47;
    double fir[TAPS]{}, hist[6][TAPS]{};
    int pos = 0;
    Delay fdn[4], ground[2];
    double fl[4]{};
    OnePole fdLp[4], dcOut[2], subCut[2];
    double bassMix = 0;
    Biquad boom[2], wall[2], exLp[2], inLp, meLp;
    double env = 0.0, gain = 0.3;
    static double limit(double x) {                                           // clean to 0.6, then rounds off
        const double a = std::fabs(x);
        if (a <= 0.6) return x;
        const double y = 0.6 + 0.38 * std::tanh((a - 0.6) / 0.38);
        return x < 0 ? -y : y;
    }
};

// =============================================================================






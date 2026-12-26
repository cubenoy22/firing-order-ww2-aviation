#pragma once
// Sound choreography; time and aircraft performance are intentionally compressed.
struct Scene {
    double power=0, kmh=0, altitude=0, bank=0, load=1, roll=0;
};
struct FlightPath {
    struct Leg { const char* label; int seconds; };
    inline static constexpr Leg normal[]={{"TAKEOFF",22},{"CLIMB",30},{"CRUISE",70},{"DESCENT",28},{"LANDING",24},{"TAXI",6}};
    inline static constexpr Leg alert[]={{"SCRAMBLE",16},{"RAPID CLIMB",32},{"VERTICAL TURN",22},
        {"LEVEL TURN",24},{"DIVE",18},{"PULL OUT",14},{"APPROACH",24},{"LANDING",24},{"TAXI",6}};
    bool rapid=false, active=true, automatic=true;
    bool tour=false, starting=false, advance=false;
    int index=0, length=3, lap=1;
    double elapsed=0;
    int count() const { return rapid?9:6; }
    const Leg& leg(int i) const { return rapid?alert[i]:normal[i]; }
    double duration() const {
        if(length==0)return 10.0; // fixed time per stage, including TOUR startup
        if(starting)return 8.0;
        return leg(index).seconds*length/3.0;
    }
    double progress() const { return elapsed/duration(); }
    const char* timeLabel() const {return length==0?"10s/step":length==3?"3 min":length==10?"10 min":"30 min";}
    void beginAircraft(){restart(); automatic=true; starting=true;}
    void endTour(){
        double f=progress();tour=false;advance=false;
        if(starting)restart();else elapsed=f*duration();
    }
    void restart() { starting=advance=false; active=true; index=0; lap=1; elapsed=0; }
    void toggle() { if(!active){active=true;automatic=true;} else automatic=!automatic; }
    void changeLength() {
        double f=progress(); length=length==3?10:length==10?30:length==30?0:3; elapsed=f*duration();
    }
    void step(int dir) {
        active=true;
        advance=false;
        if(starting){starting=false;elapsed=0;if(dir>0)return;}
        if(dir>0 && index==count()-1)++lap;
        if(dir<0 && !index && lap>1)--lap;
        index=(index+dir+count())%count();
        elapsed=automatic?0:duration()*(index==0?0.73:0.55);
    }
    void tick(double dt) {
        if(!active || !automatic || advance)return;
        elapsed+=dt;
        while(elapsed+1e-9>=duration()){
            if(tour && !starting && index==count()-1){
                advance=true;elapsed=duration();return;
            }
            double extra=elapsed-duration();step(1);elapsed=std::max(0.0,extra);
        }
    }
    Scene sample(const EngineSpec& spec) const {
        if(starting)return Scene{};
        const double f=progress();
        auto ramp=[&](double a,double b){return smooth01(clampd((f-a)/(b-a),0,1));};
        auto lerp=[](double a,double b,double w){return a+(b-a)*w;};
        const double u=ramp(0,1), arc=std::sin(PI*f), s=arc*arc;
        Scene a;
        if(index==0) {
            a.power=lerp(.08,rapid?1:.93,ramp(.03,rapid?.24:.39));
            a.kmh=lerp(12,rapid?302:256,ramp(.15,1));
            a.altitude=90*ramp(.65,1);
            a.roll=(1-ramp(.58,.70))*clampd(a.kmh/135,0,1);
        } else if(index==1) {
            a.power=lerp(rapid?1:.93,rapid?.94:.60,ramp(.62,1));
            a.kmh=lerp(rapid?302:256,rapid?414:365,u)-(rapid?56:0)*s;
            a.altitude=lerp(90,rapid?3200:2400,u); a.load=1+.35*s;
        } else if(index==2 && !rapid) {
            a.power=.60+.016*std::sin(4*PI*f)*s;
            a.kmh=365+8*std::sin(4*PI*f)*s; a.altitude=2400;
        } else if(rapid && index==2) {
            a.power=.94-.32*ramp(.40,.68)+.24*ramp(.72,1);
            a.altitude=3200+900*s;
            a.kmh=414-191*s+36*u; a.load=1+2.5*std::pow(std::sin(2*PI*f),2);
        } else if(rapid && index==3) {
            a.power=.86+.09*s; a.kmh=450-50*s; a.altitude=3200;
            a.bank=66*std::sin(2*PI*f)*std::min(1.0,4*arc);
            a.load=1/std::cos(a.bank*PI/180);
        } else if(rapid && index==4) {
            a.power=lerp(.86,.13,ramp(0,.35)); a.kmh=450+190*u;
            a.altitude=3200-2350*u; a.load=1-.55*s;
        } else if(rapid && index==5) {
            a.power=.13+.44*ramp(.18,.83); a.kmh=640-242*u;
            a.altitude=850-260*s+50*u; a.load=1+3.1*s;
        } else if(index==count()-3) {
            a.power=lerp(rapid?.57:.60,.24,ramp(0,.72));
            a.altitude=lerp(rapid?900:2400,92,u); a.kmh=lerp(rapid?398:365,192,u);
        } else if(index==count()-2) {
            a.power=.24-.16*ramp(.15,.48); a.altitude=92*(1-ramp(0,.44));
            a.kmh=192-48*ramp(0,.44)-132*ramp(.44,1);
            a.roll=ramp(.435,.465)*clampd(a.kmh/140,0,1);
        } else { a.power=.08;a.kmh=12;a.roll=12.0/135; }
        if(spec.four || spec.wingTwin || spec.name=="T-6 Texan") {
            double scale=spec.four?.72:.87;
            a.kmh*=scale;a.bank*=scale;a.load=1+(a.load-1)*scale;
        }
        return a;
    }
};
class FlightSound {
    Rng noise{0xac35ed75u};
    Biquad runway,buffet,hull,spray;
    double swell=0;
    double roll=0,bank=0,stress=0,hit=0;
    bool touching=false;
public:
    FlightSound(){hull.bandpass(49,1.15,RATE);spray.bandpass(1430,.63,RATE);runway.bandpass(76,1.7,RATE);buffet.bandpass(142,1.3,RATE);}
    void update(const Scene& a){
        if(a.roll>.65 && !touching && a.altitude<1)hit=1;
        touching=a.roll>.25;
    }
    void mix(const Scene& a,double gain,double& l,double& r,bool water) {
        roll+=.00032*(a.roll-roll);
        bank+=.00022*(a.bank/66-bank);
        stress+=.00024*(std::abs(a.load-1)-stress);
        const double n=noise.bi();
        double wheels=runway.run(n)*(roll*1.25+hit*3.3);
        if(water){
            swell+=.00016*(noise.bi()-swell);
            double wave=clampd(1+26*swell,.35,1.85);
            wheels=hull.run(n)*(roll*2.1*wave+hit*2.8)+spray.run(noise.bi())*(roll*.14*wave+hit*.25);
            hit*=.99993;
        }else hit*=.99983;
        const double air=buffet.run(n)*(.41*stress+.29*std::abs(bank));
        l+=gain*(wheels+air*(1+.45*bank));
        r+=gain*(wheels+air*(1-.45*bank));
    }
};

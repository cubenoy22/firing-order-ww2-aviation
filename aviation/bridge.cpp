#include "engine.h"
#define API(key) extern "C" __attribute__((export_name(#key)))
static auto planes=makeEngines();
static std::unique_ptr<Engine> engine;
static std::unique_ptr<Studio> studio;
static FlightPath path;
static int current;
static float out[8192],stat[32];
API(count) int count(){return planes.size();}
API(meta) float* meta(int i){
    const auto& s=planes.at(i);
    stat[0]=s.aircraftId; stat[1]=s.cyl.size(); stat[2]=s.six?6:s.four?4:s.wingTwin||s.tandem?2:1;
    stat[3]=s.propBlades;stat[4]=s.redline;stat[5]=s.litres;stat[6]=s.wetBoost;stat[7]=s.openCockpit;stat[8]=s.pressurized;
    stat[9]=s.helicalProp;stat[10]=s.blown==Blown::Centrifugal;
    stat[11]=s.airHz;stat[12]=s.propGear;return stat;
}
static double hl=1,hd=1,tl=1,td=1;
API(tune) void tune(int a,int b,int c,int d){
 hl=std::clamp(a,50,180)*.01;hd=std::clamp(b,75,130)*.01;
 tl=std::clamp(c,50,180)*.01;td=std::clamp(d,75,130)*.01;
}
API(dim) float* dim(int i){
 auto &s=planes.at(i);double lo=100,hi=0,len=0;
 for(auto &c:s.cyl){lo=std::min(lo,c.headerLen);hi=std::max(hi,c.headerLen);}
 for(auto &p:s.exhaust)len+=p.len;
 stat[0]=lo;stat[1]=hi;stat[2]=s.headerDia;stat[3]=len;stat[4]=s.exhaust.back().dia;return stat;
}
API(selectPlane) void selectPlane(int i,int rapid,int length,int tour,int lite){
    current=i;
    engine.reset();studio.reset();
    auto model=planes.at(i);
 for(auto &c:model.cyl)c.headerLen*=hl;
 model.headerDia*=hd;
 for(auto &p:model.exhaust){p.len*=tl;p.dia*=td;}
  if(lite&4)model.airHz=9000; if(lite&1){model.mobile=true;model.simRate=24000;} engine=std::make_unique<Engine>(model);
    studio=std::make_unique<Studio>();
    path=FlightPath{}; path.rapid=rapid;path.length=length;path.tour=tour;path.beginAircraft();engine->start();
}
API(control) void control(int key,int v){
    auto& s=*studio;
    switch(key){
    case 0:s.mic=v; break;
    case 1:s.bass=v; break;
    case 2:s.wind=v;break;
    case 3:s.vibration=v;break;
    case 4:s.airMode=v;break;
    case 5:engine->setCondition(Condition(v));break;
    case 6:s.injectionMode=v;break;
    case 7:s.window=v;break;
    case 8:s.sealed=!!v;break;
    case 9:path.automatic=!v;break;
    case 10:path.step(v);break;
    case 11:path.tour=v;break;
    case 12:{double f=path.progress();path.length=v;path.elapsed=f*path.duration();break;}
    case 13:engine->toggleIgnition();break;
    case 14:path.active=v<0;break;
    case 40:engine->propGoal=v;break;
    case 33:s.muteExteriorMechanical=!!v;break;
    case 34:engine->outletGain=v>=90?0:std::pow(10.,-.05*v);break;
    case 15:s.flyby.separation=.6*std::clamp(v,0,3);break;
    case 16:s.exteriorTarget=std::pow(10.,.15*std::clamp(v,-2,2));break;
    }
}
API(render) float* render(int frames,double power){
    auto &s=*studio;
    s.drive(*engine,path,power);
    s.render(*engine,out,frames);
    path.tick(frames/double(RATE));
    return out;
}
API(status) float* status(){
    auto t=engine->telemetry();
    stat[0]=t.rpm;stat[1]=t.midL;stat[2]=t.innerL;stat[3]=t.innerR;stat[4]=t.midR;stat[5]=t.rearRpm;
    stat[6]=t.kw;stat[7]=t.throttle;stat[8]=studio->scene.kmh;stat[9]=studio->scene.altitude;
    stat[10]=path.starting?-1:path.index;stat[11]=path.progress();stat[12]=path.lap;stat[13]=path.advance;
    stat[14]=studio->cabinKpa.load();stat[15]=studio->ambientKpa.load();stat[16]=studio->opened.load();
    stat[17]=t.injection;stat[18]=path.duration();stat[19]=t.running;stat[20]=t.limiter;stat[21]=t.rearCuts;stat[22]=t.cuts;stat[23]=engine->allLimitEvents();
    stat[24]=engine->compressorGear();stat[25]=engine->compressorRatio();
    stat[26]=t.map;stat[27]=t.boost;
    stat[28]=studio->flyby.rangeX;stat[29]=studio->flyby.delayMs;stat[30]=studio->flyby.echoMs;
    return stat;
}

API(stems) float* stems(){return studio->stems;}


API(tap) void tap(int mode){engine->tap50=mode;}
API(gains) float* gains(){return studio->gain50;}

API(blade) void blade(int i){engine->bladeTest=i;}

API(mix) void mix(int m){engine->mix52=m;engine->bladeTest=m>=2;}

API(lab) void lab(int i){engine->lab53=i;}

API(levels) void levels(double jet,double start,double prop,double ex,double air,double block){
 engine->jet55=jet;engine->starter55=start;engine->prop55=prop;engine->ex55=ex;engine->air55=air;engine->block55=block;
}
API(trim) void trim(int active){engine->trim55=active!=0;}

API(tube) float* tube(int material,double mm,double length,double q){
 const double E[]={205,193,110},density[]={7850,8000,4500};
 int i=std::clamp(material,0,2);
 engine->tube56(E[i]*1e9,density[i],mm*.001,length*.001,q);
 stat[0]=engine->wallHz56;stat[1]=engine->time56*1000;stat[2]=engine->spec.litres/engine->spec.cyl.size(); stat[3]=engine->spec.idle;return stat;
}
API(adjust) void adjust(double wall,double scale,double idle){
 engine->wall56=wall;engine->scale56=scale;engine->idle56=idle;
}

API(flow) void flow(double f,double s){engine->flow57=f;engine->side57=s;}

API(airSetup) void airSetup(){
 engine->eachMotor([](Engine& e){
  e.mix52=2;e.bladeTest=1;e.lab53=5;e.trim55=true;
  e.tube56(205e9,7850,.0013,.37,12);
  e.starter55=e.air55=std::pow(10.,-.3);e.prop55=std::pow(10.,.3);e.ex55=std::pow(10.,.45);
  e.idle56=1.1;e.wall56=0;
 });
}
API(airBlend) void airBlend(double mix,double scale){
 engine->eachMotor([=](Engine& e){e.flow57=.05*mix;e.side57=mix;e.scale56=scale;});
}


API(viewProp) void viewProp(double angle,int mode,int solo){
 engine->directionMode=mode;
 engine->broadside=std::sin(angle*PI/180.);
 engine->tap50=solo?2:0;
 engine->ex55=solo?0:engine->lab53?std::pow(10.,.45):1.;
}

API(passMode) void passMode(int mode){ studio->flyby.passMode=mode; }

API(common80) void common80(){
 engine->eachMotor([](Engine& e){
  e.common80=true;
  auto& s=e.spec;
  if(s.aircraftId==11)s.propDiameter=3.30;
  if(s.propDiameter<=0){
   // Match the legacy reference speed at redline when no diameter was supplied.
   s.propDiameter=250.*60/(PI*s.redline*s.propGear);
   e.estimated80=true;
  }
 });
}
API(disc80) float* disc80(){
 auto& e=*engine;
 stat[0]=e.spec.propDiameter;stat[1]=e.estimated80;
 stat[2]=e.tipMach(e.rpm()*2*PI/60);stat[3]=e.rpm()/60*e.spec.propGear*e.spec.propBlades;
 return stat;
}
API(tune81) void tune81(double jet,double starter,double prop,double exhaust,double air,double block,double idle,double flow,double blend,double hold,double liquid,double blower,double hd86,double td86,double event87,double path88,double angle88){
 engine->eachMotor([=](Engine& e){
  // Stay on the shared blade model even on the two former test planes.
  e.collectors97=!liquid;e.paths88=path88;e.place88(angle88,!liquid && e.spec.aircraftId!=110);e.event87=liquid?clampd(event87,0.,1.5):0;e.bladeTest=0;e.bore86(clampd(hd86,.75,1.30),clampd(td86,.75,1.30));
  e.jet55=jet;e.starter55=starter;e.prop55=prop;
  e.ex55=e.tap50?0:exhaust;e.air55=1;e.intake85=air;e.blower85=blower;e.block55=liquid?1:block;e.mech83=liquid?block:1;
  e.idle56=idle;e.flow57=flow*blend;e.hold82=clampd(hold,0.,1.);
 });
}

API(pulses87) float* pulses87(){
 auto &e=*engine;
 stat[0]=e.n87;stat[1]=e.cap87;stat[2]=e.sum87;stat[3]=e.sq87;stat[4]=e.asum87;stat[5]=e.asq87;
 e.n87=e.cap87=e.sum87=e.sq87=e.asum87=e.asq87=0;
 return stat;
}
API(layout90) float* layout90(int i){
 const auto &s=planes.at(i);
 int n=0;for(auto &c:s.cyl)n=std::max(n,c.bank+1);
 stat[0]=n;stat[1]=s.cyl.size();stat[2]=s.innerCollectors;stat[3]=s.litres;
 for(int k=0;k<std::min(26,int(s.cyl.size()));k++)stat[k+4]=s.cyl[k].bank;
 return stat;
}

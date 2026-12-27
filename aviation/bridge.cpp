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
    return stat;
}
API(selectPlane) void selectPlane(int i,int rapid,int length,int tour,int lite){
    current=i;
    engine.reset();studio.reset();
    auto model=planes.at(i); if(lite){model.mobile=true;model.simRate=24000;} engine=std::make_unique<Engine>(model);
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

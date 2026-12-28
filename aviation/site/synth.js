let env,amp,blend;let api, channel, config, generation, load=0, next=false, fade=0
const view=(p,n)=>new Float32Array(api.memory.buffer,p,n)
const report=e=>postMessage({error:String(e.message||e)})
let plane77,angle=90,phase71=0
// Stereo-linked, 5 ms lookahead. Hold each gain bound through the smoothing
// window so the peak that caused the cut never reaches the output unprotected.
const ahead94=240, delay94=new Float64Array(2*ahead94), history94=new Float64Array(ahead94)
const limits94=new Float64Array(512),expiry94=new Float64Array(512)
let energy94,pos94,sum94,cap94,first94,end94,clock94
function reset94(){
 delay94.fill(0);history94.fill(1)
 energy94=pos94=first94=end94=clock94=0;sum94=ahead94;cap94=1
}
function peak94(b,j,scale){
 const l=b[j]*scale,r=b[j+1]*scale
 const k=pos94*2,g=sum94/ahead94
 // Limit dense runs of loud pulses as well as individual peaks.
 energy94+=.5*(l*l+r*r-delay94[k]**2-delay94[k+1]**2)
 const bound=Math.min(.84/Math.max(.84,Math.abs(l),Math.abs(r)),
                       .30/Math.sqrt(Math.max(.09,energy94/ahead94)))
 // Minimum bound over the last 240 samples, including overlapping peaks.
 while(first94<end94 && expiry94[first94&511]<=clock94)first94++
 while(first94<end94 && limits94[(end94-1)&511]>=bound)end94--
 limits94[end94&511]=bound;expiry94[end94&511]=clock94+ahead94
 end94++;clock94++
 cap94=Math.min(limits94[first94&511],cap94+.00028*(1-cap94))
 b[j]=delay94[k]*g;b[j+1]=delay94[k+1]*g
 delay94[k]=l;delay94[k+1]=r
 sum94+=cap94-history94[pos94];history94[pos94]=cap94
 pos94=(pos94+1)%ahead94
}

function start(index) {
  reset94()
  config.index=index
  const id=new Float32Array(api.memory.buffer,api.meta(index),1)[0]
  plane77=id
  phase71=0;angle=config.prop?.angle??90

  env=0;amp=1;blend=0
  api.selectPlane(index,config.rapid,config.minutes,config.tour,config.lite)
  for (const [k,v] of Object.entries(config.set)) api.control(+k,v)
  api.common80()
  {
    api.airSetup()
    if(14 in config.set)api.control(9,1)
  }
  next=false;fade=0
}
function applyOutput(b,n){
  for (let i=0;i<n;i++) {
    let gain=Math.min(1,(fade+i)/1400)
    {
      const l=b[i*2],r=b[i*2+1],sq=.5*(l*l+r*r)
      env+=(sq-env)*(sq>env?.0008:.00008)
      const goal=Math.max(.32,Math.min(28,.144/Math.sqrt(env+.00003)))
      amp+=(goal-amp)*(goal<amp?.002:.00016)
      peak94(b,2*i,amp*gain)
      gain=1
    }
    if(next)gain*=Math.min(1,(n-i)/1400)
    if(!Number.isFinite(b[2*i]+b[2*i+1]))throw Error("音声計算エラー。再始動してください")
    b[2*i]*=gain;b[2*i+1]*=gain
  }
}
function supply(m){
  if(m.gen!==generation)return
  if(next){
    Object.assign(config.set,{5:0,6:2,7:0,8:1})
    start((config.index+1)%api.count())
  }
  const t=performance.now(), n=2048,b=new Float32Array(n*2)
  for(let i=0;i<n;){
    let len=Math.min(512,n-i)
    {
      const offset=(fade+i)%480
      len=Math.min(480-offset,n-i)
      if(!offset){
        blend+=.2*(1-blend)
        {
          const p=config.prop||{angle:90,mode:2}
          const exterior=config.set[0]===0
          if(p.auto&&exterior)phase71+=Math.PI/1200
          const goal=p.auto?90*Math.abs(Math.cos(phase71)):p.angle
          angle+=.13*(goal-angle)
          const pass=[17,18,19].includes(config.set[0])?(p.pass??3):0
          api.passMode(pass)
          const aft=plane77===140&&[11,12,13,14].includes(config.set[0])?(p.aft??1):0
          // Reuse the blade pulse shapes as voicings. The listener stays on the tail axis.
          api.viewProp(aft===1?55:aft===2?90:angle,aft?2:exterior?(p.modes77?.[plane77]??(1)):pass>=2?2:0,+(exterior&&!!p.solo))
        }
        api.airBlend(blend,.5*(1-.72**(1+(fade+i)/480)))
        {
          const liquid83=![2, 66, 84, 5, 31, 110, 87, 32, 88, 85, 140, 69, 70, 89, 90, 72, 7, 73, 112, 122, 114, 115, 120, 11, 38, 35, 8, 139, 65, 52, 51, 55, 56, 100, 53, 83, 29, 54, 57, 58, 59, 60, 98, 16, 106, 79, 80, 23, 63, 64, 101, 25, 17, 97, 81, 99, 22, 103, 77, 33, 62, 26, 30, 24, 18, 21, 28, 75, 82, 102, 27, 76, 78, 95, 96, 91].includes(plane77)
          const db=(liquid83?[-12,-6,12,3,-6,-6,110,100,100,-6,130,90,0,100,90]:[0,-6,6,9,-6,0,110,25,100,-6,100,100,100,0,60])
          const target=[...db.slice(0,8),db[8]??100,db[9]??-6,db[10]??100,db[11]??100,db[12]??100,db[13]??100,db[14]??90].map((v,k)=>k>=6&&k!==9?v/100:v===-31?0:10**(v/20))
          const smooth81=target
          api.tune81(...smooth81.slice(0,8),blend,liquid83?(smooth81[8]??1):0,+liquid83,smooth81[9],smooth81[10],smooth81[11],smooth81[12],smooth81[13],100*smooth81[14])
        }
      }
    }
    b.set(view(api.render(len,config.power),len*2),i*2);i+=len
  }
  const state=Array.from(view(api.status(),31))
  state.push(...view(api.disc80(),4))
  if(!state.every(Number.isFinite))throw Error('数値エラー。軽量モードで再始動してください')
  next=Boolean(state[13])
  applyOutput(b,n)
  fade+=n
  load=load*.9+.1*(performance.now()-t)*4800/n
  channel.postMessage({gen:generation,b,state,angle,index:config.index,load},[b.buffer])
}
onmessage=async ({data:m})=>{
 try{
  if(m.init){
   async function loadEngine(url){
     const r=await fetch(url)
     if(!r.ok)throw Error(url)
     const {instance}=await WebAssembly.instantiate(await r.arrayBuffer(),{wasi_snapshot_preview1:{fd_close:()=>8,fd_seek:()=>8,fd_write:()=>8,proc_exit:()=>{throw Error('WASI')}}})
     instance.exports._initialize()
     return instance.exports
   }
   api=await loadEngine('./engine.wasm')
   postMessage({ready:api.count()})
  }else if(m.connect){
   channel=m.connect
   channel.onmessage=e=>{try{supply(e.data)}catch(err){report(err)}}
  }else if(m.config){
   generation=m.gen;config=m.config;load=0
   start(config.index)
   channel.postMessage({reset:true,gen:generation})
  }else if(config && m.prop){
    if(m.prop.auto&&!config.prop?.auto)phase71=Math.acos(Math.max(-1,Math.min(1,angle/90)))
    config.prop=m.prop
  }else if(config && m.key!==undefined){
   if(m.key===11)config.tour=m.val
   else if(m.key===12)config.minutes=m.val
   else if(m.key===14)config.power=Math.max(0,m.val/100)
   else if(m.key<=9)config.set[m.key]=m.val
   api.control(m.key,m.val)
  }
 }catch(e){report(e)}
}

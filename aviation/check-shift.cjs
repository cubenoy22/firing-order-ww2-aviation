'use strict'
// Follow a normal flight from startup through descent through both Yak-3 changes of gear.
// Also verify the Merlin stays in low gear and the UI notes match the engine presets.
const fs=require('node:fs'), path=require('node:path'), assert=require('node:assert/strict')
const mod=new WebAssembly.Module(fs.readFileSync(path.join(__dirname,'site','engine.wasm')))
const api=new WebAssembly.Instance(mod,{wasi_snapshot_preview1:{fd_write:()=>8,fd_close:()=>8,fd_seek:()=>8,proc_exit:()=>{throw Error('exit')}}}).exports
api._initialize()
// Web 97 uses floating-point headroom between the engine and the worker limiter.
const dsp=require('node:vm').runInNewContext(fs.readFileSync(path.join(__dirname,'site','synth.js'),'utf8')+
 '\n;({reset(){reset94();env=0;amp=1;fade=0;next=false},process(b,n){applyOutput(b,n);fade+=n}})')
const fleet=JSON.parse(fs.readFileSync(path.join(__dirname,'site','fleet.js'),'utf8').trim().slice(12,-1))
for(const [i,p] of fleet.entries()){
 const meta=new Float32Array(api.memory.buffer,api.meta(i),11)
 assert.equal(!!meta[10],!!p.sc,'Compressor note for '+p.id)
}
for(const lite of [0,1])for(const id of [36,46]){
 api.selectPlane(fleet.findIndex(p=>p.id===id),0,0,0,lite)
 api.control(0,1)
 dsp.reset()
 api.common80();api.airSetup()
 const gain=db=>10**(db/20)
 api.airBlend(1,.5)
 api.tune81(gain(-12),gain(-6),gain(12),gain(3),gain(-6),gain(-6),1.1,1,1,1,1,gain(-6),1.30,.90,0,1,90)
 const shifts=[]
 let previous,up,baseline,dip=Infinity,low=Infinity,recovered=0
 for(let frame=0;frame<50*48000;frame+=512){
  const n=Math.min(512,50*48000-frame)
  const audio=new Float32Array(api.memory.buffer,api.render(n,0),2*n)
  assert(audio.every(Number.isFinite))
  dsp.process(audio,n)
  assert(audio.every(x=>Number.isFinite(x)&&Math.abs(x)<1))
  const s=new Float32Array(api.memory.buffer,api.status(),28).slice()
  assert(s.every(Number.isFinite))
  assert.equal(s[23],0)
  if(id===46){
   assert.equal(s[24],1)
   assert(Math.abs(s[25]-6.39)<.001)
   continue
  }
  if(previous && previous[24]!==s[24]){
   shifts.push(s[24])
   if(s[24]===2){
    assert(previous[9]<2000 && s[9]>=2000)
    up=frame;baseline=previous
   }else assert(previous[9]>1800 && s[9]<=1800)
  }
  if(up!==undefined){
   const t=(frame-up)/48000
   if(t<.36){dip=Math.min(dip,s[26]);low=Math.min(low,s[0])}
   if(t>.4 && t<.6){assert.equal(s[25],10);recovered=Math.max(recovered,s[26])}
  }
  previous=s
 }
 if(id===36){
  assert.deepEqual(shifts,[2,1])
  assert(Math.abs(previous[25]-7.85)<.001)
  assert(low<baseline[0]-10)
  if(!lite){assert(dip<baseline[26]-.05);assert(recovered>dip+.05)}
 }
 console.log('PASS',id,lite?'lite':'full',shifts)
}

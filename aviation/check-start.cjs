'use strict'
// Pass a Web 20 wasm path to compare engine behaviour through two starts.
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict')
function load(file){
 const mod=new WebAssembly.Module(fs.readFileSync(file))
 const api=new WebAssembly.Instance(mod,{wasi_snapshot_preview1:{fd_write:()=>8,fd_close:()=>8,fd_seek:()=>8}}).exports
 api._initialize()
 return api
}
const current=load(path.join(__dirname,'site','engine.wasm'))
const baseline=process.argv[2] && load(process.argv[2])
function capture(api,id,lite){
 const index=Array.from({length:api.count()},(_,i)=>new Float32Array(api.memory.buffer,api.meta(i),1)[0]).indexOf(id)
 assert.ok(index>=0)
 api.selectPlane(index,0,1,0,lite)
 api.control(0,0)
 api.control(14,0)
 const pcm=new Float32Array(22*48000*2),states=[]
 for(let sec=0;sec<22;sec++){
  if(sec===7||sec===15)api.control(13,1)
  let energy=0
  for(let i=0;i<48000;i+=512){
   const n=Math.min(512,48000-i)
   const b=new Float32Array(api.memory.buffer,api.render(n,0),2*n)
   pcm.set(b,2*(48000*sec+i))
   for(const x of b)energy+=x*x
   const status=new Float32Array(api.memory.buffer,api.status(),31)
   states.push(...status.slice(0,8),status[19],status[23])
  }
  if(sec===0||sec===15)assert.ok(energy>0.01,'silent starter')
  if(sec===6||sec===21)assert.equal(states.at(-2),1,'failed start')
  if(sec===14)assert.equal(states.at(-2),0,'failed stop')
 }
 assert.ok(pcm.every(x=>Number.isFinite(x)&&Math.abs(x)<1))
 return {states,pcm}
}
for(const lite of [1,0])for(const id of [52,16,46,112,2,53,113]){
 const now=capture(current,id,lite)
 if(baseline){
  const old=capture(baseline,id,lite)
  assert.deepEqual(now.states,old.states,'engine telemetry changed '+id)
  const changed=[52,16,46,112].includes(id)
  for(const second of [0,15]){
   const i=second*96000
   const different=now.pcm.subarray(i,i+96000).some((x,j)=>Math.abs(x-old.pcm[i+j])>.001)
   assert.equal(different,changed,'starter scope '+id)
  }
  if(!changed)assert.ok(now.pcm.every((x,i)=>x===old.pcm[i]),'control audio changed '+id)
 }
 console.log('PASS',id,lite?'lite':'full')
}

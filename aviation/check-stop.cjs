'use strict'
// Exercise the shipped synth worker without audio hardware. Load is the
// worker's smoothed DSP percentage, not a percentage of total system CPU.
const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm')
const assert=require('node:assert/strict')
const site=name=>path.join(__dirname,'site',name)
const fleet=JSON.parse(fs.readFileSync(site('fleet.js'),'utf8').trim().slice(12,-1))
const bytes=fs.readFileSync(process.argv[2]||site('engine.wasm'))
const worker={
 performance,
 fetch:async()=>({ok:true,arrayBuffer:async()=>bytes}),
 postMessage(m){if(m.error)throw Error(m.error);assert.equal(m.ready,fleet.length)}
}
vm.runInNewContext(fs.readFileSync(site('synth.js'),'utf8'),worker)
const send=data=>worker.onmessage({data})
let block
const port={postMessage(m){block=m}}
function measure(seconds){
 const loads=[]
 let peak=0
 for(let i=0;i<Math.ceil(seconds*48000/2048);i++){
  port.onmessage({data:{gen:1}})
  assert.ok(block.b && Number.isFinite(block.load))
  if(i>=(seconds-3)*48000/2048){
   loads.push(block.load)
   for(const v of block.b)peak=Math.max(peak,Math.abs(v))
  }
 }
 const rpm=block.state.slice(0,6)
 return {load:loads.sort((a,b)=>a-b)[loads.length>>1].toFixed(2),peak,rpm}
}
async function main(){
 await send({init:true})
 await send({connect:port})
 for(const id of [52,112])for(const lite of [1,0]){
  const index=fleet.findIndex(p=>p.id===id)
  const {num,name}=fleet[index]
  await send({gen:1,config:{index,rapid:0,minutes:1,tour:0,lite,power:.4,set:{0:0,14:40}}})
  const run=measure(10)
  await send({key:13,val:1})
  const off=measure(23)
  await send({key:13,val:1})
  const restart=measure(10)
  console.log(name,lite?'lite':'full','DSP % (run / off / restart)',run.load,off.load,restart.load)
  for(const active of [run,restart]){
   assert.equal(active.rpm.filter(r=>r>100).length,num)
   assert.ok(active.peak>.01 && active.peak<=1)
  }
  assert.ok(off.rpm.every(r=>r<.5) && off.peak<1e-8)
 }
}
main().catch(e=>{console.error(e);process.exitCode=1})

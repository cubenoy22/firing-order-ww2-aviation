'use strict'
// Pass Web 23's engine.wasm as the argument. Resolve IDs in each binary.
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict')
function load(file){
 const mod=new WebAssembly.Module(fs.readFileSync(file))
 const api=new WebAssembly.Instance(mod,{wasi_snapshot_preview1:{fd_write:()=>8,fd_close:()=>8,fd_seek:()=>8,proc_exit:()=>{throw Error('exit')}}}).exports
 api._initialize()
 return api
}
const old=load(process.argv[2]),now=load(path.join(__dirname,'site','engine.wasm'))
function start(api,id,mic,lite){
 const ids=Array.from({length:api.count()},(_,i)=>new Float32Array(api.memory.buffer,api.meta(i),1)[0])
 assert(ids.includes(id))
 api.selectPlane(ids.indexOf(id),1,0,0,lite)
 api.control(0,mic);api.control(1,2);api.control(6,2)
 // Advance from startup through takeoff to the dive for a complete pass.
 for(let t=0;t<48000*4;t+=512)api.render(512,0)
 for(let i=0;i<5;i++)api.control(10,1)
}
for(const [id,mic,lite,changed] of [[85,17,0,true],[140,18,1,true],[1,19,1,true],[43,11,0,false],[24,17,1,false],[94,17,1,false]]){
 for(const a of [old,now])start(a,id,mic,lite)
 let front=0,aft=0,power=0,base=0,diff=0
 for(let t=0;t<48000*6;t+=512){
  const [x,y]=[old,now].map(a=>{
   const ptr=a.render(512,0)
   return new Float32Array(a.memory.buffer,ptr,1024)
  })
  const pos=new Float32Array(now.memory.buffer,now.status(),31)[28]
  assert(y.every(v=>Number.isFinite(v)&&Math.abs(v)<1))
  if(!changed || (pos < -10 && pos > -300)){
   assert(x.every((v,i)=>v===y[i]),[id,mic,t,pos])
   front++
  }else if(pos>40 && pos<300){
   for(let i=0;i<x.length;i++){
    power+=y[i]**2;base+=x[i]**2;diff+=(x[i]-y[i])**2
   }
   aft++
  }
 }
 assert(front>10)
 if(changed){
  assert(aft>10 && diff>.001*base,[id,aft,diff,base])
  assert(Math.abs(10*Math.log10(power/base))<1,[id,power,base])
 }
 console.log('PASS',id,mic,lite,changed?'aft change':'unchanged')
}

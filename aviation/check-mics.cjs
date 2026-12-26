'use strict'
const fs=require('node:fs'), path=require('node:path'), assert=require('node:assert/strict')
const mod=new WebAssembly.Module(fs.readFileSync(path.join(__dirname,'site','engine.wasm')))
const api=new WebAssembly.Instance(mod,{wasi_snapshot_preview1:{fd_write:()=>8,fd_close:()=>8,fd_seek:()=>8,proc_exit:()=>{throw Error('exit')}}}).exports
api._initialize()
const view=(p,len)=>new Float32Array(api.memory.buffer,p,len)
const fleet=Array.from({length:api.count()},(_,i)=>view(api.meta(i),9)[0])
const select=(id,m,lite)=>{api.selectPlane(fleet.indexOf(id),0,0,0,lite);api.control(0,m)}
function render(n){
 let b=new Float32Array(2*n)
 for(let j=0;j<n;j+=1024){
  const k=Math.min(1024,n-j)
  b.set(view(api.render(k,0),k*2),2*j)
 }
 assert(b.every(v=>Number.isFinite(v)&&Math.abs(v)<1))
 return b
}
function measure(b){
 let sum=0,diff=0
 for(let i=2;i<b.length;i++){sum+=b[i]**2;diff+=(b[i]-b[i-2])**2}
 assert(sum>0)
 return [Math.sqrt(sum/b.length),Math.sqrt(diff/sum)]
}
const dist=[10,50,100,500,100,100]
for(const lite of [1,0]){
 const results=[]
 for(let k=0;k<6;k++){
  select(lite?118:43,k+11,lite)
  let b=render(48000*4)
  let start=b.findIndex(x=>x!==0)>>1
  const expected=Math.floor(48000*dist[k]/343)
  assert(start>=expected&&start<expected+2400,[k,start,expected])
  api.control(10,1)
  let a=render(48000*7)
  let part=a.subarray((48000*3+expected)*2,(48000*5+expected)*2)
  const metrics=measure(part)
  console.log(lite,k+11,start,metrics)
  results.push(metrics)
 }
 for(let j=1;j<4;j++)assert(results[j][0]<results[j-1][0]&&results[j][1]<results[j-1][1])
 assert(results[4][1]<results[5][1])
}
select(112,2,1)
render(48000*7)
api.control(10,1)
for(let m of [0,11,12,13,14,15,16,3,7,13,2,1,16,10,14,0]){
 api.control(0,m)
 const x=render(24000)
 for(let j=0;j<x.length;j+=4800)assert(measure(x.subarray(j,j+4800))[0]>.00001)
}
console.log('PASS follow microphones')

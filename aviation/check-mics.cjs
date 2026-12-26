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
for(let m of [0,11,12,13,14,15,16,3,4,5,6,7,8,9,10,17,18,19,13,2,1,16,10,14,0]){
 api.control(0,m)
 const x=render(24000)
 for(let j=0;j<x.length;j+=4800)assert(measure(x.subarray(j,j+4800))[0]>.00001)
}
console.log('PASS follow microphones')

// Straight passes use source time. Check delay, mirror path, pan, distance
// and changing pitch direction without assuming a fixed aircraft RPM.
for(const [mic,height,lite] of [[17,30,0],[18,60,1],[19,100,1]]){
 api.selectPlane(fleet.indexOf(16),1,0,0,lite)
 api.control(0,mic)
 render(48000*4)
 api.control(10,1)
 // Select the dive directly, with four changes from takeoff.
 for(let i=0;i<4;i++)api.control(10,1)
 let before=0,after=0,near=0,far=0,previous,minDelay=Infinity
 const pan=[0,0,0,0], travel=[-300]
 // Integrate reported speeds independently. Each ray has its own emission time.
 // The DSP interpolates over 32 frames from the preceding geometry update.
 function sourceX(frame){
  if(frame<=0)return -300
  const k=Math.floor(frame/512),f=frame/512-k
  const x=travel[k]+(travel[k+1]-travel[k])*f
  return x-800*Math.floor((x+400)/800)
 }
 for(let t=0;t<48000*6;t+=512){
  const b=render(Math.min(512,48000*6-t)),s=view(api.status(),31)
  const x=s[28],lag=s[29],echo=s[30]
  minDelay=Math.min(lag,minDelay)
  const n=b.length/2, end=t+n
  travel.push(travel.at(-1)+s[8]*512/48000/3.6)
  assert(Math.abs(x-sourceX(end-lag*48))<.01,[mic,t,x])
  for(const [ms,h] of [[lag,height],[lag+echo,height+3]]){
   const pos=sourceX(end-32-ms*48)
   assert(Math.abs(ms-Math.hypot(pos,h)*1000/343)<.01,[mic,t,ms,h,pos])
  }
  assert(echo>0 && lag<1300)
  if(previous && x>-180 && x<180 && Math.abs(x)>40){
   const rate=(lag-previous)*48/512
   if(x<0){assert(rate<0);before++}else{assert(rate>0);after++}
   const j=x<0?0:2
   for(let k=0;k<b.length;k++)pan[j+k%2]+=b[k]**2
  }
  if(Math.abs(x)<25)near=Math.max(near,measure(b)[0])
  if(Math.abs(x)>250)far=Math.max(far,measure(b)[0])
  previous=lag
 }
 assert(before>10 && after>10 && near>far,[mic,before,after,near,far])
 assert(pan[0]>pan[1] && pan[3]>pan[2])
 assert(Math.abs(minDelay-height*1000/343)<.2)
 console.log('PASS flyby',height,minDelay,near,far)
}

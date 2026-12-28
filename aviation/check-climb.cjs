'use strict'
const fs=require('node:fs'),path=require('node:path'),os=require('node:os')
const {Worker,isMainThread,parentPort,workerData}=require('node:worker_threads')
const wasm=path.join(__dirname,'site','engine.wasm')
function load(mod){
 const api=new WebAssembly.Instance(mod,{wasi_snapshot_preview1:{fd_write:()=>8,fd_close:()=>8,fd_seek:()=>8,proc_exit:()=>{throw Error('exit')}}}).exports
 api._initialize()
 return api
}
if(isMainThread){
 const data=fs.readFileSync(wasm),mod=new WebAssembly.Module(data),api=load(mod)
 const rows=JSON.parse(fs.readFileSync(path.join(__dirname,'site','fleet.js'),'utf8').trim().slice(12,-1))
 if(rows.length!==api.count()||!rows.length)throw Error('fleet size')
 const jobs=[]
 for(let i=0;i<rows.length;i++){
  const a=new Float32Array(api.memory.buffer,api.meta(i),11),p=rows[i]
  if(!!a[10] !== [36,46].includes(p.id))throw Error("Unexpected centrifugal drive for "+p.id)
  if(!!a[9] !== (p.id===2))throw Error("Unexpected helical propeller setting for "+p.id)
  if(a[1]!==p.cyl||a[3]!==p.prop||!!a[8]!==p.press||a[0]!==p.id||a[2]!==p.num||a[4]!==p.rpm||!!a[6]!==p.wm)throw Error('metadata '+p.id)
  for(const lite of [0,1])for(const rapid of [0,1])jobs.push({i,id:p.id,num:p.num,rapid,lite})
 }
 jobs.sort((a,b)=>a.lite-b.lite || Number(b.id>=114)-Number(a.id>=114) || b.num-a.num)
 const total=jobs.length,results=[]
 const run=()=>{
  const w=new Worker(__filename,{workerData:mod})
  w.on('message',r=>{
   results.push(r)
   if(!r.pass||[17,18,24,74,93,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139].includes(r.id))console.log(JSON.stringify(r))
   if(results.length%20===0)console.log(results.length+'/'+total)
   if(jobs.length)w.postMessage(jobs.shift());else w.terminate()
   if(results.length===total){
    const pass=results.every(x=>x.pass)&&data.equals(fs.readFileSync(wasm))
    const report={pass,total,sha256:require('node:crypto').createHash('sha256').update(data).digest('hex'),results}
    fs.writeFileSync(path.join(__dirname,'climb-report.json'),JSON.stringify(report,null,1))
    console.log(pass?'PASS':'FAIL',total)
    if(!pass)process.exitCode=1
   }
  })
  w.postMessage(jobs.shift())
 }
 for(let i=0;i<Math.min(total,12,os.availableParallelism());i++)run()
}else{
 const api=load(workerData)
 parentPort.on('message',job=>{
  const {i,num,rapid,lite}=job
  api.selectPlane(i,rapid,0,0,lite);api.control(6,2);api.control(0,2)
  const liquid=![2, 66, 84, 5, 31, 110, 87, 32, 88, 85, 140, 69, 70, 89, 90, 72, 7, 73, 112, 122, 114, 115, 120, 11, 38, 35, 8, 139, 65, 52, 51, 55, 56, 100, 53, 83, 29, 54, 57, 58, 59, 60, 98, 16, 106, 79, 80, 23, 63, 64, 101, 25, 17, 97, 81, 99, 22, 103, 77, 33, 62, 26, 30, 24, 18, 21, 28, 75, 82, 102, 27, 76, 78, 95, 96, 91].includes(job.id)
  const gain=db=>10**(db/20)
  api.common80();api.airSetup();api.passMode(0);api.viewProp(90,0,0)
  const slots=num===1?[0]:num===2?[0,5]:num===4?[0,2,3,5]:[0,1,2,3,4,5]
  let prev=0,pass=true,legs=[],gear=0,shifts=0,ratio=0
  for(let stage=-1;stage<=1;stage++){
   let peak=0,low=1e6,energy=0,inj=0,s
   for(let n=0;n<480000;n+=480){
    const size=Math.min(480,480000-n)
    const j=(stage+1)*1000+Math.floor(n/480)+1
    const blend=1-.8**j
    api.airBlend(blend,.5*(1-.72**j))
    api.tune81(gain(liquid?-12:0),gain(-6),gain(liquid?12:6),gain(liquid?3:9),gain(-6),gain(liquid?-6:0),1.1,liquid?1:.25,blend,+liquid,+liquid,gain(-6),liquid?1.30:1,liquid?.90:1,liquid?0:1,+liquid,liquid?90:60)
    const audio=new Float32Array(api.memory.buffer,api.render(size,0),size*2)
    for(let k=0;k<audio.length;k++)energy+=audio[k]*audio[k]
    s=new Float32Array(api.memory.buffer,api.status(),28)
    if(job.id===36||job.id===46){
     if(gear && gear!==s[24])shifts++
     gear=s[24];ratio=s[25]
     const expected=job.id===36 && s[9]>=2000?2:1
     if(gear!==expected||s[25]<=0||s[26]<=0)pass=false
    }
    inj=Math.max(inj,s[17]);if(n+size<480000&&s[10]!==stage)throw Error('stage '+s[10])
    for(const k of slots){peak=Math.max(peak,s[k]);low=Math.min(low,s[k])}
    if(!s.every(Number.isFinite)||s[20])pass=false
   }
   const cuts=s[23]-prev;prev=s[23]
   if(cuts||!Number.isFinite(energy)||energy<=0||s[10]!==stage+1||(stage===1&&low<100))pass=false
   if([93,98,99,102,104].includes(job.id)&&stage>=0&&inj<.9)pass=false
   legs.push({stage,inj,peak:Math.round(peak),min:Math.round(low),cuts})
  }
  if(job.id===36 && (shifts!==1 || Math.abs(ratio-10)>.001))pass=false
  if(job.id===46 && (shifts!==0 || Math.abs(ratio-6.39)>.001))pass=false
  parentPort.postMessage({...job,pass,legs,shifts})
 })
}

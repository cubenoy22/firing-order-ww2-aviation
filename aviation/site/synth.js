let api, channel, config, generation, load=0, next=false, fade=0
const view=(p,n)=>new Float32Array(api.memory.buffer,p,n)
const report=e=>postMessage({error:String(e.message||e)})
function start(index) {
  config.index=index
  api.selectPlane(index,config.rapid,config.minutes,config.tour,config.lite)
  for (const [k,v] of Object.entries(config.set)) api.control(+k,v)
  next=false;fade=0
}
function supply(m){
  if(m.gen!==generation)return
  if(next){
    Object.assign(config.set,{5:0,6:2,7:0,8:1})
    start((config.index+1)%api.count())
  }
  const t=performance.now(), n=2048,b=new Float32Array(n*2)
  for(let i=0;i<n;i+=512)b.set(view(api.render(512,config.power),1024),i*2)
  const state=Array.from(view(api.status(),31))
  if(!state.every(Number.isFinite))throw Error('数値エラー。軽量モードで再始動してください')
  next=Boolean(state[13])
  for (let i=0;i<n;i++) {
    let gain=Math.min(1,(fade+i)/1400)
    if(next)gain*=Math.min(1,(n-i)/1400)
    if(!Number.isFinite(b[2*i]+b[2*i+1]))throw Error("音声計算エラー。再始動してください")
    b[2*i]*=gain;b[2*i+1]*=gain
  }
  fade+=n
  load=load*.9+.1*(performance.now()-t)*4800/n
  channel.postMessage({gen:generation,b,state,index:config.index,load},[b.buffer])
}
onmessage=async ({data:m})=>{
 try{
  if(m.init){
   const r=await fetch('./engine.wasm')
   if(!r.ok)throw Error('engine.wasm がありません')
   const {instance}=await WebAssembly.instantiate(await r.arrayBuffer(),{wasi_snapshot_preview1:{fd_close:()=>8,fd_seek:()=>8,fd_write:()=>8}})
   api=instance.exports;api._initialize()
   postMessage({ready:api.count()})
  }else if(m.connect){
   channel=m.connect
   channel.onmessage=e=>{try{supply(e.data)}catch(err){report(err)}}
  }else if(m.config){
   generation=m.gen;config=m.config;load=0
   start(config.index)
   channel.postMessage({reset:true,gen:generation})
  }else if(config && m.key!==undefined){
   if(m.key===11)config.tour=m.val
   else if(m.key===12)config.minutes=m.val
   else if(m.key===14)config.power=Math.max(0,m.val/100)
   else if(m.key<=9)config.set[m.key]=m.val
   api.control(m.key,m.val)
  }
 }catch(e){report(e)}
}

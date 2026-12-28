class FlightOutput extends AudioWorkletProcessor {
 constructor(){
  super()
  this.queue=[];this.head=0;this.active=false;this.drop=0;this.gain=0
  this.port.onmessage=({data:d})=>{
   if(d.pipe){
    this.pipe=d.pipe;this.pipe.onmessage=({data:m})=>{
     if(m.reset){
      this.gen=m.gen;this.queue=[];this.head=0;this.active=false;this.drop=0;this.gain=0
      for(let i=0;i<7;i++)this.request()
     }else if(m.gen===this.gen)this.queue.push(m)
    }
   }else if(d.flush){
    this.active=false;this.queue=[];this.gen=-1
   }else this.record=d.record
  }
 }
 request(){this.pipe.postMessage({gen:this.gen})}
 process(inputs,outputs){
  const [l,r]=outputs[0]
  if(!this.active&&this.queue.length>=5)this.active=true
  if(!this.active)return true
  for(let i=0;i<l.length;i++){
   let m=this.queue[0]
   if(!m){this.active=false;this.drop++;this.gain=0;break}
   const j=Math.floor(this.head),f=this.head-j,b=m.b
   const c=j===2047?this.queue[1]?.b:b,k=j===2047?0:2*j+2
   this.gain=Math.min(1,this.gain+.003)
   l[i]=(b[j*2]*(1-f)+(c?c[k]:b[j*2])*f)*this.gain
   r[i]=(b[j*2+1]*(1-f)+(c?c[k+1]:b[j*2+1])*f)*this.gain
   this.head+=48000/sampleRate
   if(this.head>=2048){
    this.head-=2048;this.queue.shift();this.request()
    const msg={gen:this.gen,state:m.state,angle:m.angle,index:m.index,load:m.load,drop:this.drop}
    if(this.record){msg.pcm=b;this.port.postMessage(msg,[b.buffer])}
    else this.port.postMessage(msg)
   }
  }
  return true
 }
}
registerProcessor('flight-output',FlightOutput)

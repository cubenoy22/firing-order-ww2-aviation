'use strict'
const el=id=>document.getElementById(id),ja=lang==='ja',say=(j,e)=>ja?j:e
document.documentElement.lang=lang
el('language').href=ja?'?lang=en':'?lang=ja'
el('language').textContent=ja?'English':'日本語'
el('back').href='./?lang='+lang
el('title').textContent=say('急降下','Dive')
el('pass').textContent=say('通過2秒前','8.0 s ↗')
el('repeat').textContent=say('反復','Loop')
el('vol').textContent=say('音量','Volume')
el('note').textContent=say('再生中もボタンまたは A〜D キーで切り替えられます。10秒で観測点の横を通過。グラフは機体の高度で、音は少し遅れて届きます。T-6 専用の事前合成音です。初回は約12 MBを読み込みます。','Switch with buttons or A–D during playback. The chart shows altitude. The aircraft passes at 10 s, audio arrives slightly later. Pre-rendered for the T-6 only. Initial load about 12 MB.')
const descriptions=ja?['従来の回転制御。絞ると回転数も落ちます。','降下中のプロペラ負荷を補正し、約2,050 rpmを維持。','Bに排気を中心とした中低域の厚みを追加。','暫定採用版。Cの重みを残し、耳につく響きを抑えました。']:['Original governor. RPM falls as throttle closes.','Adjusted propeller load. Target 2,050 rpm in the dive.','B with more low-mid energy from the exhaust.','Provisional mix. Keeps the weight of C with less ringing.']
const buttons=[...document.querySelectorAll('nav button')]
let ctx,master,buffers,voices=[],choice=3,offset=0,start=0,busy=false
const position=()=>voices.length?Math.min(16,Math.max(0,ctx.currentTime-start)):offset
function select(n){
 choice=n
 buttons.forEach((b,i)=>b.setAttribute('aria-pressed',i===choice))
 voices.forEach(({g},i)=>g.gain.setTargetAtTime(+(i===n),ctx.currentTime,.008))
 el('info').textContent='ABCD'[n]+'　'+descriptions[n]
 draw()
}
function stop(){
 offset=position()
 for(const {s,g} of voices){g.gain.setTargetAtTime(0,ctx.currentTime,.004);s.stop(ctx.currentTime+.025)}
 voices=[]
}
function run(){
 if(offset>=16)offset=0
 const when=ctx.currentTime+.03
 start=when-offset
 voices=buffers.map((buffer,i)=>{
  const s=ctx.createBufferSource(),g=ctx.createGain()
  s.buffer=buffer;g.gain.value=+(i===choice);s.connect(g).connect(master);s.start(when,offset)
  return {s,g}
 })
 requestAnimationFrame(tick)
}
async function toggle(){
 if(busy)return
 if(voices.length){stop();draw();return}
 busy=true;el('error').textContent='';draw()
 try{
  if(!ctx){ctx=new AudioContext();master=ctx.createGain();master.connect(ctx.destination);volume()}
  await ctx.resume()
  if(!buffers)buffers=await Promise.all([... 'ABCD'].map(async c=>{
   const r=await fetch(c+'.wav')
   if(!r.ok)throw Error(r.status)
   return ctx.decodeAudioData(await r.arrayBuffer())
  }))
  run()
 }catch{el('error').textContent=say('再生できません。もう一度お試しください。','Playback failed. Please retry.')}
 finally{busy=false;draw()}
}
function move(t){
 const playing=voices.length
 stop();offset=t
 if(playing&&t<16)run()
 draw()
}
function volume(){
 el('pct').textContent=el('volume').value+'%'
 if(master)master.gain.value=el('volume').value/100
}
function draw(){
 const t=position(),i=Math.round(t*10)
 el('clock').textContent=t.toFixed(1)+' / 16.0 s'
 el('phase').textContent=t<9.7?say('降下','Dive'):t<11?say('通過','Pass'):say('引き起こし','Pull-up')
 el('speed').textContent=track[0][i];el('height').textContent=track[1][i];el('rpm').textContent=track[choice?3:2][i]
 el('dot').setAttribute('cx',10+t*38.75);el('dot').setAttribute('cy',110-track[1][i]*.23)
 el('seek').value=t
 el('play').textContent=busy?say('読込中…','Loading…'):voices.length?say('一時停止','Pause'):say('▶ 再生','▶ Play')
}
let frame
function tick(){
 cancelAnimationFrame(frame)
 if(!voices.length)return
 if(position()>=16){stop();if(el('loop').checked)run()}
 else frame=requestAnimationFrame(tick)
 draw()
}
el('path').setAttribute('points',track[1].map((h,i)=>[10+i*3.875,110-h*.23].join(',')).join(' '))
el('play').onclick=toggle
el('pass').onclick=()=>{move(8);if(!voices.length)toggle()}
el('seek').oninput=e=>move(+e.target.value)
el('volume').oninput=volume
buttons.forEach((b,i)=>b.onclick=()=>select(i))
document.onkeydown=e=>{if(!e.ctrlKey&&!e.altKey&&!e.metaKey&&/^[abcd]$/i.test(e.key))select('ABCD'.indexOf(e.key.toUpperCase()))}
select(3)

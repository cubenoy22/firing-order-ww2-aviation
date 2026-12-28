'use strict'
const $=id=>document.getElementById(id), num=id=>Number($(id).value)
const translated=new Map()
function text(id,s){
 if(['play','rec','phase','seal','error'].includes(id)){
  translated.set(id,s)
  s=tr(s)
 }
 $(id).textContent=s
}
const pressed=id=>$(id).getAttribute('aria-pressed')==='true',set=(id,b)=>$(id).setAttribute('aria-pressed',String(!!b))
const options=(id,pairs)=>$(id).replaceChildren(...pairs.map(([value,label])=>new Option(id==="fault"?tr(label):label,value)))
const countries=['米国','ドイツ','ソ連','英国','日本','イタリア']
const stages=[['離陸','上昇','巡航','降下','着陸','地上走行'],['スクランブル','急上昇','縦旋回','横旋回','急降下','引き起こし','進入','着陸','地上走行']]
const idByQuery=Number(new URLSearchParams(location.search).get('id'))
let index=fleet.findIndex(p=>p.id===idByQuery)
if(index<0)index=fleet.findIndex(p=>p.id===69)
let raf,ctx,node,gain,worker,generation=0,playing=false,ready=false,busy=false,recording=false,pcm=[],saved,phase=0,rpm=0,lastDraw=0,drop=0
const optionKeys={mic:0,bass:1,wind:2,vib:3,air:4,fault:5,window:7,length:12,throttle:14}
const click=(id,fn)=>$(id).onclick=fn
function fail(e){
 text('error',String(e?.message||e));text('ready','ERROR')
}
let injectionMode=2
let injecting=false
function showInjection(active=false){
 injecting=active
 const p=fleet[index]
 if(!p.wm)return
 const label=p.id===104?'純メタノール噴射':p.id===93?'MW 50 水メタノール噴射':((p.id>=69&&p.id<=73)||[85,87,90].includes(p.id))?'水噴射':'水メタノール噴射'
 const value=tr(label)+'  '+['OFF','ON',tr('自動')][injectionMode]+(active&&injectionMode?(lang==='en'?' · Active':' ・ 作動中'):'')
 if($('wm').textContent!==value)text('wm',value)
 set('wm',injectionMode!==0)
}
function choose(i,auto=false){
 index=(i+fleet.length)%fleet.length
 const p=fleet[index]
 pm=exteriorProfile95(p.id);syncProp(false)
 renderAircraft(p);
 $('window').value=p.open?2:0
 injectionMode=2;showInjection();set('seal',true);text('seal','与圧')
 $('wm').hidden=!p.wm;$('seal').hidden=!p.press;$('opts').hidden=!p.press&&!p.wm
 cabin()
 if(!auto)restart()
}
function renderAircraft(p){
 const list=fleet.map((q,j)=>[j,q]).filter(([,q])=>q.country===p.country)
 options('plane',list.map(([j,q])=>[j,lang==='en'?q.en:q.name]))
 $('plane').value=index
 Array.from($('countries').children).forEach((b,j)=>b.setAttribute('aria-pressed',j===p.country))
 text('fleetCount',lang==='en'?tr(countries[p.country])+' · '+list.length+' / '+fleet.length+' total':countries[p.country]+'　'+list.length+' 機  /  全'+fleet.length+'設定')
 text('model','#'+String(p.id).padStart(2,'0')+'  '+p.en.toUpperCase())
 text('title',lang==='en'?p.en:p.name)
 text('spec',lang==='en'?(p.id===105?'Ha-201 · 2 × Ha-40 V12 · 3+3 blades':engineName(p)+' · '+p.num+' × '+p.cyl+' cyl · '+([63,89,94,111,138].includes(p.id)?'3+3':p.prop)+' blades'):p.id===105?'ハ201　ハ40（12気筒）× 2基　3＋3翅':p.motor+'　'+p.cyl+'気筒 × '+p.num+'基　'+([63,89,94,111,138].includes(p.id)?'3＋3':p.prop)+'翅')
 options('fault',[[0,'正常'],[1,'整備不良'],[2,p.num===1?'被弾':[15,105].includes(p.id)?'後部被弾':'右側被弾'],...(p.num>1?[[3,[15,105].includes(p.id)?'前部被弾':'左側被弾']]:[])])
 text('advice',lang==='en'?englishNotes(p):(p.id===140?'単列9気筒。複列14気筒のF4F-4と比較できます。排気経路は推定です。':p.id===78?'6翅の計画案です。':p.id===76?'試作時の4翅仕様です。':'')+(p.open?'開放式操縦席です。':p.press?(p.id===137?'左のマーリン77で単座与圧室に給気。右はマーリン76。':p.id===116?'DB 606搭載試作機を参考にした比較用の仮想仕様。':p.id===117?'DB 605を2基ずつ連結し、左右の4翅を駆動します。':p.id===112?'補助ジェットのない推進式6発。回転数は左翼端から順に表示します。':p.id===113?'地上試験用の36気筒を6基積んだ架空の換装例です。':p.id===109?'倒立V12と排気タービンを備えた試作機。与圧を想定。':p.id===103?'単座与圧室の給気音を再現。':'')+'窓を開けるには与圧を解除して、気圧差がなくなるまでお待ちください。':p.num===6?'計画機の推定音です。6基の回転数は左翼端から順に表示します。':({134:'X型24気筒のヴァルチャーV。タイフーンのH型24気筒と比較できます。',135:'X型24気筒を左右に搭載。改修後の回転制限を想定。ランカスターはマーリン4基です。',136:'H型24気筒と直径4.27 mの3翅。MB.5はグリフォンと二重反転プロペラです。',138:'後期の直径3.81 m、デ・ハビランド製二重反転プロペラを想定。',139:'セントーラスIXとロートル4翅。テンペストMk IIやシーフューリーと比較できます。',129:'マーリンIIとワッツ製木製固定2翅。後期の3翅と低音の間隔を比較できます。',130:'マーリンIIIとロートル3翅。スピットファイアMk Iaと同系の発動機です。',131:'マーリンXXと3翅。ランカスターと同型の発動機を単発で聴けます。',132:'セイバーIIAの3翅仕様。次の4翅仕様と機体振動を比較できます。',133:'セイバーIIAの4翅仕様。次のテンペストMk VはセイバーIIBです。',128:'スペイン製のBf 109系。マーリン500-45とロートル4翅を搭載。',125:'ユモ211 Dと直径3.4 mのVS 5。急降下サイレンなし。',126:'ユモ211 J-2を想定。B-2と同じく急降下サイレンなし。',127:'DB 601 Aa搭載説を採用。Bf 109 E-4と同系の倒立V12です。',122:'ブラモ323 R-2は単列星型9気筒。4基の回転数を左翼端から順に表示します。',123:'H-6後期のユモ211 F-2と幅広の木製3翅を想定。Me 264のユモ仕様は4発です。',124:'ユモ210 Cの小型倒立V12と2翅。ドイツ機最初の単発設定です。',114:'Fw 190 A-8と同じBMW 801 D-2を載せた仮想比較です。実機仕様はE-1を選択。',115:'爆撃機向けのBMW 801 G-2。D-2比較仕様より低いプロペラ回転数を想定。',118:'DB 605を2基ずつ連結したDB 610。左右の4翅は直径約4.52 mです。',119:'試作1号機の初期仕様。液冷倒立V12を4基搭載。BMW換装後と比較できます。',120:'試作1号機の空冷星型換装後。ユモ搭載時と同じ機体共振を想定。',121:'マーリンXXを4基搭載。左翼端から順に3翅プロペラの各発動機回転数を表示します。',110:'小排気量の空冷倒立V12を左右に搭載した練習機です。',111:'操縦席後方の24気筒から2本の軸を介して二重反転プロペラを駆動。左右の列は交互に点火します。',105:'回転数は前部・後部エンジンの順。前部が後方の固定ピッチ、後部が前方の可変ピッチプロペラを駆動します。',106:'夜間戦闘機型。栄二一型を左右に搭載し、同じ方向に回る3翅を駆動します。',107:'マーリン搭載の双胴機。左右逆回転の4翅です。アリソン搭載のE型と比較できます。',108:'アリソン搭載の双胴機。左右逆回転の4翅です。マーリン搭載のB型と比較できます。',100:'固定脚の九九式襲撃機。ハ26-IIと3翅プロペラの組み合わせです。',101:'試作1号機。ハ211-Iを2基搭載し、排気タービンと与圧室は未装備と想定しています。',102:'疾風の誉を金星に換装し、百式司偵三型の3翅プロペラを組み合わせた試作機です。',104:'高速研究機「研三」。輸入DB 601 A改の純メタノール噴射と冷却ファン音を想定。噴射OFFで比較できます。',97:'計画仕様の推定音。ハ145の気筒数、排気量や4翅プロペラの諸元は仮定を含みます。',98:'ハ112-IIの双発機。左右の回転差によるうなりを操縦席で聴き比べられます。',99:'誉二一型に直径3.5 mの3翅を組み合わせた設定です。疾風と紫電改は4翅です。',95:'CAFの復元零戦。ロシアと米国で復元された機体で、栄からP&W製エンジンに換装しています。',96:'米国テキサスで製作された隼のレプリカ。P&W製ツインワスプを搭載しています。',94:'グリフォン88と3＋3翅の二重反転プロペラ。スピットファイア Mk 24は5翅です。',93:'War ThunderのDB 605 AM・MW 50仕様を参考にした推定音です。噴射OFFで比較できます。',92:'G.55のDB 605系から大排気量のDB 603 Aに換装した試作機です。',71:'離陸時は水噴射が自動で作動します。OFFでP-51Dと比較できます。',86:'液冷倒立V16。60度と30度が交互に来る不等間隔点火を想定しています。',87:'高速試験時の水噴射仕様。機首冷却ファンとCH-5ターボを想定しています。',88:'1号機の大径4翅。2号機と同じ過給条件で比較できます。',89:'2号機の3＋3翅二重反転。エンジンの枝番には諸説があり、1号機と同じ出力設定です。',90:'水噴射とCH-5ターボを備えた高速型。P-47D-28と比較できます。',82:'金星六二型を搭載した試作機です。',74:'アツタ2基を共通軸で結合し、1組の6翅プロペラを駆動する想定です。',75:'試作機の排気タービンと冷却ファンをモデル化しています。',77:'未成の計画機です。誉四二型と4翅プロペラを想定しています。',67:'左右で逆方向に回る3翅プロペラと、各エンジンの排気タービンを再現しています。'})[p.id]||''))
 if(p.sc)text('advice',lang==='en'?p.sc.en:p.sc.ja)
}
function passDisplay(a){
 const manual=num('route')===2
 if(!a){
  text('passHint',lang==='en'?(manual?'Speed follows RPM. The pass height is independent of flight altitude.':'Left to right at flight speed. Pass height is independent of flight altitude.'):(manual?'回転数から速度を推定します。通過高は飛行高度とは別です。':'飛行速度に合わせて左から右へ通過。通過高は飛行高度とは別です。'))
 }
 const valid=a&&a[29]>0
 const x=valid?a[28]:-300
 $('passDot').style.left=(50+x/8)+'%'
 text('passDelay',valid?(lang==='en'?'Delay ':'遅延 ')+Math.round(a[29])+' ms':'—')
 text('passPosition',valid?(Math.abs(x)<5?(lang==='en'?'Overhead':'直上'):(x>0?'+':'')+Math.round(x)+' m'):'—')
}
function cabin(){
 $('rear78').hidden=fleet[index].id!==140||![11,12,13,14].includes(num('mic'))
 $('pass73').hidden=![17,18,19].includes(num('mic'))
 $('fmPanel').hidden=num('mic')!==0
 const p=fleet[index],off=num('mic')!==2
 const pos=num('mic')-11
 $('flyby').hidden=pos<6
 $('micInfo').hidden=pos<0||pos>=6
 if(pos>=6){
  text('passName',(lang==='en'?'Flyby · ':'低空通過 ・ ')+[30,60,100][pos-6]+' m')
  passDisplay()
 }else if(pos>=0){
  const m=[10,50,100,500,100,100][pos]
  text('micInfo',lang==='en'?'Following · '+(pos===4?'Above':pos===5?'Below':'Rear')+' '+m+' m · Delay ≈ '+Math.round(m/343*1000)+' ms':'機体に追従 ・ '+(pos===4?'背面側':pos===5?'腹面側':'尾部側')+' '+m+' m ・ 音の遅れ 約'+Math.round(m/343*1000)+' ms')
 }
 for(const id of ['vib','wind','air'])$(id).disabled=off
 $('seal').disabled=off||num('window')!==0
 $('window').disabled=off||p.open||(p.press&&pressed('seal'))
}
function stateConfig(){
 let settings={6:injectionMode,8:+pressed('seal'),9:+pressed('hold')}
 for(const [id,k] of Object.entries(optionKeys))if(k<9)settings[k]=num(id)
 const manual=num('route')===2
 if(manual)settings[14]=num('throttle')
 return {index,prop:propState(),rapid:+(num('route')===1),minutes:num('length'),tour:+(pressed('tour')&&!manual),lite:num('quality'),set:settings,power:num('throttle')/100}
}
function send(key,val){if(node)worker.postMessage({key,val})}
function restart(){
 text('disc80','')
 if(num('mic')>=17)passDisplay()
 if(node)node.port.postMessage({record:recording})
 rpm=0;drop=0;showInjection();text('error','');set('hold',false)
 for(const id of ['rpm','power','ps','speed','alt'])text(id,0)
 text('motors',fleet[index].litres+' L / ENGINE');text('lap','LAP 01');text('phase',playing?'始動準備中':'始動待機')
 text('clock','—');$('progress').style.width='0';draw(performance.now())
 if(!node)return
 node.port.postMessage({flush:true})
 worker.postMessage({gen:++generation,config:stateConfig()})
}
function update(m){
 if(m.gen!==generation)return
 if(m.index!==index)choose(m.index,true)
 if(!$('fmPanel').hidden&&pressed('orbit')&&Number.isFinite(m.angle)){
   $('azimuth').value=Math.round(Math.abs(m.angle));text('az',$('azimuth').value+'°')
 }
 const a=m.state,p=fleet[index],manual=num('route')===2
 if(num('mic')>=17)passDisplay(a)
 if(a.length>=35){
  const estimated=a[32]?(lang==='ja'?'推定径':'Est. Ø'):'Ø'
  text('disc80',estimated+' '+a[31].toFixed(2)+' m　 /　'+(lang==='ja'?'翼端':'Tip')+' M '+a[33].toFixed(2)+'　 /　'+(lang==='ja'?'羽根通過':'BPF')+' '+a[34].toFixed(1)+' Hz')
 }
 rpm=Math.round(a[0])
 text('rpm',rpm);text('ps',Math.round(a[6]/.73549875));if(p.wm)showInjection(a[17]>.05)
 text('motors',p.num===1?p.litres+(a[24]?' L / S/C '+a[24]+' / ':' L　/　')+Math.round(a[7]*100)+'% THR':(p.num===6?a.slice(0,6):p.num===4?[a[0],a[2],a[3],a[5]]:[a[0],a[5]]).map(v=>Math.round(v)).join(' · '))
 for(const [name,k] of [['power',6],['speed',8],['alt',9]])text(name,Math.round(a[k]))
 text('phase',manual?'手動スロットル':a[10]<0?'エンジン始動':stages[num('route')][a[10]]+(pressed('hold')?'  HOLD':''))
 text('clock',manual?num('throttle')+'%':(a[11]*a[18]).toFixed(1)+' / '+Number(a[18].toFixed(1))+' s')
 $('progress').style.width=(manual?num('throttle'):a[11]*100)+'%'
 text('lap',pressed('tour')?'TOUR '+(index+1)+'/'+fleet.length:'LAP '+String(a[12]).padStart(2,'0'))
 text('cpu','DSP '+Math.round(m.load)+'%')
 if(playing)text('ready',a[19]?'RUNNING':a[0]<1?'OFF':'START')
 if(p.press){
  text('seal',(pressed('seal')?'与圧中':'減圧')+' '+a[14]+' kPa')
  $('window').disabled=num('mic')!==2||pressed('seal')||a[14]>a[15]+1
  $('seal').disabled=num('mic')!==2||num('window')!==0||a[16]>0
 }
 if(m.drop>drop){drop=m.drop;text('error','音声バッファ不足 × '+drop+'　'+(num('quality')?'ほかの処理を減らしてください。':'軽量モードをお試しください。'))}
 if(m.pcm&&recording){
  const x=new Int16Array(m.pcm.length)
  for(let i=0;i<x.length;i++)x[i]=Math.round(m.pcm[i]*32767)
  pcm.push(x)
  text('rec','■ '+Math.floor(pcm.length*2048/48000)+' s')
  if(pcm.length*2048>=600*48000)finish()
 }
}
function finish(){
 recording=false;node.port.postMessage({record:false});set('rec',false);text('rec','● 録音')
 if(!pcm.length)return
 const len=pcm.length*8192,h=new DataView(new ArrayBuffer(44))
 const tag=(i,s)=>Array.from(s).forEach((c,k)=>h.setUint8(i+k,c.charCodeAt(0)))
 tag(0,'RIFF');tag(8,'WAVEfmt ');tag(36,'data')
 for(const [i,x] of [[4,36+len],[16,16],[24,48000],[28,192000],[40,len]])h.setUint32(i,x,true)
 for(const [i,x] of [[20,1],[22,2],[32,4],[34,16]])h.setUint16(i,x,true)
 if(saved)URL.revokeObjectURL(saved)
 saved=URL.createObjectURL(new Blob([h.buffer,...pcm],{type:'audio/wav'}))
 const a=document.createElement('a');a.href=saved;a.download='Flight-'+Date.now()+'.wav';a.dataset.ja='↓ WAVを保存（'+(len/192000).toFixed(1)+' 秒）';a.textContent=tr(a.dataset.ja)
 $('save').replaceChildren(a);pcm=[]
}
async function play(){
 if(!ready||busy)return
 busy=true;$('play').disabled=true
 try{
  if(!ctx){
   const AC=window.AudioContext||window.webkitAudioContext
   try{ctx=new AC({sampleRate:48000})}catch{ctx=new AC()}
  }
  if(!playing){
   await ctx.resume()
   if(!node){
    await ctx.audioWorklet.addModule('./output.js')
    node=new AudioWorkletNode(ctx,'flight-output',{numberOfInputs:0,numberOfOutputs:1,outputChannelCount:[2]})
    node.onprocessorerror=()=>fail('再生エラー。ページを再読み込みしてください。')
    const ch=new MessageChannel()
    worker.postMessage({connect:ch.port1},[ch.port1]);node.port.postMessage({pipe:ch.port2},[ch.port2])
    node.port.onmessage=({data})=>update(data)
    gain=ctx.createGain();gain.gain.value=num('vol')/100;node.connect(gain).connect(ctx.destination)
    restart()
   }
   playing=true;text('play','Ⅱ　一時停止');text('ready','START');text('error','');raf=requestAnimationFrame(draw)
  }else{
   await ctx.suspend();playing=false;text('play','▶　再開');text('ready','PAUSED')
  }
  $('rec').disabled=!playing&&!recording; $('ignition').disabled=!playing
 }catch(e){fail(e)}
 finally{busy=false;$('play').disabled=false}
}
const dial=$('dial'),dc=dial.getContext('2d')
function draw(now){cancelAnimationFrame(raf);
 if(playing&&now-lastDraw<33){raf=requestAnimationFrame(draw);return}
 lastDraw=now
 const p=fleet[index],max=Math.ceil(p.rpm/500)*500,a0=-Math.PI*1.06,da=Math.PI*1.12,ang=a0+da*Math.min(1,rpm/max)
 dc.clearRect(0,0,750,460);dc.save();dc.translate(375,380)
 const ring=(r,l,u,c,w)=>{dc.beginPath();dc.arc(0,0,r,l,u);dc.strokeStyle=c;dc.lineWidth=w;dc.stroke()}
 ring(319,a0,a0+da,'#35494d',2);ring(302,a0,a0+da,'#28383b',17)
 ring(302,a0+da*p.rpm/max*.94,a0+da,'#874e3e',17)
 if(rpm>0)ring(302,a0,ang,'#eab470',17)
 for(let x=0;x<=max;x+=100){
  const a=a0+da*x/max,big=x%500===0,c=Math.cos(a),s=Math.sin(a)
  dc.beginPath();dc.moveTo(280*c,280*s);dc.lineTo((big?251:266)*c,(big?251:266)*s)
  dc.strokeStyle=big?'#ecf0de':'#708889';dc.lineWidth=big?4:2;dc.stroke()
  if(big){dc.font='600 25px monospace';dc.textAlign='center';dc.fillStyle='#bfd0cf';dc.fillText(x,210*c,210*s+9)}
 }
 dc.rotate(ang);dc.beginPath();dc.moveTo(238,-11);dc.lineTo(289,0);dc.lineTo(238,11);dc.closePath();dc.fillStyle='#ffc172';dc.fill()
 dc.restore()
 if(playing)raf=requestAnimationFrame(draw)
}
countries.forEach((c,j)=>{const b=document.createElement('button');b.textContent=c;b.onclick=()=>choose(fleet.findIndex(p=>p.country===j));$('countries').append(b)})
for(const id of ['bass','air','vib']){options(id,[[0,'オフ'],[1,'標準'],[2,'強']]);$(id).value=id==='vib'?1:2}
const far=document.createElement('optgroup')
far.label='地上から観測'
for(let j=0;j<8;j++)far.append(new Option((j<4?'地上 ':'旋回 ')+(j%4+1)*1500+' m',j+3))
$('mic').append(far)
const followId=['rear10','rear50','rear100','rear500','above100','below100','flyby30','flyby60','flyby100'].indexOf(new URLSearchParams(location.search).get('mic'))
if(followId>=0)$('mic').value=String(11+followId)
$('plane').onchange=()=>choose(num('plane'))
click('prev',()=>choose(index-1));click('next',()=>choose(index+1))
click('ignition',()=>send(13,1));click('play',play);click('reset',restart)
for(const [id,k] of Object.entries(optionKeys))$(id)[id==='throttle'?'oninput':'onchange']=()=>{
 if(id==='throttle')text('gas',num(id)+'%')
 if(id==='mic'||id==='window')cabin()
 send(k,num(id))
}
$('quality').onchange=()=>{text('error','');restart()}
$('route').onchange=()=>{
 const free=num('route')===2
 $('manual').hidden=!free;$('steps').hidden=free;$('tour').disabled=free;$('length').disabled=free
 if(free)set('tour',false)
 restart()
}
click('wm',()=>{injectionMode=(injectionMode+1)%3;showInjection();send(6,injectionMode)})
for(const [id,k] of Object.entries({seal:8,hold:9,tour:11}))click(id,()=>{
 set(id,!pressed(id));send(k,+pressed(id));if(id==='seal')cabin()
})
click('back',()=>send(10,-1));click('forward',()=>send(10,1))
$('vol').oninput=()=>{text('volText',num('vol')+'%');if(gain)gain.gain.setTargetAtTime(num('vol')/100,ctx.currentTime,.02)}
$('rec').disabled=true
click('rec',()=>{
 if(recording){finish();return}
 if(!playing)return
 recording=true;pcm=[];set('rec',true);node.port.postMessage({record:true});text('rec','■ 停止')
})

bindLabels()
function renderLanguage(){
 $('diveLink').href='dive.html?lang='+lang
 text('diveLink',lang==='ja'?'↘ T-6 テキサン　急降下を聴き比べる →':'↘ T-6 Texan · Compare dive sounds →')
 
 document.documentElement.lang=lang
 $('language').value=lang
 for(const refresh of bindings)refresh()
 for(const [id,s] of translated)$(id).textContent=tr(s)
 const link=$('save').querySelector('a')
 if(link)link.textContent=tr(link.dataset.ja)
}
$('language').onchange=()=>{
 lang=$('language').value
 try{localStorage.setItem(languageKey,lang)}catch{}
 const url=new URL(location.href)
 if(url.searchParams.has('lang')){
  url.searchParams.set('lang',lang)
  history.replaceState(null,'',url)
 }
 const fault=num('fault'),disabled=$('window').disabled,locked=$('seal').disabled
 renderLanguage()
 renderAircraft(fleet[index])
 $('fault').value=fault
 showInjection(injecting)
 cabin()
 $('window').disabled=disabled
 $('seal').disabled=locked
}
text('play',$('play').textContent)
text('rec',$('rec').textContent)
let pm=1,passMode=3; const modes77={}
function exteriorProfile95(id){return modes77[id]??1}
let aftMode=1
const aftButtons=Array.from($('aft78').children)
aftButtons.forEach((b,i)=>b.onclick=()=>{aftMode=i;syncProp()})
const variants=Array.from($('variants').children)
variants.forEach((b,i)=>b.onclick=()=>{passMode=i;syncProp()})
const profiles=Array.from($('profile').children)
function propState(){return {aft:aftMode,pass:passMode,modes77,mode:pm,angle:num('azimuth'),auto:pressed('orbit'),solo:pressed('propOnly')}}
function syncProp(sendNow=true){
 aftButtons.forEach((b,i)=>b.setAttribute('aria-pressed',String(i===aftMode)))
 variants.forEach((b,i)=>b.setAttribute('aria-pressed',String(i===passMode)))
 profiles.forEach((b,i)=>b.setAttribute('aria-pressed',String(i===pm)))
 text('az',$('azimuth').value+'°')
 if(sendNow&&node)worker.postMessage({prop:propState()})
}
profiles.forEach((b,i)=>b.onclick=()=>{pm=i;modes77[fleet[index].id]=i;syncProp()})
for(const id of ['orbit','propOnly'])click(id,()=>{set(id,!pressed(id));syncProp()})
$('azimuth').oninput=()=>{set('orbit',false);syncProp()}
syncProp()
$('route').value='2'
if(followId<0)$('mic').value='0'
$('route').onchange()
renderLanguage()
choose(index)
document.addEventListener('keydown',e=>{
 if(e.repeat||e.metaKey||e.ctrlKey||e.altKey||e.target.matches('select,input')||e.key===' '&&e.target.matches('button,summary'))return
 const k=e.key.toLowerCase(),id=({arrowleft:'prev',arrowright:'next',n:'next',p:'prev',v:'tour',r:'rec',x:'reset',e:'ignition',i:'wm',a:'hold',z:'back',' ':'forward'})[k]
 if(id&&!$(id).closest('[hidden]')){e.preventDefault();$(id).click()}
 if(['t','c','g'].includes(k)){
   const item=$(({t:'length',c:'mic',g:'route'})[k])
   if(!item.disabled){item.selectedIndex=(item.selectedIndex+1)%item.length;item.onchange()}
 }
})
if(!window.isSecureContext||location.protocol==='file:'||!window.AudioWorkletNode)fail('HTTPS または localhost のURLで開いてください。AudioWorklet対応ブラウザーが必要です。')
else{
 worker=new Worker('./synth.js')
 worker.onerror=fail
 worker.onmessage=({data})=>{
  if(data.error)fail(data.error)
  if(data.ready===fleet.length){ready=true;text('ready','READY');$('play').disabled=false}
 }
 worker.postMessage({init:true})
}

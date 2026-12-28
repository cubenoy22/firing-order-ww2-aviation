'use strict'
const languageKey='firing-order.language'
function initialLanguage(){
 const query=new URLSearchParams(location.search).get('lang')
 if(['en','ja'].includes(query))return query
 try{
  const saved=localStorage.getItem(languageKey)
  if(['en','ja'].includes(saved))return saved
 }catch{}
 return /^ja\b/i.test(navigator.language)?'ja':'en'
}
let lang=initialLanguage()
const english={
 'Firing Order ｜ 航空機エンジン試聴室':'Firing Order | Aircraft Engine Listening Room',
 '国':'Country','前の機体':'Previous aircraft','機体':'Aircraft','次の機体':'Next aircraft','回転計':'Tachometer',
 '米国':'USA','ドイツ':'Germany','ソ連':'USSR','英国':'UK','日本':'Japan','イタリア':'Italy',
 '出力':'Power','速度':'Speed','高度':'Altitude','始動待機':'Standby','始動準備中':'Preparing','エンジン始動':'Starting',
 '▶　エンジン始動':'▶ Start engine','再始動':'Restart','音量':'Volume','コース':'Flight path','通常飛行':'Normal flight','スクランブル':'Scramble','手動スロットル':'Manual throttle',
 '時間':'Duration','各区間 10 秒':'10 s per stage','1周 3 分':'3 min per lap','1周 10 分':'10 min per lap','1周 30 分':'30 min per lap',
 '‹ 前区間':'‹ Back','区間固定':'Hold','次区間 ›':'Next ›','TOUR　機種を順送り':'Tour aircraft','● 録音':'● Record',
 'マイク':'Microphone','操縦席':'Cockpit','機外':'Exterior','エンジン近接':'Close-up','機体に追従':'Follow aircraft',
 '演算モード':'Quality','精密 ・ PC版相当':'Full · PC','軽量 ・ モバイル':'Lite · Mobile','低音':'Bass','機体振動':'Airframe vibration','風切り音':'Wind noise',
 '自動':'Auto','オフ':'Off','標準':'Normal','強':'Strong','空気の振動':'Air pressure pulses','風防 / 側窓':'Canopy / window',
 '閉':'Closed','半開':'Half open','全開':'Open','エンジン状態':'Engine condition','E　点火 切 / 入':'E · Toggle ignition','水メタノール噴射':'Water-methanol injection',
 '与圧':'Pressurization','操作方法とモデルについて':'Controls and sound model','非公式航空機版':'Unofficial aircraft edition',
 '離陸':'Takeoff','上昇':'Climb','巡航':'Cruise','降下':'Descent','着陸':'Landing','地上走行':'Taxi','急上昇':'Rapid climb','縦旋回':'Vertical turn','横旋回':'Level turn','急降下':'Dive','引き起こし':'Pullout','進入':'Approach',
 '正常':'Normal','整備不良':'Poor maintenance','被弾':'Battle damage','後部被弾':'Rear hit','右側被弾':'Right hit','前部被弾':'Front hit','左側被弾':'Left hit',
 '低空フライバイ':'Low flyby','接近':'Approach','離脱':'Departure',
 '地上から観測':'Ground observer','Ⅱ　一時停止':'Ⅱ Pause','▶　再開':'▶ Resume','■ 停止':'■ Stop',
 '純メタノール噴射':'Methanol injection','水噴射':'Water injection','MW 50 水メタノール噴射':'MW 50 injection',
 '再生エラー。ページを再読み込みしてください。':'Playback failed. Reload the page.',
 'HTTPS または localhost のURLで開いてください。AudioWorklet対応ブラウザーが必要です。':'Open via HTTPS or localhost in a browser with AudioWorklet support.',
 '数値エラー。軽量モードで再始動してください':'Simulation error. Restart in Lite mode.',
 '音声計算エラー。再始動してください':'Audio error. Restart the engine.',
 'engine.wasm がありません':'Could not load engine.wasm.'
}
const helpEn=[
 'Start at low volume. Changing aircraft, flight path or quality restarts the engine. Hold keeps the current stage running. Use ← and → to select aircraft, X to restart, A to hold, Space and Z to move forward and back, T for duration, G for flight path, C for microphone, V for tour, R to record, E for ignition and I for injection. Automatic injection engages under high load during takeoff, climb, scramble and rapid climb on supported aircraft. Select ON for manual throttle. Power is estimated. Tour advances after landing and taxi.',
 'Full mode simulates cylinders, intake and exhaust. Lite uses firing pulses. DSP shows processing time relative to audio duration. Try Lite if playback breaks up. Airframe vibration, wind and pressure pulses are available in the cockpit.',
 'Record up to ten minutes of sound before volume adjustment. Your browser creates the WAV locally without using your microphone. Stop recording and select the save link. Locking the screen or changing tabs may interrupt playback.',
 'Sounds and readings are estimates. The sounds of prototypes and unbuilt designs such as Project Z, Fugaku and Jinpu are interpretations.'
]
const notesEn={
 137:'The left Merlin 77 supplies cabin air. The right engine is a Merlin 76.',
 116:'A hypothetical comparison based on the DB 606 prototype.',117:'Two DB 605 engines drive each four-blade propeller.',
 112:'Six pushers without auxiliary jets. RPM runs from left to right.',113:'A fictional installation of six experimental 36-cylinder engines.',
 109:'Inverted V12 prototype with turbocharging and assumed pressurization.',103:'Includes airflow for a pressurized single-seat cabin.',
 134:'Compare the Vulture V X-24 with the Typhoon H-24.',135:'Twin X-24 engines with a reduced RPM limit. Compare the four Merlin engines on the Lancaster.',
 136:'H-24 with a 4.27 m three-blade propeller. Compare the Griffon on the MB.5.',138:'Late 3.81 m de Havilland contra-rotating propellers.',
 140:'Nine-cylinder Cyclone. Compare the 14-cylinder F4F-4. Exhaust routing is estimated.',
 139:'Centaurus IX with a four-blade Rotol. Compare the Tempest II and Sea Fury.',
 129:'Merlin II with a wooden Watts fixed-pitch propeller. Listen to the slower beat of two blades.',
 130:'Merlin III with a three-blade Rotol. Compare the Spitfire Mk Ia.',131:'A single Merlin XX with three blades. The Lancaster uses four of these engines.',
 132:'Three-blade Sabre IIA. Compare airframe vibration with the next four-blade version.',133:'Four-blade Sabre IIA. The Tempest V uses a Sabre IIB.',
 128:'Spanish Bf 109 derivative with a Merlin 500-45 and four-blade Rotol.',
 125:'Jumo 211 D with a 3.4 m VS 5. No dive siren.',126:'Jumo 211 J-2 configuration without a dive siren.',127:'Assumes a DB 601 Aa, related to the inverted V12 on the Bf 109 E-4.',
 122:'Single-row nine-cylinder Bramo 323 R-2 engines. RPM is shown from left to right.',123:'Late Jumo 211 F-2 with broad wooden blades. Compare the four-engine Me 264.',
 124:'Compact inverted Jumo 210 C V12 with two blades.',114:'Hypothetical BMW 801 D-2 comparison. Select the E-1 for the historical installation.',115:'BMW 801 G-2 bomber engine with lower propeller RPM than the D-2 model.',
 118:'Each DB 610 combines two DB 605 engines to turn a 4.52 m four-blade propeller.',119:'First prototype with four liquid-cooled inverted V12s before the BMW conversion.',120:'BMW radial conversion with the same assumed structural resonances as the Jumo version.',
 121:'Four Merlin XX engines with three-blade propellers. RPM is shown from left to right.',
 110:'Trainer with two small air-cooled inverted V12s.',111:'A 24-cylinder engine behind the cockpit drives contra-rotating propellers through two shafts. Banks fire alternately.',
 105:'RPM is shown front then rear. The front engine drives the aft fixed-pitch propeller. The rear engine drives the forward variable-pitch propeller.',
 106:'Two Sakae 21 engines turn three-blade propellers in the same direction.',107:'Twin-boom Merlin variant with opposite-handed four-blade propellers. Compare the Allison E model.',108:'Twin-boom Allison variant with opposite-handed four-blade propellers. Compare the Merlin B model.',
 100:'Fixed-gear attack aircraft with a Ha-26-II and three blades.',101:'First prototype with two Ha-211-I engines. Assumes no turbochargers or pressurization.',
 102:'Prototype with a Kinsei in place of the Homare and a Ki-46-III propeller.',104:'Modified DB 601 A with methanol injection and cooling fan. Try switching injection off.',
 97:'Proposed configuration. Cylinder count, displacement and four-blade propeller are estimates.',98:'Listen in the cockpit for beats from small RPM differences between the Ha-112-II engines.',
 99:'Homare 21 with a 3.5 m three-blade propeller. Compare the four blades on the Hayate and Shiden-Kai.',
 95:'CAF Zero restored in Russia and the US with a Pratt & Whitney engine in place of the Sakae.',96:'Texas-built Hayabusa replica with a Pratt & Whitney Twin Wasp.',
 94:'Griffon 88 with two contra-rotating three-blade propellers. Compare the five blades on the Spitfire Mk 24.',
 93:'Estimated DB 605 AM and MW 50 configuration inspired by War Thunder. Try switching injection off.',
 92:'Prototype with the larger DB 603 A in place of the DB 605 series.',
 71:'Automatic water injection on takeoff. Switch it off to compare with the P-51D.',
 86:'Liquid-cooled inverted V16 with assumed alternating 60° and 30° firing intervals.',
 87:'Water injection, nose fan and CH-5 turbocharger for speed trials.',88:'First prototype with four large blades. Both prototypes use the same boost setting.',
 89:'Second prototype with contra-rotating propellers. Engine variant uncertain. Uses the same power setting as the first.',
 90:'Water injection and CH-5 turbocharger. Compare the P-47D-28.',82:'Prototype with a Kinsei 62.',
 74:'Two Atsuta engines coupled to one shaft driving a six-blade propeller.',75:'Includes turbocharger and cooling fan sounds.',77:'Unbuilt design with an assumed Homare 42 and four blades.',
 67:'Opposite-handed three-blade propellers with a turbocharger for each engine.',76:'Four-blade prototype.',78:'Proposed six-blade version.'
}
function englishNotes(p){
 const note=notesEn[p.id]||''
 if(p.open)return 'Open cockpit.'
 if(p.press)return (note+' Depressurize and wait for the pressure to equalize before opening a window.').trim()
 return p.num===6?'Estimated design. Six RPM readings from left to right.':note
}
function engineName(p){
 const parts={'ハ':'Ha-','乙':'b','寿':'Kotobuki ','栄':'Sakae ','護':'Mamoru ','火星':'Kasei ','金星':'Kinsei ','アツタ':'Atsuta ','瑞星':'Zuisei','誉':'Homare ','一':'1','二':'2','三':'3','四':'4','五':'5','六':'6','型':'','改':'modified','甲':'a','ル':'Ru','（推定）':' (estimated)','（アツタ双子式）':' (twin Atsuta)'}
 return p.motor.replace(/（アツタ双子式）|（推定）|アツタ|金星|火星|瑞星|[ハ乙寿栄護誉一二三四五六型改甲ル]/g,x=>parts[x]).replace(/ +/g,' ').trim()
}
Object.assign(english,{
 'FM-2　/　後方のペラ音':'FM-2 / Rear propeller sound','追加なし':'Off','控えめ':'Subtle','強め':'Strong',
 'A　従来配分':'A · Original','B　音源分離':'B · Separate sources','C　角度連動':'C · By angle','D　後方寄り':'D · Rear emphasis','E　全方向':'E · All angles','F　通過時に強調':'F · At pass',
 'A　指向性なし':'A · Uniform','B　向き':'B · Directional','C　短い脈動':'C · Short pulses','真後ろ':'Rear','真横':'Side','自動往復':'Auto sweep','ペラ単独':'Prop only','真後ろからの角度':'Angle from rear'
})
function tr(s,language=lang){
 if(language==='ja'||typeof s!=='string')return s
 if(english[s])return english[s]
 const m=s.match(/^(低空|地上|旋回|後方|上方|下方) (\d+ m)$/)
 if(m)return ({低空:'Flyby',地上:'Ground',旋回:'Orbit',後方:'Rear',上方:'Above',下方:'Below'})[m[1]]+' '+m[2]
 return s.replace(/^(.*)  HOLD$/,(_,stage)=>(english[stage]||stage)+'  HOLD')
  .replace('与圧中','Pressurized').replace('減圧','Venting')
  .replace('音声バッファ不足 × ','Buffer underruns × ').replace('軽量モードをお試しください。','Try Lite mode.').replace('ほかの処理を減らしてください。','Reduce background activity.')
  .replace('↓ WAVを保存（','↓ Save WAV (').replace(' 秒）',' s)')
}
const bindings=[]
function bindLabels(){
 const walker=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT)
 while(walker.nextNode()){
  const n=walker.currentNode
  if(!/[ぁ-龠]/.test(n.data)||n.parentElement.closest('#language,#phase,#wm,#seal,#play,#rec'))continue
  const ja=n.data
  const help=Array.from(document.querySelectorAll('details p')).indexOf(n.parentElement)
  const en=help>=0?helpEn[help]:ja.replace('非公式航空機版','Unofficial aircraft edition').replace(ja.trim(),tr(ja.trim(),'en'))
  bindings.push(()=>{n.data=lang==='en'?en:ja})
 }
 for(const el of document.querySelectorAll('[aria-label],optgroup')){
  const key=el.tagName==='OPTGROUP'?'label':'aria-label',ja=el.getAttribute(key)
  bindings.push(()=>el.setAttribute(key,tr(ja)))
 }
 const title=document.title
 bindings.push(()=>{document.title=tr(title)})
}

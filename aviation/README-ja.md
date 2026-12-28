# Firing Order 航空機編 Web 97

Meenic/firing-orderをもとにした非公式のブラウザー試聴版です。全138設定、うち日本機52設定を収録しています。
初期設定はP-47D-28、機外、手動スロットル、音量28%です。

## Web 97
機外マイクのプロペラは「B 向き」、フライバイは「D 後方寄り」で始まります。ミキサーと機種ショートカットは公開版から外しました。国別の機種選択とT-6の急降下比較は引き続き使えます。
空冷機の流量は25%、排気は＋9 dBです。集合管では管の全長と出口の内径に応じて噴出のタイミングと立ち上がりを調整します。液冷機は流量100%、排気＋3 dB、気筒側内径130%、出口側内径90%、到達時間差は真後ろの推定値です。これらは試聴用の設定です。
配信ワーカーの5 ms先読みリミッターで最終出力を制御します。WASMの出力は処理途中の浮動小数点信号です。再生にはsite内のsynth.jsとoutput.jsを併用してください。

## 公開する

Netlify Drop (https://app.netlify.com/drop) へ Firing-Order-Web-97-Deploy.zip をドロップします。
展開した場合は index.html を含むフォルダーをドロップします。Source.zip は開発用です。
Cloudflare Pages の Direct Upload も使用できます。公開後のHTTPS URLをスマホで開いてください。
Netlifyで更新する際は同じサイトの Deploys に新しい配布物をドロップします。

ビルド済みの静的ファイルです。外部API、秘密鍵、サーバーでの音声計算、WebGPUは不要です。
配信時は .wasm を application/wasm、.js を text/javascript として返してください。
サブフォルダーでも動作します。全ファイルを同じ階層に保ってください。ライセンス表記は license.txt にあります。
公開ページにはリンクを知っている人以外もアクセスできる場合があります。
公開用ZIPには録音・個人ファイル・ビルド用ツールは含みません。

## リリース前の LIMIT 試験
ソース版では Node.js 22 以降と Python 3.10 以降を使い、再ビルドした後に python release.py を実行します。
全設定で通常とスクランブル、精密と軽量を組み合わせ、噴射は自動、機体状態は正常、操縦席で始動・離陸・上昇を各10秒間実行します。
全エンジンの点火カット開始回数を合算し、区間ごとに記録します。軽量は簡易合成のため精密と同じ点火カット機構を通りません。
1回以上のLIMIT、上昇中の回転停止、区間進行の異常、非有限値、区間全体の無音、検査漏れ、対象Wasmの不一致で配布用ZIPの作成を中止します。
単独試験は node check-climb.cjs です。climb-report.json で stage -1 は始動、0 は離陸、1 は上昇、rapid 1 はスクランブル、lite 1 は軽量を示します。
手動設定、長時間飛行、端末の再生バッファ不足はこの試験の対象外です。

[回転翼の騒音とフライバイの研究メモ](ROTOR-NOISE.md)

## Web 24 通過後のプロペラ音

低空30 / 60 / 100 mで機体が遠ざかるとき、プロペラの回転と羽根通過に同期して、主に中高音の強さが変化します。F6F-5やFM-2を選び、機体の印が中央を過ぎてからの数秒を聴いてください。接近中の音と後方10 mなどの追従マイクは従来どおりです。

機首にプロペラを1つ持つ単発機が対象です。複数エンジン、二重反転、推進式は対象外です。変化の深さは試聴用の推定値です。Web 23 の配布物を別の場所に展開し、node check-aft.cjs 旧版のengine.wasmへのパス で差分を検証できます。

## Web 23 FM-2 ワイルドキャット

ID 140。R-1820-56、単列9気筒、3翅。1944年の試験の離陸設定の一つである2,700 rpmを使用。水噴射なし。減速比2/3、直径3.30 m、排気の4系統と配管長は試聴用の推定。F4F-4は従来どおりです。

- https://www.militaryaviationmuseum.org/aircraft/general-motors-fm-2-wildcat/
- https://www.wwiiaircraftperformance.com/org/f4f/fm-2.html

## Web 22 コルセアの接近音

F4U-1 のフライバイ 30 / 60 / 100 m で、機体が近づくときだけ中音域を補正します。合成されたエンジン音から回転数の4.5倍と9倍の成分を追跡し、周波数をそれぞれ5/6倍に移して重ねます。実録音を参考にした試聴用の近似です。RPM、減速比、ドップラー計算は従来どおりです。機体の通過後は補正を切ります。

## Web 21 始動音の聴き比べ

九七式戦 乙型・零戦 五二型・スピットファイア F Mk IX・B-36B の4設定で、機外マイクを選んでから再生してみてください。九七戦は圧縮に合わせた強弱、零戦は細かい歯車音、スピットファイアは高めのうなり、B-36Bは低い音の重なりを聴き比べられます。始動直後の排気音にも気筒数とクランク角に合わせて強弱をつけました。

音色は試聴用の推定です。実機のスターターの方式や歯数を特定したものではありません。始動トルク、点火判定、停止時の計算は従来どおりです。

開発時は aviation で `node check-start.cjs` を実行します。引数に Web 20 の engine.wasm のパスを渡すと、初回始動・停止・再始動を通して回転数や出力などを比較し、対象4機と比較用3機で音の変更範囲も確認できます。

## Web 20 停止中の処理負荷

点火を切り、全発の回転とエンジン音のフェードが止まると、Web版は燃焼や排気の計算を休止します。冷却、飛行シーン、地上マイクまでの伝搬、残響は続きます。フィルターや遅延回路で極小の値が残り続けるのを防ぎます。再始動は従来どおり点火ボタンまたは E キーで行えます。休止中は乱数やクランクの進み方が変わるため、再始動の音には旧版と差が出ます。

開発用の確認は aviation で `node check-stop.cjs` を実行します。九七戦と B-36B の精密・軽量で、手動40%、機外マイク、運転10秒・点火オフ23秒・再始動10秒を試します。各区間の最後の約3秒から synth.js の DSP 表示値の中央値を出します。これは音声の長さに対する計算時間の割合で、端末全体のCPU使用率とは異なります。時間は環境に左右されるので、表示値の比較は同じ端末でほかの処理が少ないときに行ってください。

## Web 19 低空フライバイ

マイクで「低空 30 m」「低空 60 m」「低空 100 m」を選択します。機体が左から近づき、中央を通過して右に遠ざかります。遠いときに音量を上げすぎないようにしてください。試聴例は[零戦五二型 30 m](https://meek-heliotrope-78b9b6.netlify.app/?id=16&mic=flyby30&lang=ja)、[P-51D 60 m](https://meek-heliotrope-78b9b6.netlify.app/?id=1&mic=flyby60&lang=ja)、[T-6 100 m](https://meek-heliotrope-78b9b6.netlify.app/?id=2&mic=flyby100&lang=ja)です。

- マーカーと符号付きの水平距離は、いま届いた直達音を出したときの位置です。負の値は接近側、正の値は離脱側です。始動時は左300 mから音が届くまで約1秒かかります。
- 経路の速度を積算し、800 mごとに通過を繰り返します。始動中は静止し、低速では通過間隔が長くなります。スクランブルの急降下や区間固定で高速通過を試せます。手動スロットルでは回転数から速度を推定します。
- 通過高はマイクからの垂直距離で、飛行高度計や過給機の計算から独立しています。音速343 m/s、マイクの地上高1.5 mを仮定。直達音と地面反射音がそれぞれ出た位置を求め、伝搬時間の変化でドップラー効果を表現します。
- 低空通過時はプロペラ音を回転面付近で、排気音を後方で強くしています。指向性、地面反射、距離による音量変化は試聴用の近似です。実測音圧や各機の排気管の向きは再現していません。
- node check-mics.cjs で従来の追従マイクと地上・旋回の切替に加え、低空3高度の遅延、左右移動、距離減衰を検証します。

## Web 18 遠心式過給機

Yak-3 とスピットファイア F Mk IX の2機で、回転計の近くに過給機の変速段（S/C 1・2）を表示します。通常飛行・各10秒のYak-3は上昇開始から約7.4秒後に二速へ切り替わります。エンジン近接で吸気音の高さと、回転が一瞬落ちて戻る様子を聴き比べてください。

| 機体 | 構成 | 増速比 | 二速へ | 一速へ |
|---|---|---|---|---|
| Yak-3（VK-105PF2） | 一段二速 | 7.85 / 10 | 2,000 m | 1,800 m |
| スピットファイア F Mk IX（Merlin 61） | 二段二速 | 6.39 / 8.03 | 約6,401 m | 約5,791 m |

- [Yak-3操縦資料の仏訳](https://www.thyzoon.fr/Avion/Yak3/PDF/Manuel_Yak-3.pdf#page=42)にある上昇時の操作を自動化しました。降下側は頻繁な切替を防ぐための仮設定です。増速比は[同系M-105の資料](https://ru.djvu.online/file/USXc5rMyc5KPq)からの推定です。
- Merlin 61は[増速比の資料](https://airpages.ru/eng/mt/merlin02.shtml)と[操縦資料](https://www.aviatorsdatabase.com/wp-content/uploads/2013/07/Spitfire-MK-IXXI-and-XVI-Manual.pdf#page=10)の約21,000 ft / 19,000 ftを使用。現在の通常・スクランブル経路はこの高度に届かず、一速のままです。
- 入口気圧を高度で補正し、段ごとの圧力上昇をインペラー回転数の二乗に応じて計算します。過給上限は既存設定を維持。精密モードは駆動負荷も計算し、軽量モードは変速時の回転変化を近似します。排気背圧や気温を含むエンジン全体の高度補正は未実装です。
- 広帯域の吸気音に弱い羽根通過音を重ねます。音響用の羽根数12、切替時間0.36秒、圧力と負荷の係数は試聴用の推定値です。手動スロットルで経路が無効な場合は高度0 mとして計算します。

単独の変速試験は node check-shift.cjs で実行します。精密・軽量で始動から通常降下まで進め、Yak-3の変速順と回転低下、精密時の吸気圧回復、Merlin 61の一速維持を確認します。

## Web 17 T-6 テキサンのプロペラ音

T-6のみ、プロペラの回転周速と飛行区間の速度を合成し、高度から推定した音速で割って翼端マッハ数を求めます。マッハ0.78を超えると、羽根の通過周期を保ったまま高調波を徐々に強めます。手動で飛行経路が無効な場合は海面静止として計算します。

直結2枚、直径は[FAA A-2-575](https://data.ntsb.gov/Docket/Document/docBLOB?FileExtension=.PDF&FileName=AT-6+Aircraft+Information-Master.PDF&ID=40452197#page=3)の最大径9フィート1インチ（2.7686 m）を採用しました。区間速度を軸方向の対気速度とみなし、誘導流や迎角の影響は省略しています。[NASAの飛行試験](https://ntrs.nasa.gov/citations/19890016304)で報告された高調波の傾向を参考にした合成音で、変化の開始点や強さは試作用に設定しています。エンジンの出力と過給圧の計算は従来どおりです。

## Web 16 日本語・英語
ヘッダーで言語を選択。選択はブラウザーに保存されます。?lang=en または ?lang=ja を付けると指定した言語で開きます。指定がなければ保存した言語、ブラウザー言語の順に使用します。

## Web 15 英国機6機
- ?id=134 Hawker Tornado　ヴァルチャーV、X型24気筒、3翅。3,000 rpmを上限に設定。
- ?id=135 Avro Manchester Mk I　ヴァルチャー双発。回転制限を2,850 rpmに引き下げた改修機を想定。
- ?id=136 Martin-Baker MB.3　セイバーIIと直径4.27 mの3翅。燃焼特性はIIAをベースにした推定。
- ?id=137 Westland Welkin Mk I　左マーリン77、右76。左右共通の燃焼モデルで、単座与圧室の給気音を左発の回転数に連動。気圧は共通の簡易モデルを使用。スクランブルの縦旋回中に操縦席で減圧すると気圧差が分かります。
- ?id=138 Martin-Baker MB.5　グリフォン83と後期の直径3.81 mの二重反転3＋3翅。グリフォン88の過給・減速設定を流用。
- ?id=139 Blackburn Firebrand TF.V　セントーラスIX、ロートル4翅、2,700 rpm。過給圧は離陸時の+8.5 psiを基準に設定。
精密モードのヴァルチャーはII・IVの点火順をVにも仮定し、30度ごとに点火。排気管の集合方法、共振、負荷、減速比や寸法の一部は推定。機体固有の故障率は反映していません。

参考資料
- https://enginehistory.org/Piston/Rolls-Royce/R-RVulture/R-RVulture.shtml
- https://oldmachinepress.com/2021/01/05/rolls-royce-vulture-x-24-aircraft-engine/
- https://www.britishaircraft.co.uk/aircraft/hawker/tornado/81/
- https://npht.org/napier-and-martin-baker/
- https://cyberaerobreton.fr/document/mb_3.pdf#page=4
- https://www.cyberaerobreton.fr/document/mb_5.pdf#page=3
- https://www.worldwarphotos.info/gallery/uk/raf/welkin/
- https://www.airwar.ru/other/manuals/%5Baviation%5D%20-%20%5Bmanuals%5D%20-%20Firebrand%20T.F.V.%20Pilot%60s%20Notes.pdf#page=36

## Web 14 ホーカー機の聞き比べ

英国欄に5仕様を追加。後方100 mは各URLの末尾に &mic=rear100 を付けます。操縦席では機体振動を切り替えて比較できます。
- ?id=129 Hurricane Mk I 初期　マーリンIIとワッツ製木製固定2翅。回転数の二乗に比例する負荷とし、定速調速の補正は使いません。
- ?id=130 Hurricane Mk I 後期　マーリンIIIとロートル3翅。スピットファイアMk Iaと同系の燃焼モデル。
- ?id=131 Hurricane Mk IIC　マーリンXXと3翅。ランカスターの単発分に近い過給設定を使用。
- ?id=132 / ?id=133 Typhoon Mk IB　セイバーIIAの3翅・4翅比較。両方とも3,750 rpm、過給圧+0.48 barを基準にして、プロペラ慣性と機体の共振を変更。次の ?id=6 はテンペストMk V。
音色、機体の共振、負荷、プロペラ径は推定を含みます。固定ピッチの対気速度依存や個別の翼の弾性変形は計算していません。

参考資料
- https://caspir.warplane.com/documents/aircraft/200000894-002.pdf#page=90
- https://www.si.edu/object/hawker-hurricane-mk-iic%3Anasm_A19700066000
- https://www.rafmuseum.org.uk/documents/collections/74-A-27-Typhoon-MN235.pdf
- https://cyberaerobreton.fr/moteur/document/ns.pdf

## Web 13 機体に追従するマイク
「マイク」の「機体に追従」から選択。Cキーでマイクを順送りできます。
- 後方 10 / 50 / 100 / 500 m　機体の尾部側。距離に合わせて音量・高域・左右の広がりを抑えます。
- 上方 100 m　背面側。機体による遮音を強め、機械音の比率を上げます。
- 下方 100 m　腹面側。上方より排気・プロペラの高域が通るように設定。
相対位置は機体基準で固定し、地上や旋回マイクと異なり通過時のドップラー効果はありません。
音速343 m/s、遅延約29 / 146 / 292 / 1458 ms。風や対気速度による伝播時間の変化は省略。
距離による音量差は試聴向けに圧縮。音の方向・遮音は全機共通の推定で、実測音圧や各翼の形状に基づく計算ではありません。
例　?id=118&mic=rear100　mic は rear10 / rear50 / rear100 / rear500 / above100 / below100 を指定できます。
追加試験　node check-mics.cjs　距離別の遅延と減衰、上下の音色差、マイク切替時の連続再生を検査。

## Web 13 ドイツ欄の追加機体
- ?id=128 ドイツ欄・スペイン製 HA-1112-M1L ブチョン　マーリン500-45と4翅。回転数、減速比、排気管は推定。https://planesoffame.org/aircraft/plane-HA-1112-M1L
- ?id=125 Ju 87 B-2　Jumo 211 D、2,300 rpm、VS 5。https://stephentaylorhistorian.com/wp-content/uploads/2020/04/ju-87b2.pdf#page=135
- ?id=126 Ju 87 D-1　Jumo 211 J-2、2,600 rpm。減速比は36/66と仮定。両型とも急降下サイレンなし。https://www.museomotori.unipa.it/scheda.php?id=236
- ?id=127 He 100 D-1　DB 601 Aa説を採用。https://airpages.ru/eng/lw/he100.shtml

## Web 12 ドイツ機とランカスター
- ?id=124 He 112 B-0　ユモ210 Cと2翅を想定。
- ?id=122 Fw 200 C-3　ブラモ323 R-2 4基、VDM 3翅。回転上限は2,500 rpm。
- ?id=123 He 111 H-6　ユモ211 F-2 2基、後期の幅広3翅仕様を想定。
- https://wiki.warthunder.com/unit/he_112b_0
- https://stephentaylorhistorian.com/wp-content/uploads/2020/04/fw200-c3-bedienvorschrift.pdf#page=46
- https://sites.google.com/site/he111handbook/engine
- ?id=114 Ju 188 BMW 801 D-2 は比較用の仮想換装。?id=115 E-1 は BMW 801 G-2。冷却ファンを再現し、減速比はそれぞれ0.54と0.442を想定。
- ?id=116 Ju 288 C DB 606 はDB 606搭載試作機を参考にした比較仕様。?id=117 はWar ThunderのJu 288 Cと同じDB 610を搭載。両方とも与圧室を想定。
- ?id=118 He 177 A-5　DB 610を左右に1基ずつ、約4.52 mの4翅を駆動。Ju 288との比較用。
- DB 606はDB 601を、DB 610はDB 605を2基連結。片翼24気筒、点火位相は30度差と仮定。左右の歯車比はDB 606の33/80と31/75を両形式に適用し、歯のかみ合い音を合成。回転数・被弾は連結単位。切り離しは扱わない。
- ?id=119 Me 264 V1はJumo 211 J-1、?id=120 はBMW 801 G搭載時。機体の共振条件を揃えて比較。
- ?id=121 ランカスター B Mk I　マーリンXX 4基、約3.96 mの3翅。
過給圧、吸排気、機体音、プロペラ設定、位相には推定値を含みます。録音との照合は行っていません。
- https://www.cyberaerobreton.fr/document/ju188.pdf#page=4
- https://oldmachinepress.com/2021/07/20/daimler-benz-db-606-db-610-and-db-613-doppelmotoren/
- https://wiki.warthunder.com/unit/ju-288c
- https://www.rafmuseum.org.uk/research/collections/engine-daimler-benz-db610/
- https://cyberaerobreton.fr/document/pdf-anglais/me264.pdf#page=5
- https://www.lancaster-archive.com/lanc_eng_props.htm

## Web 11 米国のエンジン
- ?id=109 XP-49　コンチネンタル XI-1430-13/15 と排気タービン、与圧を想定。比較は ?id=67 P-38L。
- ?id=110 AT-21　空冷倒立V12 レンジャー V-770 双発。3翅、減速比0.5と仮定。
- ?id=111 P-75A　V-3420-23 の二軸を固定の位相差で合成。30度ごとの交互点火、直径約3.99 mの3＋3翅。比較は ?id=105 キ64。
- ?id=112 B-36B　R-4360-41を6基、推進式3翅、直径5.79 m、減速比0.375、補助ジェットなし。与圧対応。機体振動・過給の応答、排気音は推定。
- ?id=113 B-36 XR-7755　未飛行のエンジンを6基積む仮想比較。単回転のXR-7755-1と離昇用減速比0.246を全区間に使用。実機と同じプロペラ寸法を仮定。出力値や飛行性能は実測値ではありません。
- https://oldmachinepress.com/2020/04/20/continental-xi-1430-aircraft-engine/
- https://www.historyofwar.org/articles/weapons_lockheed_XP-49.html
- https://www.nationalmuseum.af.mil/Visit/Museum-Exhibits/Fact-Sheets/Display/Article/195795/AFmuseum/ranger-v-770-inverted/
- https://oldmachinepress.com/2017/04/20/allison-v-3420-24-cylinder-aircraft-engine/
- https://www.enginehistory.org/members/Convention/2012/Presentations/Fey/Contra-Rotating02.pdf#page=9
- https://www.generalstaff.org/CDA/Air/B-36/B-36B_Peacemaker_SAC_20-OCT-1950.pdf#page=3
- https://www.thisdayinaviation.com/tag/pratt-whitney-r-4360-41/
- https://oldmachinepress.com/2018/05/20/lycoming-xr-7755-35-cylinder-aircraft-engine/

## Web 10 の双発機
- ?id=105 キ64　ハ201（ハ40×2）。前部発動機で後方の固定ピッチ、後部発動機で前方の可変ピッチを駆動。各軸の回転から3翅ずつの通過音と両者の干渉を計算。前部・後部被弾の順は発動機の位置に対応。ピッチは負荷曲線で近似。
- ?id=106 月光一一型　栄二一型×2、左右同方向の3翅。零戦五二型は ?id=16。
- ?id=107 P-82B　パッカード製マーリン。?id=108 P-82E　アリソン V-1710-143/145。両機とも左右逆回転の4翅、同一の機体共振を想定。
排気長・減速比・プロペラ負荷・過給設定と干渉音の大きさは推定。実機録音との照合は行っていません。
- https://oldmachinepress.com/2016/10/20/kawasaki-ki-64-experimental-fighter/
- https://www.combinedfleet.com/ijna/j1n.htm
- https://www.nationalmuseum.af.mil/Visit/Museum-Exhibits/Fact-Sheets/Display/Article/196411/north-american-f-82b-twin-mustang/
- https://www.joebaugher.com/usaf_fighters/p82_6.html

## Web 09 の追加機
- ?id=100 キ51 九九式襲撃機。ハ26-II、3翅。集合排気管を想定。
- ?id=101 キ74 試作1号機。ハ211-I双発、4翅。与圧なし、機械式過給の初期仕様を採用。
- ?id=102 キ116。?id=17 疾風と比較。?id=98 百式司偵三型の金星と3翅を単発で使い、排気と機体共振を変更。
- ?id=103 キ108。ハ112-IIル双発。単座与圧室用の遮音と給気音。室圧は共通の75.3 kPa下限モデルで、減圧と窓の操作は音響比較用。
- ?id=104 キ78 研三。DB 601 A改、純メタノール噴射は自動・OFF・ON。通常の噴射制御による近似。冷却ファンは主機回転数に連動する合成音。
プロペラ寸法、過給、排気、室内の音響は推定。実機の録音や性能試験の再現ではありません。
- https://pacificwrecks.com/aircraft/ki-51/tech.html
- https://jumbomushipan4710.blog.jp/tachikawa_ki74
- https://www.gruppofalchi.com/files/Profile-Publications-Aircraft-070---Nakajima-Ki-84.pdf#page=10
- https://www.daveswarbirds.com/Nippon/aircraft/Ki-108.htm
- https://wikiwiki.jp/warthunder/Ki-108%20Kai
- https://www.i-repository.net/contents/osakacu/kiyo/111C0000001-78.pdf#page=176
- https://oldmachinepress.com/2012/11/03/kawasaki-ki-78-ken-iii/

## Web 08 の変更

### 日本の試作・偵察機
- ?id=97 鍾馗 三型甲　ハ145を18気筒・4翅とした仮想音です。機体の製作状況に異説があり、48.22 Lや回転数を含め推定です。比較用の二型は ?id=58。
- ?id=98 百式司偵 三型　ハ112-IIの左右の始動と回転変動を個別に計算します。同系統の単発機は ?id=21 五式戦です。
- ?id=99 彩雲 一一型　誉二一型と3翅です。?id=17 疾風、?id=18 紫電改は同系列の4翅です。
- https://j-aircraft.com/main/newkits/ki44desc.htm
- https://www.ne.jp/asahi/airplane/museum/cl-pln5/350hyakusitei.html
- https://www.combinedfleet.com/ijna/c6n.htm

### 復元・復刻機
日本の末尾に現代の復元・復刻機を追加しました。FAA登録情報をもとにエンジンを選び、排気経路、プロペラ径、減速比、共鳴を推定しています。実機録音からの再現ではありません。
- ?id=95 復元零戦 A6M3 N712Z は R-1830-75。比較用の ?id=57 は栄二一型搭載の三二型です。
- ?id=96 復刻隼 三型甲 N43JE は R-1830-92。比較用の ?id=59 はハ115搭載の二型です。原型機と復元機で型が異なり、エンジン以外にも差があります。
- https://registry.faa.gov/AircraftInquiry/Search/NNumberResult?nNumberTxt=N712Z
- https://commemorativeairforce.org/aircraft/36
- https://registry.faa.gov/aircraftinquiry/Search/NNumberResult?NNumberTxt=43JE


### イタリア機
- ?id=93 Re.2005 VDM はWar ThunderのDB 605 AM仕様に合わせ、MW 50を追加しました。標準型（?id=50）は従来のままです。実機の噴射装備や出力値を確定したものではありません。
- 噴射は「自動」で離陸・上昇時に作動し、巡航で停止します。機体選択後に「OFF」を選ぶと噴射を切って比較できます。
- 参考資料　https://wiki.warthunder.com/unit/re_2005_vdm
- 公式変更履歴　https://forum.warthunder.com/t/war-thunder-line-of-contact-changelog/291995/
- 関連報告　https://community.gaijin.net/issues/p/warthunder/i/ZaPpsUfxHzrr

### 回転上限の調整
精密モードで回転上限付近のプロペラ負荷を調整し、離陸時の点火カットを抑えました。
- ?id=17 四式戦 疾風 と ?id=18 紫電改 は水メタノール噴射の設定と3,000 rpmの上限を維持しています。
- ?id=24 キ83 は左右それぞれのプロペラ負荷を調整しています。上限は2,900 rpmです。このモデルでは排気タービン過給を使用し、水メタノール噴射の設定はありません。

- ?id=74 景雲 の共通軸も同様に調整しました。他の機体にも上限直前で滑らかにプロペラ負荷が増える処理を設けました。回転上限と点火カット機能は維持しています。

## Web 07 の追加機
- ?id=91 G.50 bis　A.74 RC.38、開放式操縦席
- ?id=92 G.56　DB 603 A、3翅

### イタリア機
- ?id=93 Re.2005 VDM　MM.495、VDM製3翅。標準仕様は ?id=50
- ?id=94 シーファイア FR Mk 47　Griffon 88、3＋3翅二重反転
- ?id=71 P-51H　水噴射による追加過給を抑え、回転上限付近でプロペラ負荷を増やしました。

吸排気、過給圧、プロペラの寸法と音響特性には推定値を含みます。
https://museomotori.unipa.it/scheda.php?id=24&lang=en
https://airpages.ru/eng/ot/g56.shtml
https://www.gruppofalchi.com/files/Profile-Publications-Aircraft-244---Reggiane-Re-2001.pdf#page=23
https://www.baesystems.com/heritage/page/vickers-supermarine-seafire

## リパブリック機の比較

URLの末尾に ?id= と機体番号を付けて選択できます。通常離陸10秒、機外、精密モードが比較の目安です。
- 69 P-47D-28 は従来の比較機。86・87・90とともに回転上限手前でプロペラ負荷を増やしています。
- 86 XP-47H は液冷倒立V16です。不等間隔点火を60度と30度の交互の間隔で近似しています。
- 87 XP-47J はR-2800-14WとCH-5を組み合わせた高速試験仕様で、冷却ファン音を加えています。
- 88 XP-72 1号機は4翅、89 2号機は3＋3翅の二重反転です。2号機のエンジン型式や別置き過給器の装備には不確実な点があり、比較のため同じ過給条件を使います。
- 90 P-47M-1 はR-2800-57CとCH-5の水噴射仕様です。

減速比、ファンの回転次数、吸排気管、過給応答は推定を含みます。実機録音との照合や出力の厳密な校正は行っていません。
参考資料
- https://enginehistory.org/Museums/Chrysler/chrysler.shtml
- https://oldmachinepress.com/2013/12/17/republic-xp-47j-superbolt/
- https://oldmachinepress.com/2018/03/05/republic-xp-72super-thunderbolt-ultrabolt-fighter/
- https://www.368thfightergroup.com/P-47-N-M-Prototypes.html

## 自動噴射と馬力表示

噴射対応機は機種選択時とTOURの機種切替時に自動（AUTO）になります。
通常の離陸と上昇、スクランブルと急上昇で負荷と回転数に応じて噴射します。巡航に入ると停止します。
噴射ボタンまたは I キーで 自動 → OFF → ON → 自動。ON は手動スロットルを含む全区間で高負荷時に噴射します。
飛燕一型（ハ40）は噴射なし、飛燕二型改（ハ140）は噴射ありの設定です。
Ta 152 C-3 は回転上限の手前でプロペラ負荷を増やしました。点火カットの上限は維持しています。
kW と PS は音響モデルの推定出力です。実機の公称値と異なる場合があります。多発機は全基の合計です。
「作動中」が噴射の目印です。

## 試聴

音量を下げてからエンジン始動をタップします。自動再生はしません。
URLの末尾に ?id=84 でF4F-4、?id=85 でF6F-5、?id=82 で金星零戦、?id=81 で空冷彗星、?id=79 で天山一一型、?id=83 で深山を最初に選択できます。
航空機の選択順は米・独・ソ・英・日・伊。TOURを有効にすると着陸、地上走行の後で次の機体へ進みます。
区間固定は飛行時間を止めます。一時停止は音声も止めます。音声の処理には短いバッファ遅延があります。
録音ボタンで開始し、停止後に保存リンクをタップします。48 kHz、ステレオ、16 bit WAVです。
音量つまみの手前で録音します。録音は端末内のメモリを1分約11.5MB使用し、10分で自動停止します。
次の録音やページ移動の前に保存してください。スマホでは画面を開いたまま使用してください。

## 動作環境

WebAssembly、Web Worker、AudioWorklet 対応ブラウザーが必要です。
ローカル確認時は公開用ZIPを展開し、index.html と同じ場所で次を実行します。

    python -m http.server 8080 --bind 127.0.0.1

同じPCで http://localhost:8080/ を開きます。ファイルのダブルクリックやLAN内IPのHTTPではAudioWorkletが利用できません。
軽量は各エンジンの点火パルス、排気共鳴、プロペラ音、スターターを組み合わせる簡易合成です。
精密はPC版の気筒・吸排気計算を使用し、内部は原則96 kHz、六発機は24 kHzです。
軽量も内部24 kHzです。音声出力は48 kHzを基準に再生デバイスへ変換します。
表示のDSPは合成時間を対象の音声の長さで割った目安で、端末全体のCPU使用率ではありません。
音切れがあるときは軽量に切り替えてください。実機の録音ではなく、諸元に推定を含む音響モデルです。
WindowsのEdgeでテストしています。スマホ実機、Safari、各公開先での動作は未確認です。

## ソース版の再ビルド

配布用ファイルは site/ 内です。C++部分は Zig 0.15.2 で次のように再ビルドできます。

    zig c++ -target wasm32-wasi -mexec-model=reactor -std=c++17 -O3 -s -fno-exceptions -fno-rtti "-Wl,-z,stack-size=1048576" bridge.cpp -o site/engine.wasm

engine.h はPC版から抽出してWeb向けに変更したエンジン、flight.h はフライトパス、bridge.cpp はWasm用の入出力です。
機種を追加・並べ替える場合は site/fleet.js の配列をC++の aircraftOrder と同じ順に保ってください。
synth.js が専用Workerで音声を合成し、output.js のAudioWorkletへ転送します。SharedArrayBufferは不要です。
Git連携の場合は公開ディレクトリを site、ビルドコマンドを空欄にします。配信に必要なWasmは同梱済みです。

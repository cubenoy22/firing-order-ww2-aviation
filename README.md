# Firing Order · WWII Aviation

**[日本語で試聴](https://meek-heliotrope-78b9b6.netlify.app/?lang=ja)** · **[Listen in English](https://meek-heliotrope-78b9b6.netlify.app/?lang=en)** · [日本語ガイド](aviation/README-ja.md) · [Source](aviation/)

第二次世界大戦期の航空機を中心に、レシプロエンジンの音をブラウザー上で合成します。
Web 24 は試作機・計画機・復元機などを含む138設定を収録。初期設定は零戦五二型の操縦席です。
画面上部で日本語と英語を切り替えられます。音量を控えめにして再生し、マイクを切り替えてみてください。

An unofficial aircraft adaptation of [Meenic/firing-order](https://github.com/Meenic/firing-order).
C++ and WebAssembly synthesize the engines in real time without recorded engine samples.
Switch between English and Japanese in the header. Your browser remembers the selection. Use ?lang=en or ?lang=ja to override it in a shared link. Start at low volume and select a microphone to compare the cockpit with an exterior or ground position.

Web 24 varies the sound of receding single-engine tractor aircraft with propeller rotation and blade passage. Try a 30 m flyby with the F6F-5 or FM-2. The approach and following microphones are unchanged. The effect is an acoustic approximation.

Web 23 adds the nine-cylinder FM-2 Wildcat (ID 140). Compare it with the 14-cylinder F4F-4 (ID 84). See the [rotor noise research notes](aviation/ROTOR-NOISE.md) for the listening tests.

Web 22 adjusts two engine orders on approaching F4U-1 flybys. The correction fades out at the pass.

Web 21 gives the Ki-27 Otsu, A6M5 Zero 52, Spitfire F Mk IX and B-36B distinctive starter sounds. Select the exterior microphone before pressing Play to hear the gear whine, compression pulses and first exhaust beats. These are listening estimates. The engine torque and firing model are unchanged.

Web 20 reduces DSP load after ignition is switched off and all engines have come to rest. The flight scene and microphone delays continue during shutdown.

Web 19 adds straight passes at 30, 60 and 100 m above the microphone. Try the [Zero at 30 m](https://meek-heliotrope-78b9b6.netlify.app/?id=16&mic=flyby30&lang=en). The moving dot shows the position at which the sound you hear was emitted. Speed follows the flight profile, and pass height is independent of the altitude gauge. Keep the volume low as the aircraft approaches.

Web 18 adds two-speed centrifugal superchargers to the Yak-3 and Spitfire F Mk IX. On the [Yak-3](https://meek-heliotrope-78b9b6.netlify.app/?id=36&lang=en), listen for the change to S/C 2 at 2,000 m. The Merlin 61 stays in low gear on the current routes.

Web 17 updated the T-6 Texan propeller sound. Forward speed and altitude now affect its upper harmonics. The flight profile supplies approximate airspeed, and the sound is synthesized.

## Listen side by side

| Aircraft | What to listen for |
| --- | --- |
| [零戦五二型](https://meek-heliotrope-78b9b6.netlify.app/) | Start in the cockpit and switch to a following microphone. |
| [MB.3](https://meek-heliotrope-78b9b6.netlify.app/?id=136&mic=rear100) / [MB.5](https://meek-heliotrope-78b9b6.netlify.app/?id=138&mic=rear100) | A three-blade Sabre installation and a Griffon with two counter-rotating propellers, both heard from 100 m behind. |
| [Tornado](https://meek-heliotrope-78b9b6.netlify.app/?id=134&mic=rear100) / [Manchester](https://meek-heliotrope-78b9b6.netlify.app/?id=135&mic=rear100) | One Vulture X-24 versus two. |
| [Welkin](https://meek-heliotrope-78b9b6.netlify.app/?id=137) | Try depressurizing the cockpit during the vertical turn on the scramble route. |

機体の共振、排気管、プロペラ負荷などは推定を含みます。実機録音や実測音圧の再現を保証するものではありません。
The presets are acoustic interpretations. Some dimensions, engine settings and structural resonances are estimates.

## Run locally

The prebuilt WebAssembly module is included. From the repository root run

```sh
python -m http.server 8000 --bind 127.0.0.1 --directory aviation/site
```

Open [localhost](http://127.0.0.1:8000/). For static hosting, publish only [aviation/site](aviation/site/) over HTTPS and serve .wasm files as application/wasm.

## Rebuild and test

Use Zig 0.15.2, Node.js 22 or later and Python 3.10 or later.

```sh
cd aviation
zig c++ -target wasm32-wasi -mexec-model=reactor -std=c++17 -O3 -s -fno-exceptions -fno-rtti "-Wl,-z,stack-size=1048576" bridge.cpp -o site/engine.wasm
python release.py
```

The release script checks microphone behavior and exercises startup, takeoff and climb in both routes and both quality modes. It writes Deploy.zip after the checks pass. The full test can take several minutes.

## Credits and license

Based on [Firing Order](https://github.com/Meenic/firing-order) by Meenic, distributed under the [MIT license](LICENSE).
See the [runtime notices](aviation/site/license.txt) and [aircraft notes and sources](aviation/README-ja.md).

The original [terminal simulator and build instructions](README-upstream.md) remain at the repository root. Its CMake build and upstream workflow target the terminal program. The browser edition lives in [aviation](aviation/).

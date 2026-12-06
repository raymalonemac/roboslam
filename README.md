# RoboSlam

An open-source vocoder: a single-file web app and AU / VST3 plugins for Mac and Windows (plus AUv3 for AUM).

**Play it:** https://raymalonemac.github.io/roboslam/

Work in progress. Done so far: the web app (`index.html`, built from `web/`; full screen on desktop and iPad), the vocoder engine, the built-in 8-voice carrier synth and 14 factory presets (`core/`), tests (`tests/`) and the demo voice (`tools/make_voice.py`).

```
g++ -O2 -std=c++17 -Icore tests/harness.cc core/roboslam.cc -o harness
./harness web/assets/voice.wav out/          # renders examples + prints measurements
./harness web/assets/voice.wav out/ sweep    # clarity score across settings

g++ -O2 -std=c++17 -Icore tests/synth_test.cc core/roboslam.cc core/synth.cc -o synth_test
./synth_test web/assets/voice.wav out/       # synth checks + every preset rendered
```

MIT licence.

Web app build (needs the [WASI SDK](https://github.com/WebAssembly/wasi-sdk)):

```
WASI_SDK=/path/to/wasi-sdk sh web/build_wasm.sh
python3 web/build.py        # writes index.html
```

## Plugin (Mac, Windows, iPhone / iPad)

Downloads: [macOS installer](https://github.com/raymalonemac/roboslam/releases/latest/download/RoboSlam-macOS.pkg) (AU + VST3 + app) · [Windows installer](https://github.com/raymalonemac/roboslam/releases/latest/download/RoboSlam-Windows-Setup.exe) (VST3 + app).

The plugin is an audio effect that also takes MIDI. Put it on the vocal track: that audio is the **voice**. The **carrier** is the built-in synth (play it with MIDI or the on-screen keys), the sidechain input, or both. The interface is the same as the web app.

- **Logic:** insert it as an Audio FX on the vocal track, then pick a MIDI track's output for its MIDI sidechain (the menu at the top of the plugin window).
- **Ableton Live:** put it on the vocal track; on a MIDI track set *MIDI To* → the vocal track → RoboSlam.
- **Sidechain carrier:** route any track into the plugin's sidechain and set CARRIER to SIDE or BOTH.

Build: `cmake -S plugin -B build -G Xcode && cmake --build build --config Release` (Windows: see `.github/workflows/plugin.yml` for the WebView2 package step). iPhone / iPad AUv3: `cmake -S plugin -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DROBOSLAM_TEAM_ID=<your team id>`, open the Xcode project, pick your device, Run.

The plugin uses [JUCE](https://juce.com) (AGPLv3 / JUCE licence).

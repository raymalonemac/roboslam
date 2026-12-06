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

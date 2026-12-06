# RoboSlam

An open-source vocoder: a single-file web app and AU / VST3 plugins for Mac and Windows (plus AUv3 for AUM).

Work in progress. Step 1 is done: the vocoder engine (`core/`), a measurement harness (`tests/`) and the demo voice (`tools/make_voice.py`).

```
g++ -O2 -std=c++17 -Icore tests/harness.cc core/roboslam.cc -o harness
./harness web/assets/voice.wav out/          # renders examples + prints measurements
./harness web/assets/voice.wav out/ sweep    # clarity score across settings
```

MIT licence.

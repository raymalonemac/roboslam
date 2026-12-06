#!/bin/sh
# Builds web/roboslam.wasm from core/ with the WASI SDK (https://github.com/WebAssembly/wasi-sdk).
# Usage: WASI_SDK=/path/to/wasi-sdk sh web/build_wasm.sh && python3 web/build.py
set -e
cd "$(dirname "$0")/../core"
W="${WASI_SDK:?set WASI_SDK to your wasi-sdk folder}"
EXP=""
for f in init voice ext_l ext_r out_l out_r car_l set synth_set note_on note_off all_off panic bend process meters gated notes band_centre preset_count preset preset_v preset_s; do EXP="$EXP,--export=rs_$f"; done
"$W/bin/clang++" --target=wasm32-wasip1 --sysroot="$W/share/wasi-sysroot" -O3 -fno-exceptions -fno-rtti -std=c++17 \
  -I. -DNDEBUG -mexec-model=reactor -Wl"$EXP" -Wl,--strip-all \
  roboslam_wasm.cc roboslam.cc synth.cc -o ../web/roboslam.wasm
echo "built web/roboslam.wasm"

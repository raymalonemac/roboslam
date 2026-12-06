// RoboSlam WebAssembly glue: one vocoder + synth, shared I/O buffers.
// Copyright (c) 2026 Ray Malone. MIT licence.
#include "presets.h"

using namespace roboslam;

namespace {
const int kMax = 1024;
Vocoder vocoder;
Synth synth;
float voice[kMax], ext_l[kMax], ext_r[kMax], car_l[kMax], car_r[kMax], out_l[kMax], out_r[kMax];
float preset_v[kParamCount], preset_s[kSynthParamCount];
int notes[kSynthVoices];
}  // namespace

extern "C" {
void rs_init(float rate) { vocoder.Init(rate); synth.Init(rate); }
float* rs_voice() { return voice; }
float* rs_ext_l() { return ext_l; }
float* rs_ext_r() { return ext_r; }
float* rs_out_l() { return out_l; }
float* rs_out_r() { return out_r; }
float* rs_car_l() { return car_l; }
void rs_set(int p, float v) { vocoder.Set(p, v); }
void rs_synth_set(int p, float v) { synth.Set(p, v); }
void rs_note_on(int n, float vel) { synth.NoteOn(n, vel); }
void rs_note_off(int n) { synth.NoteOff(n); }
void rs_all_off() { synth.AllNotesOff(); }
void rs_panic() { synth.Panic(); }
void rs_bend(float semis) { synth.SetPitchBend(semis); }
// mode 0: built-in synth, 1: external carrier, 2: both.
void rs_process(int n, int mode) {
  if (n > kMax) n = kMax;
  if (mode != 1) synth.Process(car_l, car_r, static_cast<size_t>(n));
  if (mode == 1) { for (int i = 0; i < n; ++i) { car_l[i] = ext_l[i]; car_r[i] = ext_r[i]; } }
  if (mode == 2) { for (int i = 0; i < n; ++i) { car_l[i] += ext_l[i]; car_r[i] += ext_r[i]; } }
  vocoder.Process(voice, car_l, car_r, out_l, out_r, static_cast<size_t>(n));
}
const Meters* rs_meters() { return &vocoder.meters(); }
int rs_gated() { return synth.GatedNotes(notes, kSynthVoices); }
int* rs_notes() { return notes; }
float rs_band_centre(int k) { return vocoder.BandCentre(k); }
int rs_preset_count() { return kPresetCount; }
// Fills the preset buffers; returns their addresses through the getters below.
void rs_preset(int i) { PresetValues(i, preset_v, preset_s); }
float* rs_preset_v() { return preset_v; }
float* rs_preset_s() { return preset_s; }
}

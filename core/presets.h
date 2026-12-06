// RoboSlam factory presets. Copyright (c) 2026 Ray Malone. MIT licence.
//
// A preset is the defaults plus a short list of changes, so adding a parameter
// later never breaks the existing presets.
#ifndef ROBOSLAM_PRESETS_H_
#define ROBOSLAM_PRESETS_H_

#include "params.h"
#include "roboslam.h"
#include "synth.h"

namespace roboslam {

struct PresetChange { bool synth; int param; float value; };

struct Preset {
  const char* name;
  const char* hint;          // one line for the display
  PresetChange changes[12];  // unused entries have param -1
};

#define V(p, x) { false, p, x }
#define S(p, x) { true, p, x }
#define END { false, -1, 0 }

constexpr Preset kPresets[] = {
  { "RoboSlam", "Bright supersaw chord, clear words",
    { END } },
  { "Talk Box", "Mono saw with glide, tight and wordy",
    { V(kBands, 32), V(kWidth, 0.9f), V(kAttack, 1.0f), V(kRelease, 18), V(kEmphasis, 0.7f), V(kOutput, 4),
      S(kWave, kSaw), S(kMono, 1), S(kGlide, 60), S(kSub, 0.2f), END } },
  { "Tin Choir", "Slow supersaw strings behind the voice",
    { V(kBands, 24), V(kRelease, 45), V(kSpread, 0.8f),
      S(kDetune, 0.5f), S(kAmpAttack, 120), S(kAmpRelease, 900), S(kStereo, 0.9f), END } },
  { "Giant", "Formant down, sub octave, huge",
    { V(kFormant, -7), V(kBands, 28), S(kWave, kSaw), S(kOctave, -1), S(kSub, 0.6f), END } },
  { "Chipmunk Choir", "Formant and octave up",
    { V(kFormant, 7), S(kOctave, 1), S(kDetune, 0.45f), S(kSub, 0.0f), END } },
  { "Whisper", "Noise carrier, breathy and pitchless",
    { V(kUnvoiced, 1.0f), V(kSibilance, 0.5f), V(kRelease, 40), V(kFlatten, 1.0f),
      S(kWave, kNoise), S(kSub, 0.0f), END } },
  { "Cathedral", "Long tails, chord hold on",
    { V(kAttack, 10), V(kRelease, 160), V(kFormant, -2), V(kSpread, 0.9f),
      S(kDetune, 0.6f), S(kAmpAttack, 90), S(kAmpRelease, 4000), S(kHold, 1), END } },
  { "Radio Bot", "Narrow band, few bands, lo-fi",
    { V(kBands, 12), V(kLowHz, 300), V(kHighHz, 3500), V(kSibilance, 0.15f), V(kSpread, 0.0f),
      S(kWave, kPulse), S(kPulseWidth, 0.3f), S(kPwmDepth, 0.0f), S(kSub, 0.0f), END } },
  { "Laser Speech", "Fast PWM, formant up",
    { V(kBands, 16), V(kFormant, 3),
      S(kWave, kPulse), S(kPwmDepth, 0.8f), S(kPwmRate, 5), S(kSub, 0.2f), END } },
  { "Bass Bot", "Mono, an octave down, glide",
    { V(kBands, 16), V(kFormant, -4), V(kSpread, 0.2f), V(kOutput, 3),
      S(kWave, kSaw), S(kMono, 1), S(kOctave, -1), S(kSub, 0.6f), S(kGlide, 80), END } },
  { "Wide Choir", "Widest supersaw and band spread",
    { V(kBands, 24), V(kSpread, 1.0f), S(kDetune, 0.7f), S(kStereo, 1.0f), END } },
  { "8-Bit", "Thin pulse, few bands, snappy",
    { V(kBands, 10), V(kAttack, 0.5f), V(kRelease, 10), V(kSpread, 0.0f),
      S(kWave, kPulse), S(kPulseWidth, 0.125f), S(kPwmDepth, 0.0f), S(kSub, 0.0f), S(kStereo, 0.0f), END } },
  { "Ghost", "Saw and noise, slow release",
    { V(kRelease, 70), V(kUnvoiced, 0.8f), S(kWave, kSaw), S(kNoiseMix, 0.35f), S(kAmpRelease, 1500), END } },
  { "Frozen Pad", "Hit Freeze on a vowel, then play chords",
    { V(kRelease, 80), S(kDetune, 0.55f), S(kAmpAttack, 200), S(kAmpRelease, 2500), END } },
};

#undef V
#undef S
#undef END

constexpr int kPresetCount = sizeof(kPresets) / sizeof(kPresets[0]);

// Fills both arrays with the preset's full values.
inline void PresetValues(int index, float* vocoder, float* synth) {
  for (int i = 0; i < kParamCount; ++i) vocoder[i] = kVocoderInfo[i].def;
  for (int i = 0; i < kSynthParamCount; ++i) synth[i] = kSynthInfo[i].def;
  if (index < 0 || index >= kPresetCount) return;
  for (const PresetChange& c : kPresets[index].changes) {
    if (c.param < 0) break;
    (c.synth ? synth : vocoder)[c.param] = c.value;
  }
}

inline void ApplyPreset(int index, Vocoder& vocoder, Synth& synth) {
  float v[kParamCount], s[kSynthParamCount];
  PresetValues(index, v, s);
  for (int i = 0; i < kParamCount; ++i) vocoder.Set(i, v[i]);
  for (int i = 0; i < kSynthParamCount; ++i) synth.Set(i, s[i]);
}

}  // namespace roboslam

#endif  // ROBOSLAM_PRESETS_H_

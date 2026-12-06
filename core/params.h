// RoboSlam parameter tables, shared by the engine, the web app and the plugin.
// Copyright (c) 2026 Ray Malone. MIT licence.
#ifndef ROBOSLAM_PARAMS_H_
#define ROBOSLAM_PARAMS_H_

namespace roboslam {

struct ParamInfo {
  const char* id;     // stable identifier (host automation, saved state, URLs)
  const char* name;   // label on the panel
  float lo, hi, def;
  const char* unit;   // "", "Hz", "ms", "dB", "st", "%"
  int steps;          // 0 = continuous, otherwise the number of positions
  float skew;         // >1 puts more of the knob travel on low values
};

// Vocoder (order matches roboslam::Param).
constexpr ParamInfo kVocoderInfo[] = {
  { "bands",     "Bands",     8,    32,    20,    "",   25, 1 },
  { "low",       "Low",       60,   400,   110,   "Hz", 0,  2 },
  { "high",      "High",      2000, 12000, 8000,  "Hz", 0,  2 },
  { "width",     "Width",     0.5f, 2,     1.2f,  "",   0,  1 },
  { "attack",    "Attack",    0.5f, 100,   2.5f,  "ms", 0,  4 },
  { "release",   "Release",   5,    1000,  30,    "ms", 0,  4 },
  { "formant",   "Formant",   -12,  12,    0,     "st", 0,  1 },
  { "emphasis",  "Emphasis",  0,    1,     0.5f,  "%",  0,  1 },
  { "gate",      "Gate",      -90,  -20,   -60,   "dB", 0,  1 },
  { "agc",       "Level",     0,    1,     1,     "",   2,  1 },
  { "sibilance", "Sibilance", 0,    1,     0.35f, "%",  0,  1 },
  { "unvoiced",  "Consonant", 0,    1,     0.6f,  "%",  0,  1 },
  { "flatten",   "Flatten",   0,    1,     0.7f,  "%",  0,  1 },
  { "freeze",    "Freeze",    0,    1,     0,     "",   2,  1 },
  { "spread",    "Spread",    0,    1,     0.5f,  "%",  0,  1 },
  { "dry",       "Dry",       0,    1,     0,     "%",  0,  1 },
  { "output",    "Output",    -24,  12,    0,     "dB", 0,  1 },
};

// Built-in carrier synth (order matches roboslam::SynthParam).
constexpr ParamInfo kSynthInfo[] = {
  { "wave",      "Wave",      0,    3,     1,     "",   4,  1 },  // saw, supersaw, pulse, noise
  { "detune",    "Detune",    0,    1,     0.35f, "%",  0,  1 },
  { "pw",        "Width",     0.05f, 0.5f, 0.5f,  "",   0,  1 },
  { "pwm",       "PWM",       0,    1,     0.3f,  "%",  0,  1 },
  { "pwmrate",   "PWM Rate",  0.05f, 10,   0.8f,  "Hz", 0,  3 },
  { "sub",       "Sub",       0,    1,     0.3f,  "%",  0,  1 },
  { "noise",     "Noise",     0,    1,     0,     "%",  0,  1 },
  { "octave",    "Octave",    -2,   2,     0,     "",   5,  1 },
  { "glide",     "Glide",     0,    2000,  0,     "ms", 0,  3 },
  { "mono",      "Mono",      0,    1,     0,     "",   2,  1 },
  { "hold",      "Hold",      0,    1,     0,     "",   2,  1 },
  { "attack",    "Attack",    1,    3000,  8,     "ms", 0,  4 },
  { "release",   "Release",   5,    6000,  250,   "ms", 0,  4 },
  { "velocity",  "Velocity",  0,    1,     0.3f,  "%",  0,  1 },
  { "stereo",    "Stereo",    0,    1,     0.6f,  "%",  0,  1 },
  { "level",     "Level",     -24,  6,     0,     "dB", 0,  1 },
};

}  // namespace roboslam

#endif  // ROBOSLAM_PARAMS_H_

// RoboSlam built-in carrier synth.
// Copyright (c) 2026 Ray Malone. MIT licence.
//
// Eight voices of band-limited (PolyBLEP) oscillators made to feed a vocoder:
// saw, a seven-saw supersaw, pulse with PWM, or noise, plus a sub octave and a
// noise layer. Poly or mono (legato, last-note priority), glide, octave,
// chord hold (latch), velocity and stereo width. No allocation after Init().
#ifndef ROBOSLAM_SYNTH_H_
#define ROBOSLAM_SYNTH_H_

#include <cstddef>
#include <cstdint>

namespace roboslam {

enum SynthParam {
  kWave = 0,     // 0 saw, 1 supersaw, 2 pulse, 3 noise
  kDetune,       // supersaw spread 0..1
  kPulseWidth,   // 0.05..0.5
  kPwmDepth,     // 0..1
  kPwmRate,      // Hz
  kSub,          // 0..1 square one octave down
  kNoiseMix,     // 0..1 noise layer
  kOctave,       // -2..+2
  kGlide,        // ms
  kMono,         // 0 / 1
  kHold,         // 0 / 1 chord hold (latch)
  kAmpAttack,    // ms
  kAmpRelease,   // ms
  kVelocity,     // 0..1 velocity sensitivity
  kStereo,       // 0..1
  kLevel,        // dB
  kSynthParamCount
};

enum Wave { kSaw = 0, kSuperSaw, kPulse, kNoise };

constexpr int kSynthVoices = 8;
constexpr int kUnison = 7;

class Synth {
 public:
  void Init(float sample_rate);
  void Set(int param, float value);
  float Get(int param) const { return p_[param]; }

  void NoteOn(int note, float velocity);   // velocity 0..1 (0 = note off)
  void NoteOff(int note);
  void AllNotesOff();                      // releases everything, clears hold
  void Panic();                            // silence now
  void SetPitchBend(float semitones) { bend_ = semitones; }

  // Adds nothing: writes the carrier into out_l / out_r.
  void Process(float* out_l, float* out_r, size_t n);

  int ActiveVoices() const;
  // Notes currently sounding (gated), for the keyboard display. Returns count.
  int GatedNotes(int* notes, int max) const;

 private:
  struct Voice {
    int note = -1;
    bool gate = false;
    int stage = 0;             // 0 idle, 1 attack, 2 sustain, 3 release
    float env = 0.0f;
    float amp = 1.0f;
    float pitch = 60.0f;       // semitones, gliding toward target
    float target = 60.0f;
    float phase[kUnison] = { 0 };
    float sub_phase = 0.0f;
    float lfo_offset = 0.0f;
    float pan = 0.0f;
    uint32_t age = 0;
  };

  void Start(Voice& v, int note, float velocity, bool legato);
  void Release(Voice& v);
  void ReleaseUnheld();
  int Allocate(int note);
  float Rand();
  void UpdateCoefs();

  float sr_ = 48000.0f;
  float p_[kSynthParamCount];
  Voice voices_[kSynthVoices];
  bool key_down_[128] = { false };
  int keys_down_ = 0;
  int stack_[16];
  int stack_size_ = 0;
  float last_pitch_ = -1.0f;
  float bend_ = 0.0f;
  uint32_t age_ = 0;
  uint32_t rng_ = 0x9e3779b9u;
  float lfo_phase_ = 0.0f;
  float att_inc_ = 0, rel_mul_ = 0, glide_coef_ = 1.0f;
  float level_ = 1.0f, level_target_ = 1.0f, level_coef_ = 0.0f;
  float unison_off_[kUnison];
  float unison_pan_[kUnison];
};

}  // namespace roboslam

#endif  // ROBOSLAM_SYNTH_H_

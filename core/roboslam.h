// RoboSlam vocoder engine.
// Copyright (c) 2026 Ray Malone. MIT licence.
//
// A channel vocoder: the voice (modulator) and the carrier each go through a
// bank of 4th-order band-pass filters; the loudness of every voice band shapes
// the matching carrier band. On top of the classic design:
//   - automatic voice levelling, pre-emphasis and a noise gate
//   - consonant (unvoiced) detection, which brings in noise and the voice's own
//     sibilance so "s", "t", "k" and "f" stay intelligible
//   - carrier flattening, so any carrier (saw, pad, drums) speaks evenly
//   - formant shift, freeze, stereo spread, dry mix and a peak limiter
// Runs at any sample rate, no latency, no allocation after Init().
#ifndef ROBOSLAM_H_
#define ROBOSLAM_H_

#include <cstddef>
#include <cstdint>

namespace roboslam {

enum Param {
  kBands = 0,      // 8..32
  kLowHz,          // lowest band centre, 60..400
  kHighHz,         // highest band centre, 2000..12000
  kWidth,          // band overlap, 0.5..2 (1 = adjacent bands cross at -3 dB)
  kAttack,         // ms, 0.5..100
  kRelease,        // ms, 5..1000
  kFormant,        // semitones, -12..+12 (shifts the carrier bands)
  kEmphasis,       // 0..1 high-frequency lift on the voice
  kGate,           // dB, -90 (off) .. -20
  kAgc,            // 0 / 1 automatic voice levelling
  kSibilance,      // 0..1 the voice's own consonants passed through
  kUnvoiced,       // 0..1 noise brought into the carrier on consonants
  kFlatten,        // 0..1 carrier flattening (whitening)
  kFreeze,         // 0 / 1 hold the current band levels
  kSpread,         // 0..1 alternate bands left / right
  kDry,            // 0..1 dry voice in the output
  kOutput,         // dB, -24..+12
  kParamCount
};

constexpr int kMaxBands = 32;

struct Biquad {
  float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
  float z1 = 0, z2 = 0;
  void SetBandPass(float fc, float q, float sr);
  void SetHighPass(float fc, float q, float sr);
  void SetLowPass(float fc, float q, float sr);
  inline float Process(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
  void Reset() { z1 = z2 = 0.0f; }
};

struct Meters {
  float voice[kMaxBands];     // 0..1 band levels of the voice (display scale)
  float carrier[kMaxBands];   // 0..1 band levels of the carrier
  float output[kMaxBands];    // 0..1 band levels after vocoding
  int bands;
  float unvoiced;             // 0..1 consonant detector
  float voice_in;             // 0..1 voice input level
  float gain_reduction;       // dB applied by the limiter (>= 0)
  float agc_gain;             // dB applied by voice levelling
};

class Vocoder {
 public:
  void Init(float sample_rate);
  void Set(int param, float value);
  float Get(int param) const { return p_[param]; }
  // voice: mono modulator. carrier_l / carrier_r: carrier (may be the same
  // pointer for mono). out_l / out_r: stereo output. Any block size.
  void Process(const float* voice, const float* carrier_l, const float* carrier_r,
               float* out_l, float* out_r, size_t n);
  const Meters& meters() const { return meters_; }
  float BandCentre(int k) const { return mod_fc_[k]; }

 private:
  void Rebuild();
  void UpdateTimes();

  float sr_ = 48000.0f;
  float p_[kParamCount];
  bool dirty_ = true;
  int bands_ = 20;

  // Filter banks (two cascaded band-passes per band = 4th order).
  Biquad mod_bp_[kMaxBands][2];
  Biquad car_bp_[kMaxBands][2];
  float mod_fc_[kMaxBands], car_fc_[kMaxBands];
  float band_gain_[kMaxBands];   // flat-sum compensation
  float pan_l_[kMaxBands], pan_r_[kMaxBands];

  // Envelopes.
  float mod_env_[kMaxBands], mod_env2_[kMaxBands];
  float car_env_[kMaxBands];
  float att_ = 0, rel_ = 0, smooth_ = 0, car_coef_ = 0;

  // Voice conditioning.
  Biquad voice_hp_;              // removes rumble below 60 Hz
  float emph_z_ = 0.0f;
  float agc_level_ = 1e-4f, agc_gain_ = 1.0f, agc_coef_ = 0, agc_gain_coef_ = 0;
  float gate_env_ = 0.0f, gate_gain_ = 1.0f, gate_coef_ = 0;

  // Consonant detection and sibilance.
  Biquad uv_hp_[2], uv_lp_[2];
  Biquad sib_hp_[2];
  float uv_hi_ = 0, uv_lo_ = 0, uv_ = 0, uv_coef_ = 0, uv_smooth_ = 0;
  float zc_rate_ = 0, zc_prev_ = 0, zc_coef_ = 0;
  uint32_t noise_ = 0x12345678u;
  Biquad noise_tilt_;

  // Output.
  float lim_env_ = 0.0f, lim_att_ = 0, lim_rel_ = 0;
  float gain_smooth_[4] = { 0, 0, 0, 0 };   // dry, sibilance, output, unvoiced (smoothed)
  float param_coef_ = 0;

  Meters meters_;
  float meter_coef_ = 0;
  float voice_meter_ = 0;
};

}  // namespace roboslam

#endif  // ROBOSLAM_H_

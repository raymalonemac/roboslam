// RoboSlam vocoder engine. Copyright (c) 2026 Ray Malone. MIT licence.
#include "roboslam.h"

#include <cmath>
#include <cstring>

namespace roboslam {

namespace {
constexpr float kPi = 3.14159265358979f;
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float Coef(float ms, float sr) { return 1.0f - std::exp(-1.0f / (0.001f * ms * sr)); }
inline float DbToLin(float db) { return std::pow(10.0f, db * 0.05f); }
inline float Smoothstep(float a, float b, float x) {
  float t = Clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
// Display scale: -60 dB .. 0 dB -> 0..1.
inline float MeterScale(float lin) {
  if (lin < 1e-6f) return 0.0f;
  return Clamp(1.0f + 20.0f * std::log10(lin) / 60.0f, 0.0f, 1.0f);
}
// Per-stage Q giving the requested -3 dB bandwidth (octaves) for two cascaded
// identical 2nd-order band-passes.
inline float CascadeQ(float bw_oct) {
  float x = std::pow(2.0f, bw_oct * 0.5f) - std::pow(2.0f, -bw_oct * 0.5f);
  return 0.6436f / (x > 1e-4f ? x : 1e-4f);
}
// Magnitude of a 2nd-order band-pass (0 dB peak) at frequency f.
inline float BandPassMag(float f, float fc, float q) {
  float x = f / fc - fc / f;
  return 1.0f / std::sqrt(1.0f + q * q * x * x);
}
const float kDefaults[kParamCount] = {
  20.0f, 110.0f, 8000.0f, 1.2f,   // bands, low, high, width (tuned on the clarity score)
  2.5f, 30.0f, 0.0f, 0.5f,        // attack, release, formant, emphasis
  -60.0f, 1.0f, 0.35f, 0.6f,      // gate, agc, sibilance, unvoiced
  0.7f, 0.0f, 0.5f, 0.0f, 0.0f    // flatten, freeze, spread, dry, output
};
}  // namespace

void Biquad::SetBandPass(float fc, float q, float sr) {
  float w = 2.0f * kPi * fc / sr, c = std::cos(w), s = std::sin(w), alpha = s / (2.0f * q);
  float a0 = 1.0f + alpha;
  b0 = alpha / a0; b1 = 0.0f; b2 = -alpha / a0; a1 = -2.0f * c / a0; a2 = (1.0f - alpha) / a0;
}
void Biquad::SetHighPass(float fc, float q, float sr) {
  float w = 2.0f * kPi * fc / sr, c = std::cos(w), s = std::sin(w), alpha = s / (2.0f * q);
  float a0 = 1.0f + alpha;
  b0 = (1.0f + c) * 0.5f / a0; b1 = -(1.0f + c) / a0; b2 = b0; a1 = -2.0f * c / a0; a2 = (1.0f - alpha) / a0;
}
void Biquad::SetLowPass(float fc, float q, float sr) {
  float w = 2.0f * kPi * fc / sr, c = std::cos(w), s = std::sin(w), alpha = s / (2.0f * q);
  float a0 = 1.0f + alpha;
  b0 = (1.0f - c) * 0.5f / a0; b1 = (1.0f - c) / a0; b2 = b0; a1 = -2.0f * c / a0; a2 = (1.0f - alpha) / a0;
}

void Vocoder::Init(float sample_rate) {
  sr_ = sample_rate;
  std::memcpy(p_, kDefaults, sizeof(p_));
  std::memset(mod_env_, 0, sizeof(mod_env_));
  std::memset(mod_env2_, 0, sizeof(mod_env2_));
  for (int k = 0; k < kMaxBands; ++k) car_env_[k] = 0.05f;
  std::memset(&meters_, 0, sizeof(meters_));
  for (int k = 0; k < kMaxBands; ++k) for (int s = 0; s < 2; ++s) { mod_bp_[k][s].Reset(); car_bp_[k][s].Reset(); }

  voice_hp_.SetHighPass(60.0f, 0.707f, sr_); voice_hp_.Reset();
  float uv_hi = std::fmin(3500.0f, 0.4f * sr_);
  for (int s = 0; s < 2; ++s) {
    uv_hp_[s].SetHighPass(uv_hi, 0.707f, sr_); uv_hp_[s].Reset();
    uv_lp_[s].SetLowPass(1200.0f, 0.707f, sr_); uv_lp_[s].Reset();
    sib_hp_[s].SetHighPass(std::fmin(5000.0f, 0.42f * sr_), 0.707f, sr_); sib_hp_[s].Reset();
  }
  noise_tilt_.SetHighPass(800.0f, 0.5f, sr_); noise_tilt_.Reset();

  emph_z_ = 0.0f;
  agc_level_ = 1e-4f; agc_gain_ = 1.0f;
  agc_coef_ = Coef(400.0f, sr_);
  agc_gain_coef_ = Coef(150.0f, sr_);
  gate_env_ = 0.0f; gate_gain_ = 1.0f; gate_coef_ = Coef(60.0f, sr_);
  uv_hi_ = uv_lo_ = uv_ = uv_smooth_ = 0.0f;
  uv_coef_ = Coef(8.0f, sr_);
  zc_rate_ = 0.0f; zc_prev_ = 0.0f; zc_coef_ = Coef(15.0f, sr_);
  car_coef_ = Coef(25.0f, sr_);
  lim_env_ = 1.0f; lim_att_ = Coef(0.5f, sr_); lim_rel_ = Coef(120.0f, sr_);
  param_coef_ = Coef(20.0f, sr_);
  meter_coef_ = Coef(60.0f, sr_);
  voice_meter_ = 0.0f;
  for (float& g : gain_smooth_) g = 0.0f;
  dirty_ = true;
  Rebuild();
  UpdateTimes();
}

void Vocoder::Set(int param, float value) {
  if (param < 0 || param >= kParamCount) return;
  static const float lo[kParamCount] = { 8, 60, 2000, 0.5f, 0.5f, 5, -12, 0, -90, 0, 0, 0, 0, 0, 0, 0, -24 };
  static const float hi[kParamCount] = { 32, 400, 12000, 2, 100, 1000, 12, 1, -20, 1, 1, 1, 1, 1, 1, 1, 12 };
  value = Clamp(value, lo[param], hi[param]);
  if (param == kBands) value = std::floor(value + 0.5f);
  if (p_[param] == value) return;
  p_[param] = value;
  if (param == kBands || param == kLowHz || param == kHighHz || param == kWidth || param == kFormant || param == kSpread)
    dirty_ = true;
  if (param == kAttack || param == kRelease) UpdateTimes();
}

void Vocoder::UpdateTimes() {
  att_ = Coef(p_[kAttack], sr_);
  rel_ = Coef(p_[kRelease], sr_);
  // Second smoothing stage removes ripple without slowing the attack much.
  smooth_ = Coef(std::fmax(1.5f, p_[kAttack] * 0.75f), sr_);
}

void Vocoder::Rebuild() {
  dirty_ = false;
  int n = static_cast<int>(p_[kBands]);
  float lo = p_[kLowHz];
  float hi = std::fmin(p_[kHighHz], 0.42f * sr_);
  if (hi < lo * 4.0f) hi = lo * 4.0f;
  if (n != bands_) {
    for (int k = bands_; k < n; ++k) { mod_env_[k] = mod_env2_[k] = 0.0f; car_env_[k] = 0.05f; }
    bands_ = n;
  }
  float ratio = std::pow(hi / lo, 1.0f / static_cast<float>(n - 1));
  float bw_oct = std::log2(ratio) * p_[kWidth];
  float q = CascadeQ(bw_oct);
  float shift = std::pow(2.0f, p_[kFormant] / 12.0f);
  for (int k = 0; k < n; ++k) {
    float fc = lo * std::pow(ratio, static_cast<float>(k));
    mod_fc_[k] = fc;
    car_fc_[k] = Clamp(fc * shift, 30.0f, 0.45f * sr_);
    for (int s = 0; s < 2; ++s) {
      mod_bp_[k][s].SetBandPass(fc, q, sr_);
      car_bp_[k][s].SetBandPass(car_fc_[k], q, sr_);
    }
  }
  // Flat-sum compensation: average the summed bank magnitude over the range.
  float acc = 0.0f;
  const int kProbe = 96;
  for (int i = 0; i < kProbe; ++i) {
    float f = car_fc_[0] * std::pow(car_fc_[n - 1] / car_fc_[0], (i + 0.5f) / kProbe);
    float sum = 0.0f;
    for (int k = 0; k < n; ++k) { float m = BandPassMag(f, car_fc_[k], q); sum += m * m; }
    acc += sum;
  }
  float norm = 1.0f / std::sqrt(acc / kProbe);
  for (int k = 0; k < n; ++k) band_gain_[k] = norm;
  // Stereo: alternate bands left and right.
  float spread = p_[kSpread];
  for (int k = 0; k < n; ++k) {
    float side = (k & 1) ? 1.0f : -1.0f;
    float theta = kPi * 0.25f * (1.0f + side * spread);
    pan_l_[k] = std::cos(theta) * 1.41421356f;
    pan_r_[k] = std::sin(theta) * 1.41421356f;
  }
}

void Vocoder::Process(const float* voice, const float* carrier_l, const float* carrier_r,
                      float* out_l, float* out_r, size_t n) {
  if (dirty_) Rebuild();
  const int nb = bands_;
  const float gate_thr = p_[kGate] <= -89.0f ? 0.0f : DbToLin(p_[kGate]);
  const bool agc_on = p_[kAgc] > 0.5f;
  const bool freeze = p_[kFreeze] > 0.5f;
  const float emph = p_[kEmphasis] * 0.94f;
  const float flatten = p_[kFlatten];
  const float target_dry = p_[kDry];
  const float target_sib = p_[kSibilance] * 1.6f;
  const float target_out = DbToLin(p_[kOutput]);
  const float target_uv = p_[kUnvoiced];
  const float kAgcTarget = 0.1f;          // -20 dBFS speech level
  const float kMakeup = 23.0f;            // overall vocoded level (output ~ as loud as the voice)
  const float kCarrierRef = 0.04f;        // band level treated as "unity" by flattening
  const float kLimit = 0.89f;             // -1 dBFS

  float flat_gain[kMaxBands];
  float car_rms = 0.0f;
  for (int k = 0; k < nb; ++k) flat_gain[k] = std::pow((car_env_[k] + 1e-5f) / kCarrierRef, -flatten);

  float mv[kMaxBands], mc[kMaxBands], mo[kMaxBands];
  for (int k = 0; k < nb; ++k) { mv[k] = mc[k] = mo[k] = 0.0f; }
  float peak_gr = 0.0f;

  for (size_t i = 0; i < n; ++i) {
    // Control rate: refresh the carrier flattening gains every 16 samples.
    if ((i & 15) == 15)
      for (int k = 0; k < nb; ++k) flat_gain[k] = std::pow((car_env_[k] + 1e-5f) / kCarrierRef, -flatten);

    gain_smooth_[0] += param_coef_ * (target_dry - gain_smooth_[0]);
    gain_smooth_[1] += param_coef_ * (target_sib - gain_smooth_[1]);
    gain_smooth_[2] += param_coef_ * (target_out - gain_smooth_[2]);
    gain_smooth_[3] += param_coef_ * (target_uv - gain_smooth_[3]);

    // ---- voice conditioning ----
    float v = voice_hp_.Process(voice ? voice[i] : 0.0f);
    float av = std::fabs(v);
    voice_meter_ += (av > voice_meter_ ? 0.3f : meter_coef_) * (av - voice_meter_);
    // gate
    gate_env_ += (av > gate_env_ ? 0.05f : gate_coef_) * (av - gate_env_);
    float gate_target = gate_thr > 0.0f ? (gate_env_ > gate_thr ? 1.0f : 0.0f) : 1.0f;
    gate_gain_ += (gate_target > gate_gain_ ? 0.01f : 0.0015f) * (gate_target - gate_gain_);
    // levelling (frozen while gated so silence does not pump the gain up)
    if (agc_on) {
      if (gate_gain_ > 0.5f) agc_level_ += agc_coef_ * (v * v - agc_level_);
      float rms = std::sqrt(agc_level_ + 1e-9f);
      float g = Clamp(kAgcTarget / rms, 0.25f, 16.0f);
      agc_gain_ += agc_gain_coef_ * (g - agc_gain_);
    } else {
      agc_gain_ += agc_gain_coef_ * (1.0f - agc_gain_);
    }
    float vl = v * agc_gain_ * gate_gain_;          // levelled voice
    float ve = vl - emph * emph_z_;                  // pre-emphasis
    emph_z_ = vl;
    ve *= 1.0f + emph * 1.2f;

    // ---- consonant detection ----
    float hi_s = uv_hp_[1].Process(uv_hp_[0].Process(vl));
    float lo_s = uv_lp_[1].Process(uv_lp_[0].Process(vl));
    uv_hi_ += uv_coef_ * (hi_s * hi_s - uv_hi_);
    uv_lo_ += uv_coef_ * (lo_s * lo_s - uv_lo_);
    float zc = (vl > 0.0f) != (zc_prev_ > 0.0f) ? 1.0f : 0.0f;
    zc_prev_ = vl;
    zc_rate_ += zc_coef_ * (zc - zc_rate_);                     // crossings per sample
    float ratio = uv_hi_ / (uv_hi_ + uv_lo_ + 1e-9f);
    float zc_hz = zc_rate_ * sr_ * 0.5f;
    float uv_raw = Smoothstep(0.35f, 0.7f, ratio) * Smoothstep(1500.0f, 3500.0f, zc_hz);
    uv_raw *= Smoothstep(1e-4f, 1e-3f, uv_hi_ + uv_lo_) * gate_gain_;
    uv_ += (uv_raw > uv_ ? 0.02f : 0.004f) * (uv_raw - uv_);
    float sib = sib_hp_[1].Process(sib_hp_[0].Process(vl)) * (0.3f + 0.7f * uv_);

    // ---- carrier (+ noise on consonants) ----
    float cl = carrier_l ? carrier_l[i] : 0.0f;
    float cr = carrier_r ? carrier_r[i] : cl;
    float c = 0.5f * (cl + cr);
    noise_ = noise_ * 1664525u + 1013904223u;
    float white = static_cast<float>(static_cast<int32_t>(noise_)) * (1.0f / 2147483648.0f);
    float nz = noise_tilt_.Process(white);
    car_rms += c * c;
    float u = uv_ * gain_smooth_[3];
    c = c * (1.0f - 0.7f * u) + nz * u * 0.35f;

    // ---- the bank ----
    float sum_l = 0.0f, sum_r = 0.0f;
    for (int k = 0; k < nb; ++k) {
      float m = mod_bp_[k][1].Process(mod_bp_[k][0].Process(ve));
      float a = std::fabs(m) * 1.5708f;            // mean |sine| -> amplitude
      if (!freeze) {
        float& e = mod_env_[k];
        e += (a > e ? att_ : rel_) * (a - e);
        mod_env2_[k] += smooth_ * (e - mod_env2_[k]);
      }
      float cb = car_bp_[k][1].Process(car_bp_[k][0].Process(c));
      float ca = std::fabs(cb) * 1.5708f;
      car_env_[k] += car_coef_ * (ca - car_env_[k]);
      float y = cb * flat_gain[k] * mod_env2_[k] * band_gain_[k] * kMakeup;
      sum_l += y * pan_l_[k];
      sum_r += y * pan_r_[k];
      if (mod_env2_[k] > mv[k]) mv[k] = mod_env2_[k];
      if (car_env_[k] > mc[k]) mc[k] = car_env_[k];
      float ay = std::fabs(y);
      if (ay > mo[k]) mo[k] = ay;
    }

    // ---- output ----
    float dry = v * agc_gain_ * gate_gain_ * gain_smooth_[0];
    float l = (sum_l + sib * gain_smooth_[1] + dry) * gain_smooth_[2];
    float r = (sum_r + sib * gain_smooth_[1] + dry) * gain_smooth_[2];
    float pk = std::fmax(std::fabs(l), std::fabs(r));
    float need = pk > kLimit ? kLimit / pk : 1.0f;
    lim_env_ += (need < lim_env_ ? lim_att_ : lim_rel_) * (need - lim_env_);
    float g = std::fmin(lim_env_, need > lim_env_ ? lim_env_ : need);
    l *= g; r *= g;
    if (g < 1.0f) { float gr = -20.0f * std::log10(g); if (gr > peak_gr) peak_gr = gr; }
    // Safety soft clip above the limiter ceiling.
    if (std::fabs(l) > 0.97f) l = std::tanh(l);
    if (std::fabs(r) > 0.97f) r = std::tanh(r);
    out_l[i] = l;
    out_r[i] = r;
  }

  // ---- meters (smoothed for display) ----
  float blk = 1.0f - std::exp(-static_cast<float>(n) / (0.001f * 70.0f * sr_));
  meters_.bands = nb;
  for (int k = 0; k < nb; ++k) {
    float tv = MeterScale(mv[k] * 4.0f), tc = MeterScale(mc[k] * 4.0f), to = MeterScale(mo[k] * 2.0f);
    meters_.voice[k] += (tv > meters_.voice[k] ? 0.6f : blk) * (tv - meters_.voice[k]);
    meters_.carrier[k] += (tc > meters_.carrier[k] ? 0.6f : blk) * (tc - meters_.carrier[k]);
    meters_.output[k] += (to > meters_.output[k] ? 0.6f : blk) * (to - meters_.output[k]);
  }
  meters_.unvoiced = uv_;
  meters_.voice_in = MeterScale(voice_meter_ * 1.4142f);
  meters_.gain_reduction = peak_gr;
  meters_.agc_gain = 20.0f * std::log10(agc_gain_ + 1e-9f);
  (void) car_rms;
}

}  // namespace roboslam

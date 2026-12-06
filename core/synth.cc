// RoboSlam built-in carrier synth. Copyright (c) 2026 Ray Malone. MIT licence.
#include "synth.h"
#include "params.h"

#include <cmath>

namespace roboslam {

namespace {
static_assert(sizeof(kSynthInfo) / sizeof(kSynthInfo[0]) == kSynthParamCount, "param table");
constexpr float kPi = 3.14159265358979f;
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// PolyBLEP residual for a unit step at phase 0.
inline float Blep(float t, float dt) {
  if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
  if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
  return 0.0f;
}
inline float Saw(float t, float dt) { return 2.0f * t - 1.0f - Blep(t, dt); }
inline float Wrap(float t) { return t - std::floor(t); }
// Supersaw detune ratios at full spread (seven saws, outer ones widest).
const float kSpreadRatio[kUnison] = { 0.0f, -0.01952f, 0.01991f, -0.06288f, 0.06217f, -0.11002f, 0.10745f };
const float kSpreadPan[kUnison] = { 0.0f, -0.35f, 0.35f, -0.7f, 0.7f, -1.0f, 1.0f };
}  // namespace

void Synth::Init(float sample_rate) {
  sr_ = sample_rate;
  for (int i = 0; i < kSynthParamCount; ++i) p_[i] = kSynthInfo[i].def;
  for (auto& v : voices_) v = Voice();
  for (bool& k : key_down_) k = false;
  keys_down_ = 0; stack_size_ = 0; last_pitch_ = -1.0f; bend_ = 0.0f; age_ = 0; lfo_phase_ = 0.0f;
  for (int i = 0; i < kSynthVoices; ++i) voices_[i].lfo_offset = 0.13f * static_cast<float>(i);
  for (int u = 0; u < kUnison; ++u) { unison_off_[u] = kSpreadRatio[u]; unison_pan_[u] = kSpreadPan[u]; }
  level_coef_ = 1.0f - std::exp(-1.0f / (0.02f * sr_));
  UpdateCoefs();
  level_ = level_target_;
}

void Synth::Set(int param, float value) {
  if (param < 0 || param >= kSynthParamCount || !(value == value)) return;
  const ParamInfo& info = kSynthInfo[param];
  value = Clamp(value, info.lo, info.hi);
  if (info.steps > 0) value = std::floor(value + 0.5f);
  if (p_[param] == value) return;
  bool was_hold = p_[kHold] > 0.5f, was_mono = p_[kMono] > 0.5f;
  p_[param] = value;
  if (param == kHold && was_hold && value < 0.5f) ReleaseUnheld();
  if (param == kMono && was_mono != (value > 0.5f)) { AllNotesOff(); }
  UpdateCoefs();
}

void Synth::UpdateCoefs() {
  att_inc_ = 1.0f / std::fmax(1.0f, 0.001f * p_[kAmpAttack] * sr_);
  rel_mul_ = std::exp(-6.9f / std::fmax(1.0f, 0.001f * p_[kAmpRelease] * sr_));
  glide_coef_ = p_[kGlide] < 0.5f ? 1.0f : 1.0f - std::exp(-1.0f / (0.001f * p_[kGlide] * sr_ / 3.0f));
  level_target_ = std::pow(10.0f, p_[kLevel] * 0.05f);
}

float Synth::Rand() {
  rng_ = rng_ * 1664525u + 1013904223u;
  return static_cast<float>(static_cast<int32_t>(rng_)) * (1.0f / 2147483648.0f);
}

void Synth::Start(Voice& v, int note, float velocity, bool legato) {
  float from = v.stage != 0 ? v.pitch : (last_pitch_ >= 0.0f ? last_pitch_ : static_cast<float>(note));
  bool fresh = v.stage == 0;
  v.note = note;
  v.gate = true;
  v.target = static_cast<float>(note);
  v.pitch = glide_coef_ >= 1.0f ? v.target : from;
  if (!legato) {
    v.stage = 1;
    v.amp = 1.0f - p_[kVelocity] * (1.0f - Clamp(velocity, 0.0f, 1.0f));
  }
  if (fresh) {
    for (float& ph : v.phase) ph = 0.5f * (Rand() + 1.0f);
    v.sub_phase = 0.0f;
  }
  v.age = ++age_;
  last_pitch_ = static_cast<float>(note);
}

void Synth::Release(Voice& v) {
  v.gate = false;
  if (v.stage != 0) v.stage = 3;
}

int Synth::Allocate(int note) {
  for (int i = 0; i < kSynthVoices; ++i) if (voices_[i].stage != 0 && voices_[i].note == note) return i;
  for (int i = 0; i < kSynthVoices; ++i) if (voices_[i].stage == 0) return i;
  int best = -1; float quietest = 2.0f;
  for (int i = 0; i < kSynthVoices; ++i)
    if (!voices_[i].gate && voices_[i].env < quietest) { quietest = voices_[i].env; best = i; }
  if (best >= 0) return best;
  uint32_t oldest = 0xffffffffu;
  for (int i = 0; i < kSynthVoices; ++i) if (voices_[i].age < oldest) { oldest = voices_[i].age; best = i; }
  return best;
}

void Synth::NoteOn(int note, float velocity) {
  if (note < 0 || note > 127) return;
  if (velocity <= 0.0f) { NoteOff(note); return; }
  bool hold = p_[kHold] > 0.5f;
  if (hold && keys_down_ == 0) {   // a new chord replaces the held one
    for (auto& v : voices_) Release(v);
    stack_size_ = 0;
  }
  if (!key_down_[note]) { key_down_[note] = true; ++keys_down_; }

  if (p_[kMono] > 0.5f) {
    for (int i = 0; i < stack_size_; ++i)
      if (stack_[i] == note) { for (int j = i; j < stack_size_ - 1; ++j) stack_[j] = stack_[j + 1]; --stack_size_; break; }
    if (stack_size_ == 16) { for (int j = 0; j < 15; ++j) stack_[j] = stack_[j + 1]; --stack_size_; }
    stack_[stack_size_++] = note;
    Voice& v = voices_[0];
    Start(v, note, velocity, v.gate);
    return;
  }
  Start(voices_[Allocate(note)], note, velocity, false);
}

void Synth::NoteOff(int note) {
  if (note < 0 || note > 127 || !key_down_[note]) return;
  key_down_[note] = false; --keys_down_;
  if (p_[kHold] > 0.5f) return;   // latched
  if (p_[kMono] > 0.5f) {
    for (int i = 0; i < stack_size_; ++i)
      if (stack_[i] == note) { for (int j = i; j < stack_size_ - 1; ++j) stack_[j] = stack_[j + 1]; --stack_size_; break; }
    Voice& v = voices_[0];
    if (stack_size_ > 0) {
      if (v.note == note) {
        v.note = stack_[stack_size_ - 1];
        v.target = static_cast<float>(v.note);
        if (glide_coef_ >= 1.0f) v.pitch = v.target;
        last_pitch_ = v.target;
      }
    } else {
      Release(v);
    }
    return;
  }
  for (auto& v : voices_) if (v.gate && v.note == note) Release(v);
}

void Synth::ReleaseUnheld() {
  if (p_[kMono] > 0.5f) {
    int k = 0;
    for (int i = 0; i < stack_size_; ++i) if (key_down_[stack_[i]]) stack_[k++] = stack_[i];
    stack_size_ = k;
    Voice& v = voices_[0];
    if (k == 0) Release(v);
    else { v.note = stack_[k - 1]; v.target = static_cast<float>(v.note); }
    return;
  }
  for (auto& v : voices_) if (v.gate && !key_down_[v.note]) Release(v);
}

void Synth::AllNotesOff() {
  for (bool& k : key_down_) k = false;
  keys_down_ = 0; stack_size_ = 0;
  for (auto& v : voices_) Release(v);
}

void Synth::Panic() {
  AllNotesOff();
  for (auto& v : voices_) { v.stage = 0; v.env = 0.0f; v.note = -1; }
}

int Synth::ActiveVoices() const {
  int n = 0;
  for (const auto& v : voices_) n += v.stage != 0;
  return n;
}

int Synth::GatedNotes(int* notes, int max) const {
  int n = 0;
  for (const auto& v : voices_) if (v.gate && n < max) notes[n++] = v.note;
  return n;
}

void Synth::Process(float* out_l, float* out_r, size_t n) {
  const int wave = static_cast<int>(p_[kWave]);
  const float detune = p_[kDetune];
  const float spread_amt = std::pow(detune, 2.4f);
  const float side = -0.73764f * detune * detune + 1.2841f * detune + 0.044372f;
  const float centre = -0.55366f * detune + 0.99785f;
  const float ss_norm = 1.0f / std::sqrt(centre * centre + 6.0f * side * side);
  const float pw = p_[kPulseWidth], pwm = p_[kPwmDepth] * 0.42f;
  const float lfo_inc = p_[kPwmRate] / sr_;
  const float sub = p_[kSub], noise = p_[kNoiseMix];
  const float stereo = p_[kStereo];
  const float octave = 12.0f * p_[kOctave];
  const float nyq = 0.45f;

  float uni_l[kUnison], uni_r[kUnison];
  for (int u = 0; u < kUnison; ++u) {
    float th = kPi * 0.25f * (1.0f + unison_pan_[u] * stereo);
    float g = u == 0 ? centre : side;
    uni_l[u] = std::cos(th) * g * ss_norm * 1.4142f;
    uni_r[u] = std::sin(th) * g * ss_norm * 1.4142f;
  }

  for (size_t i = 0; i < n; ++i) { out_l[i] = 0.0f; out_r[i] = 0.0f; }

  for (int vi = 0; vi < kSynthVoices; ++vi) {
    Voice& v = voices_[vi];
    if (v.stage == 0) continue;
    // Voices sit alternately left and right of centre for plain waves.
    float vpan = (vi & 1 ? 1.0f : -1.0f) * (0.15f + 0.1f * static_cast<float>(vi >> 1)) * stereo;
    float th = kPi * 0.25f * (1.0f + vpan);
    float vl = std::cos(th) * 1.4142f, vr = std::sin(th) * 1.4142f;
    float lfo = lfo_phase_ + v.lfo_offset;

    for (size_t i = 0; i < n; ++i) {
      // Envelope.
      if (v.stage == 1) { v.env += att_inc_; if (v.env >= 1.0f) { v.env = 1.0f; v.stage = 2; } }
      else if (v.stage == 3) { v.env *= rel_mul_; if (v.env < 1e-4f) { v.env = 0.0f; v.stage = 0; v.note = -1; break; } }
      // Pitch.
      v.pitch += (v.target - v.pitch) * glide_coef_;
      float f = 440.0f * std::exp2((v.pitch + octave + bend_ - 69.0f) * (1.0f / 12.0f));
      float dt = Clamp(f / sr_, 1e-6f, nyq);
      float gain = v.env * v.env * v.amp * 0.32f;   // squared: a softer, more natural fade
      float l = 0.0f, r = 0.0f;

      switch (wave) {
        case kSaw: {
          float s = Saw(v.phase[0], dt);
          v.phase[0] = Wrap(v.phase[0] + dt);
          l = s * vl; r = s * vr;
          break;
        }
        case kSuperSaw: {
          for (int u = 0; u < kUnison; ++u) {
            float du = Clamp(dt * (1.0f + unison_off_[u] * spread_amt), 1e-6f, nyq);
            float s = Saw(v.phase[u], du);
            v.phase[u] += du; if (v.phase[u] >= 1.0f) v.phase[u] -= 1.0f;
            l += s * uni_l[u]; r += s * uni_r[u];
          }
          break;
        }
        case kPulse: {
          lfo += lfo_inc; if (lfo >= 1.0f) lfo -= 1.0f;
          float w = Clamp(pw + pwm * std::sin(2.0f * kPi * lfo), 0.03f, 0.97f);
          float t = v.phase[0];
          float s = Saw(t, dt) - Saw(Wrap(t + w), dt);
          v.phase[0] = Wrap(t + dt);
          s *= 0.6f;
          l = s * vl; r = s * vr;
          break;
        }
        default: {
          float s = Rand() * 0.9f;
          l = s * vl; r = s * vr;
          break;
        }
      }
      if (sub > 0.0f) {
        float t = v.sub_phase, d2 = dt * 0.5f;
        float sq = (t < 0.5f ? 1.0f : -1.0f) + Blep(t, d2) - Blep(Wrap(t + 0.5f), d2);
        v.sub_phase = Wrap(t + d2);
        l += sq * sub * 0.7f; r += sq * sub * 0.7f;
      }
      if (noise > 0.0f) { float s = Rand() * noise * 0.8f; l += s; r += s; }
      out_l[i] += l * gain;
      out_r[i] += r * gain;
    }
  }

  lfo_phase_ = Wrap(lfo_phase_ + lfo_inc * static_cast<float>(n));
  for (size_t i = 0; i < n; ++i) {
    level_ += (level_target_ - level_) * level_coef_;
    // Soft saturation keeps big chords in range without hard clipping.
    out_l[i] = std::tanh(out_l[i] * level_);
    out_r[i] = std::tanh(out_r[i] * level_);
  }
}

}  // namespace roboslam

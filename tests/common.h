// Shared test helpers (WAV I/O, measurements).
#pragma once
#include <algorithm>
#include <chrono>
#include <tuple>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "roboslam.h"

using namespace roboslam;

inline std::vector<float> ReadWav(const char* path, int* sr) {
  std::vector<float> out;
  FILE* f = std::fopen(path, "rb");
  if (!f) return out;
  char id[4]; uint32_t size = 0; size_t rd = 0; uint16_t fmt = 0, ch = 1, bits = 16; uint32_t rate = 48000;
  rd += std::fread(id, 1, 4, f); rd += std::fread(&size, 4, 1, f); rd += std::fread(id, 1, 4, f);
  while (std::fread(id, 1, 4, f) == 4 && std::fread(&size, 4, 1, f) == 1) {
    if (!std::memcmp(id, "fmt ", 4)) {
      rd += std::fread(&fmt, 2, 1, f); rd += std::fread(&ch, 2, 1, f); rd += std::fread(&rate, 4, 1, f);
      std::fseek(f, 6, SEEK_CUR); rd += std::fread(&bits, 2, 1, f); std::fseek(f, size - 16, SEEK_CUR);
    } else if (!std::memcmp(id, "data", 4)) {
      std::vector<int16_t> d(size / 2);
      rd += std::fread(d.data(), 2, d.size(), f);
      for (size_t i = 0; i < d.size(); i += ch) out.push_back(d[i] / 32768.0f);
      break;
    } else std::fseek(f, size, SEEK_CUR);
  }
  std::fclose(f);
  (void) rd; (void) fmt; (void) bits;
  *sr = static_cast<int>(rate);
  return out;
}

inline void WriteWav(const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sr) {
  FILE* f = std::fopen(path.c_str(), "wb");
  uint32_t n = static_cast<uint32_t>(l.size()), data = n * 4, riff = 36 + data, br = sr * 4, fmtlen = 16, rate = sr;
  uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
  std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
  std::fwrite(&fmtlen, 4, 1, f); std::fwrite(&pcm, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f);
  std::fwrite(&br, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
  std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f);
  for (uint32_t i = 0; i < n; ++i) {
    int16_t a = static_cast<int16_t>(std::fmax(-1.0f, std::fmin(1.0f, l[i])) * 32767);
    int16_t b = static_cast<int16_t>(std::fmax(-1.0f, std::fmin(1.0f, r[i])) * 32767);
    std::fwrite(&a, 2, 1, f); std::fwrite(&b, 2, 1, f);
  }
  std::fclose(f);
}

// Band-limited saw chord (PolyBLEP), a stand-in carrier until the built-in synth (step 2).
inline std::vector<float> SawChord(size_t n, int sr, std::vector<float> notes, float detune) {
  std::vector<float> out(n, 0.0f);
  for (float note : notes)
    for (int u = -1; u <= 1; ++u) {
      double f = 440.0 * std::pow(2.0, (note - 69 + u * detune / 100.0) / 12.0), dt = f / sr, ph = 0.37 * (u + 2);
      for (size_t i = 0; i < n; ++i) {
        double t = ph, v = 2.0 * t - 1.0;
        if (t < dt) { double x = t / dt; v -= x + x - x * x - 1.0; }
        else if (t > 1.0 - dt) { double x = (t - 1.0) / dt; v -= x * x + x + x + 1.0; }
        out[i] += static_cast<float>(v) * 0.08f;
        ph += dt; if (ph >= 1.0) ph -= 1.0;
      }
    }
  return out;
}

struct Result { std::vector<float> l, r; double seconds; bool finite; };

inline Result Run(Vocoder& v, const std::vector<float>& voice, const std::vector<float>& carrier, int sr,
                  std::initializer_list<std::pair<int, float>> params) {
  v.Init(static_cast<float>(sr));
  for (auto& p : params) v.Set(p.first, p.second);
  Result res; res.l.resize(voice.size()); res.r.resize(voice.size());
  auto t0 = std::chrono::high_resolution_clock::now();
  const size_t kBlock = 128;
  for (size_t i = 0; i < voice.size(); i += kBlock) {
    size_t m = std::min(kBlock, voice.size() - i);
    v.Process(voice.data() + i, carrier.data() + i, carrier.data() + i, res.l.data() + i, res.r.data() + i, m);
  }
  res.seconds = std::chrono::duration<double>(std::chrono::high_resolution_clock::now() - t0).count();
  res.finite = true;
  for (size_t i = 0; i < voice.size(); ++i) if (!std::isfinite(res.l[i]) || !std::isfinite(res.r[i])) { res.finite = false; break; }
  return res;
}

// Band-energy trajectories with a fixed analysis bank (independent of the vocoder's own filters).
inline std::vector<std::vector<float>> Trajectories(const std::vector<float>& x, int sr, int bands = 24) {
  std::vector<std::vector<float>> tr(bands);
  const int hop = sr / 200;  // 5 ms frames
  for (int k = 0; k < bands; ++k) {
    float fc = 120.0f * std::pow(7000.0f / 120.0f, k / float(bands - 1));
    Biquad a, b; a.SetBandPass(fc, 4.0f, float(sr)); b.SetBandPass(fc, 4.0f, float(sr));
    double acc = 0; int cnt = 0;
    for (size_t i = 0; i < x.size(); ++i) {
      float y = b.Process(a.Process(x[i]));
      acc += y * y; if (++cnt == hop) { tr[k].push_back(float(10 * std::log10(acc / hop + 1e-10))); acc = 0; cnt = 0; }
    }
  }
  return tr;
}

// Mean correlation (over bands) between the voice's and the output's band-energy trajectories,
// restricted to frames where the voice is active: how much of the spoken shape survives.
inline double ShapeCorrelation(const std::vector<float>& voice, const std::vector<float>& out, int sr) {
  auto a = Trajectories(voice, sr), b = Trajectories(out, sr);
  size_t frames = std::min(a[0].size(), b[0].size());
  std::vector<bool> active(frames, false);
  for (size_t t = 0; t < frames; ++t) { float mx = -200; for (auto& band : a) mx = std::fmax(mx, band[t]); active[t] = mx > -55; }
  double sum = 0; int nb = 0;
  for (size_t k = 0; k < a.size(); ++k) {
    double ma = 0, mb = 0; int n = 0;
    for (size_t t = 0; t < frames; ++t) if (active[t]) { ma += a[k][t]; mb += b[k][t]; ++n; }
    if (n < 4) continue;
    ma /= n; mb /= n;
    double sab = 0, saa = 0, sbb = 0;
    for (size_t t = 0; t < frames; ++t) if (active[t]) { double x = a[k][t] - ma, y = b[k][t] - mb; sab += x * y; saa += x * x; sbb += y * y; }
    if (saa > 0 && sbb > 0) { sum += sab / std::sqrt(saa * sbb); ++nb; }
  }
  return nb ? sum / nb : 0;
}

inline double Rms(const std::vector<float>& x, size_t a = 0, size_t b = 0) {
  if (!b) { b = x.size(); }
  double s = 0; for (size_t i = a; i < b; ++i) s += x[i] * x[i]; return std::sqrt(s / double(b - a));
}
inline double HighBandRms(const std::vector<float>& x, int sr, size_t a, size_t b) {
  Biquad h1, h2; h1.SetHighPass(4000, 0.707f, float(sr)); h2.SetHighPass(4000, 0.707f, float(sr));
  double s = 0; for (size_t i = 0; i < x.size(); ++i) { float y = h2.Process(h1.Process(x[i])); if (i >= a && i < b) s += y * y; }
  return std::sqrt(s / double(b - a));
}
inline double Db(double x) { return 20 * std::log10(x + 1e-12); }


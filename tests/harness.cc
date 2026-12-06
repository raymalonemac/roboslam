// RoboSlam test harness: renders example WAVs and prints measurements.
// Build: g++ -O2 -std=c++17 -Icore tests/harness.cc core/roboslam.cc -o /tmp/harness
// Run:   /tmp/harness web/assets/voice.wav out_dir
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "roboslam.h"

using namespace roboslam;

static std::vector<float> ReadWav(const char* path, int* sr) {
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

static void WriteWav(const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sr) {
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
static std::vector<float> SawChord(size_t n, int sr, std::vector<float> notes, float detune) {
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

static Result Run(Vocoder& v, const std::vector<float>& voice, const std::vector<float>& carrier, int sr,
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
static std::vector<std::vector<float>> Trajectories(const std::vector<float>& x, int sr, int bands = 24) {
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
static double ShapeCorrelation(const std::vector<float>& voice, const std::vector<float>& out, int sr) {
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

static double Rms(const std::vector<float>& x, size_t a = 0, size_t b = 0) {
  if (!b) { b = x.size(); }
  double s = 0; for (size_t i = a; i < b; ++i) s += x[i] * x[i]; return std::sqrt(s / double(b - a));
}
static double HighBandRms(const std::vector<float>& x, int sr, size_t a, size_t b) {
  Biquad h1, h2; h1.SetHighPass(4000, 0.707f, float(sr)); h2.SetHighPass(4000, 0.707f, float(sr));
  double s = 0; for (size_t i = 0; i < x.size(); ++i) { float y = h2.Process(h1.Process(x[i])); if (i >= a && i < b) s += y * y; }
  return std::sqrt(s / double(b - a));
}
static double Db(double x) { return 20 * std::log10(x + 1e-12); }

int main(int argc, char** argv) {
  if (argc < 3) { std::printf("usage: harness voice.wav out_dir\n"); return 1; }
  int sr = 48000;
  std::vector<float> voice = ReadWav(argv[1], &sr);
  std::string out = argv[2];
  // Say it three times with a short gap, so envelopes settle and the demo is longer.
  std::vector<float> v3;
  for (int rep = 0; rep < 3; ++rep) { v3.insert(v3.end(), voice.begin(), voice.end()); v3.insert(v3.end(), sr / 4, 0.0f); }
  size_t n = v3.size();
  std::printf("voice: %.2f s at %d Hz, rms %.1f dBFS\n", n / double(sr), sr, Db(Rms(v3)));

  Vocoder v;
  if (argc > 3 && std::string(argv[3]) == "sweep") {
    auto ch = SawChord(n, sr, { 48, 55, 60, 64 }, 12.0f);
    std::printf("bands width attack release -> shape\n");
    for (float bands : { 16.0f, 20.0f, 24.0f, 32.0f })
      for (float width : { 0.75f, 1.0f, 1.25f })
        for (float att : { 2.0f, 4.0f, 8.0f })
          for (float rel : { 25.0f, 45.0f, 80.0f }) {
            Result r = Run(v, v3, ch, sr, { { kBands, bands }, { kWidth, width }, { kAttack, att }, { kRelease, rel } });
            std::printf("%4.0f %5.2f %5.1f %6.0f -> %.3f\n", bands, width, att, rel, ShapeCorrelation(v3, r.l, sr));
          }
    return 0;
  }
  auto chord = SawChord(n, sr, { 48, 55, 60, 64 }, 12.0f);
  auto drone = SawChord(n, sr, { 45 }, 8.0f);

  struct Case { const char* name; std::vector<float>* car; std::initializer_list<std::pair<int, float>> p; };
  Result base = Run(v, v3, chord, sr, {});
  WriteWav(out + "/1_saw_chord.wav", base.l, base.r, sr);
  Result mono = Run(v, v3, drone, sr, { { kSpread, 0.0f } });
  WriteWav(out + "/2_robot_drone.wav", mono.l, mono.r, sr);
  Result deep = Run(v, v3, chord, sr, { { kFormant, -7.0f }, { kBands, 28.0f } });
  WriteWav(out + "/3_giant_formant_-7.wav", deep.l, deep.r, sr);
  Result high = Run(v, v3, chord, sr, { { kFormant, 6.0f } });
  WriteWav(out + "/4_small_formant_+6.wav", high.l, high.r, sr);
  Result clean = Run(v, v3, chord, sr, { { kSibilance, 0.0f }, { kUnvoiced, 0.0f } });
  WriteWav(out + "/5_no_consonant_help.wav", clean.l, clean.r, sr);
  WriteWav(out + "/0_voice_dry.wav", v3, v3, sr);

  std::printf("\nlevels: saw chord out %.1f dBFS, drone %.1f, giant %.1f, small %.1f; all finite: %s\n",
              Db(Rms(base.l)), Db(Rms(mono.l)), Db(Rms(deep.l)), Db(Rms(high.l)),
              base.finite && mono.finite && deep.finite && high.finite && clean.finite ? "yes" : "NO");

  // 1) How much of the spoken shape survives (higher = clearer words).
  std::vector<float> noise(n); uint32_t s = 1;
  for (auto& x : noise) { s = s * 1664525u + 1013904223u; x = int32_t(s) / 2147483648.0f * 0.2f; }
  Result wn = Run(v, v3, noise, sr, {});
  std::printf("\nspoken-shape correlation (voice vs output band energies, 0..1):\n");
  std::printf("  saw chord %.3f | noise carrier %.3f | consonant help off %.3f | drone %.3f\n",
              ShapeCorrelation(v3, base.l, sr), ShapeCorrelation(v3, wn.l, sr),
              ShapeCorrelation(v3, clean.l, sr), ShapeCorrelation(v3, mono.l, sr));

  // 2) The "s" (0.53..0.66 s of each take): high-band energy with and without consonant help.
  size_t s0 = size_t(0.53 * sr), s1 = size_t(0.66 * sr);
  double hv = HighBandRms(v3, sr, s0, s1), hb = HighBandRms(base.l, sr, s0, s1), hc = HighBandRms(clean.l, sr, s0, s1);
  double vowel = Rms(base.l, size_t(0.75 * sr), size_t(0.92 * sr));
  std::printf("\n\"s\" above 4 kHz: voice %.1f dB | RoboSlam %.1f dB (%.1f dB under the vowel) | without consonant help %.1f dB\n",
              Db(hv), Db(hb), Db(vowel) - Db(hb), Db(hc));

  // 3) Flatness: white noise voice into white noise carrier, flattening on; output spectrum in 1/3 octaves.
  {
    std::vector<float> nv(sr * 4), nc(sr * 4); uint32_t a = 7, b = 99;
    for (size_t i = 0; i < nv.size(); ++i) { a = a * 1664525u + 1013904223u; b = b * 1664525u + 1013904223u; nv[i] = int32_t(a) / 2147483648.0f * 0.3f; nc[i] = int32_t(b) / 2147483648.0f * 0.3f; }
    {  // white -> pink (Paul Kellet's filter)
      double b0=0,b1=0,b2=0,b3=0,b4=0,b5=0,b6=0;
      for (auto& x : nv) { double w = x; b0=0.99886*b0+w*0.0555179; b1=0.99332*b1+w*0.0750759; b2=0.96900*b2+w*0.1538520;
        b3=0.86650*b3+w*0.3104856; b4=0.55000*b4+w*0.5329522; b5=-0.7616*b5-w*0.0168980; x=float((b0+b1+b2+b3+b4+b5+b6+w*0.5362)*0.11); b6=w*0.115926; }
    }
    Result fl = Run(v, nv, nc, sr, { { kSibilance, 0.0f }, { kUnvoiced, 0.0f }, { kEmphasis, 0.0f }, { kSpread, 0.0f }, { kFlatten, 1.0f } });
    double mn = 1e9, mx = -1e9;
    for (float f = 160; f <= 6400; f *= 1.2599f) {
      Biquad a1, a2; a1.SetBandPass(f, 4.32f, float(sr)); a2.SetBandPass(f, 4.32f, float(sr));
      double e = 0; for (size_t i = sr; i < fl.l.size(); ++i) { float y = a2.Process(a1.Process(fl.l[i])); e += y * y; }
      double d = 10 * std::log10(e + 1e-12); mn = std::fmin(mn, d); mx = std::fmax(mx, d);
    }
    std::printf("\nflatness 160 Hz..6.4 kHz (pink voice into white carrier, 1/3-octave): ripple %.1f dB\n", mx - mn);
  }

  // 4) Processing cost and stability at several sample rates, 32 bands.
  std::printf("\nprocessing cost, 32 bands (fraction of one CPU core):\n");
  for (int rate : { 44100, 48000, 96000 }) {
    size_t m = size_t(rate) * 20;
    std::vector<float> vv(m), cc(m); uint32_t a = 3;
    for (size_t i = 0; i < m; ++i) { a = a * 1664525u + 1013904223u; vv[i] = std::sin(i * 0.03f) * 0.3f + int32_t(a) / 2147483648.0f * 0.05f; cc[i] = std::fmod(i * 110.0f / rate, 1.0f) - 0.5f; }
    Result r = Run(v, vv, cc, rate, { { kBands, 32.0f } });
    std::printf("  %6d Hz: %.2f%% of real time, finite: %s, peak %.2f\n", rate, 100.0 * r.seconds / 20.0, r.finite ? "yes" : "NO",
                [&] { float p = 0; for (float x : r.l) p = std::fmax(p, std::fabs(x)); return p; }());
  }
  return 0;
}

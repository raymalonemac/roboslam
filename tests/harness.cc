// RoboSlam test harness: renders example WAVs and prints measurements.
// Build: g++ -O2 -std=c++17 -Icore tests/harness.cc core/roboslam.cc -o /tmp/harness
// Run:   /tmp/harness web/assets/voice.wav out_dir
#include "common.h"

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

// RoboSlam synth + preset tests: pitch, glide, hold, mono, stealing, aliasing,
// cost, and a render of every factory preset speaking the demo voice.
// Build: g++ -O2 -std=c++17 -Icore tests/synth_test.cc core/roboslam.cc core/synth.cc -o /tmp/synth_test
// Run:   /tmp/synth_test web/assets/voice.wav out_dir
#include "common.h"
#include "presets.h"
#include "synth.h"

static double PitchHz(const std::vector<float>& x, int sr, size_t a, size_t b) {
  // Rising zero crossings with linear interpolation.
  double first = -1, last = -1; int count = 0;
  for (size_t i = a + 1; i < b; ++i)
    if (x[i - 1] < 0 && x[i] >= 0) {
      double t = (i - 1) + x[i - 1] / (x[i - 1] - x[i]);
      if (first < 0) first = t; else ++count;
      last = t;
    }
  return count > 0 ? count * sr / (last - first) : 0;
}

static std::vector<float> RenderSynth(Synth& s, size_t n, std::initializer_list<std::pair<int, float>> p,
                                      std::vector<std::tuple<size_t, int, float>> events) {
  std::vector<float> l(n), r(n);
  for (auto& kv : p) s.Set(kv.first, kv.second);
  size_t e = 0;
  for (size_t i = 0; i < n; i += 64) {
    while (e < events.size() && std::get<0>(events[e]) <= i) {
      auto [t, note, vel] = events[e++];
      (void)t;
      if (vel > 0) s.NoteOn(note, vel); else s.NoteOff(note);
    }
    size_t m = std::min<size_t>(64, n - i);
    s.Process(l.data() + i, r.data() + i, m);
  }
  return l;
}

static double Goertzel(const std::vector<float>& x, size_t a, size_t b, double f, int sr) {
  double w = 2 * M_PI * f / sr, c = 2 * std::cos(w), s0 = 0, s1 = 0, s2 = 0;
  for (size_t i = a; i < b; ++i) {
    double win = 0.5 - 0.5 * std::cos(2 * M_PI * (i - a) / double(b - a));
    s0 = x[i] * win + c * s1 - s2; s2 = s1; s1 = s0;
  }
  return s1 * s1 + s2 * s2 - c * s1 * s2;
}

int main(int argc, char** argv) {
  const int sr = 48000;
  int fails = 0;
  auto check = [&](bool ok, const char* what) { std::printf("  [%s] %s\n", ok ? "ok" : "FAIL", what); fails += !ok; };
  Synth s;

  std::printf("pitch\n");
  {
    s.Init(sr);
    auto x = RenderSynth(s, sr, { { kWave, kSaw }, { kSub, 0 } }, { { 0, 69, 1.0f } });
    double f = PitchHz(x, sr, sr / 4, sr);
    std::printf("  A4 saw: %.2f Hz\n", f);
    check(std::fabs(f - 440.0) < 0.5, "A4 = 440 Hz");
    s.Init(sr);
    x = RenderSynth(s, sr, { { kWave, kPulse }, { kSub, 0 }, { kOctave, 1 }, { kPwmDepth, 0 } }, { { 0, 57, 1.0f } });
    f = PitchHz(x, sr, sr / 4, sr);
    std::printf("  A3 pulse, octave +1: %.2f Hz\n", f);
    check(std::fabs(f - 440.0) < 0.5, "octave switch");
  }

  std::printf("glide (mono, 300 ms, A2 -> A4 legato)\n");
  {
    s.Init(sr);
    auto x = RenderSynth(s, sr * 2, { { kWave, kSaw }, { kSub, 0 }, { kMono, 1 }, { kGlide, 300 } },
                         { { 0, 45, 1.0f }, { size_t(sr * 0.5), 69, 1.0f } });
    double early = PitchHz(x, sr, size_t(sr * 0.55), size_t(sr * 0.6));
    double late = PitchHz(x, sr, size_t(sr * 1.5), size_t(sr * 2.0));
    std::printf("  50 ms in: %.0f Hz, 1 s in: %.1f Hz\n", early, late);
    check(early > 130 && early < 400, "glides through the middle");
    check(std::fabs(late - 440.0) < 1.0, "arrives at A4");
  }

  std::printf("mono note priority\n");
  {
    s.Init(sr);
    auto x = RenderSynth(s, sr * 2, { { kWave, kSaw }, { kSub, 0 }, { kMono, 1 } },
                         { { 0, 60, 1.0f }, { size_t(sr * 0.3), 64, 1.0f }, { size_t(sr * 0.8), 64, 0.0f } });
    double held = PitchHz(x, sr, size_t(sr * 0.4), size_t(sr * 0.75));
    double back = PitchHz(x, sr, size_t(sr * 1.0), size_t(sr * 1.9));
    std::printf("  second key %.1f Hz, after releasing it %.1f Hz\n", held, back);
    check(std::fabs(held - 329.63) < 1 && std::fabs(back - 261.63) < 1, "last note wins, returns to held key");
    check(s.ActiveVoices() == 1, "one voice in mono");
  }

  std::printf("chord hold\n");
  {
    s.Init(sr);
    RenderSynth(s, sr, { { kHold, 1 }, { kAmpRelease, 50 } },
                { { 0, 60, 1.0f }, { 0, 64, 1.0f }, { 4800, 60, 0.0f }, { 4800, 64, 0.0f } });
    check(s.ActiveVoices() == 2, "chord keeps sounding after keys are released");
    RenderSynth(s, sr, {}, { { 0, 67, 1.0f }, { 0, 71, 1.0f }, { 100, 74, 1.0f } });
    check(s.ActiveVoices() == 3, "a new chord replaces the held one");
    RenderSynth(s, sr, {}, { { 0, 67, 0.0f }, { 0, 71, 0.0f } });
    s.Set(kHold, 0);
    RenderSynth(s, sr, {}, {});
    check(s.ActiveVoices() == 1, "turning hold off releases keys not pressed");
  }

  std::printf("voice stealing\n");
  {
    s.Init(sr);
    std::vector<std::tuple<size_t, int, float>> ev;
    for (int k = 0; k < 12; ++k) ev.push_back({ size_t(k) * 2400, 48 + k * 2, 1.0f });
    auto x = RenderSynth(s, sr * 2, { { kAmpRelease, 2000 } }, ev);
    bool finite = true; float peak = 0;
    for (float v : x) { finite &= std::isfinite(v); peak = std::fmax(peak, std::fabs(v)); }
    check(s.ActiveVoices() == 8 && finite && peak <= 1.0f, "12 notes on 8 voices: no overflow, peak within 1.0");
  }

  std::printf("aliasing (saw at B7, 3951 Hz, 48 kHz)\n");
  {
    s.Init(sr);
    auto x = RenderSynth(s, sr, { { kWave, kSaw }, { kSub, 0 } }, { { 0, 107, 1.0f } });
    size_t a = sr / 4, b = a + 32768;
    double total = 0; for (size_t i = a; i < b; ++i) { double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i - a) / double(b - a)); total += x[i] * w * x[i] * w; }
    double harm = 0, f0 = 440.0 * std::exp2((107 - 69) / 12.0);
    for (int k = 1; k * f0 < sr / 2; ++k) for (double d : { -2.0, -1.0, 0.0, 1.0, 2.0 }) harm += Goertzel(x, a, b, k * f0 + d * sr / double(b - a), sr);
    harm *= 2.0 / (b - a);
    double alias_db = 10 * std::log10(std::fmax(1e-12, (total - harm) / total));
    std::printf("  energy outside the harmonics: %.1f dB\n", alias_db);
    check(alias_db < -25, "PolyBLEP keeps aliasing low");
  }

  std::printf("cost (8 voices, supersaw + sub + noise, 48 kHz)\n");
  {
    s.Init(sr);
    std::vector<std::tuple<size_t, int, float>> ev;
    for (int k = 0; k < 8; ++k) ev.push_back({ 0, 48 + k * 3, 1.0f });
    s.Set(kNoiseMix, 0.3f);
    auto t0 = std::chrono::steady_clock::now();
    RenderSynth(s, size_t(sr) * 20, {}, ev);
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  %.2f%% of one core\n", 100 * sec / 20);
    check(sec / 20 < 0.05, "under 5% of a core");
  }

  if (argc < 3) { std::printf("\n%d failure(s)\n", fails); return fails ? 1 : 0; }

  // Every preset speaking the demo voice over a chord progression.
  int vsr = sr;
  std::vector<float> voice = ReadWav(argv[1], &vsr);
  std::vector<float> v3;
  size_t take = voice.size() + vsr / 4;
  for (int rep = 0; rep < 3; ++rep) { v3.insert(v3.end(), voice.begin(), voice.end()); v3.insert(v3.end(), vsr / 4, 0.0f); }
  v3.insert(v3.end(), vsr, 0.0f);   // let tails ring out
  size_t n = v3.size();
  const std::vector<std::vector<int>> chords = { { 57, 60, 64 }, { 53, 57, 60, 65 }, { 55, 59, 62, 67 } };
  const std::vector<int> bass = { 45, 41, 43 };

  std::printf("\npresets (voice x3 over Am - F - G), output level / peak / clarity:\n");
  for (int p = 0; p < kPresetCount; ++p) {
    Vocoder v; v.Init(float(vsr));
    s.Init(float(vsr));
    ApplyPreset(p, v, s);
    std::vector<std::tuple<size_t, int, float>> ev;
    bool mono = s.Get(kMono) > 0.5f;
    for (int c = 0; c < 3; ++c) {
      size_t t = c * take, off = (c + 1) * take - 64;
      if (c == 2) off = 3 * take;
      if (mono) { ev.push_back({ t, bass[c], 0.9f }); ev.push_back({ off, bass[c], 0.0f }); }
      else for (int note : chords[c]) { ev.push_back({ t, note, 0.9f }); ev.push_back({ off, note, 0.0f }); }
    }
    std::sort(ev.begin(), ev.end(), [](auto& a, auto& b) { return std::get<0>(a) < std::get<0>(b) || (std::get<0>(a) == std::get<0>(b) && std::get<2>(a) < std::get<2>(b)); });
    std::vector<float> cl(n), cr(n), ol(n), orr(n);
    size_t e = 0;
    for (size_t i = 0; i < n; i += 64) {
      while (e < ev.size() && std::get<0>(ev[e]) <= i) {
        auto [t, note, vel] = ev[e++]; (void)t;
        if (vel > 0) s.NoteOn(note, vel); else s.NoteOff(note);
      }
      size_t m = std::min<size_t>(64, n - i);
      s.Process(cl.data() + i, cr.data() + i, m);
      v.Process(v3.data() + i, cl.data() + i, cr.data() + i, ol.data() + i, orr.data() + i, m);
    }
    bool finite = true; float peak = 0;
    for (size_t i = 0; i < n; ++i) { finite &= std::isfinite(ol[i]) && std::isfinite(orr[i]); peak = std::fmax(peak, std::fmax(std::fabs(ol[i]), std::fabs(orr[i]))); }
    std::vector<float> mid(n); for (size_t i = 0; i < n; ++i) mid[i] = ol[i] + orr[i];
    std::vector<float> spoken(v3.begin(), v3.begin() + 3 * take), out_sp(mid.begin(), mid.begin() + 3 * take);
    double clar = ShapeCorrelation(spoken, out_sp, vsr);
    std::printf("  %2d %-15s %6.1f dBFS  peak %.2f  clarity %.3f %s\n", p + 1, kPresets[p].name,
                Db(Rms(ol, 0, 3 * take)), peak, clar, finite ? "" : "NOT FINITE");
    fails += !finite || peak > 1.0f;
    char name[128]; std::snprintf(name, sizeof name, "%s/%02d_%s.wav", argv[2], p + 1, kPresets[p].name);
    for (char* c = name + std::strlen(argv[2]) + 1; *c; ++c) if (*c == ' ') *c = '_';
    WriteWav(name, ol, orr, vsr);
  }
  std::printf("\n%d failure(s)\n", fails);
  return fails ? 1 : 0;
}

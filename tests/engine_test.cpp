// Offline measurements of the audio engine. No plugin framework needed.
#include "../src/dsp/Engine.h"
#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <thread>
#include <memory>
#include <random>
using namespace firewall;
using Buf = std::vector<std::vector<float>>;
static int fails = 0;
static void check (bool ok, const char* what, double v = 0) { printf ("%s  %-62s %.4f\n", ok ? "PASS" : "FAIL", what, v); fails += ! ok; }
static const float W[kMaxCh] = { 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1 };

// Synthetic 128 bpm loop: kick, bass, snare, hats, wide pad.
static Buf music (double fs, double secs, float level = 0.5f)
{
    const int n = (int) (fs * secs); Buf b (2, std::vector<float> ((size_t) n)); std::mt19937 r (7); std::uniform_real_distribution<float> u (-1, 1);
    const double beat = 60.0 / 128; float hp = 0, last = 0;
    std::vector<float> kern (65), hist (65); { double sum = 0; for (int k = 0; k < 65; ++k) { const double d = k - 32, h = (d == 0 ? 0.7 : std::sin (kPi * 0.7 * d) / (kPi * d)) * (0.5 + 0.5 * std::cos (kPi * d / 33)); kern[(size_t) k] = (float) h; sum += h; } for (auto& k : kern) k /= (float) sum; }
    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs, tb = std::fmod (t, beat), ts = std::fmod (t + beat, 2 * beat), th = std::fmod (t + beat / 2, beat);
        const double kick = std::exp (-tb * 9) * std::sin (2 * kPi * (50 * tb + 9 * (1 - std::exp (-tb * 30)))) * 0.9;
        const double bass = 0.35 * (1 - std::exp (-tb * 12)) * (std::sin (2 * kPi * 55 * t) + 0.4 * std::sin (2 * kPi * 110 * t));
        for (size_t k = 64; k > 0; --k) hist[k] = hist[k - 1];
        hist[0] = u (r); float w = 0; for (size_t k = 0; k < 65; ++k) w += hist[k] * kern[k];
        hp = w - last; last = w;
        const double sn = std::exp (-ts * 18) * (0.45 * w + 0.4 * std::sin (2 * kPi * 190 * ts)), hat = std::exp (-th * 40) * 0.18 * hp;
        double pl = 0, pr = 0; int k = 0;
        for (double f : { 220.0, 277.2, 329.6, 440.0, 554.4, 880.0 }) { pl += std::sin (2 * kPi * f * 1.001 * t + k); pr += std::sin (2 * kPi * f * 0.999 * t + 2 * k++); }
        b[0][(size_t) i] = level * (float) (kick + bass + sn + hat + 0.05 * pl); b[1][(size_t) i] = level * (float) (kick + bass + sn * 0.9 + hat * 0.8 + 0.05 * pr);
    }
    return b;
}
struct Result { Buf out; int lat; double secs; float maxGr, lufs, tp; };
static Result run (const Settings& s, const Buf& in, double fs, int block = 512)
{
    auto e = std::make_unique<Engine>(); const int ch = (int) in.size(), n = (int) in[0].size();
    e->prepare (fs, ch, W); e->set (s); Result r; r.out = in; r.lat = e->latency(); r.maxGr = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; i += block)
    {
        float* p[kMaxCh]; for (int c = 0; c < ch; ++c) p[c] = &r.out[(size_t) c][(size_t) i];
        e->set (s); e->process (p, std::min (block, n - i), [&] (Frame f, int) { r.maxGr = std::max (r.maxGr, f.gr); });
    }
    r.secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(); r.lufs = e->loud.integrated; r.tp = e->truePeakMax; return r;
}
static float samplePeak (const Buf& b) { float m = 0; for (auto& c : b) for (float v : c) m = std::max (m, std::fabs (v)); return m; }
// Independent true-peak measurement: 16x with a much longer kernel than the plugin uses.
static float truePeak (const Buf& b)
{
    float m = samplePeak (b); const int T = 64;
    std::vector<std::vector<float>> k (16, std::vector<float> (2 * T));
    for (int p = 1; p < 16; ++p) for (int j = 0; j < 2 * T; ++j) { const double t = j - (T - 1) - p / 16.0; k[(size_t) p][(size_t) j] = (float) (std::sin (kPi * t) / (kPi * t) * besselI0 (8 * std::sqrt (std::max (0.0, 1 - t * t / (T * T)))) / besselI0 (8)); }
    for (auto& c : b) for (size_t i = T; i + T < c.size(); ++i)
    {
        if (std::max (std::fabs (c[i]), std::fabs (c[i + 1])) < 0.5f * m) continue;
        for (int p = 1; p < 16; ++p) { float a = 0; for (int j = 0; j < 2 * T; ++j) a += c[i - (size_t) (T - 1) + (size_t) j] * k[(size_t) p][(size_t) j]; m = std::max (m, std::fabs (a)); }
    }
    return m;
}
static double nullDb (const Buf& in, const Buf& out, int lat, float g, size_t from)
{
    double e = 0, s = 0; for (size_t c = 0; c < in.size(); ++c) for (size_t i = from; i < in[c].size(); ++i) { const double d = out[c][i] - g * in[c][i - (size_t) lat]; e += d * d; s += in[c][i] * in[c][i]; }
    return 10 * std::log10 (e / s + 1e-20);
}
// Residual after removing the fundamental, dB relative to it.
static double thd (const std::vector<float>& x, double f, double fs, size_t from)
{
    double a = 0, b = 0, e = 0; const size_t n = (size_t) (std::floor ((double) (x.size() - from) * f / fs) * fs / f);
    for (size_t i = 0; i < n; ++i) { const double p = 2 * kPi * f * (double) i / fs; a += x[from + i] * std::cos (p); b += x[from + i] * std::sin (p); }
    a *= 2.0 / (double) n; b *= 2.0 / (double) n;
    for (size_t i = 0; i < n; ++i) { const double p = 2 * kPi * f * (double) i / fs, d = x[from + i] - a * std::cos (p) - b * std::sin (p); e += d * d; }
    return 10 * std::log10 (e / (double) n / ((a * a + b * b) / 2) + 1e-20);
}
int main (int argc, char** argv)
{
    const double fs = 48000; char t[160]; const int only = argc > 1 ? atoi (argv[1]) : 0; int sec = 0;
    const auto section = [&] (const char* name) { ++sec; const bool on = only == 0 || only == sec; if (on) printf ("== %s\n", name); return on; };
    if (section ("Below the ceiling the signal must pass unchanged"))
    { auto in = music (fs, 4, 0.2f);
      for (int os = 0; os <= 5; ++os) for (int mode = 0; mode < 4; ++mode)
      { Settings s; s.oversampling = os; s.ceilingDb = 0; s.mbOn = mode & 1; s.mbCeilingDb.fill (0); s.impactOn = mode & 2; s.impactTransients = 0;
        auto r = run (s, in, fs, 333); const double d = nullDb (in, r.out, r.lat, 1, 24000);
        snprintf (t, sizeof t, "null, %dx, multiband %d, impact %d (dB), latency %d", 1 << os, mode & 1, mode >> 1, r.lat); check (d < -70, t, d); } }
    if (section ("Ceiling is never exceeded, 18 dB of drive"))
    { auto in = music (fs, 5); const float ceil = dbToGain (-1);
      for (int st = 0; st < 8; ++st) for (int m = 0; m < 3; ++m)
      { Settings s; s.style = st; s.gainDb = 18; s.ceilingDb = -1; s.oversampling = m == 0 ? 0 : 2; s.truePeak = m != 1; s.mbOn = s.impactOn = m == 2;
        auto r = run (s, in, fs); const float sp = gainToDb (samplePeak (r.out)), tp = gainToDb (truePeak (r.out));
        snprintf (t, sizeof t, "%-8s os %d TP %d mb/impact %d: sample %.3f true-peak", kStyles[(size_t) st].name, 1 << s.oversampling, s.truePeak, s.mbOn, sp);
        check (samplePeak (r.out) <= ceil * 1.00001f && (! s.truePeak || tp <= -1 + 0.02f), t, tp); } }
    if (section ("Hostile input"))
    { std::mt19937 g (3); std::uniform_real_distribution<float> u (-8, 8); Buf in (2, std::vector<float> (96000)); for (auto& c : in) for (auto& v : c) v = u (g); in[0][5000] = NAN; in[1][6000] = INFINITY;
      Settings s; s.ceilingDb = -1; auto r = run (s, in, fs, 17); const float tp = gainToDb (truePeak (r.out)); check (std::isfinite (tp) && tp < -0.8f, "full-band white noise at +18 dBFS with NaN/Inf, within 0.2 dB", tp); }
    if (section ("Distortion of a steady tone, 6 dB of limiting (Safe should be lowest)"))
    for (double f : { 50.0, 1000.0 }) for (int st = 0; st < 8; ++st)
    { Buf in (2, std::vector<float> (240000)); for (size_t i = 0; i < in[0].size(); ++i) in[0][i] = in[1][i] = (float) std::sin (2 * kPi * f * (double) i / fs);
      Settings s; s.style = st; s.gainDb = 6; auto r = run (s, in, fs); const double d = thd (r.out[0], f, fs, 144000); snprintf (t, sizeof t, "%.0f Hz %-8s residual (dB)", f, kStyles[(size_t) st].name); check (d < (st == 5 ? -30 : -34), t, d); }
    if (section ("Loudness meter: 997 Hz, 0 dBFS, one channel = -3.01 LUFS"))
    { Buf in (2, std::vector<float> (240000)); for (size_t i = 0; i < in[0].size(); ++i) in[0][i] = (float) std::sin (2 * kPi * 997 * (double) i / fs);
      Settings s; s.bypass = true; auto r = run (s, in, fs); check (std::fabs (r.lufs + 3.01) < 0.1, "integrated LUFS", r.lufs); }
    if (section ("Unity gain and audition"))
    { auto in = music (fs, 3, 0.2f); Settings s; s.gainDb = 6; s.unityGain = true; s.style = 1; auto r = run (s, in, fs); check (nullDb (in, r.out, r.lat, 1, 24000) < -10, "unity gain stays level-matched (dB)", nullDb (in, r.out, r.lat, 1, 24000));
      s.gainDb = 0; s.unityGain = false; s.audition = true; auto q = run (s, in, fs); check (nullDb (in, q.out, q.lat, 0, 24000) < -70, "audition is silent when nothing is limited (dB)", nullDb (in, q.out, q.lat, 0, 24000)); }
    if (section ("Punch at matched loudness, -1 dBTP (information)"))
    { auto in = music (fs, 5);
      // Level of the 60 ms after each kick relative to the body between hits, and body spectrum change is ignored.
      auto punch = [&] (const Buf& b, int lat) { double a = 0, s = 0; for (double bt = 3; bt < 9; ++bt) { const size_t k = (size_t) (bt * 60.0 / 128 * fs) + (size_t) lat; for (size_t i = k; i < k + 2880; ++i) a += b[0][i] * b[0][i] / 2880; for (size_t i = k + 9600; i < k + 19200; ++i) s += b[0][i] * b[0][i] / 9600; } return 10 * std::log10 (a / s); };
      printf ("  untouched mix: %.1f dB\n", punch (in, 0));
      std::vector<std::future<std::string>> jobs;
      for (float target : { -8.5f, -7.8f, -7.2f }) for (int m = 0; m < 4; ++m) for (int st : { 0, 5 }) jobs.push_back (std::async (std::launch::deferred, [=, &in, &punch]
      { Settings s; s.ceilingDb = -1; s.style = st; s.mbOn = m == 1; s.impactOn = m >= 2; if (m == 3) { s.impactAmount = 1; s.impactTransients = 0.6f; s.impactClip = 0.8f; }
        float lo = 0, hi = 24; Result r; for (int k = 0; k < 5; ++k) { s.gainDb = 0.5f * (lo + hi); r = run (s, in, fs); (r.lufs < target ? lo : hi) = s.gainDb; }
        char t[200]; snprintf (t, sizeof t, "  target %.1f %-12s %-8s gain %4.1f -> %.2f LUFS, max limiter GR %4.1f dB, punch %.1f dB", target, m == 0 ? "limiter" : m == 1 ? "+multiband" : m == 2 ? "+impact" : "+impact max", kStyles[(size_t) st].name, s.gainDb, r.lufs, r.maxGr, punch (r.out, r.lat)); return std::string (t); }));
      std::atomic<size_t> next { 0 }; std::vector<std::string> res (jobs.size()); std::vector<std::thread> pool;
      for (int k = 0; k < 4; ++k) pool.emplace_back ([&] { for (size_t j; (j = next++) < jobs.size();) res[j] = jobs[j].get(); });
      for (auto& th : pool) th.join(); for (auto& l : res) puts (l.c_str()); }
    if (section ("CPU, % of one core at 48 kHz stereo (information)"))
    { auto in = music (fs, 5); for (int m = 0; m < 9; ++m) { Settings s; s.gainDb = 10; s.oversampling = m < 6 ? m : 2; s.mbOn = m == 6 || m == 8; s.impactOn = m >= 7; auto r = run (s, in, fs, 64); printf ("  %2dx mb %d impact %d: %.1f%%\n", 1 << s.oversampling, s.mbOn, s.impactOn, r.secs / 5 * 100); } }
    if (section ("Other rates and layouts"))
    for (double f : { 44100.0, 96000.0, 192000.0 }) for (int ch : { 1, 6, 12 })
    { auto m = music (f, 1.5); Buf in; for (int c = 0; c < ch; ++c) in.push_back (m[(size_t) (c & 1)]); Settings s; s.gainDb = 12; s.ceilingDb = -1; s.mbOn = s.impactOn = true; s.oversampling = 1; auto r = run (s, in, f, 1000); const float tp = gainToDb (truePeak (r.out)); snprintf (t, sizeof t, "%.0f Hz, %d channels, true peak", f, ch); check (tp <= -0.98f && tp > -3, t, tp); }
    printf ("\n%d failure(s)\n", fails); return fails != 0;
}

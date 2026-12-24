#pragma once
#include "Impact.h"
#include "Limiter.h"
#include "Loudness.h"
#include "Resample.h"

namespace firewall
{
constexpr int kMbBands = 5;

struct Settings
{
    float gainDb = 0, ceilingDb = -0.1f;
    int style = 0;
    float lookaheadMs = 1.5f, attackMs = 120, releaseMs = 250, linkTransients = 0.75f, linkRelease = 1.0f;
    int oversampling = 2;                    // log2: 0..5
    bool truePeak = true, unityGain = false, audition = false, dcFilter = false, bypass = false;
    int ditherBits = 0, noiseShaping = 1;    // 0 bits = off
    bool mbOn = false; int mbBands = 4; float mbLink = 0.0f, mbLookaheadMs = 3.0f;
    std::array<float, kMbBands - 1> crossover { 100, 500, 2500, 8000 };
    std::array<float, kMbBands> mbCeilingDb { -3, -3, -3, -3, -3 }, mbGainDb {}, mbRelease { 1, 1, 1, 1, 1 };
    bool impactOn = false; float impactAmount = 0.6f, impactAdapt = 0.8f, impactTransients = 0.3f, impactSpeed = 0.5f, impactClip = 0.4f;
};

struct Frame { float in, out, gr; };          // one display step, linear peaks and dB of reduction

/*  input -> DC filter -> gain -> [Impact] -> [Multiband] -> oversampled limiter -> true-peak guard
          -> ceiling / unity gain / audition -> dither
    Internally the ceiling is always 1.0; the output level is applied at the end. */
class Engine
{
public:
    void prepare (double sampleRate, int channels, const float* loudnessWeights)
    {
        fs = sampleRate; numCh = std::min (channels, kMaxCh);
        maxOs = fs > 100000 ? 3 : fs > 60000 ? 4 : 5;
        const int sizes[kMaxOsLog2] = { 34, 8, 5, 4, 4 };
        for (int c = 0; c < numCh; ++c)
            for (int s = 0; s < maxOs; ++s)
            { auto& h = hb[(size_t) c][(size_t) s]; h.design (sizes[s], 100); h.prepare (kChunk << s); }
        for (auto& v : work) v.assign ((size_t) (numCh * (kChunk << maxOs)), 0.0f);
        main.prepare (fs, numCh, 1 << maxOs);
        for (auto& b : mbLim) b.prepare (fs, numCh, 1);
        mbSplit.prepare (fs, numCh, kMbBands, 2.0f);
        impact.prepare (fs, numCh);
        guardLook = (int) std::lround (0.0015 * fs);
        for (int c = 0; c < numCh; ++c)
        {
            for (auto* gp : { &guard[(size_t) c], &guard2[(size_t) c] })
            {
            auto& g = *gp;
            g.tp.prepare(); g.outTp.prepare(); g.audio.prepare (guardLook + 128); g.slide.prepare (guardLook + 8); g.a.prepare (guardLook); g.b.prepare (guardLook);
            g.slide.window = guardLook + 3; g.a.setLength (guardLook / 2); g.b.setLength (guardLook - guardLook / 2);
            }
            const int maxLat = 4 * 1024 * 4 * 2 + (int) (0.05 * fs) + 1024;
            raw[(size_t) c].prepare (maxLat); dry[(size_t) c].prepare (maxLat);
        }
        guardRel = onePole (30, fs); smooth = 1 - onePole (15, fs);
        loud.prepare (fs, numCh, loudnessWeights);
        gain = tgtGain; ceil = tgtCeil; primed = false;
        configure();
    }

    // Returns true if the latency or structure changed.
    bool set (const Settings& n)
    {
        const int os = std::clamp (n.oversampling, 0, maxOs);
        const bool structure = os != osLog || n.mbOn != p.mbOn || n.impactOn != p.impactOn || n.mbBands != p.mbBands || n.truePeak != p.truePeak;
        p = n; osLog = os;
        tgtGain = dbToGain (p.gainDb); tgtCeil = dbToGain (p.ceilingDb);
        LimiterSettings l; l.style = kStyles[(size_t) std::clamp (p.style, 0, (int) kStyles.size() - 1)];
        l.lookaheadMs = p.lookaheadMs; l.attackMs = p.attackMs; l.releaseMs = p.releaseMs;
        l.linkTransients = p.linkTransients; l.linkRelease = p.linkRelease;
        l.extraShaveDb = p.impactOn ? p.impactClip * 5.0f : 0.0f;
        if (structure) configure();
        main.set (l);
        l.style.shaveDb = l.extraShaveDb = 0; l.style.transientDb = 0; l.lookaheadMs = p.mbLookaheadMs;
        for (int b = 0; b < kMbBands; ++b)
        {
            auto s = l; s.style.releaseScale *= p.mbRelease[(size_t) b]; s.style.fastReleaseMs *= p.mbRelease[(size_t) b];
            mbLim[(size_t) b].set (s);
        }
        float last = 20;
        for (int i = 0; i < kMbBands - 1; ++i) { last = std::max (last * 1.1f, p.crossover[(size_t) i]); mbSplit.setCrossover (i, last); }
        if (! primed) { mbSplit.designAll(); gain = tgtGain; ceil = tgtCeil; primed = true; }
        impact.set ({ p.impactAmount, p.impactAdapt, p.impactTransients, p.impactSpeed, 1.5f + p.impactClip * 5.0f });
        lift = kStyles[(size_t) std::clamp (p.style, 0, 7)].transientDb;
        return structure;
    }

    void reset() { if (! primed) return; configure(); loud.reset(); peakHold = 0; }   // hosts may call this before prepare()
    int latency() const { return totalLatency; }

    template <typename OnFrame>
    void process (float* const* io, int total, OnFrame&& onFrame)
    {
        int at = 0;
        while (at < total)
        {
            int n = std::min (kChunk, total - at);
            if (p.impactOn) n = std::min (n, impact.room());
            if (p.mbOn)     n = std::min (n, mbSplit.room());
            float* x[kMaxCh]; for (int c = 0; c < numCh; ++c) x[c] = io[c] + at;
            onFrame (step (x, n), n);
            at += n;
        }
    }

    void resetMeters() { resetRequested = true; }
    Loudness loud;
    std::atomic<float> truePeakMax { 0 };                          // linear
    std::array<std::atomic<float>, kMaxCh> outPeak {};             // linear, decaying
    std::array<std::atomic<float>, kMbBands> mbGr {};
    std::array<std::atomic<float>, Impact::kBands> impactGr {};
    int channels() const { return numCh; }

private:
    struct Guard { TruePeakDetector tp, outTp; DelayLine audio; SlidingMax slide; Boxcar a, b; float fast = 0; };
    void configure()
    {
        const int f = 1 << osLog;
        int hi = 0;                                               // resampler delay in top-rate samples
        for (int s = 0; s < osLog; ++s) hi += hb[0][(size_t) s].roundTripLowRate() * (f >> s);
        const int pad = (f - hi % f) % f;
        main.configure (f, pad);
        for (int c = 0; c < numCh; ++c)
        {
            for (int s = 0; s < maxOs; ++s) hb[(size_t) c][(size_t) s].reset();
            for (auto* gp : { &guard[(size_t) c], &guard2[(size_t) c] })
            { auto& g = *gp; g.tp.reset(); g.outTp.reset(); g.audio.clear(); g.slide.clear(); g.a.clear(); g.b.clear(); g.fast = 0; }
            raw[(size_t) c].clear(); dry[(size_t) c].clear(); dcX[(size_t) c] = dcY[(size_t) c] = 0; err[(size_t) c] = {};
        }
        for (auto& b : mbLim) b.configure (1, 0);
        mbSplit.setBands (p.mbBands); mbSplit.reset(); impact.reset(); tFast = tSlow = 0; tGain = 1;
        guardDelay = guardLook + 1 + (p.truePeak ? TruePeakDetector::kDelay : 0);
        totalLatency = main.baseLatency() + (hi + pad) / f + guardDelay * (p.truePeak ? 2 : 1)
                     + (p.impactOn ? impact.latency() : 0) + (p.mbOn ? mbSplit.latency() + mbLim[0].baseLatency() : 0);
        fade = 0;
    }

    Frame step (float* const* x, int n)
    {
        if (resetRequested.exchange (false)) { loud.reset(); peakHold = 0; }
        const float dcR = (float) (1 - 2 * kPi * 4.0 / fs);
        std::array<float, kChunk> gains, ceils;
        for (int i = 0; i < n; ++i) { gain += (tgtGain - gain) * smooth; ceil += (tgtCeil - ceil) * smooth; gains[(size_t) i] = gain; ceils[(size_t) i] = ceil; }
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < n; ++i)
            {
                float v = x[c][i]; if (! std::isfinite (v)) v = 0;
                raw[(size_t) c].push (v);
                if (p.dcFilter) { const float y = v - dcX[(size_t) c] + dcR * dcY[(size_t) c]; dcX[(size_t) c] = v; dcY[(size_t) c] = y; v = y; }
                v *= gains[(size_t) i] / ceils[(size_t) i];
                dry[(size_t) c].push (v); x[c][i] = v;
            }
        if (p.impactOn)
        {
            impact.process (x, n);
            const auto r = impact.reduction(); for (size_t b = 0; b < r.size(); ++b) impactGr[b] = r[b];
        }
        if (p.mbOn) multiband (x, n);
        if (lift > 0) liftTransients (x, n);

        // oversampled limiter
        const int f = 1 << osLog; float* top[kMaxCh];
        for (int c = 0; c < numCh; ++c)
        {
            float* a = &work[0][(size_t) (c * (kChunk << maxOs))]; float* b = &work[1][(size_t) (c * (kChunk << maxOs))];
            std::copy (x[c], x[c] + n, a);
            for (int s = 0; s < osLog; ++s) { hb[(size_t) c][(size_t) s].upsample (a, b, n << s); std::swap (a, b); }
            top[c] = a;
        }
        main.detect (top, n * f);
        float gr = main.apply (top, n * f);
        for (int c = 0; c < numCh; ++c)
        {
            float* a = top[c]; float* b = a == &work[0][(size_t) (c * (kChunk << maxOs))] ? &work[1][(size_t) (c * (kChunk << maxOs))] : &work[0][(size_t) (c * (kChunk << maxOs))];
            for (int s = osLog - 1; s >= 0; --s) { hb[(size_t) c][(size_t) s].downsample (a, b, n << s); std::swap (a, b); }
            std::copy (a, a + n, x[c]);
        }
        gr += guardStage (guard, x, n);
        if (p.truePeak) gr += guardStage (guard2, x, n);   // changing the gain can move peaks slightly, so check again

        // output
        Frame fr { 0, 0, gr };
        const float scale = p.ditherBits ? std::ldexp (1.0f, p.ditherBits - 1) : 0;
        const float fadeInc = (float) (1.0 / (0.01 * fs));
        for (int i = 0; i < n; ++i)
        {
            fade = std::min (1.0f, fade + fadeInc);
            const float ce = ceils[(size_t) i], unity = p.unityGain ? 1.0f / gains[(size_t) i] : 1.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const int back = totalLatency + n - 1 - i;
                const float d = dry[(size_t) c].read (back);
                float y = x[c][i];
                fr.in = std::max (fr.in, std::fabs (d) * ce); fr.out = std::max (fr.out, std::fabs (y) * ce);
                if (p.bypass) { x[c][i] = raw[(size_t) c].read (back); continue; }
                if (p.audition) y = d - y;
                y *= ce * unity * fade;
                if (scale > 0) y = quantise (y, c, scale);
                x[c][i] = y;
            }
        }
        loud.process (x, n);
        for (int c = 0; c < numCh; ++c)
        {
            float pk = 0; auto& g = guard[(size_t) c];
            for (int i = 0; i < n; ++i) { pk = std::max (pk, std::fabs (x[c][i])); peakHold = std::max (peakHold, g.outTp.process (x[c][i])); }
            const float was = outPeak[(size_t) c].load();
            outPeak[(size_t) c] = std::max (pk, was * (1.0f - (float) (n / (0.35 * fs))));
        }
        truePeakMax = peakHold;
        return fr;
    }

    void multiband (float* const* x, int n)
    {
        mbSplit.process (x, n);
        const int B = p.mbBands; float* ptr[kMbBands][kMaxCh]; float thr[kMbBands];
        for (int b = 0; b < B; ++b)
        {
            thr[b] = dbToGain (p.mbCeilingDb[(size_t) b]); const float k = 1.0f / thr[b];
            for (int c = 0; c < numCh; ++c)
            {
                ptr[b][c] = bandBuf[(size_t) b][(size_t) c].data(); const float* s = mbSplit.band (b, c);
                for (int i = 0; i < n; ++i) ptr[b][c][i] = s[i] * k;
            }
            mbLim[(size_t) b].detect (ptr[b], n);
        }
        if (p.mbLink > 0)
            for (int c = 0; c < numCh; ++c) for (int i = 0; i < n; ++i)
            {
                const size_t j = (size_t) (c * mbLim[0].stride + i); float f = 0, s = 0;
                for (int b = 0; b < B; ++b) { f = std::max (f, mbLim[(size_t) b].fastDemand[j]); s = std::max (s, mbLim[(size_t) b].slowDemand[j]); }
                for (int b = 0; b < B; ++b)
                {
                    auto& u = mbLim[(size_t) b].fastDemand[j]; u += p.mbLink * (f - u);
                    auto& v = mbLim[(size_t) b].slowDemand[j]; v += p.mbLink * (s - v);
                }
            }
        for (int c = 0; c < numCh; ++c) std::fill (x[c], x[c] + n, 0.0f);
        for (int b = 0; b < B; ++b)
        {
            mbGr[(size_t) b] = mbLim[(size_t) b].apply (ptr[b], n);
            const float target = dbToGain (p.mbGainDb[(size_t) b]) * thr[b]; const float inc = (target - mbOut[(size_t) b]) / (float) n;
            for (int i = 0; i < n; ++i) { mbOut[(size_t) b] += inc; for (int c = 0; c < numCh; ++c) x[c][i] += ptr[b][c][i] * mbOut[(size_t) b]; }
        }
    }

    void liftTransients (float* const* x, int n)
    {
        const float fa = 1 - onePole (0.3, fs), fr = 1 - onePole (20, fs), sa = 1 - onePole (25, fs), sr = 1 - onePole (150, fs), gs = 1 - onePole (0.5, fs);
        for (int i = 0; i < n; ++i)
        {
            float m = 0; for (int c = 0; c < numCh; ++c) m = std::max (m, std::fabs (x[c][i]));
            tFast += (m - tFast) * (m > tFast ? fa : fr); tSlow += (m - tSlow) * (m > tSlow ? sa : sr);
            const float ratio = tFast / (tSlow + 1.0e-4f);
            const float want = 1.0f + (dbToGain (lift) - 1.0f) * std::clamp ((ratio - 1.2f) * 0.6f, 0.0f, 1.0f);
            tGain += (want - tGain) * gs;
            for (int c = 0; c < numCh; ++c) x[c][i] *= tGain;
        }
    }

    // Catches what is left after resampling: inter-sample peaks when True Peak is on, sample peaks otherwise.
    float guardStage (std::array<Guard, kMaxCh>& gs, float* const* x, int n)
    {
        const float limit = p.truePeak ? 0.9943f : 1.0f; float most = 0;      // 0.05 dB margin
        for (int i = 0; i < n; ++i)
        {
            float dem[kMaxCh], top = 0;
            for (int c = 0; c < numCh; ++c)
            {
                auto& g = gs[(size_t) c]; g.audio.push (x[c][i]);
                const float m = p.truePeak ? g.tp.process (x[c][i]) : std::fabs (x[c][i]);
                dem[c] = m > limit ? 20.0f * std::log10 (m / limit) : 0.0f; top = std::max (top, dem[c]);
            }
            for (int c = 0; c < numCh; ++c)
            {
                auto& g = gs[(size_t) c]; const float h = g.slide.process (top);
                g.fast = h >= g.fast ? h : h + (g.fast - h) * guardRel; if (g.fast < 1e-6f) g.fast = 0;
                const float r = std::max (0.0f, g.b.process (g.a.process (g.fast))); most = std::max (most, r);
                float y = g.audio.read (guardDelay); if (r > 1e-6f) y *= reductionToGain (r);
                x[c][i] = std::clamp (y, -1.0f, 1.0f);
            }
        }
        return most;
    }

    inline float rnd() { seed = seed * 1664525u + 1013904223u; return (float) (seed >> 8) * (1.0f / 16777216.0f); }
    float quantise (float y, int c, float scale)
    {
        auto& e = err[(size_t) c]; double v = (double) y * scale;
        if (p.noiseShaping == 1) v -= e[0];
        else if (p.noiseShaping == 2) v -= 1.6 * e[0] - 0.8 * e[1] + 0.15 * e[2];
        const double q = std::floor (v + (double) rnd() - (double) rnd() + 0.5);
        e[2] = e[1]; e[1] = e[0]; e[0] = (float) std::clamp (q - v, -2.0, 2.0);
        return (float) (q / scale);
    }

    Settings p; double fs = 48000; int numCh = 2, osLog = 2, maxOs = 5, guardLook = 72, guardDelay = 0, totalLatency = 0;
    std::array<std::array<HalfBand, kMaxOsLog2>, kMaxCh> hb; std::array<std::vector<float>, 2> work;
    TwoStageLimiter main; std::array<TwoStageLimiter, kMbBands> mbLim; BandSplitter mbSplit; Impact impact;
    std::array<std::array<std::array<float, kChunk>, kMaxCh>, kMbBands> bandBuf {}; std::array<float, kMbBands> mbOut { 1, 1, 1, 1, 1 };
    std::array<Guard, kMaxCh> guard, guard2; std::array<DelayLine, kMaxCh> raw, dry;
    std::array<float, kMaxCh> dcX {}, dcY {}; std::array<std::array<float, 3>, kMaxCh> err {};
    float guardRel = 0, smooth = 0, gain = 1, ceil = 1, tgtGain = 1, tgtCeil = 1, fade = 0, lift = 0, tFast = 0, tSlow = 0, tGain = 1, peakHold = 0;
    bool primed = false; uint32_t seed = 22222; std::atomic<bool> resetRequested { false };
};
}

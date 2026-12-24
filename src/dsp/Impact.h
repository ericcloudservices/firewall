#pragma once
#include "BandSplitter.h"

namespace firewall
{
struct ImpactSettings { float amount = 0.6f, adapt = 0.8f, transients = 0.3f, speed = 0.5f, headroomDb = 3.0f; };

/*  Loudness stage. Splits the signal into 20 ear-spaced bands and, whenever the mix would hit the
    ceiling, takes level only from the bands that are causing it, down to a common "water line".
    Everything below the line keeps its level. Onsets in each band can be lifted to keep hits audible. */
class Impact
{
public:
    static constexpr int kBands = 20;
    void prepare (double sampleRate, int channels)
    {
        fs = sampleRate; numCh = channels; split.prepare (fs, numCh, kBands, 4.0f);
        const double top = mel (std::min (20000.0, fs * 0.44)), low = mel (60.0);
        for (int i = 0; i < kBands - 1; ++i) split.setCrossover (i, (float) invMel (low + (top - low) * i / (kBands - 1)));
        split.designAll();
        step = fs > 100000 ? 64 : fs > 60000 ? 32 : 16;
        ahead = 8 * step;
        for (auto& d : lines) d.prepare (ahead + 4);
        reset();
    }
    void reset()
    {
        split.reset(); for (auto& d : lines) d.clear();
        for (auto& b : st) b = {};
        count = 0; total = 0; wide = 0;
    }
    int latency() const { return split.latency() + ahead; }
    int room() const { return split.room(); }
    void set (const ImpactSettings& s)
    {
        p = s; const double r = fs / step;
        const double rel = 250.0 * std::pow (0.1, (double) s.speed);      // 250 ms .. 25 ms
        relC = onePole (rel, r); attC = 1 - onePole (30.0, r); fastAttC = 1 - onePole (1.2, r); gRelC = 1 - onePole (rel, r);
        fastA = 1 - onePole (0.7, r); fastR = 1 - onePole (25, r); slowA = 1 - onePole (30, r); slowR = 1 - onePole (120, r);
    }
    void process (float* const* x, int n)
    {
        split.process (x, n);
        for (int i = 0; i < n; ++i)
        {
            float sums[kMaxCh] {};
            for (int b = 0; b < kBands; ++b)
            {
                auto& s = st[(size_t) b]; s.g += s.inc;
                for (int c = 0; c < numCh; ++c)
                {
                    const float v = split.band (b, c)[i];
                    auto& d = lines[(size_t) (b * kMaxCh + c)];
                    sums[c] += v; s.peak = std::max (s.peak, std::fabs (v));
                    d.push (v);
                    const float y = d.read (ahead) * s.g;
                    if (b == 0) x[c][i] = y; else x[c][i] += y;
                }
            }
            for (int c = 0; c < numCh; ++c) wide = std::max (wide, std::fabs (sums[c]));
            if (++count >= step) { count = 0; update(); }
        }
    }
    std::array<float, kBands> reduction() const { std::array<float, kBands> r {}; for (int b = 0; b < kBands; ++b) r[(size_t) b] = st[(size_t) b].gr; return r; }

private:
    static double mel (double f) { return 2595 * std::log10 (1 + f / 700); }
    static double invMel (double m) { return 700 * (std::pow (10.0, m / 2595) - 1); }
    void update()
    {
        total = std::max (wide, total * relC); wide = 0;
        float energy = 0;
        for (auto& b : st)
        {
            b.env = std::max (b.peak, b.env * relC);
            b.fast += (b.peak - b.fast) * (b.peak > b.fast ? fastA : fastR);
            b.slow += (b.peak - b.slow) * (b.peak > b.slow ? slowA : slowR);
            b.peak = 0; energy += b.env * b.env;
        }
        const float overDb = total > 1.0f ? std::min (18.0f, gainToDb (total)) * p.amount : 0.0f;
        float line = 1.0e9f;
        if (overDb > 0.01f)
        {
            const float target = energy * dbToGain (-2.0f * overDb);
            float lo = 0, hi = std::sqrt (energy);
            for (int k = 0; k < 14; ++k)
            {
                const float mid = 0.5f * (lo + hi); float e = 0;
                for (auto& b : st) { const float v = std::min (b.env, mid); e += v * v; }
                (e > target ? hi : lo) = mid;
            }
            line = hi;
        }
        for (auto& b : st)
        {
            float want = 0;
            if (overDb > 0.01f)
            {
                const float cut = b.env > line ? std::min (gainToDb (b.env / line), overDb + 8.0f) : 0.0f;
                want = overDb + std::clamp (cut - overDb, -3.0f, 2.25f) * p.adapt;   // bounded, so the mix keeps its tonal balance
            }
            // A hit may pass by headroomDb (the clipper takes that part); anything beyond is caught at once.
            const float urgent = want - p.headroomDb;
            if (urgent > b.gr) b.gr += (urgent - b.gr) * fastAttC;
            b.gr += (want - b.gr) * (want > b.gr ? attC : gRelC);
            float lift = 0;
            if (p.transients > 0 && b.fast > 1.0e-4f)
                lift = p.transients * std::clamp ((gainToDb (b.fast / (b.slow + 1.0e-5f)) - 1.5f) * 0.7f, 0.0f, 7.0f);
            b.inc = (dbToGain (lift - b.gr) - b.g) / (float) step;
        }
    }
    struct Band { float peak = 0, env = 0, fast = 0, slow = 0, gr = 0, g = 1, inc = 0; };
    BandSplitter split; std::array<Band, kBands> st; std::array<DelayLine, (size_t) kBands * kMaxCh> lines;
    ImpactSettings p; double fs = 48000; int numCh = 2, step = 16, ahead = 128, count = 0;
    float total = 0, wide = 0, relC = 0, attC = 0, fastAttC = 0, gRelC = 0, fastA = 0, fastR = 0, slowA = 0, slowR = 0;
};
}

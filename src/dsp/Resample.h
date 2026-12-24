#pragma once
#include "Util.h"

namespace firewall
{
// One 2x stage: linear-phase half-band FIR, polyphase.
class HalfBand
{
public:
    void design (int m, double attenuationDb)   // length 4m+3
    {
        const int centre = 2 * m + 1;
        const double beta = 0.1102 * (attenuationDb - 8.7);
        half.clear(); double sum = 0;
        for (int k = 1; k <= centre; k += 2)
        {
            const double r = (double) k / (centre + 1);
            const double v = std::sin (kPi * k / 2) / (kPi * k) * besselI0 (beta * std::sqrt (1 - r * r)) / besselI0 (beta);
            half.push_back ((float) v); sum += 2 * v;
        }
        taps.assign (half.size() * 2, 0.0f);
        const size_t h = half.size();
        for (size_t i = 0; i < h; ++i) { const float v = (float) (half[i] * 0.5 / sum); taps[h + i] = v; taps[h - 1 - i] = v; }
        order = (int) taps.size(); mid = m;       // branch delays at the low rate
    }
    int roundTripLowRate() const { return 2 * mid + 1; }
    void prepare (int maxIn)
    {
        for (auto* v : { &up, &downA, &downB }) v->assign ((size_t) (maxIn + order + 4), 0.0f);
    }
    void reset() { for (auto* v : { &up, &downA, &downB }) std::fill (v->begin(), v->end(), 0.0f); }

    void upsample (const float* in, float* out, int n)
    {
        std::copy (in, in + n, up.begin() + order);
        for (int i = 0; i < n; ++i)
        {
            const float* p = &up[(size_t) (i + 1)];
            float a = 0; for (int k = 0; k < order; ++k) a += p[k] * taps[(size_t) k];
            out[2 * i] = 2.0f * a;
            out[2 * i + 1] = up[(size_t) (order + i - mid)];
        }
        std::copy (up.begin() + n, up.begin() + n + order, up.begin());
    }
    void downsample (const float* in, float* out, int n)   // n = output samples
    {
        for (int i = 0; i < n; ++i) { downA[(size_t) (order + i)] = in[2 * i]; downB[(size_t) (order + i)] = in[2 * i + 1]; }
        for (int i = 0; i < n; ++i)
        {
            const float* p = &downA[(size_t) (i + 1)];
            float a = 0; for (int k = 0; k < order; ++k) a += p[k] * taps[(size_t) k];
            out[i] = a + 0.5f * downB[(size_t) (order + i - mid - 1)];
        }
        std::copy (downA.begin() + n, downA.begin() + n + order, downA.begin());
        std::copy (downB.begin() + n, downB.begin() + n + order, downB.begin());
    }
private:
    std::vector<float> half, taps, up, downA, downB; int order = 0, mid = 0;
};

// Interpolates between samples to find inter-sample peaks (8x).
class TruePeakDetector
{
public:
    static constexpr int kTaps = 64, kPhases = 8, kDelay = kTaps / 2;
    void prepare()
    {
        for (int p = 1; p < kPhases; ++p)
        {
            double sum = 0;
            for (int k = 0; k < kTaps; ++k)
            {
                const double t = (k - (kTaps / 2 - 1)) - (double) p / kPhases;
                const double r = t / (kTaps / 2);
                const double win = std::fabs (r) < 1 ? besselI0 (7.0 * std::sqrt (1 - r * r)) / besselI0 (7.0) : 0;
                const double v = (std::fabs (t) < 1e-9 ? 1.0 : std::sin (kPi * t) / (kPi * t)) * win;
                c[(size_t) p][(size_t) k] = (float) v; sum += v;
            }
            for (auto& v : c[(size_t) p]) v = (float) (v / sum);
        }
        reset();
    }
    void reset() { h.fill (0); w = 0; }
    // Largest magnitude from sample n-kDelay up to (not including) the one after it.
    inline float process (float x)
    {
        w = (w + 1) % kTaps; h[(size_t) w] = h[(size_t) (w + kTaps)] = x;
        const float* p = &h[(size_t) (w + 1)];           // oldest first
        float m = std::fabs (p[kTaps / 2 - 1]);
        for (int ph = 1; ph < kPhases; ++ph)
        {
            float a = 0; const float* q = c[(size_t) ph].data();
            for (int k = 0; k < kTaps; ++k) a += p[k] * q[k];
            m = std::max (m, std::fabs (a));
        }
        return m;
    }
private:
    std::array<std::array<float, kTaps>, kPhases> c {}; std::array<float, 2 * kTaps + 1> h {}; int w = 0;
};
}

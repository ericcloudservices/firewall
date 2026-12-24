#pragma once
#include "Util.h"

namespace firewall
{
// ITU-R BS.1770 / EBU R128 loudness: momentary, short-term, gated integrated and range.
class Loudness
{
public:
    void prepare (double fs, int channels, const float* channelWeights)
    {
        numCh = channels; block = (int) std::lround (fs * 0.1);
        for (int c = 0; c < kMaxCh; ++c) weight[(size_t) c] = c < channels ? channelWeights[c] : 0.0f;
        {   // high shelf
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (kPi * f0 / fs), Vh = std::pow (10.0, G / 20), Vb = std::pow (Vh, 0.4996667741545416), a = 1 + K / Q + K * K;
            s1 = { (Vh + Vb * K / Q + K * K) / a, 2 * (K * K - Vh) / a, (Vh - Vb * K / Q + K * K) / a, 2 * (K * K - 1) / a, (1 - K / Q + K * K) / a };
        }
        {   // high-pass
            const double f0 = 38.13547087602444, Q = 0.5003270373238773, K = std::tan (kPi * f0 / fs), a = 1 + K / Q + K * K;
            s2 = { 1, -2, 1, 2 * (K * K - 1) / a, (1 - K / Q + K * K) / a };
        }
        reset();
    }
    void reset()
    {
        z = {}; ring.fill (0); acc = 0; count = 0; filled = 0; w = 0; histE.fill (0); histN.fill (0); rangeN.fill (0);
        momentary = shortTerm = integrated = -100; range = 0;
    }
    void process (const float* const* x, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < numCh; ++c)
            {
                if (weight[(size_t) c] <= 0.0f) continue;
                auto& q = z[(size_t) c];
                const double a = tick (s1, q[0], q[1], x[c][i]), b = tick (s2, q[2], q[3], a);
                acc += weight[(size_t) c] * b * b;
            }
            if (++count == block) { count = 0; finish(); }
        }
    }
    std::atomic<float> momentary { -100 }, shortTerm { -100 }, integrated { -100 }, range { 0 };
private:
    using Co = std::array<double, 5>;
    static inline double tick (const Co& c, double& z1, double& z2, double x)
    { const double y = c[0] * x + z1; z1 = c[1] * x - c[3] * y + z2; z2 = c[2] * x - c[4] * y; return y; }
    static double lufs (double e) { return e > 1e-12 ? -0.691 + 10 * std::log10 (e) : -120; }
    static int bin (double l) { return std::clamp ((int) ((l + 70) * 10), 0, 899); }
    double mean (int n) const { double s = 0; for (int i = 0; i < n; ++i) s += ring[(size_t) ((w - i + 30) % 30)]; return s / n; }
    void finish()
    {
        w = (w + 1) % 30; ring[(size_t) w] = acc / block; acc = 0; filled = std::min (30, filled + 1);
        if (filled >= 4)
        {
            const double e = mean (4), l = lufs (e); momentary = (float) l;
            if (l > -70) { histE[(size_t) bin (l)] += e; ++histN[(size_t) bin (l)]; }
            integrated = (float) gated (histE, histN);
        }
        if (filled >= 30)
        {
            const double l = lufs (mean (30)); shortTerm = (float) l;
            if (l > -70) ++rangeN[(size_t) bin (l)];
            updateRange();
        }
    }
    static double gated (const std::array<double, 900>& e, const std::array<int64_t, 900>& n)
    {
        double s = 0; int64_t k = 0; for (size_t i = 0; i < 900; ++i) { s += e[i]; k += n[i]; }
        if (! k) return -100;
        const int from = bin (lufs (s / (double) k) - 10); s = 0; k = 0;
        for (size_t i = (size_t) from; i < 900; ++i) { s += e[i]; k += n[i]; }
        return k ? lufs (s / (double) k) : -100;
    }
    void updateRange()
    {
        double s = 0; int64_t k = 0;
        for (size_t i = 0; i < 900; ++i) { s += (double) rangeN[i] * std::pow (10.0, ((double) i / 10 - 70 + 0.691) / 10); k += rangeN[i]; }
        if (! k) return;
        const size_t from = (size_t) bin (lufs (s / (double) k) - 20); k = 0;
        for (size_t i = from; i < 900; ++i) k += rangeN[i];
        int64_t a = 0; double lo = 0, hi = 0; bool gotLo = false;
        for (size_t i = from; i < 900; ++i)
        {
            a += rangeN[i];
            if (! gotLo && (double) a >= 0.10 * (double) k) { lo = (double) i; gotLo = true; }
            if ((double) a >= 0.95 * (double) k) { hi = (double) i; break; }
        }
        range = (float) ((hi - lo) / 10);
    }
    int numCh = 2, block = 4800, count = 0, filled = 0, w = 0; double acc = 0; Co s1 {}, s2 {};
    std::array<float, kMaxCh> weight {}; std::array<std::array<double, 4>, kMaxCh> z {}; std::array<double, 30> ring {};
    std::array<double, 900> histE {}; std::array<int64_t, 900> histN {}, rangeN {};
};
}

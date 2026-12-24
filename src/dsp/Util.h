#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firewall
{
constexpr int kMaxCh = 16;
constexpr int kChunk = 32;          // base-rate samples handled per internal step
constexpr int kMaxOsLog2 = 5;       // 32x
constexpr double kPi = 3.14159265358979323846;

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return g > 1.0e-10f ? 20.0f * std::log10 (g) : -200.0f; }

// 2^x for x <= 0, relative error around 2e-7.
inline float fastExp2 (float x)
{
    if (x < -100.0f) return 0.0f;
    const float fl = std::floor (x);
    const float f = x - fl;
    const float p = 1.0f + f * (0.693147180f + f * (0.240226507f + f * (0.0555041087f
                  + f * (0.00961812911f + f * (0.00133335581f + f * 0.000154035304f)))));
    const int32_t bits = ((int32_t) fl + 127) << 23;
    float s; std::memcpy (&s, &bits, 4);
    return p * s;
}
// Gain for a (positive) amount of reduction in dB.
inline float reductionToGain (float db) { return fastExp2 (-db * 0.166096405f); }

inline int nextPow2 (int n) { int p = 1; while (p < n) p <<= 1; return p; }
inline float onePole (double ms, double rate) { return (float) std::exp (-1.0 / std::max (1.0e-9, ms * 0.001 * rate)); }

inline double besselI0 (double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 40; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
    return s;
}

struct DelayLine
{
    std::vector<float> buf; int mask = 0, w = 0;
    void prepare (int maxDelay) { const int n = nextPow2 (maxDelay + 2); buf.assign ((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    inline void push (float x) { w = (w + 1) & mask; buf[(size_t) w] = x; }
    inline float read (int d) const { return buf[(size_t) ((w - d) & mask)]; }
};

// Maximum of the most recent `window` values, O(1) amortised.
struct SlidingMax
{
    std::vector<float> v; std::vector<int64_t> t; int mask = 0; int64_t head = 0, tail = 0, now = 0; int window = 1;
    void prepare (int maxWindow) { const int n = nextPow2 (maxWindow + 2); v.assign ((size_t) n, 0); t.assign ((size_t) n, 0); mask = n - 1; clear(); }
    void clear() { head = tail = now = 0; }
    inline float process (float x)
    {
        while (tail > head && v[(size_t) ((tail - 1) & mask)] <= x) --tail;
        v[(size_t) (tail & mask)] = x; t[(size_t) (tail & mask)] = now; ++tail;
        while (t[(size_t) (head & mask)] <= now - window) ++head;
        ++now;
        return v[(size_t) (head & mask)];
    }
};

struct Boxcar
{
    std::vector<float> buf; int mask = 0, w = 0, len = 1; double sum = 0;
    void prepare (int maxLen) { const int n = nextPow2 (maxLen + 2); buf.assign ((size_t) n, 0.0f); mask = n - 1; clear(); }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); sum = 0; w = 0; }
    void setLength (int l)
    {
        l = std::clamp (l, 1, mask);
        if (l == len) return;
        len = l; sum = 0;
        for (int i = 0; i < len; ++i) sum += buf[(size_t) ((w - i) & mask)];
    }
    inline float process (float x)
    {
        w = (w + 1) & mask;
        sum += (double) x - (double) buf[(size_t) ((w - len) & mask)];
        buf[(size_t) w] = x;
        return (float) (sum / len);
    }
};
}

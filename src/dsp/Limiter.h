#pragma once
#include "Util.h"

namespace firewall
{
// Behaviour of a limiting style. These values are FireWall's own tuning.
struct Style
{
    const char* name;
    const char* hint;
    float fastReleaseMs;   // recovery of the transient stage
    float kneeDb;          // soft knee width
    float attackScale;     // multiplies the Attack control
    float releaseScale;    // multiplies the Release control
    float adapt;           // how much bursts speed the release up
    float shaveDb;         // transient peak that may be soft-clipped instead of ducked
    float windowSplit;     // attack curve: 0.5 = smoothest, towards 1 = more linear
    float transientDb;     // transient lift ahead of the limiter
};

inline constexpr std::array<Style, 8> kStyles {{
    { "Modern",   "All-purpose loudness, the best starting point",      9.0f, 0.4f, 1.0f, 0.8f, 1.0f, 0.5f, 0.55f, 0.0f },
    { "Clear",    "Least colour, for masters that are already balanced", 28.0f, 0.8f, 0.8f, 1.2f, 0.6f, 0.0f, 0.50f, 0.0f },
    { "Punch",    "Lets hits through, slow to clamp down",               6.0f, 0.3f, 2.2f, 0.7f, 0.8f, 1.0f, 0.65f, 0.0f },
    { "Lively",   "Lifts transients before limiting them",               9.0f, 0.4f, 1.6f, 0.8f, 0.9f, 0.7f, 0.60f, 2.5f },
    { "Balanced", "Middle ground between clean and loud",               14.0f, 0.5f, 1.0f, 1.0f, 0.7f, 0.3f, 0.55f, 0.0f },
    { "Hard",     "Loudest and most forward, for dense EDM and rock",    3.0f, 0.1f, 1.4f, 0.4f, 1.2f, 1.6f, 0.75f, 0.0f },
    { "Glue",     "Soft-kneed, audible bus compression",                20.0f, 3.0f, 0.3f, 1.3f, 0.3f, 1.0f, 0.55f, 0.0f },
    { "Safe",     "Lowest distortion, for delicate material",           60.0f, 0.8f, 0.4f, 1.6f, 0.2f, 0.0f, 0.50f, 0.0f },
}};

struct LimiterSettings
{
    Style style = kStyles[0];
    float lookaheadMs = 1.5f, attackMs = 120.0f, releaseMs = 250.0f;
    float linkTransients = 0.75f, linkRelease = 1.0f;   // 0..1
    float extraShaveDb = 0.0f;
};

/*  Two-stage look-ahead limiter with a ceiling of 1.0.

    Transient stage: the reduction each peak needs is held over the look-ahead window and
    smoothed by two moving averages whose total length equals that window, so the gain is
    guaranteed to have arrived when the peak does.
    Release stage: a slower envelope that only takes over while limiting is sustained. Short
    hits recover quickly, long passages are held steady, and that keeps bass clean.
    The larger of the two reductions is applied. */
class TwoStageLimiter
{
public:
    void prepare (double baseRate, int channels, int maxFactor)
    {
        base = baseRate; numCh = channels;
        maxLook = (int) std::ceil (0.005 * base);
        const int m = (maxLook + 2) * maxFactor + 4096;
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];
            s.audio.prepare (m); s.slide.prepare (m); s.a.prepare (m); s.b.prepare (m);
            s.sustain.prepare ((int) (0.026 * base)); s.sustain.window = std::max (1, (int) (0.025 * base));   // spans half a cycle of 20 Hz
        }
        for (auto* v : { &fastDemand, &slowDemand }) v->assign ((size_t) (numCh * kChunk * maxFactor), 0.0f);
        stride = kChunk * maxFactor;
        configure (1, 0);
    }
    // extraDelay is in oversampled samples and pads the total latency to a whole base sample.
    void configure (int f, int extraDelay)
    {
        factor = f; delay = maxLook * f + extraDelay; reset(); dirty = true;
    }
    int baseLatency() const { return maxLook; }

    void reset()
    {
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];
            s.audio.clear(); s.slide.clear(); s.a.clear(); s.b.clear(); s.sustain.clear();
            s.fast = s.slow = s.hold = s.avg = 0;
        }
    }

    void set (const LimiterSettings& n)
    {
        const double fs = base * factor;
        look = std::clamp ((int) std::lround (n.lookaheadMs * 0.001 * fs), 2, maxLook * factor);
        const int la = std::clamp ((int) std::lround (look * n.style.windowSplit), 1, look - 1);
        for (int c = 0; c < numCh; ++c)
        {
            ch[(size_t) c].slide.window = look + 1;
            ch[(size_t) c].a.setLength (la);
            ch[(size_t) c].b.setLength (look - la);
        }
        linkT = n.linkTransients; linkR = n.linkRelease;
        knee = n.style.kneeDb; kneeStart = dbToGain (-knee * 0.5f);
        shave = n.style.shaveDb + n.extraShaveDb;
        clipMax = dbToGain (shave);
        clipStart = std::max (1.0f - 0.5f * (clipMax - 1.0f), 0.72f);
        clipPow = shave > 0.001f ? (clipMax - clipStart) / (1.0f - clipStart) : 1.0f;
        fastC = onePole (n.style.fastReleaseMs, fs);
        attC = 1.0f - onePole (n.attackMs * n.style.attackScale, base);
        relRate = 1.0f / (float) (std::max (1.0f, n.releaseMs * n.style.releaseScale) * 0.001 * base);
        avgC = 1.0f - onePole (1500.0, base);
        adapt = n.style.adapt;
    }

    // Step 1: work out how much reduction each channel needs. n is in oversampled samples.
    void detect (float* const* x, int n)
    {
        for (int c = 0; c < numCh; ++c)
        {
            float* f = &fastDemand[(size_t) (c * stride)];
            float* s = &slowDemand[(size_t) (c * stride)];
            auto& d = ch[(size_t) c];
            const int wait = delay - look;
            for (int i = 0; i < n; ++i)
            {
                d.audio.push (x[c][i]);
                const float m = std::fabs (d.audio.read (wait));
                if (m <= kneeStart) { f[i] = s[i] = 0.0f; continue; }
                const float over = 20.0f * std::log10 (m);
                s[i] = curve (over); f[i] = curve (over - shave);
            }
        }
        if (numCh > 1)
            for (int i = 0; i < n; ++i)
            {
                float mf = 0, ms = 0;
                for (int c = 0; c < numCh; ++c) { mf = std::max (mf, fastDemand[(size_t) (c * stride + i)]); ms = std::max (ms, slowDemand[(size_t) (c * stride + i)]); }
                if (ms <= 0.0f) continue;
                for (int c = 0; c < numCh; ++c)
                {
                    auto& a = fastDemand[(size_t) (c * stride + i)]; a += linkT * (mf - a);
                    auto& b = slowDemand[(size_t) (c * stride + i)]; b += linkR * (ms - b);
                }
            }
    }

    // Step 2: turn that into gain and write the limited signal. Returns the largest reduction (dB).
    float apply (float* const* x, int n)
    {
        float maxGr = 0;
        for (int c = 0; c < numCh; ++c)
        {
            auto& d = ch[(size_t) c];
            const float* f = &fastDemand[(size_t) (c * stride)];
            const float* s = &slowDemand[(size_t) (c * stride)];
            for (int i = 0; i < n; i += factor)
            {
                float peak = 0;
                for (int k = 0; k < factor; ++k) peak = std::max (peak, s[i + k]);
                d.hold = d.sustain.process (peak);
                d.avg += (d.hold - d.avg) * avgC;
                if (d.hold > d.slow) d.slow += (d.hold - d.slow) * attC;
                else
                {
                    const float burst = std::clamp ((d.slow - d.avg) * 0.33f, 0.0f, 3.0f);
                    d.slow += (d.hold - d.slow) * std::min (1.0f, relRate * (1.0f + adapt * burst));
                }
                for (int k = 0; k < factor; ++k)
                {
                    const float h = d.slide.process (f[i + k]);
                    d.fast = h >= d.fast ? h : h + (d.fast - h) * fastC;
                    if (d.fast < 1.0e-6f) d.fast = 0;
                    const float gr = std::max (0.0f, d.b.process (d.a.process (std::max (d.fast, d.slow))));
                    maxGr = std::max (maxGr, gr);
                    // look is counted inclusively, so the audio tap sits exactly at the end of the window
                    float y = d.audio.read (delay + n - 1 - (i + k));
                    if (gr > 1.0e-6f) y *= reductionToGain (gr);
                    x[c][i + k] = clip (y);
                }
            }
        }
        return maxGr;
    }

    std::vector<float> fastDemand, slowDemand;  // public so bands can be linked to each other
    int stride = 0;

private:
    inline float curve (float over) const
    {
        const float h = knee * 0.5f;
        if (over <= -h) return 0.0f;
        if (over >= h || knee < 1.0e-3f) return std::max (0.0f, over);
        return (over + h) * (over + h) / (2.0f * knee);
    }
    inline float clip (float y) const
    {
        const float m = std::fabs (y);
        if (shave <= 0.001f) return m > 1.0f ? std::copysign (1.0f, y) : y;
        if (m <= clipStart) return y;
        const float u = std::max (0.0f, 1.0f - (m - clipStart) / (clipMax - clipStart));
        const float r = std::fabs (clipPow - 3.0f) < 1.0e-3f ? u * u * u : std::pow (u, clipPow);
        return std::copysign (clipStart + (1.0f - clipStart) * (1.0f - r), y);
    }
    struct Channel { DelayLine audio; SlidingMax slide, sustain; Boxcar a, b; float fast = 0, slow = 0, hold = 0, avg = 0; };
    std::array<Channel, kMaxCh> ch;
    double base = 48000; int numCh = 2, factor = 1, maxLook = 240, delay = 240, look = 64; bool dirty = true;
    float linkT = 1, linkR = 1, knee = 0, kneeStart = 1, shave = 0, clipMax = 1, clipStart = 1, clipPow = 2;
    float fastC = 0, attC = 0, relRate = 0, avgC = 0, adapt = 0;
};
}

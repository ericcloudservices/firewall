#pragma once
#include "Util.h"

namespace firewall
{
class Fft   // complex, split storage, radix-2
{
public:
    void prepare (int size)
    {
        n = size; rev.resize ((size_t) n); int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev[(size_t) i] = r; }
        wr.assign ((size_t) n, 0); wi.assign ((size_t) n, 0);
        for (int h = 1; h < n; h *= 2) for (int k = 0; k < h; ++k)
        { wr[(size_t) (h + k)] = (float) std::cos (kPi * k / h); wi[(size_t) (h + k)] = (float) -std::sin (kPi * k / h); }
    }
    void forward (float* re, float* im) const
    {
        for (int i = 0; i < n; ++i) { const int r = rev[(size_t) i]; if (r > i) { std::swap (re[i], re[r]); std::swap (im[i], im[r]); } }
        for (int h = 1; h < n; h *= 2)
        {
            const float* cr = &wr[(size_t) h]; const float* ci = &wi[(size_t) h];
            for (int s = 0; s < n; s += 2 * h)
            {
                float* __restrict ar = re + s; float* __restrict ai = im + s; float* __restrict br = ar + h; float* __restrict bi = ai + h;
                for (int k = 0; k < h; ++k)
                {
                    const float tr = br[k] * cr[k] - bi[k] * ci[k], ti = br[k] * ci[k] + bi[k] * cr[k];
                    br[k] = ar[k] - tr; bi[k] = ai[k] - ti; ar[k] += tr; ai[k] += ti;
                }
            }
        }
    }
    void inverse (float* re, float* im) const { forward (im, re); }   // unscaled
    int n = 0;
private:
    std::vector<int> rev; std::vector<float> wr, wi;
};

/*  Linear-phase splitter. Bands are differences between neighbouring low-pass filters, so they
    always add back up to the exact input. Two channels share one complex FFT, and the work is
    spread across the hop to avoid CPU spikes at small host buffers. */
class BandSplitter
{
public:
    void prepare (double sampleRate, int channels, int bands, float cyclesPerFilter)
    {
        fs = sampleRate; numCh = channels; numBands = maxBands = bands; cycles = cyclesPerFilter;
        const int scale = fs > 100000 ? 4 : fs > 60000 ? 2 : 1;
        size = 4096 * scale; hop = 1024 * scale; half = (size - hop) / 2;
        fft.prepare (size); pairs = (numCh + 1) / 2;
        in.assign ((size_t) (numCh * size), 0);
        specR.assign ((size_t) (pairs * size), 0); specI = specR;
        tr.assign ((size_t) size, 0); ti = tr; dr = tr; di = tr;
        for (auto& o : out) o.assign ((size_t) (numCh * bands * hop), 0);
        lp.assign ((size_t) (bands - 1), std::vector<float> ((size_t) size, 0.0f));
        freq.assign ((size_t) (bands - 1), 0.0f); want = freq;
        reset();
    }
    void reset()
    {
        std::fill (in.begin(), in.end(), 0.0f);
        for (auto& o : out) std::fill (o.begin(), o.end(), 0.0f);
        std::fill (specR.begin(), specR.end(), 0.0f); std::fill (specI.begin(), specI.end(), 0.0f);
        pos = 0; done = 0; front = 0;
    }
    int latency() const { return 2 * hop + half; }
    void setBands (int n) { numBands = std::clamp (n, 2, maxBands); }
    void setCrossover (int i, float hz) { want[(size_t) i] = std::min (hz, (float) (fs * 0.45)); }
    void designAll() { for (size_t i = 0; i < want.size(); ++i) design ((int) i); }
    int room() const { return hop - pos; }             // process() must not be asked for more than this

    // band output pointers for the samples just consumed are given by band()
    void process (const float* const* x, int n)
    {
        for (int c = 0; c < numCh; ++c) std::copy (x[c], x[c] + n, &in[(size_t) (c * size + size - hop + pos)]);
        readPos = pos; readFront = front; pos += n;
        const int tasks = pairs * (numBands + 1);
        const int due = (int) ((int64_t) tasks * pos / hop);
        while (done < due) runTask (done++);
        if (pos == hop)
        {
            pos = 0; done = 0; front ^= 1;
            for (int c = 0; c < numCh; ++c)
            {
                // snapshot for the next round of tasks, then slide
                float* d = (c & 1) ? &specI[(size_t) (c / 2 * size)] : &specR[(size_t) (c / 2 * size)];
                float* s = &in[(size_t) (c * size)];
                std::copy (s, s + size, d);
                std::copy (s + hop, s + size, s);
            }
            if (numCh & 1) std::fill_n (&specI[(size_t) ((pairs - 1) * size)], size, 0.0f);
            for (size_t i = 0; i < want.size(); ++i) if (std::fabs (want[i] - freq[i]) > 0.001f * freq[i]) { design ((int) i); break; }
        }
    }
    const float* band (int b, int c) const { return &out[(size_t) readFront][(size_t) ((b * numCh + c) * hop + readPos)]; }

private:
    void runTask (int t)
    {
        const int p = t / (numBands + 1), k = t % (numBands + 1);
        float* sr = &specR[(size_t) (p * size)]; float* si = &specI[(size_t) (p * size)];
        if (k == 0) { fft.forward (sr, si); return; }
        const int b = k - 1;
        const float* hi = b < numBands - 1 ? lp[(size_t) b].data() : nullptr;
        const float* lo = b > 0 ? lp[(size_t) (b - 1)].data() : nullptr;
        const float g = 1.0f / size;
        for (int i = 0; i < size; ++i)
        {
            const float h = ((hi ? hi[i] : 1.0f) - (lo ? lo[i] : 0.0f)) * g;
            tr[(size_t) i] = sr[i] * h; ti[(size_t) i] = si[i] * h;
        }
        fft.inverse (tr.data(), ti.data());
        auto& o = out[(size_t) (front ^ 1)];
        std::copy_n (&tr[(size_t) half], hop, &o[(size_t) ((b * numCh + 2 * p) * hop)]);
        if (2 * p + 1 < numCh) std::copy_n (&ti[(size_t) half], hop, &o[(size_t) ((b * numCh + 2 * p + 1) * hop)]);
    }
    void design (int i)
    {
        const double fc = want[(size_t) i] / fs; freq[(size_t) i] = want[(size_t) i];
        const int len = std::clamp ((int) (cycles / fc), 16, half - 1);
        std::fill (dr.begin(), dr.end(), 0.0f); std::fill (di.begin(), di.end(), 0.0f);
        double sum = 0;
        for (int k = 0; k <= len; ++k)
        {
            const double r = (double) k / (len + 1);
            const double w = 0.42 + 0.5 * std::cos (kPi * r) + 0.08 * std::cos (2 * kPi * r);
            const double v = (k == 0 ? 2 * fc : std::sin (2 * kPi * fc * k) / (kPi * k)) * w;
            dr[(size_t) k] = (float) v; if (k) dr[(size_t) (size - k)] = (float) v;
            sum += k ? 2 * v : v;
        }
        for (auto& v : dr) v = (float) (v / sum);
        fft.forward (dr.data(), di.data());
        std::copy (dr.begin(), dr.end(), lp[(size_t) i].begin());
    }
    Fft fft; double fs = 48000; float cycles = 3;
    int numCh = 2, numBands = 2, maxBands = 2, size = 0, hop = 0, half = 0, pairs = 1, pos = 0, done = 0, front = 0, readPos = 0, readFront = 0;
    std::vector<float> in, specR, specI, tr, ti, dr, di, freq, want; std::array<std::vector<float>, 2> out; std::vector<std::vector<float>> lp;
};
}

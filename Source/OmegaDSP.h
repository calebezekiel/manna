// OMEGA DSP core: loudness meter (ITU-R BS.1770-4 / EBU R128), true-peak look-ahead limiter,
// instant auto gain, and the engine that chains them.
//
// Real-time rules: everything is sized in prepare(); process() never allocates, locks or blocks.
// All timing runs on sample counters, so the output does not depend on the host's block size.
// Plain C++17 with no JUCE dependency, so the check tool can drive it directly.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#if defined(__SSE2__)
#include <immintrin.h>
#endif

namespace omega
{
inline float dbToGain (float db) noexcept   { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g) noexcept    { return 20.0f * std::log10 (std::max (g, 1.0e-12f)); }
inline double energyToLufs (double e) noexcept { return -0.691 + 10.0 * std::log10 (std::max (e, 1.0e-20)); }
inline double lufsToEnergy (double l) noexcept { return std::pow (10.0, (l + 0.691) / 10.0); }
// NaN, Inf and absurd values (beyond +36 dBFS, never real audio) become silence.
inline float sanitize (float x) noexcept    { return (std::isfinite (x) && std::abs (x) <= 64.0f) ? x : 0.0f; }

//==============================================================================
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    inline double process (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0; }
};

// Suite EQ bands (RBJ cookbook). The interface draws its curve from these same designs.
enum class EqBand { low, mid, high, air, toneLow, toneHigh, clarity };
// f0Hz / qIn > 0 override the band's default frequency / Q (the parametric EQ dots).
inline void designEq (Biquad& f, EqBand band, double gainDb, double fs, double f0Hz = 0.0, double qIn = 0.0)
{
    const double pi = 3.14159265358979323846;
    double f0 = 1000, q = 0.7; int type = 0; // 0 peak, 1 low shelf, 2 high shelf
    switch (band)
    {
        case EqBand::low:      f0 = 100;   q = 0.7; type = 1; break;
        case EqBand::mid:      f0 = 1000;  q = 0.7; type = 0; break;
        case EqBand::high:     f0 = 4500;  q = 0.8; type = 0; break;
        case EqBand::air:      f0 = 14000; q = 0.7; type = 2; break;
        case EqBand::toneLow:  f0 = 250;   q = 0.5; type = 1; break;
        case EqBand::toneHigh: f0 = 4000;  q = 0.5; type = 2; break;
        case EqBand::clarity:  f0 = 3000;  q = 0.9; type = 0; break;
    }
    if (f0Hz > 0.0) f0 = f0Hz;
    if (qIn > 0.0) q = qIn;
    f0 = std::min (f0, 0.45 * fs);
    const double A = std::pow (10.0, gainDb / 40.0), w = 2.0 * pi * f0 / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * q);
    double b0, b1, b2, a0, a1, a2;
    if (type == 0)
    {
        b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A;
    }
    else
    {
        const double sA = 2.0 * std::sqrt (A) * al, s = type == 1 ? 1.0 : -1.0;
        b0 = A * ((A + 1) - s * (A - 1) * cw + sA);
        b1 = s * 2 * A * ((A - 1) - s * (A + 1) * cw);
        b2 = A * ((A + 1) - s * (A - 1) * cw - sA);
        a0 = (A + 1) + s * (A - 1) * cw + sA;
        a1 = -s * 2 * ((A - 1) + s * (A + 1) * cw);
        a2 = (A + 1) + s * (A - 1) * cw - sA;
    }
    f.b0 = b0 / a0; f.b1 = b1 / a0; f.b2 = b2 / a0; f.a1 = a1 / a0; f.a2 = a2 / a0;
}
// Magnitude of a biquad at frequency hz, in dB.
inline double biquadDb (const Biquad& f, double hz, double fs)
{
    const double w = 2.0 * 3.14159265358979323846 * hz / fs;
    const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
    const double nr = f.b0 + f.b1 * c1 + f.b2 * c2, ni = -(f.b1 * s1 + f.b2 * s2);
    const double dr = 1 + f.a1 * c1 + f.a2 * c2, di = -(f.a1 * s1 + f.a2 * s2);
    return 10.0 * std::log10 ((nr * nr + ni * ni) / std::max (1e-30, dr * dr + di * di));
}

// K-weighting filter of BS.1770 for any sample rate (same analog prototype as libebur128).
struct KWeighting
{
    Biquad shelf, hp;
    void prepare (double fs)
    {
        const double pi = 3.14159265358979323846;
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf.b1 = 2.0 * (K * K - Vh) / a0;
            shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf.a2 = (1.0 - K / Q + K * K) / a0;
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (pi * f0 / fs), a0 = 1.0 + K / Q + K * K;
            hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
            hp.a1 = 2.0 * (K * K - 1.0) / a0;
            hp.a2 = (1.0 - K / Q + K * K) / a0;
        }
        reset();
    }
    void reset() noexcept { shelf.reset(); hp.reset(); }
    inline double process (double x) noexcept { return hp.process (shelf.process (x)); }
};

//==============================================================================
// Loudness meter. Works in 10 ms segments: momentary = last 40 segments (400 ms),
// short-term = last 300 (3 s), integrated = gated mean of 400 ms blocks every 100 ms
// (absolute gate -70 LUFS, relative gate -10 LU), kept in a 0.1 LU histogram so it can run for hours.
class LoudnessMeter
{
public:
    static constexpr int ringSize = 300, momentarySegs = 40, shortSegs = 300;
    static constexpr int bins = 800; // -70 .. +10 LUFS in 0.1 LU steps

    void prepare (double fs)
    {
        segLen = std::max (1, (int) std::lround (fs * 0.01));
        for (auto& k : kw) k.prepare (fs);
#if defined(__SSE2__)
        shelfPair.set(kw[0].shelf); hpPair.set(kw[0].hp);
#endif
        reset();
    }

    void reset() noexcept
    {
        for (auto& k : kw) k.reset();
#if defined(__SSE2__)
        shelfPair.reset(); hpPair.reset();
#endif
        ring.fill (0.0);
        hCount.fill (0);
        hEnergy.fill (0.0);
        acc = 0; inSeg = 0; head = 0; filled = 0; segsSinceBlock = 0;
        integ = -70.0f; haveInteg = false; lastSegEnergy = 0;
    }

    // Returns true when a 10 ms segment has just completed.
    inline bool push (float l, float r) noexcept
    {
#if defined(__SSE2__)
        const auto pair=hpPair.tick(shelfPair.tick(_mm_set_pd(r,l)));
        const auto sq=_mm_mul_pd(pair,pair);
        const auto h=_mm_unpackhi_pd(sq,sq);
        acc += _mm_cvtsd_f64(_mm_add_sd(sq,h));
#else
        const double a = kw[0].process (l), b = kw[1].process (r);
        acc += a * a + b * b;
#endif
        if (++inSeg < segLen) return false;

        lastSegEnergy = acc / segLen;
        acc = 0; inSeg = 0;
        ring[(size_t) head] = lastSegEnergy;
        head = (head + 1) % ringSize;
        if (filled < ringSize) ++filled;

        if (withIntegrated && filled >= momentarySegs && ++segsSinceBlock >= 10)
        {
            segsSinceBlock = 0;
            addBlock (meanEnergy (momentarySegs));
        }
        return true;
    }

    // Mean energy over the last n segments (n clamped to what has been filled).
    double meanEnergy (int n) const noexcept
    {
        n = std::min (n, filled);
        if (n <= 0) return 0.0;
        double s = 0;
        int idx = head;
        for (int i = 0; i < n; ++i) { idx = (idx + ringSize - 1) % ringSize; s += ring[(size_t) idx]; }
        return s / n;
    }

    // Clears only the integrated (song) measurement; momentary and short-term keep running.
    void resetIntegrated() noexcept { hCount.fill (0); hEnergy.fill (0.0); integ = -70.0f; haveInteg = false; segsSinceBlock = 0; }

    float lufsOver (int nSegs) const noexcept   { return (float) energyToLufs (meanEnergy (nSegs)); }
    float momentary() const noexcept            { return lufsOver (momentarySegs); }
    float shortTerm() const noexcept            { return lufsOver (shortSegs); }
    float integrated() const noexcept           { return integ; }
    bool  hasIntegrated() const noexcept        { return haveInteg; }
    float lastSegmentLufs() const noexcept      { return (float) energyToLufs (lastSegEnergy); }
    int   segmentLength() const noexcept        { return segLen; }

    bool withIntegrated = true;

private:
    void addBlock (double e) noexcept
    {
        const double l = energyToLufs (e);
        if (l <= -70.0) return;
        const int bin = std::clamp ((int) ((l + 70.0) * 10.0), 0, bins - 1);
        ++hCount[(size_t) bin];
        hEnergy[(size_t) bin] += e;

        double sum = 0; uint64_t cnt = 0;
        for (int i = 0; i < bins; ++i) { sum += hEnergy[(size_t) i]; cnt += hCount[(size_t) i]; }
        if (cnt == 0) return;
        const double relGate = energyToLufs (sum / (double) cnt) - 10.0;
        const int firstBin = std::clamp ((int) std::ceil ((relGate + 70.0) * 10.0), 0, bins);
        sum = 0; cnt = 0;
        for (int i = firstBin; i < bins; ++i) { sum += hEnergy[(size_t) i]; cnt += hCount[(size_t) i]; }
        if (cnt > 0) { integ = (float) energyToLufs (sum / (double) cnt); haveInteg = true; }
    }

#if defined(__SSE2__)
    struct BiquadPair {
        __m128d b0,b1,b2,a1,a2,z1,z2;
        void set(const Biquad& c) noexcept {
            b0=_mm_set1_pd(c.b0);b1=_mm_set1_pd(c.b1);b2=_mm_set1_pd(c.b2);
            a1=_mm_set1_pd(c.a1);a2=_mm_set1_pd(c.a2);
        }
        void reset() noexcept { z1=z2=_mm_setzero_pd(); }
        __m128d tick(__m128d x) noexcept {
            const auto y=_mm_add_pd(_mm_mul_pd(b0,x),z1);
            z1=_mm_add_pd(_mm_sub_pd(_mm_mul_pd(b1,x),_mm_mul_pd(a1,y)),z2);
            z2=_mm_sub_pd(_mm_mul_pd(b2,x),_mm_mul_pd(a2,y));
            return y;
        }
    };
    BiquadPair shelfPair{},hpPair{};
#endif
    std::array<KWeighting, 2> kw;
    std::array<double, ringSize> ring {};
    std::array<uint64_t, bins> hCount {};
    std::array<double, bins> hEnergy {};
    double acc = 0, lastSegEnergy = 0;
    int segLen = 480, inSeg = 0, head = 0, filled = 0, segsSinceBlock = 0;
    float integ = -70.0f;
    bool haveInteg = false;
};

//==============================================================================
// 4x interpolator used only to SEE inter-sample peaks (detection side).
// 48-tap Kaiser-windowed sinc per phase. At step m it reports the peak over [m-24, m-23):
// the sample x[m-24] itself plus the points a quarter, half and three quarters of a sample later,
// with a parabolic refinement of each local maximum (4x points alone can miss a crest by 0.7 dB).
struct TruePeakDetector
{
    static constexpr int taps = 48, os = 4, phases = os - 1, delay = taps / 2;
    static const std::array<std::array<float, taps>, phases>& coeffs()
    {
        static const auto c = []
        {
            std::array<std::array<float, taps>, phases> h {};
            const double pi = 3.14159265358979323846, beta = 9.0, half = taps / 2;
            auto bessel0 = [] (double x) { double s = 1, t = 1; for (int k = 1; k < 30; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
            for (int p = 0; p < phases; ++p)
            {
                const double frac = (p + 1) / (double) os;
                double sum = 0;
                std::array<double, taps> tmp {};
                for (int j = 0; j < taps; ++j)
                {
                    const double t = j - delay + frac;           // distance from the point being estimated
                    const double sinc = std::abs (t) < 1e-12 ? 1.0 : std::sin (pi * t) / (pi * t);
                    const double r = t / (half + 1.0);
                    const double w = bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / bessel0 (beta);
                    tmp[(size_t) j] = sinc * w;
                    sum += tmp[(size_t) j];
                }
                for (int j = 0; j < taps; ++j) h[(size_t) p][(size_t) j] = (float) (tmp[(size_t) j] / sum);
            }
            return h;
        }();
        return c;
    }

    // the same coefficients, tap-major with the phases side by side (4th lane zero)
    static const std::array<std::array<float, 4>, taps>& coeffsT()
    {
        static const auto t = []
        {
            std::array<std::array<float, 4>, taps> r {};
            for (int j = 0; j < taps; ++j)
                for (int p = 0; p < phases; ++p) r[(size_t) j][(size_t) p] = coeffs()[(size_t) p][(size_t) j];
            return r;
        }();
        return t;
    }

    void reset() noexcept { hist.fill (0.0f); pos = 0; prevLast = 0; }

    inline float push (float x) noexcept
    {
        pos = (pos + taps - 1) % taps;
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + taps)] = x;
        const float* xs = hist.data() + pos; // xs[j] = x[m - j]
        const auto& ct = coeffsT();
        // points across the interval: previous interval's last point, the sample, three interpolated, the next sample
        float v[os + 2];
        v[0] = prevLast;                     // the 3/4 point of the previous interval
        v[1] = std::abs (xs[delay]);
        // all three phases at once: one 4-wide multiply-add per tap (vectorises on SSE/NEON)
        alignas (16) float acc[4] = { 0, 0, 0, 0 };
        for (int j = 0; j < taps; ++j)
        {
            const float xj = xs[j];
            const float* cj = ct[(size_t) j].data();
            for (int q = 0; q < 4; ++q) acc[q] += xj * cj[q];
        }
        for (int p = 0; p < phases; ++p) v[2 + p] = std::abs (acc[p]);
        v[os + 1] = std::abs (xs[delay - 1]);
        prevLast = v[os];
        // refine each local maximum with a parabola through its neighbours
        float pk = 0;
        for (int i = 1; i <= os; ++i)
        {
            const float a = v[i - 1], b = v[i], cc = v[i + 1];
            float est = b;
            const float den = a - 2.0f * b + cc;
            if (b >= a && b >= cc && den < 0.0f) est = b - (cc - a) * (cc - a) / (8.0f * den);
            pk = std::max (pk, est);
        }
        return pk;
    }

    std::array<float, taps * 2> hist {};
    int pos = 0;
    float prevLast = 0;
};

//==============================================================================
// True-peak look-ahead limiter (stereo-linked).
// Gain law: required gain r for each sample (from the 4x detector) -> sliding minimum over W + hold samples
// -> program-dependent release -> W-sample moving average. The average of W values that are each at or
// below r[n-L] guarantees the gain has fully arrived when the peak plays, with a smooth W-sample attack.
class TruePeakLimiter
{
public:
    void prepare (double fs)
    {
        sampleRate = fs;
        look = std::max (8, (int) std::lround (fs * 0.0015)); // 1.5 ms
        W = look + 1;
        // The audio waits pre extra samples, so the full reduction is already in place 'pre' samples before
        // each peak and holds afterwards: the interpolated waveform around the peak then sees one flat gain.
        hold = std::max (look, 2 * pre);
        H = W + hold;
        dqIdx.assign ((size_t) H + 2, 0);
        dqVal.assign ((size_t) H + 2, 1.0f);
        box.assign ((size_t) W, 1.0);
        audioLen = look + TruePeakDetector::delay + pre + 1;
        for (auto& d : audio) d.assign ((size_t) audioLen, 0.0f);
        segLen = std::max (1, (int) std::lround (fs * 0.01));
        reset();
    }

    void reset() noexcept
    {
        for (auto& d : det) d.reset();
        for (auto& d : audio) std::fill (d.begin(), d.end(), 0.0f);
        std::fill (box.begin(), box.end(), 1.0);
        boxSum = (double) W; boxPos = 0;
        dqHead = dqTail = 0; t = 0; prevPeak = 0; rel = 1.0; aPos = 0;
        avgGain = 1.0; segCount = 0; sinceRecompute = 0; gain = 1.0f;
        updateRelease();
    }

    void setCeilingDb (float db) noexcept
    {
        ceiling = dbToGain (db);
        detCeiling = ceiling * dbToGain (-0.15f); // safety margin for detector error on dense, full-band material
    }

    int latency() const noexcept { return look + TruePeakDetector::delay + pre; }
    static constexpr int pre = 16;

    inline void process (float& l, float& r) noexcept
    {
        // detection
        const float pk = std::max (det[0].push (l), det[1].push (r));
        const float both = std::max (pk, prevPeak);
        prevPeak = pk;
        const float req = both > detCeiling ? detCeiling / both : 1.0f;

        // sliding minimum over the last W + hold requirements (monotonic queue)
        const int cap = H + 2;
        while (dqTail != dqHead && dqVal[(size_t) ((dqTail + cap - 1) % cap)] >= req)
            dqTail = (dqTail + cap - 1) % cap;
        dqIdx[(size_t) dqTail] = t; dqVal[(size_t) dqTail] = req;
        dqTail = (dqTail + 1) % cap;
        while (dqIdx[(size_t) dqHead] <= t - H) dqHead = (dqHead + 1) % cap;
        const double h = dqVal[(size_t) dqHead];
        ++t;

        // release (only ever slower than the requirement, so the guarantee holds)
        rel = std::min (h, rel + (1.0 - rel) * relCoef);
        if (rel > 0.9999999 && h >= 1.0) rel = 1.0;

        // W-sample moving average (exact recompute every 2^16 samples to stop drift over hours)
        boxSum += rel - box[(size_t) boxPos];
        box[(size_t) boxPos] = rel;
        if (++boxPos == W) boxPos = 0;
        if (++sinceRecompute >= 65536)
        {
            sinceRecompute = 0;
            boxSum = 0; for (double v : box) boxSum += v;
        }
        const double g = std::min (1.0, boxSum / W);
        gain = (float) g;

        // delayed audio
        const int rd = (aPos + 1) % audioLen; // oldest sample = written audioLen-1 steps ago
        const float dl = audio[0][(size_t) rd], dr = audio[1][(size_t) rd];
        audio[0][(size_t) aPos] = l; audio[1][(size_t) aPos] = r;
        aPos = rd;

        l = g >= 1.0 ? dl : (float) (dl * g);
        r = g >= 1.0 ? dr : (float) (dr * g);
        // last-resort sample clamp (should never engage; counted for the check)
        if (std::abs (l) > ceiling) { l = std::copysign (ceiling, l); ++clampCount; }
        if (std::abs (r) > ceiling) { r = std::copysign (ceiling, r); ++clampCount; }

        avgGain += (g - avgGain) * avgCoef;
        if (++segCount >= segLen) { segCount = 0; updateRelease(); }
    }

    float currentGain() const noexcept { return gain; }
    float averageGrDb() const noexcept { return -gainToDb ((float) avgGain); }
    uint64_t clampCount = 0;

private:
    // Program-dependent release: 40 ms for occasional peaks, up to 400 ms when limiting is sustained.
    void updateRelease() noexcept
    {
        const double grDb = -20.0 * std::log10 (std::max (avgGain, 1e-6));
        const double tau = 0.040 + 0.360 * std::clamp (grDb / 6.0, 0.0, 1.0);
        relCoef = 1.0 - std::exp (-1.0 / (tau * sampleRate));
        avgCoef = 1.0 - std::exp (-1.0 / (1.0 * sampleRate));
    }

    double sampleRate = 48000;
    int look = 72, W = 73, hold = 72, H = 145, audioLen = 81, aPos = 0, boxPos = 0, segLen = 480, segCount = 0, sinceRecompute = 0;
    int dqHead = 0, dqTail = 0;
    int64_t t = 0;
    std::array<TruePeakDetector, 2> det;
    std::array<std::vector<float>, 2> audio;
    std::vector<int64_t> dqIdx;
    std::vector<float> dqVal;
    std::vector<double> box;
    double boxSum = 73, rel = 1.0, relCoef = 0.001, avgGain = 1.0, avgCoef = 0.0001;
    float ceiling = 0.891f, detCeiling = 0.89f, prevPeak = 0, gain = 1.0f;
};

struct WiderDetector
{
    static constexpr int taps = 96, os = 4, phases = os - 1, delay = taps / 2;
    static const std::array<std::array<float, taps>, phases>& coeffs()
    {
        static const auto c = []
        {
            std::array<std::array<float, taps>, phases> h {};
            const double pi = 3.14159265358979323846, beta = 9.0, half = taps / 2;
            auto bessel0 = [] (double x) { double s = 1, t = 1; for (int k = 1; k < 30; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
            for (int p = 0; p < phases; ++p)
            {
                const double frac = (p + 1) / (double) os;
                double sum = 0;
                std::array<double, taps> tmp {};
                for (int j = 0; j < taps; ++j)
                {
                    const double t = j - delay + frac;           // distance from the point being estimated
                    const double sinc = std::abs (t) < 1e-12 ? 1.0 : std::sin (pi * t) / (pi * t);
                    const double r = t / (half + 1.0);
                    const double w = bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / bessel0 (beta);
                    tmp[(size_t) j] = sinc * w;
                    sum += tmp[(size_t) j];
                }
                for (int j = 0; j < taps; ++j) h[(size_t) p][(size_t) j] = (float) (tmp[(size_t) j] / sum);
            }
            return h;
        }();
        return c;
    }

    // the same coefficients, tap-major with the phases side by side (4th lane zero)
    static const std::array<std::array<float, 4>, taps>& coeffsT()
    {
        static const auto t = []
        {
            std::array<std::array<float, 4>, taps> r {};
            for (int j = 0; j < taps; ++j)
                for (int p = 0; p < phases; ++p) r[(size_t) j][(size_t) p] = coeffs()[(size_t) p][(size_t) j];
            return r;
        }();
        return t;
    }

#if defined(__SSE2__) && (defined(__clang__) || defined(__GNUC__))
    using AvxTable = std::array<std::array<float,8>,taps/2>;
    static const AvxTable& avxTable() {
        static const auto table=[] {
            AvxTable t{};const auto& c=coeffsT();
            for(int j=0;j<taps;j++)for(int ph=0;ph<4;ph++)t[j/2][(j%2)*4+ph]=c[j][ph];
            return t;
        }();
        return table;
    }
    __attribute__((target("avx"))) static void avxDots(const float* xs,const AvxTable& c,float* acc) noexcept {
        __m256 a=_mm256_setzero_ps(),b=a;
        for(int j=0;j<taps;j+=4) {
            const auto x0=_mm256_set_m128(_mm_set1_ps(xs[j+1]),_mm_set1_ps(xs[j]));
            const auto x1=_mm256_set_m128(_mm_set1_ps(xs[j+3]),_mm_set1_ps(xs[j+2]));
            a=_mm256_add_ps(a,_mm256_mul_ps(x0,_mm256_loadu_ps(c[j/2].data())));
            b=_mm256_add_ps(b,_mm256_mul_ps(x1,_mm256_loadu_ps(c[j/2+1].data())));
        }
        const __m128 ea=_mm_add_ps(_mm256_castps256_ps128(a),_mm256_extractf128_ps(a,1));
        const __m128 eb=_mm_add_ps(_mm256_castps256_ps128(b),_mm256_extractf128_ps(b,1));
        _mm_store_ps(acc,_mm_add_ps(ea,eb));
    }
    const AvxTable* avx=nullptr;
#endif
    void prepareFast() noexcept {
#if defined(__SSE2__) && (defined(__clang__) || defined(__GNUC__))
        if(__builtin_cpu_supports("avx")) avx=&avxTable();
#endif
    }
    void reset() noexcept { hist.fill (0.0f); pos = 0; prevLast = 0; }

    inline void write (float x) noexcept
    {
        pos = pos==0 ? taps-1 : pos-1;
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + taps)] = x;
    }
    inline float push (float x) noexcept { write(x); return evaluate(); }
    inline float evaluate () noexcept
    {
        const float* xs = hist.data() + pos; // xs[j] = x[m - j]
        const auto& ct = coeffsT();
        // points across the interval: previous interval's last point, the sample, three interpolated, the next sample
        float v[os + 2];
        v[0] = prevLast;                     // the 3/4 point of the previous interval
        v[1] = std::abs (xs[delay]);
        // all three phases at once: one 4-wide multiply-add per tap (vectorises on SSE/NEON)
        alignas (16) float acc[4] = { 0, 0, 0, 0 };
#if defined(__SSE2__)
#if defined(__clang__) || defined(__GNUC__)
        if(avx) avxDots(xs,*avx,acc);
        else
#endif
        {
        __m128 a0=_mm_setzero_ps(), a1=a0, a2=a0, a3=a0;
        for(int j=0;j<taps;j+=4)
        {
            a0=_mm_add_ps(a0,_mm_mul_ps(_mm_set1_ps(xs[j+0]),_mm_loadu_ps(ct[j+0].data())));
            a1=_mm_add_ps(a1,_mm_mul_ps(_mm_set1_ps(xs[j+1]),_mm_loadu_ps(ct[j+1].data())));
            a2=_mm_add_ps(a2,_mm_mul_ps(_mm_set1_ps(xs[j+2]),_mm_loadu_ps(ct[j+2].data())));
            a3=_mm_add_ps(a3,_mm_mul_ps(_mm_set1_ps(xs[j+3]),_mm_loadu_ps(ct[j+3].data())));
        }
        _mm_store_ps(acc,_mm_add_ps(_mm_add_ps(a0,a1),_mm_add_ps(a2,a3)));
        }
#else
        for (int j = 0; j < taps; ++j)
        {
            const float xj = xs[j];
            const float* cj = ct[(size_t) j].data();
            for (int q = 0; q < 4; ++q) acc[q] += xj * cj[q];
        }
#endif
        for (int p = 0; p < phases; ++p) v[2 + p] = std::abs (acc[p]);
        v[os + 1] = std::abs (xs[delay - 1]);
        prevLast = v[os];
        // refine each local maximum with a parabola through its neighbours
        float pk = 0;
        for (int i = 1; i <= os; ++i)
        {
            const float a = v[i - 1], b = v[i], cc = v[i + 1];
            float est = b;
            const float den = a - 2.0f * b + cc;
            if (b >= a && b >= cc && den < 0.0f) est = b - (cc - a) * (cc - a) / (8.0f * den);
            pk = std::max (pk, est);
        }
    static constexpr float annexCoefs[4][12] = {
        { 0.0017089843750f, 0.0109863281250f, -0.0196533203125f, 0.0332031250000f, -0.0594482421875f, 0.1373291015625f,
          0.9721679687500f, -0.1022949218750f, 0.0476074218750f, -0.0266113281250f, 0.0148925781250f, -0.0083007812500f },
        { -0.0291748046875f, 0.0292968750000f, -0.0517578125000f, 0.0891113281250f, -0.1665039062500f, 0.4650878906250f,
          0.7797851562500f, -0.2003173828125f, 0.1015625000000f, -0.0582275390625f, 0.0330810546875f, -0.0189208984375f },
        { -0.0189208984375f, 0.0330810546875f, -0.0582275390625f, 0.1015625000000f, -0.2003173828125f, 0.7797851562500f,
          0.4650878906250f, -0.1665039062500f, 0.0891113281250f, -0.0517578125000f, 0.0292968750000f, -0.0291748046875f },
        { -0.0083007812500f, 0.0148925781250f, -0.0266113281250f, 0.0476074218750f, -0.1022949218750f, 0.9721679687500f,
          0.1373291015625f, -0.0594482421875f, 0.0332031250000f, -0.0196533203125f, 0.0109863281250f, 0.0017089843750f } };
        constexpr int annexOffset = delay - 6;
#if defined(__SSE2__)
        alignas(16) static constexpr auto annexT=[]{
            std::array<std::array<float,4>,12> t{};
            for(int i=0;i<12;++i)for(int j=0;j<4;++j)t[i][j]=annexCoefs[j][i];
            return t;
        }();
        __m128 q0=_mm_setzero_ps(),q1=q0,q2=q0;
        for(int k=0;k<12;k+=3)
        {
            q0=_mm_add_ps(q0,_mm_mul_ps(_mm_set1_ps(xs[annexOffset+k]),_mm_loadu_ps(annexT[k].data())));
            q1=_mm_add_ps(q1,_mm_mul_ps(_mm_set1_ps(xs[annexOffset+k+1]),_mm_loadu_ps(annexT[k+1].data())));
            q2=_mm_add_ps(q2,_mm_mul_ps(_mm_set1_ps(xs[annexOffset+k+2]),_mm_loadu_ps(annexT[k+2].data())));
        }
        _mm_store_ps(acc,_mm_add_ps(_mm_add_ps(q0,q1),q2));
        for(float val:acc)pk=std::max(pk,std::abs(val));
#else
        for(int p=0;p<4;++p)
        {
            float adjacent=0;
            for(int k=0;k<12;++k) adjacent+=annexCoefs[p][k]*xs[annexOffset+k];
            pk=std::max(pk,std::abs(adjacent));
        }
#endif
        return pk;
    }

    std::array<float, taps * 2> hist {};
    int pos = 0;
    float prevLast = 0;
};

//==============================================================================
// True-peak look-ahead limiter (stereo-linked).
// Gain law: required gain r for each sample (from the 4x detector) -> sliding minimum over W + hold samples
// -> program-dependent release -> W-sample moving average. The average of W values that are each at or
// below r[n-L] guarantees the gain has fully arrived when the peak plays, with a smooth W-sample attack.
class WiderLimiter
{
public:
    void prepare (double fs)
    {
        (void)WiderDetector::coeffsT();
        for(auto& d:det)d.prepareFast();
        sampleRate = fs;
        look = std::max (8, (int) std::lround (fs * 0.0015) - 24); // 1.5 ms
        W = look + 1;
        // The audio waits pre extra samples, so the full reduction is already in place 'pre' samples before
        // each peak and holds afterwards: the interpolated waveform around the peak then sees one flat gain.
        hold = std::max (look, 2 * pre);
        H = W + hold;
        dqIdx.assign ((size_t) H + 2, 0);
        dqVal.assign ((size_t) H + 2, 1.0f);
        box.assign ((size_t) W, 1.0);
        audioLen = look + WiderDetector::delay + pre + 1;
        for (auto& d : audio) d.assign ((size_t) audioLen, 0.0f);
        segLen = std::max (1, (int) std::lround (fs * 0.01));
        reset();
    }

    void reset() noexcept
    {
        for (auto& d : det) d.reset();
        for (auto& d : audio) std::fill (d.begin(), d.end(), 0.0f);
        std::fill (box.begin(), box.end(), 1.0);
        boxSum = (double) W; boxPos = 0;
        dqHead = dqTail = 0; t = 0; prevPeak = 0; rel = 1.0; aPos = 0;
        avgGain = 1.0; segCount = 0; sinceRecompute = 0; gain = 1.0f;
        quietRun=0; wasSkipped=false;
        updateRelease();
    }

    void setCeilingDb (float db) noexcept
    {
        ceiling = dbToGain (db);
        detCeiling = ceiling * dbToGain (-0.15f); // safety margin for detector error on dense, full-band material
    }

    int latency() const noexcept { return look + WiderDetector::delay + pre; }
    static constexpr int pre = 16;

    inline void process (float& l, float& r) noexcept
    {
        // detection
        if (std::abs(l)<=0.20f && std::abs(r)<=0.20f)
        { if (quietRun<97) ++quietRun; }
        else quietRun=0;
        float pk=0;
        if (quietRun==97)
        {
            det[0].write(l); det[1].write(r);
            wasSkipped=true;
#ifdef COUNT_SKIP
            ++skippedSamples;
#endif
        }
        else
        {
            if (wasSkipped)
            {
                // Evaluate the previous FIR window to restore its exact 3/4 point.
                // The uncached previous peak was certified below all supported ceilings.
                det[0].evaluate(); det[1].evaluate(); wasSkipped=false;
            }
            pk=std::max(det[0].push(l),det[1].push(r));
        }
        const float both = std::max (pk, prevPeak);
        prevPeak = pk;
        const float req = both > detCeiling ? detCeiling / both : 1.0f;

        // sliding minimum over the last W + hold requirements (monotonic queue)
        const int cap = H + 2;
        while (dqTail != dqHead) {
            const int prev=dqTail==0 ? cap-1 : dqTail-1;
            if (dqVal[(size_t)prev] < req) break;
            dqTail=prev;
        }
        dqIdx[(size_t) dqTail] = t; dqVal[(size_t) dqTail] = req;
        if(++dqTail==cap)dqTail=0;
        while (dqIdx[(size_t) dqHead] <= t - H) if(++dqHead==cap)dqHead=0;
        const double h = dqVal[(size_t) dqHead];
        ++t;

        // release (only ever slower than the requirement, so the guarantee holds)
        rel = std::min (h, rel + (1.0 - rel) * relCoef);
        if (rel > 0.9999999 && h >= 1.0) rel = 1.0;

        // W-sample moving average (exact recompute every 2^16 samples to stop drift over hours)
        boxSum += rel - box[(size_t) boxPos];
        box[(size_t) boxPos] = rel;
        if (++boxPos == W) boxPos = 0;
        if (++sinceRecompute >= 65536)
        {
            sinceRecompute = 0;
            boxSum = 0; for (double v : box) boxSum += v;
        }
        const double g = std::min (1.0, boxSum / W);
        gain = (float) g;

        // delayed audio
        const int rd = aPos+1==audioLen ? 0 : aPos+1; // oldest sample = written audioLen-1 steps ago
        const float dl = audio[0][(size_t) rd], dr = audio[1][(size_t) rd];
        audio[0][(size_t) aPos] = l; audio[1][(size_t) aPos] = r;
        aPos = rd;

        l = g >= 1.0 ? dl : (float) (dl * g);
        r = g >= 1.0 ? dr : (float) (dr * g);
        // last-resort sample clamp (should never engage; counted for the check)
        if (std::abs (l) > ceiling) { l = std::copysign (ceiling, l); ++clampCount; }
        if (std::abs (r) > ceiling) { r = std::copysign (ceiling, r); ++clampCount; }

        avgGain += (g - avgGain) * avgCoef;
        if (++segCount >= segLen) { segCount = 0; updateRelease(); }
    }

#ifdef COUNT_SKIP
    inline static uint64_t skippedSamples=0;
#endif
    float currentGain() const noexcept { return gain; }
    float averageGrDb() const noexcept { return -gainToDb ((float) avgGain); }
    uint64_t clampCount = 0;

private:
    // Program-dependent release: 40 ms for occasional peaks, up to 400 ms when limiting is sustained.
    void updateRelease() noexcept
    {
        const double grDb = -20.0 * std::log10 (std::max (avgGain, 1e-6));
        const double tau = 0.040 + 0.360 * std::clamp (grDb / 6.0, 0.0, 1.0);
        relCoef = 1.0 - std::exp (-1.0 / (tau * sampleRate));
        avgCoef = 1.0 - std::exp (-1.0 / (1.0 * sampleRate));
    }

    double sampleRate = 48000;
    int look = 72, W = 73, hold = 72, H = 145, audioLen = 81, aPos = 0, boxPos = 0, segLen = 480, segCount = 0, sinceRecompute = 0;
    int dqHead = 0, dqTail = 0, quietRun=0;
    bool wasSkipped=false;
    int64_t t = 0;
    std::array<WiderDetector, 2> det;
    std::array<std::vector<float>, 2> audio;
    std::vector<int64_t> dqIdx;
    std::vector<float> dqVal;
    std::vector<double> box;
    double boxSum = 73, rel = 1.0, relCoef = 0.001, avgGain = 1.0, avgCoef = 0.0001;
    float ceiling = 0.891f, detCeiling = 0.89f, prevPeak = 0, gain = 1.0f;
};

//==============================================================================
// Auto gain. Listens to the input (K-weighted) and sets one gain for the whole song:
//   - at the first sound it sets itself within 10 ms and settles over 0.6 s,
//   - then it follows the music's PROGRAM level: the loudness of 400 ms blocks over the last 2 minutes,
//     robust to bursts (median-anchored, louder blocks counted at most 6 LU above the median, quiet ones
//     more than 10 LU below gated out). One gain for a whole verse/chorus cycle keeps the song's dynamics.
//   - a block more than 5 LU above the program level pulls the gain down at once (a drop after a quiet
//     intro), and the gain recovers at 1 dB/s (up to 6 dB/s after a freak burst),
//   - it measures how much loudness the limiter takes away (input + gain - output over the same 2 minutes,
//     each block with the gain it really had) and makes it up, so the OUTPUT lands on the target; at most
//     4 dB, and never by pushing past 6 dB of average limiting (then it stops short and says so),
//   - gain is held through silence; after 3 s of silence it re-arms for the next song.
// All decisions happen on 10 ms segment boundaries counted in samples, with a linear gain ramp in between.
class AutoGain
{
public:
    enum State { waiting = 0, acquiring = 1, locked = 2, manual = 3 };
    static constexpr int blocksKept = 1200; // 120 s of 100 ms steps

    void prepare (double fs)
    {
        meter.withIntegrated = false;
        meter.prepare (fs);
        segLen = meter.segmentLength();
        reset();
    }

    void reset() noexcept
    {
        meter.reset();
        clearBlocks();
        haveRef = false; since = 0; silentSegs = 0; lref = -20.0; loss = 0.0;
        cur = target = dbToGain (0.0f); step = 0; curDb = 0.0f;
        state = waiting;
    }

    void setParams (bool autoOn, float targetLufs, float manualDb) noexcept
    {
        isAuto = autoOn; targetL = targetLufs; manDb = manualDb;
    }

    // Fed by the engine at every 10 ms segment.
    void setOutputMomentary (float lufs) noexcept { outM = lufs; }
    void setLimiterGr (float db) noexcept         { limGr = db; }

    inline float next (float l, float r) noexcept
    {
        const float g = cur;
        cur += step;
        if (meter.push (l, r)) segment();
        return g;
    }

    float gainDb() const noexcept       { return curDb; }
    int   getState() const noexcept     { return isAuto ? state : manual; }
    float inputLufs() const noexcept    { return meter.momentary(); }
    float programLufs() const noexcept  { return (float) prog; }
    float trimDb() const noexcept       { return (float) loss; }
    bool  atBudgetOrMax() const noexcept { return limGr > budgetDb - 0.5 || loss >= maxMakeupDb - 0.1; }

    static constexpr float maxBoostDb = 24.0f, maxCutDb = -24.0f;
    // A limiter alone cannot make very punchy material loud without crushing it: make up at most 4 dB and
    // never push past 6 dB of average limiting. (The clipper / saturation stage of the next slice goes further, cleanly.)
    static constexpr double budgetDb = 6.0, maxMakeupDb = 4.0;
    bool atBudget() const noexcept { return limGr > budgetDb; }

private:
    void clearBlocks() noexcept
    {
        bIn.fill (-100.0f); bOut.fill (-100.0f); bGain.fill (0.0f);
        head = 0; nBlocks = 0; prog = -100.0;
    }

    void segment() noexcept
    {
        const double segL = meter.lastSegmentLufs();
        const bool sound = segL > -60.0;

        if (sound) silentSegs = 0; else ++silentSegs;
        if (silentSegs > 300 && haveRef) { haveRef = false; since = 0; meter.reset(); clearBlocks(); state = waiting; }
        if (! haveRef && sound) { haveRef = true; since = 0; }

        if (haveRef)
        {
            ++since;
            const int nM = std::min (since, LoudnessMeter::momentarySegs);
            const double M = meter.lufsOver (nM);

            // every 100 ms once a full 400 ms block exists: record the block and re-estimate
            if (since % 10 == 0 && since >= LoudnessMeter::momentarySegs)
            {
                addBlock ((float) M, outM, curDb);
                updateProgram();
            }

            if (sound)
            {
                const bool acq = since < 60;
                state = acq ? acquiring : locked;
                const double P = nBlocks > 0 ? prog : M;
                const double want = std::max (P, M - 5.0);
                if (since == 1)       lref = want;
                else if (acq)         lref += (want - lref) * 0.5;
                else if (want > lref) lref += (want - lref) * 0.08;
                else
                {
                    const double rate = std::min (6.0, 1.0 + 0.5 * std::max (0.0, lref - want - 4.0));
                    lref -= std::min (lref - want, rate * 0.01);
                }
            }
        }

        double desired;
        if (! isAuto)          desired = manDb;
        else if (! haveRef)    desired = curDb; // hold
        else                   desired = std::clamp ((double) targetL - lref + loss, (double) maxCutDb, (double) maxBoostDb);

        curDb = (float) desired;
        cur = target;              // land exactly on the last ramp's end
        target = dbToGain (curDb);
        step = (target - cur) / (float) segLen;
    }

    void addBlock (float in, float out, float g) noexcept
    {
        // a block only tells us the limiter's loss if the gain held still through its 400 ms
        const float g4 = bGain[(size_t) ((head - 4 + blocksKept) % blocksKept)];
        const bool steady = nBlocks >= 4 && std::abs (g - g4) < 0.5f;
        bIn[(size_t) head] = in > -70.0f ? in : -100.0f;
        bOut[(size_t) head] = steady ? out : -100.0f;
        bGain[(size_t) head] = g;
        head = (head + 1) % blocksKept;
        nBlocks = std::min (nBlocks + 1, blocksKept);
    }

    void updateProgram() noexcept
    {
        int n = 0;
        for (int i = 0; i < blocksKept; ++i) if (bIn[(size_t) i] > -70.0f) scratch[(size_t) n++] = bIn[(size_t) i];
        if (n == 0) return;
        std::nth_element (scratch.begin(), scratch.begin() + n / 2, scratch.begin() + n);
        const double med = scratch[(size_t) (n / 2)];

        // robust program level: energy mean of blocks from med-10 to med+6 (louder ones counted as med+6)
        double e = 0; int cnt = 0;
        for (int i = 0; i < blocksKept; ++i)
        {
            const double v = bIn[(size_t) i];
            if (v < med - 10.0) continue;
            e += lufsToEnergy (std::min (v, med + 6.0)); ++cnt;
        }
        prog = cnt > 0 ? energyToLufs (e / cnt) : med;

        // limiter make-up: how much the chain takes away = input + gain - output, measured block by block over
        // the last 20 s (each block with the gain it really had), loudness-weighted like the program level
        if (isAuto && since > 100)
        {
            double ei = 0, eo = 0; int k = 0;
            for (int j = 1; j <= nBlocks; ++j)
            {
                const int i = (head - j + blocksKept) % blocksKept;
                const double v = bIn[(size_t) i];
                if (v < med - 10.0 || bOut[(size_t) i] <= -70.0f) continue;
                ei += lufsToEnergy (v + bGain[(size_t) i]);
                eo += lufsToEnergy (bOut[(size_t) i]);
                ++k;
            }
            if (k >= 10)
            {
                const double l = std::clamp (energyToLufs (ei / k) - energyToLufs (eo / k), 0.0, maxMakeupDb);
                // the more gain, the more the limiter takes: aim a little past the measured loss so the
                // repeated update converges in seconds instead of minutes
                const double aim = std::min (maxMakeupDb, l + 0.6 * std::max (0.0, l - loss));
                if (! (aim > loss && limGr > budgetDb)) loss += (aim - loss) * (since < 1000 ? 0.15 : 0.02);
            }
        }
    }

    LoudnessMeter meter;
    std::array<float, blocksKept> bIn {}, bOut {}, bGain {}, scratch {};
    int head = 0, nBlocks = 0;
    double lref = -20.0, loss = 0.0, prog = -100.0;
    float cur = 1, target = 1, step = 0, curDb = 0, targetL = -9, manDb = 0, outM = -70, limGr = 0;
    int segLen = 480, since = 0, silentSegs = 0, state = waiting;
    bool haveRef = false, isAuto = true;
};

// Default true-peak ceiling -1.5 dBTP (Caleb's pick, 2026-12-11). Measured: a 128 kb/s AAC encode then peaks at
// -0.37 dBTP (at -1 it went over, +0.15), and loudness costs about half of what -2 did.
constexpr float defaultCeilingDb = -1.5f;

//==============================================================================
// Suite EQ: LOW / MID / HIGH / AIR plus the compact view's TONE and CLARITY, before the auto gain
// (so the loudness stays on target). Gains glide (20 ms) and the coefficients follow every 16 samples.
// When every band sits at 0 dB the stage is skipped entirely, so neutral settings stay bit-exact.
class SuiteEq
{
public:
    static constexpr int numBands = 7;

    void prepare (double fs)
    {
        sampleRate = fs;
        glide = (float) (1.0 - std::exp (-16.0 / (0.02 * fs)));
        reset();
    }
    void reset() noexcept
    {
        cur = target; cF = tF; cQ = tQ;
        for (int b = 0; b < numBands; ++b) { design (f[0][(size_t) b], b); f[1][(size_t) b] = f[0][(size_t) b]; f[0][(size_t) b].reset(); f[1][(size_t) b].reset(); }
        counter = 0;
        for (int b = 0; b < numBands; ++b) on[(size_t) b] = cur[(size_t) b] != 0.0f;
        active = anyNonZero (cur);
    }
    void setGains (const std::array<float, numBands>& g) noexcept
    {
        target = g;
        if (anyNonZero (target)) active = true;
    }
    // parametric dots: frequency and Q of the four EQ bands (0 = the band's default)
    void setShape (const std::array<float, 4>& freqHz, const std::array<float, 4>& q) noexcept { tF = freqHz; tQ = q; }
    bool isActive() const noexcept { return active; }

    inline void process (float& l, float& r) noexcept
    {
        if (! active) return;
        if (counter == 0) update();
        counter = (counter + 1) & 15;
        double a = l, b = r;
        for (int k = 0; k < numBands; ++k)
            if (on[(size_t) k]) { a = f[0][(size_t) k].process (a); b = f[1][(size_t) k].process (b); }
        l = (float) a; r = (float) b;
    }

private:
    static bool anyNonZero (const std::array<float, numBands>& g) noexcept
    {
        for (auto v : g) if (v != 0.0f) return true;
        return false;
    }
    void design (Biquad& q, int k) const noexcept
    {
        if (k < 4) designEq (q, (EqBand) k, cur[(size_t) k], sampleRate, cF[(size_t) k], cQ[(size_t) k]);
        else       designEq (q, (EqBand) k, cur[(size_t) k], sampleRate);
    }
    static bool glideLog (float& c, float t, float amt) noexcept
    {
        if (c == t) return false;
        if (c <= 0.0f || t <= 0.0f) { c = t; return true; }
        c = std::exp (std::log (c) + (std::log (t) - std::log (c)) * amt);
        if (std::abs (c / t - 1.0f) < 0.001f) c = t;
        return true;
    }
    void update() noexcept
    {
        bool moving = false;
        for (int k = 0; k < numBands; ++k)
        {
            float& c = cur[(size_t) k];
            const float t = target[(size_t) k];
            bool shape = false;
            if (k < 4) { shape |= glideLog (cF[(size_t) k], tF[(size_t) k], glide); shape |= glideLog (cQ[(size_t) k], tQ[(size_t) k], glide); }
            if (c == t && ! (shape && c != 0.0f)) { on[(size_t) k] = c != 0.0f; continue; }
            on[(size_t) k] = true;
            if (c != t) { c += (t - c) * glide; if (std::abs (t - c) < 0.002f) c = t; }
            moving = true;
            if (c == 0.0f && t == 0.0f) { on[(size_t) k] = false; f[0][(size_t) k].reset(); f[1][(size_t) k].reset(); continue; }
            for (int ch = 0; ch < 2; ++ch)
            {
                auto& q = f[(size_t) ch][(size_t) k];
                const double z1 = q.z1, z2 = q.z2;
                design (q, k);
                q.z1 = z1; q.z2 = z2;
            }
        }
        // everything back at 0 dB and settled: leave the stage out again (bit-exact neutral)
        if (! moving && ! anyNonZero (cur)) { active = false; for (auto& ch : f) for (auto& q : ch) q.reset(); counter = 0; }
    }

    double sampleRate = 48000;
    float glide = 0.1f;
    std::array<float, numBands> cur {}, target {};
    std::array<float, 4> cF {}, tF {}, cQ {}, tQ {};    // 0 = default frequency / Q
    std::array<std::array<Biquad, numBands>, 2> f {};
    std::array<bool, numBands> on {};   // bands at 0 dB and settled are skipped
    int counter = 0;
    bool active = false;
};

//==============================================================================
// Suite compressor: stereo-linked glue compressor after the EQ, before the auto gain (which restores the loudness).
// RMS detector (2 ms) with a fixed 90 Hz high-pass in the side chain, so kicks and bass do not pump the mix;
// 6 dB soft knee; attack / release on the gain in dB. AMOUNT is a parallel mix (0 % = off): when it rests at 0
// the stage is skipped entirely, so neutral settings stay bit-exact.
struct CompSettings { float threshDb = -18.0f, ratio = 2.0f, amount = 0.0f, attackMs = 10.0f, releaseMs = 100.0f; };

class SuiteComp
{
public:
    void prepare (double fs)
    {
        sampleRate = fs;
        // side-chain high-pass, 2nd order Butterworth at 90 Hz
        const double w = 2.0 * 3.14159265358979323846 * 90.0 / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * 0.7071067811865476), a0 = 1 + al;
        for (auto* h : { &hpL, &hpR }) { h->b0 = (1 + cw) / 2 / a0; h->b1 = -(1 + cw) / a0; h->b2 = (1 + cw) / 2 / a0; h->a1 = -2 * cw / a0; h->a2 = (1 - al) / a0; }
        kRms = (float) (1.0 - std::exp (-1.0 / (0.002 * fs)));
        mixGlide = (float) (1.0 - std::exp (-1.0 / (0.02 * fs)));
        set (target);
        reset();
    }
    void reset() noexcept
    {
        hpL.reset(); hpR.reset(); ms = 0; grDb = 0; mix = target.amount / 100.0f;
        active = mix > 0.0f;
    }
    void set (const CompSettings& c) noexcept
    {
        target = c;
        thresh = c.threshDb;
        // Conservative linear precheck: leave 0.01 dB for roundoff at the lower-knee comparison.
        belowKnee = std::pow(10.0f,(thresh-0.5f*knee-0.01f)*0.1f); slope = 1.0f / std::max (1.0f, c.ratio) - 1.0f;
        aAtk = (float) (1.0 - std::exp (-1.0 / (std::max (0.05, (double) c.attackMs) * 0.001 * sampleRate)));
        aRel = (float) (1.0 - std::exp (-1.0 / (std::max (1.0, (double) c.releaseMs) * 0.001 * sampleRate)));
        if (c.amount > 0.0f) active = true;
    }
    bool isActive() const noexcept { return active; }
    float gainReductionDb() const noexcept { return -grDb * mix; }

    inline void process (float& l, float& r) noexcept
    {
        if (! active) return;
        const float want = target.amount / 100.0f;
        if (mix != want) { mix += (want - mix) * mixGlide; if (std::abs (want - mix) < 1.0e-4f) mix = want; }

        const float sl = (float) hpL.process (l), sr = (float) hpR.process (r);
        ms += (std::max (sl * sl, sr * sr) - ms) * kRms;
        ms = ms < 1.0e-20f ? 0.0f : ms;                    // no denormals in silence
        float t = 0.0f;
        if(ms+1.0e-20f >= belowKnee) {
            const float lvl = 10.0f * std::log10 (ms + 1.0e-20f);
            const float over = lvl - thresh;
            if (2.0f * over >= knee) t = slope * over;
            else if (2.0f * over > -knee) { const float q = over + knee * 0.5f; t = slope * q * q / (2.0f * knee); }
        }
        grDb += (t - grDb) * (t < grDb ? aAtk : aRel);
        const float g = grDb==0.0f ? 1.0f : std::exp (grDb * 0.11512925464970228f);
        const float k = mix * (g - 1.0f) + 1.0f;           // parallel mix of dry and compressed
        l *= k; r *= k;

        if (mix == 0.0f && want == 0.0f) { active = false; hpL.reset(); hpR.reset(); ms = 0; grDb = 0; }
    }

private:
    static constexpr float knee = 6.0f;
    double sampleRate = 48000;
    Biquad hpL, hpR;
    CompSettings target;
    float belowKnee = 0.0079f;
    float thresh = -18, slope = -0.5f, aAtk = 0.01f, aRel = 0.001f, kRms = 0.01f, mixGlide = 0.001f;
    float ms = 0, grDb = 0, mix = 0;
    bool active = false;
};

//==============================================================================
// Transient control: ATTACK lifts or softens the start of every hit, SUSTAIN lifts or tucks the ring-out.
// Level-independent (it works on the difference between a fast and a slow envelope, in dB), stereo-linked,
// so steady tones pass unchanged. Up to +-9 dB. At 0 / 0 the stage is skipped (bit-exact neutral).
class SuiteTransient
{
public:
    void prepare (double fs)
    {
        auto k = [fs] (double ms) { return (float) (1.0 - std::exp (-1.0 / (ms * 0.001 * fs))); };
        aFast = k (0.5); rFast = k (60.0); aSlow = k (25.0); rSlow = k (60.0);
        rTail = k (700.0); smooth = k (1.0); glide = k (20.0);
        win = std::max (1, (int) std::lround (0.011 * fs));     // 11 ms: longer than half a cycle of 50 Hz
        dqI.assign ((size_t) win + 2, 0); dqV.assign ((size_t) win + 2, 0.0f);
        reset();
    }
    void reset() noexcept
    {
        eFast = eSlow = eTail = 0; gDb = 0; att = tAtt; sus = tSus;
        head = tail = 0; n = 0;
        active = att != 0.0f || sus != 0.0f;
    }
    void set (float attackPct, float sustainPct) noexcept
    {
        tAtt = attackPct / 100.0f; tSus = sustainPct / 100.0f;
        if (tAtt != 0.0f || tSus != 0.0f) active = true;
    }
    bool isActive() const noexcept { return active; }

    inline void process (float& l, float& r) noexcept
    {
        if (! active) return;
        if (att != tAtt) { att += (tAtt - att) * glide; if (std::abs (tAtt - att) < 1.0e-4f) att = tAtt; }
        if (sus != tSus) { sus += (tSus - sus) * glide; if (std::abs (tSus - sus) < 1.0e-4f) sus = tSus; }

        // level = the highest peak of the last 11 ms (sliding maximum): steady on any tone above 50 Hz,
        // and it rises at once on a hit
        const float x = std::max (std::abs (l), std::abs (r));
        const int cap = (int) dqV.size();
        while (head != tail && dqV[(size_t) ((tail - 1 + cap) % cap)] <= x) tail = (tail - 1 + cap) % cap;
        dqV[(size_t) tail] = x; dqI[(size_t) tail] = n; tail = (tail + 1) % cap;
        while (n - dqI[(size_t) head] >= win) head = (head + 1) % cap;
        ++n;
        const float pk = dqV[(size_t) head];

        eFast += (pk - eFast) * (pk > eFast ? aFast : rFast);
        // slow follower: rises slowly toward the fast one, never sits above it, so the hit ends when the
        // sound starts to decay (the decay belongs to SUSTAIN only)
        eSlow = eFast > eSlow ? eSlow + (eFast - eSlow) * aSlow : eFast;
        eTail += (pk - eTail) * (pk > eTail ? aFast : rTail);
        if (eTail < 1.0e-9f) { eFast = eSlow = eTail = 0.0f; }     // silence: no denormals
        const float hit  = std::max (0.0f, 20.0f * std::log10 ((eFast + 1.0e-9f) / (eSlow + 1.0e-9f)) - 0.2f);
        // ring-out: how far the sound has fallen below its recent hit. Deep gaps (12 to 18 dB down, the
        // silence between hits) fade back to no change, so the next hit is never lifted by SUSTAIN.
        const float fall = 20.0f * std::log10 ((eTail + 1.0e-9f) / (eFast + 1.0e-9f));
        // SUSTAIN only acts while the sound is falling: never during the rise of a hit
        const float ring = (pk > eFast || hit > 0.0f) ? 0.0f
                         : std::max (0.0f, (fall < 12.0f ? fall : std::max (0.0f, 2.0f * (18.0f - fall))) - 0.2f);
        const float want = std::clamp (att * 1.0f * hit + sus * 1.0f * ring, -9.0f, 9.0f);
        gDb += (want - gDb) * smooth;
        const float g = std::exp (gDb * 0.11512925464970228f);
        l *= g; r *= g;
        if (att == 0.0f && sus == 0.0f && tAtt == 0.0f && tSus == 0.0f && std::abs (gDb) < 1.0e-4f)
        { active = false; eFast = eSlow = eTail = 0; gDb = 0; head = tail = 0; }
    }

private:
    float aFast = 0.1f, rFast = 0.001f, aSlow = 0.01f, rSlow = 0.001f, rTail = 0.0001f, smooth = 0.02f, glide = 0.001f;
    float eFast = 0, eSlow = 0, eTail = 0, gDb = 0, att = 0, sus = 0, tAtt = 0, tSus = 0;
    std::vector<int64_t> dqI;
    std::vector<float> dqV;
    int win = 528, head = 0, tail = 0;
    int64_t n = 0;
    bool active = false;
};

//==============================================================================
// Stereo: WIDTH (mid/side; 0 % mono, 100 % untouched, 200 % wide), PAN (balance) and SWAP (L/R, 10 ms crossfade).
// Widening only adds side above ~150 Hz, so bass stays as it was, and the mono sum (phone speakers, clubs)
// never changes: mid is not touched. Everything glides (20 ms). Untouched settings skip the stage (bit-exact).
class SuiteStereo
{
public:
    void prepare (double fs)
    {
        glide = (float) (1.0 - std::exp (-1.0 / (0.02 * fs)));
        swapStep = (float) (1.0 / (0.01 * fs));
        const double w = 2.0 * 3.14159265358979323846 * 150.0 / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * 0.7071067811865476), a0 = 1 + al;
        hp.b0 = (1 + cw) / 2 / a0; hp.b1 = -(1 + cw) / a0; hp.b2 = (1 + cw) / 2 / a0; hp.a1 = -2 * cw / a0; hp.a2 = (1 - al) / a0;
        reset();
    }
    void reset() noexcept
    {
        hp.reset(); width = tWidth; pan = tPan; sw = tSwap ? 1.0f : 0.0f;
        active = ! idle();
    }
    void set (float widthPct, float panPct, bool swap) noexcept
    {
        tWidth = widthPct / 100.0f; tPan = std::clamp (panPct / 100.0f, -1.0f, 1.0f); tSwap = swap;
        if (! idle()) active = true;
    }
    bool isActive() const noexcept { return active; }

    inline void process (float& l, float& r) noexcept
    {
        if (! active) return;
        if (width != tWidth) { width += (tWidth - width) * glide; if (std::abs (tWidth - width) < 1.0e-5f) width = tWidth; }
        if (pan != tPan)     { pan += (tPan - pan) * glide;       if (std::abs (tPan - pan) < 1.0e-5f) pan = tPan; }
        const float swTarget = tSwap ? 1.0f : 0.0f;
        if (sw != swTarget)  sw = sw < swTarget ? std::min (swTarget, sw + swapStep) : std::max (swTarget, sw - swapStep);

        const float m = 0.5f * (l + r), sd = 0.5f * (l - r);
        const float hs = (float) hp.process (sd);
        const float side = width <= 1.0f ? sd * width : sd + (width - 1.0f) * hs;
        float a = m + side, b = m - side;
        if (sw > 0.0f) { const float na = a + sw * (b - a), nb = b + sw * (a - b); a = na; b = nb; }
        a *= pan > 0.0f ? 1.0f - pan : 1.0f;
        b *= pan < 0.0f ? 1.0f + pan : 1.0f;
        l = a; r = b;
        if (idle() && width == tWidth && pan == tPan && sw == 0.0f) { active = false; hp.reset(); }
    }

private:
    bool idle() const noexcept { return tWidth == 1.0f && tPan == 0.0f && ! tSwap; }
    Biquad hp;
    float glide = 0.001f, swapStep = 0.002f, width = 1, pan = 0, sw = 0, tWidth = 1, tPan = 0;
    bool tSwap = false, active = false;
};

//==============================================================================
// Saturation: DRIVE 0..100 %, TYPE Tube (asymmetric, warm even harmonics), Tape (symmetric, soft odd harmonics),
// Transform (firmer, denser harmonics). Only the distortion itself goes through the curve: the clean signal passes
// untouched (no top-end loss), and the distortion is anti-aliased (first-order antiderivative method), so no
// oversampling and no added latency. At 0 % the stage is skipped (bit-exact neutral).
class SuiteSat
{
public:
    void prepare (double fs) { glide = (float) (1.0 - std::exp (-1.0 / (0.02 * fs))); reset(); }
    void reset() noexcept { amt = tAmt; type = tType; u1[0] = u1[1] = 0; valid[0] = valid[1] = false; active = amt > 0.0f; }
    void set (float drivePct, int satType) noexcept
    {
        tAmt = std::clamp (drivePct / 100.0f, 0.0f, 1.0f);
        if (satType != type) { tType = satType; if (amt == 0.0f) type = satType; }
        if (tAmt > 0.0f) active = true;
    }
    bool isActive() const noexcept { return active; }

    inline void process (float& l, float& r) noexcept
    {
        if (! active) return;
        // a type change fades the drive down and back up, so the curve never jumps
        const float want = tType != type ? 0.0f : tAmt;
        if (amt != want) { amt += (want - amt) * glide; if (std::abs (want - amt) < 1.0e-5f) amt = want; }
        if (amt == 0.0f && tType != type) { type = tType; u1[0] = u1[1] = 0; valid[0] = valid[1] = false; }
        if (amt == 0.0f && tAmt == 0.0f) { active = false; u1[0] = u1[1] = 0; valid[0] = valid[1] = false; return; }
        const double pre = 1.0 + 3.0 * amt;
        l = (float) (l + amt * residualCached (pre * l, 0) / pre);
        r = (float) (r + amt * residualCached (pre * r, 1) / pre);
    }

private:
    static double logCosh (double u) noexcept { const double a = std::abs (u); return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453; }
    static constexpr double bias = 0.25;
    const double tubeTb = std::tanh (bias), tubeInvC = 1.0 / (1.0 - tubeTb * tubeTb), tubeLcB = logCosh (bias);
    // curve minus the straight line (the distortion only), and its antiderivative
    double r (double u) const noexcept
    {
        switch (type)
        {
            case 0:  return (std::tanh (u + bias) - tubeTb) * tubeInvC - u;
            case 2:  return u / std::sqrt (1.0 + u * u) - u;
            default: return std::tanh (u) - u;
        }
    }
    double R (double u) const noexcept
    {
        switch (type)
        {
            case 0:  return (logCosh (u + bias) - tubeLcB - u * tubeTb) * tubeInvC - 0.5 * u * u;
            case 2:  return std::sqrt (1.0 + u * u) - 1.0 - 0.5 * u * u;
            default: return logCosh (u) - 0.5 * u * u;
        }
    }
    inline double residualCached (double u, int ch) noexcept
    {
        const double prev=u1[ch], d=u-prev;
        double y;
        if(std::abs(d)>1.0e-6) {
            const double curR=R(u), priorR=valid[ch]?cached[ch]:R(prev);
            y=(curR-priorR)/d;
            cached[ch]=curR;
            valid[ch]=true;
        } else {
            y=r(0.5*(u+prev));
            if(u!=prev)valid[ch]=false;
        }
        u1[ch]=u;
        return y;
    }

    float glide = 0.001f, amt = 0, tAmt = 0;
    int type = 1, tType = 1;
    double u1[2] {}, cached[2] {};
    bool valid[2] {};
    bool active = false;
};

//==============================================================================
struct EngineParams
{
    bool  autoGain = true;
    float targetLufs = -9.0f;
    float inputDb = 0.0f;
    float ceilingDb = defaultCeilingDb;
    float outputDb = 0.0f;
    bool  bypass = false;
    bool  suite = true;                       // false = LIMITER mode: the 0.1 chain only
    std::array<float, SuiteEq::numBands> eqDb {}; // low, mid, high, air, toneLow, toneHigh, clarity
    CompSettings comp;
    float trAttack = 0.0f, trSustain = 0.0f;   // -100..100 %
    float widthPct = 100.0f, panPct = 0.0f; bool swap = false;
    float satDrive = 0.0f; int satType = 1;     // 0 Tube, 1 Tape, 2 Transform
    std::array<float, 4> eqFreq {}, eqQ {};     // parametric dots (0 = the band's default)
    bool  limOn = true;                         // limiter power button (MASTER mode only; LIMITER mode always limits)
};

// The whole chain: auto gain -> true-peak limiter -> output trim, with a latency-matched bypass.
class Engine
{
public:
    void prepare (double fs)
    {
        sampleRate = fs;
        rider.prepare (fs);
        eq.prepare (fs);
        comp.prepare (fs);
        trans.prepare (fs);
        stereo.prepare (fs);
        sat.prepare (fs);
        limiter.prepare (fs); wider.prepare (fs); (void)TruePeakDetector::coeffsT();
        outMeter.prepare (fs);
        lat = limiter.latency();
        switchWarmLen=std::max(lat+64,(int)std::lround(fs*.03));
        switchFadeLen=std::max(1,(int)std::lround(fs*.01));
        switchStep=1.0f/(float)switchFadeLen;
        for (auto& d : dry) d.assign ((size_t) lat + 1, 0.0f);
        rampLen = std::max (1, (int) std::lround (fs * 0.02));
        reset();
    }

    void reset() noexcept
    {
        eq.setGains (params.suite ? params.eqDb : std::array<float, SuiteEq::numBands> {});
        eq.setShape (params.eqFreq, params.eqQ);
        comp.set (suiteComp (params));
        trans.set (params.suite ? params.trAttack : 0.0f, params.suite ? params.trSustain : 0.0f);
        setStereo (params);
        sat.set (params.suite ? params.satDrive : 0.0f, params.satType);
        eq.reset(); comp.reset(); trans.reset(); stereo.reset(); sat.reset(); rider.reset(); limiter.reset(); wider.reset(); outMeter.reset();
        for (auto& d : dry) std::fill (d.begin(), d.end(), 0.0f);
        dPos = 0; liveMaster=params.suite; switchActive=false; switchWarm=0; switchMix=0;
        outGain = outTarget = dbToGain (params.outputDb); outStep = 0; outLeft = 0;
        byp = byTarget = params.bypass ? 1.0f : 0.0f;
        limiter.setCeilingDb (params.ceilingDb); wider.setCeilingDb (params.limOn?params.ceilingDb:24.0f);
        rider.setParams (params.autoGain, params.targetLufs, params.inputDb);
        peakIn = peakOut = 0; tpHold = 0;
    }

    void setParams (const EngineParams& p) noexcept
    {
        params = p;
        eq.setGains (p.suite ? p.eqDb : std::array<float, SuiteEq::numBands> {});
        eq.setShape (p.eqFreq, p.eqQ);
        comp.set (suiteComp (p));
        trans.set (p.suite ? p.trAttack : 0.0f, p.suite ? p.trSustain : 0.0f);
        setStereo (p);
        sat.set (p.suite ? p.satDrive : 0.0f, p.satType);
        rider.setParams (p.autoGain, p.targetLufs, p.inputDb);
        limiter.setCeilingDb (p.ceilingDb); wider.setCeilingDb (p.limOn?p.ceilingDb:24.0f);
        const float og = dbToGain (std::min (0.0f, p.outputDb));
        if (og != outTarget) { outTarget = og; outLeft = rampLen; outStep = (outTarget - outGain) / (float) rampLen; }
        byTarget = p.bypass ? 1.0f : 0.0f;
    }

    int latency() const noexcept { return lat; }
    float currentLimiterGain() const noexcept {
        float a = liveMaster ? wider.currentGain() : limiter.currentGain();
        if(!switchActive || switchMix==0.0f) return a;
        const float b = liveMaster ? limiter.currentGain() : wider.currentGain();
        return a + switchMix * (b-a);
    }


    void setStereo (const EngineParams& p) noexcept
    {
        if (p.suite) stereo.set (p.widthPct, p.panPct, p.swap); else stereo.set (100.0f, 0.0f, false);
    }

    // limiter off: nothing is limited (ceiling far above full scale); its delay stays, so latency never changes
    static float limCeiling (const EngineParams& p) noexcept { return (p.limOn || ! p.suite) ? p.ceilingDb : 24.0f; }

    static CompSettings suiteComp (const EngineParams& p) noexcept
    {
        CompSettings c = p.comp;
        if (! p.suite) c.amount = 0.0f;
        return c;
    }

    struct SpectrumTap
    {
        float* pre = nullptr;
        float* post = nullptr;
        int start1 = 0, count1 = 0, start2 = 0, count2 = 0;
    };

    // ch: 1 or 2 channels, processed in place.
    void process (float* const* ch, int numCh, int n, const SpectrumTap* tap = nullptr) noexcept
    {
        float* L = ch[0];
        float* R = numCh > 1 ? ch[1] : nullptr;
        const float byStep = 1.0f / (float) std::max (1, (int) std::lround (sampleRate * 0.01));
        for (int i = 0; i < n; ++i)
        {
            const float inL = sanitize (L[i]);
            const float inR = R ? sanitize (R[i]) : inL;
            peakIn = std::max (peakIn, std::max (std::abs (inL), std::abs (inR)));

            // latency-matched dry path for bypass
            const int rd = dPos==lat ? 0 : dPos+1;
            const float dl = dry[0][(size_t) rd], dr = dry[1][(size_t) rd];
            dry[0][(size_t) dPos] = inL; dry[1][(size_t) dPos] = inR;
            dPos = rd;

            float a = inL, b = inR;
            eq.process (a, b);
            if (tap != nullptr && i < tap->count1 + tap->count2)
            {
                const int at = i < tap->count1 ? tap->start1 + i : tap->start2 + i - tap->count1;
                tap->pre[at] = 0.5f * (inL + inR);
                tap->post[at] = params.bypass ? tap->pre[at] : 0.5f * (a + b);
            }
            comp.process (a, b);
            trans.process (a, b);
            stereo.process (a, b);
            sat.process (a, b);
            const float g = rider.next (a, b);
            a *= g; b *= g;
            runLimiter(a,b);

            if (outLeft > 0) { outGain += outStep; if (--outLeft == 0) outGain = outTarget; }
            a *= outGain; b *= outGain;

            if (outMeter.push (a, b))
            {
                rider.setOutputMomentary (outMeter.momentary());
                rider.setLimiterGr (liveMaster ? wider.averageGrDb() : limiter.averageGrDb());
            }
            peakOut = std::max (peakOut, std::max (std::abs (a), std::abs (b)));

            if (byp != byTarget)
                byp = byTarget > byp ? std::min (byTarget, byp + byStep) : std::max (byTarget, byp - byStep);
            if (byp >= 1.0f)      { a = dl; b = dr; }
            else if (byp > 0.0f)  { a += (dl - a) * byp; b += (dr - b) * byp; }

            L[i] = a;
            if (R) R[i] = b;
        }
    }

    // read-outs (audio thread; the processor publishes them)
    SuiteEq eq;
    SuiteComp comp;
    SuiteTransient trans;
    SuiteStereo stereo;
    SuiteSat sat;
    AutoGain rider;
    TruePeakLimiter limiter; WiderLimiter wider;
    LoudnessMeter outMeter;
    float peakIn = 0, peakOut = 0, tpHold = 0;
    EngineParams params;

private:
    inline void runLimiter(float& a,float& b) noexcept {
        if(!switchActive && params.suite==liveMaster){
            if(liveMaster)wider.process(a,b);else limiter.process(a,b);
            return;
        }
        if(!switchActive){
            switchActive=true;
            switchWarm=switchWarmLen;
            switchMix=0.0f;
            if(liveMaster)limiter.reset();else wider.reset();
        }
        if(params.suite==liveMaster && switchMix==0.0f){
            switchActive=false;
            if(liveMaster)wider.process(a,b);else limiter.process(a,b);
            return;
        }
        float inL=a,inR=b;
        if(liveMaster){wider.process(a,b);limiter.process(inL,inR);}
        else{limiter.process(a,b);wider.process(inL,inR);}
        if(switchWarm>0){--switchWarm;return;}
        float target=params.suite==liveMaster?0.0f:1.0f;
        switchMix=target>switchMix?std::min(target,switchMix+switchStep):std::max(target,switchMix-switchStep);
        if(switchMix>=1.0f){a=inL;b=inR;liveMaster=!liveMaster;switchActive=false;switchMix=0.0f;}
        else if(switchMix>0.0f){a+=switchMix*(inL-a);b+=switchMix*(inR-b);}
        else switchActive=false;
    }
    bool liveMaster=true,switchActive=false;
    int switchWarmLen=1440,switchWarm=0,switchFadeLen=480;
    float switchStep=1.0f/480.f,switchMix=0.0f;
    double sampleRate = 48000;
    int lat = 0, dPos = 0, rampLen = 960, outLeft = 0;
    std::array<std::vector<float>, 2> dry;
    float outGain = 1, outTarget = 1, outStep = 0, byp = 0, byTarget = 0;
};
} // namespace omega

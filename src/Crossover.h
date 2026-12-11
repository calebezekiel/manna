// MANNA DSP core - zero-latency 4th-order Linkwitz-Riley crossover.
// Topology: TPT (topology-preserving transform) state-variable filters, the
// same approach juce::dsp::LinkwitzRileyFilter uses. One Butterworth SVF on the
// input produces LP2/HP2, which each feed a second Butterworth SVF:
//   low  = LP2(LP2(x)),  high = HP2(HP2(x))
// low + high is an allpass (flat magnitude), so 0 depth = transparent level.
// TPT is modulation-safe, so the crossover frequency can change per block.
#pragma once
#include <cmath>
#include "NoDenormals.h"

namespace manna {

struct SvfCoeffs {
    float a1 = 0, a2 = 0, a3 = 0, k = 1.41421356f;
    void set(double fc, double fs) noexcept {
        const double g = std::tan(3.14159265358979323846 * fc / fs);
        const double kk = 1.4142135623730951; // 1/Q, Q = 0.7071 (Butterworth)
        const double A1 = 1.0 / (1.0 + g * (g + kk));
        a1 = static_cast<float>(A1);
        a2 = static_cast<float>(g * A1);
        a3 = static_cast<float>(g * g * A1);
        k = static_cast<float>(kk);
    }
};

struct SvfState {
    float ic1 = 0, ic2 = 0;
    // Returns LP; writes HP.
    inline float process(float x, const SvfCoeffs& c, float& hp) noexcept {
        const float v3 = x - ic2;
        const float v1 = c.a1 * ic1 + c.a2 * v3;
        const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        hp = x - c.k * v1 - v2;
        return v2;
    }
    inline float lowpass(float x, const SvfCoeffs& c) noexcept { float hp; return process(x, c, hp); }
    inline float highpass(float x, const SvfCoeffs& c) noexcept { float hp; process(x, c, hp); return hp; }
    void reset() noexcept { ic1 = ic2 = 0; }
    void flush() noexcept { ic1 = flushTiny(ic1); ic2 = flushTiny(ic2); }
    bool finite() const noexcept { return std::isfinite(ic1) && std::isfinite(ic2); }
    bool hasSubnormal() const noexcept {
        return std::fpclassify(ic1) == FP_SUBNORMAL || std::fpclassify(ic2) == FP_SUBNORMAL;
    }
};

class LR4Crossover {
public:
    void prepare(double sampleRate) noexcept { fs = sampleRate; setFrequency(150.0f, true); reset(); }
    void setFrequency(float hz, bool force = false) noexcept {
        const float clamped = clampHz(hz);
        if (!force && std::fabs(clamped - currentHz) < 1.0e-4f) return;
        currentHz = clamped;
        c.set(clamped, fs);
    }
    float frequency() const noexcept { return currentHz; }
    inline void process(float x, float& low, float& high) noexcept {
        float hp1;
        const float lp1 = s1.process(x, c, hp1);
        low = s2.lowpass(lp1, c);
        high = s3.highpass(hp1, c);
    }
    void reset() noexcept { s1.reset(); s2.reset(); s3.reset(); }
    void flush() noexcept { s1.flush(); s2.flush(); s3.flush(); }
    bool finite() const noexcept { return s1.finite() && s2.finite() && s3.finite(); }
    bool hasSubnormal() const noexcept { return s1.hasSubnormal() || s2.hasSubnormal() || s3.hasSubnormal(); }
private:
    float clampHz(float hz) const noexcept {
        const float hi = static_cast<float>(fs * 0.45);
        if (std::isnan(hz)) return 150.0f;
        return hz < 20.0f ? 20.0f : (hz > hi ? hi : hz);
    }
    double fs = 48000.0;
    float currentHz = -1.0f;
    SvfCoeffs c;
    SvfState s1, s2, s3;
};

} // namespace manna

// MANNA DSP core - one-pole exponential slew smoother.
// Equivalent role to juce::SmoothedValue (multiplicative/exponential flavour):
// y += (1 - c) * (target - y), c = exp(-1 / (tau * fs)). With tau = 2 ms the
// gain can move at most (1 - c) per sample, which is the anti-click guarantee
// the click tests check against.
#pragma once
#include <cmath>

namespace manna {

class OnePoleSmoother {
public:
    void prepare(double sampleRate, double timeMs) noexcept {
        coeff = (timeMs <= 0.0) ? 0.0f
                                : static_cast<float>(std::exp(-1.0 / (timeMs * 0.001 * sampleRate)));
    }
    void reset(float value) noexcept { y = value; }
    float process(float target) noexcept {
        y = target + coeff * (y - target);
        const float d = y - target;
        if (d > -1.0e-9f && d < 1.0e-9f) y = target; // settle exactly, no denormal tail
        return y;
    }
    float current() const noexcept { return y; }
    float maxStepPerUnit() const noexcept { return 1.0f - coeff; } // max |dy| per sample for a unit jump
private:
    float coeff = 0.0f;
    float y = 1.0f;
};

// Attack/release one-pole used by the trance gate (separate rise/fall times).
class AttackReleaseSmoother {
public:
    void prepare(double sampleRate, double attackMs, double releaseMs) noexcept {
        sr = sampleRate;
        setTimes(attackMs, releaseMs);
    }
    void setTimes(double attackMs, double releaseMs) noexcept {
        atk = coef(attackMs);
        rel = coef(releaseMs);
    }
    void reset(float v) noexcept { y = v; }
    float process(float target) noexcept {
        const float c = (target > y) ? atk : rel;
        y = target + c * (y - target);
        const float d = y - target;
        if (d > -1.0e-9f && d < 1.0e-9f) y = target;
        return y;
    }
    float current() const noexcept { return y; }
private:
    float coef(double ms) const noexcept {
        return ms <= 0.0 ? 0.0f : static_cast<float>(std::exp(-1.0 / (ms * 0.001 * sr)));
    }
    double sr = 48000.0;
    float atk = 0.0f, rel = 0.0f, y = 1.0f;
};

} // namespace manna

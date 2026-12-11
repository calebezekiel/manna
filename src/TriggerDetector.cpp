#include "TriggerDetector.h"

namespace manna {

void TriggerDetector::prepare(double sampleRate) noexcept {
    sr = sampleRate;
    lpCoef = static_cast<float>(1.0 - std::exp(-2.0 * 3.14159265358979323846 * 250.0 / sr));
    atk = static_cast<float>(std::exp(-1.0 / (0.0002 * sr)));
    rel = static_cast<float>(std::exp(-1.0 / (0.040 * sr)));
    refractory = static_cast<int64_t>(0.050 * sr);
    mTimeout = static_cast<int64_t>(1.5 * sr);
    zcStart = static_cast<int64_t>(0.010 * sr);
    zcEnd = static_cast<int64_t>(0.060 * sr);
    reset();
}

void TriggerDetector::reset() noexcept {
    lp = env = peak = prevLp = 0;
    armed = true; trough = 0;
    sinceOnset = int64_t(1) << 40;
    measuring = false;
}

void TriggerDetector::beginBlock() noexcept {
    const int req = fitRequest.exchange(0, std::memory_order_acq_rel);
    if (req > 0) {
        fitTarget = req; fitCollected = 0; measuring = false;
        sumDecay = 0; sumF0 = 0; f0Count = 0;
        fitBusy.store(true, std::memory_order_release);
    }
}

bool TriggerDetector::process(float x) noexcept {
    ++counter;
    lp += lpCoef * (x - lp);
    const float s = kickFocus ? lp : x;
    const float a = std::fabs(s);
    env = (a > env) ? a + atk * (env - a) : a + rel * (env - a);
    if (sinceOnset < (int64_t(1) << 40)) ++sinceOnset;

    bool onset = false;
    if (armed) {
        // Onset needs the threshold AND a real rise (+6 dB over the lowest level
        // since re-arming), so a hit's own decaying tail can never re-trigger.
        if (env < trough) trough = env;
        if (env > thr && env > trough * 2.0f && sinceOnset > refractory) {
            onset = true; armed = false; peak = env; sinceOnset = 0;
        }
    } else {
        if (env > peak) peak = env;
        if (env < peak * 0.25f) { armed = true; trough = env; }
    }

    // ---- Auto-Fit measurement ----
    if (fitTarget > 0) {
        if (onset) {
            if (measuring) finishHit();
            if (fitTarget > 0) { // finishHit may have completed the fit
                measuring = true; mOnset = counter; mLastAbove = counter; mPeak = 0; mZc = 0;
            }
        }
        if (measuring) {
            if (a > mPeak) mPeak = a;
            if (a >= mPeak * 0.031622777f) mLastAbove = counter; // within -30 dB of the hit's peak
            const int64_t age = counter - mOnset;
            if (age > zcStart && age <= zcEnd && ((s >= 0.0f) != (prevLp >= 0.0f))) ++mZc;
            if (age > mTimeout) finishHit();
        }
    }
    prevLp = s;
    return onset;
}

void TriggerDetector::skipSilence(int numSamples) noexcept {
    counter += numSamples;
    if (sinceOnset < (int64_t(1) << 40)) sinceOnset += numSamples;
    lp = env = prevLp = 0;
    armed = true; trough = 0;
    if (measuring && counter - mOnset > mTimeout) finishHit();
}

void TriggerDetector::finishHit() noexcept {
    measuring = false;
    const double decayMs = 1000.0 * double(mLastAbove - mOnset) / sr;
    if (decayMs >= 5.0) { // ignore spurious blips
        sumDecay += decayMs;
        if (mZc >= 2) { sumF0 += (mZc * 0.5) / (double(zcEnd - zcStart) / sr); ++f0Count; }
        ++fitCollected;
    }
    if (fitCollected >= fitTarget) publishFit();
}

void TriggerDetector::publishFit() noexcept {
    resDecay.store(static_cast<float>(sumDecay / fitCollected), std::memory_order_relaxed);
    resF0.store(f0Count ? static_cast<float>(sumF0 / f0Count) : 0.0f, std::memory_order_relaxed);
    resHits.store(fitCollected, std::memory_order_relaxed);
    resGeneration.fetch_add(1, std::memory_order_release);
    fitTarget = 0;
    fitBusy.store(false, std::memory_order_release);
}

bool TriggerDetector::pollAutoFit(AutoFitResult& out) noexcept {
    const int g = resGeneration.load(std::memory_order_acquire);
    if (g == lastSeenGeneration) return false;
    lastSeenGeneration = g;
    out.decayMs = resDecay.load(std::memory_order_relaxed);
    out.fundamentalHz = resF0.load(std::memory_order_relaxed);
    out.hits = resHits.load(std::memory_order_relaxed);
    const float xo = out.fundamentalHz * 2.5f;
    out.suggestedCrossoverHz = out.fundamentalHz > 0 ? (xo < 80.f ? 80.f : (xo > 250.f ? 250.f : xo)) : 150.f;
    return true;
}

} // namespace manna

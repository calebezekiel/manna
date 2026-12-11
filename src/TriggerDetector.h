// MANNA DSP core - sidechain kick detection + Auto-Fit Kick measurement.
//
// WHERE SIDECHAIN DETECTION LIVES:
//  * Optional "kick focus" 1-pole low-pass (250 Hz) so hats/claps on the
//    sidechain bus don't fire the duck (off for the snare/clap preset).
//  * Peak follower (0.2 ms attack, 40 ms release).
//  * Onset = follower crosses the threshold, rises 6 dB above its lowest level
//    since re-arming, and is past a 50 ms refractory period. Re-arms once the follower falls 12 dB below the hit's
//    peak, so sustained material (bass on the sidechain) does not re-trigger.
//
// AUTO-FIT KICK: when requested (message thread sets an atomic), the next N
// hits are measured on the audio thread: decay = time from onset until the
// last sample still within -30 dB of the hit's peak (ends at the next onset or
// 1.5 s). A zero-crossing count 10..60 ms after the onset gives a rough kick
// fundamental, used to suggest a crossover frequency. Results are published
// through atomics with a generation counter; the plugin layer writes them into
// the (saved, undoable) Length/Crossover parameters.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include "NoDenormals.h"

namespace manna {

struct AutoFitResult {
    float decayMs = 0.0f;               // averaged -30 dB decay time
    float fundamentalHz = 0.0f;         // rough kick fundamental (0 if unknown)
    float suggestedCrossoverHz = 0.0f;  // clamp(2.5 * f0, 80, 250)
    int hits = 0;
};

class TriggerDetector {
public:
    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    void setThresholdDb(float db) noexcept { thr = std::pow(10.0f, db / 20.0f); }
    void setKickFocus(bool on) noexcept { kickFocus = on; }

    // Audio thread, per sample. Returns true on an onset.
    bool process(float x) noexcept;
    // Audio thread: block of silence (fast path) - decay state to rest.
    void skipSilence(int numSamples) noexcept;
    void flush() noexcept { env = flushTiny(env); lp = flushTiny(lp); }
    bool finite() const noexcept { return std::isfinite(env) && std::isfinite(lp) && std::isfinite(peak); }
    float envelope() const noexcept { return env; }

    // Message thread.
    void requestAutoFit(int hits) noexcept { fitRequest.store(hits < 1 ? 1 : (hits > 16 ? 16 : hits), std::memory_order_release); }
    bool pollAutoFit(AutoFitResult& out) noexcept;
    bool autoFitBusy() const noexcept { return fitBusy.load(std::memory_order_acquire); }

    // Audio thread, once per block: picks up a pending fit request.
    void beginBlock() noexcept;

private:
    void finishHit() noexcept;
    void publishFit() noexcept;

    double sr = 48000.0;
    float lpCoef = 0, atk = 0, rel = 0, thr = 0.01f;
    bool kickFocus = true;
    float lp = 0, env = 0, peak = 0, prevLp = 0, trough = 0;
    bool armed = true;
    int64_t sinceOnset = 1 << 30, refractory = 2400;
    int64_t counter = 0;

    // Auto-fit (audio-thread owned state)
    int fitTarget = 0, fitCollected = 0;
    bool measuring = false;
    int64_t mOnset = 0, mLastAbove = 0, mTimeout = 0, zcStart = 0, zcEnd = 0;
    float mPeak = 0; int mZc = 0;
    double sumDecay = 0, sumF0 = 0; int f0Count = 0;

    // Shared with message thread
    std::atomic<int> fitRequest{0};
    std::atomic<bool> fitBusy{false};
    std::atomic<float> resDecay{0}, resF0{0};
    std::atomic<int> resHits{0}, resGeneration{0};
    int lastSeenGeneration = 0; // message thread
    static_assert(std::atomic<float>::is_always_lock_free, "atomic<float> must be lock-free");
};

} // namespace manna

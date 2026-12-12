// MANNA DSP core - spectral ducking (0.10 feature 2).
// Splits the signal into 4 bands (80 / 200 / 2500 Hz LR4, phase-compensated so the bands sum
// to a flat-magnitude allpass) and ducks each band by how much of that band the KICK owns.
// The kick's spectrum is learned from the sidechain at every hit (peak band levels in the 25 ms
// after the onset): weight = sqrt(bandLevel / strongestBandLevel), floored at 0.05. So the
// sub/kick band dips hard while the bass body (80-200 Hz) and mids keep going.
// No sidechain yet -> a kick-shaped default. Zero latency, no allocation, ~16 SVF steps/sample/ch.
#pragma once
#include <cmath>
#include "Crossover.h"
#include "Smoother.h"

namespace manna {

constexpr int kSpecBands = 4;
constexpr float kSpecEdgesHz[kSpecBands - 1] = {80.0f, 200.0f, 2500.0f};

// 2nd-order allpass with the phase of an LR4 crossover at the same frequency (LP4 + HP4).
struct Allpass2 {
    SvfState s;
    inline float process(float x, const SvfCoeffs& c) noexcept { float hp; const float lp = s.process(x, c, hp); return 2.0f * (lp + hp) - x; }
};

// Per-channel phase-compensated 4-band splitter: b0 + b1 + b2 + b3 = allpass(x).
class SpectralSplit {
public:
    void prepare(double fs) noexcept {
        for (int i = 0; i < kSpecBands - 1; ++i) { x[i].prepare(fs); x[i].setFrequency(kSpecEdgesHz[i], true); ap[i].set(kSpecEdgesHz[i], fs); }
        reset();
    }
    inline void process(float in, float* b) noexcept {
        float hi0, hi1;
        x[0].process(in, b[0], hi0);
        x[1].process(hi0, b[1], hi1);
        x[2].process(hi1, b[2], b[3]);
        b[0] = c0b.process(c0a.process(b[0], ap[1]), ap[2]); // b0 through AP(200), AP(2500)
        b[1] = c1.process(b[1], ap[2]);                      // b1 through AP(2500)
    }
    void reset() noexcept { for (auto& v : x) v.reset(); c0a.s.reset(); c0b.s.reset(); c1.s.reset(); }
    void flush() noexcept { for (auto& v : x) v.flush(); c0a.s.flush(); c0b.s.flush(); c1.s.flush(); }
    bool finite() const noexcept { return x[0].finite() && x[1].finite() && x[2].finite() && c0a.s.finite() && c0b.s.finite() && c1.s.finite(); }
private:
    LR4Crossover x[kSpecBands - 1];
    SvfCoeffs ap[kSpecBands - 1];
    Allpass2 c0a, c0b, c1;
};

// Learns the kick's per-band share from the sidechain (mono analysis, uncompensated split).
class KickSpectrum {
public:
    void prepare(double fs) noexcept {
        for (int i = 0; i < kSpecBands - 1; ++i) { x[i].prepare(fs); x[i].setFrequency(kSpecEdgesHz[i], true); }
        rel = static_cast<float>(std::exp(-1.0 / (0.030 * fs)));
        window = static_cast<int>(0.025 * fs);
        reset();
    }
    void resetFilters() noexcept { for (auto& v : x) v.reset(); for (int k = 0; k < kSpecBands; ++k) eSc[k] = 0.0f; left = 0; }
    void reset() noexcept {
        for (auto& v : x) v.reset();
        for (int b = 0; b < kSpecBands; ++b) { eSc[b] = capSc[b] = 0.0f; w[b] = kDefault[b]; }
        left = 0; hits = 0;
    }
    // sc: mono sidechain sample; onset: the trigger detector fired on this sample
    inline void process(float sc, bool onset) noexcept {
        float b[kSpecBands], hi0, hi1;
        x[0].process(sc, b[0], hi0); x[1].process(hi0, b[1], hi1); x[2].process(hi1, b[2], b[3]);
        for (int k = 0; k < kSpecBands; ++k) { const float as = std::fabs(b[k]); eSc[k] = as > eSc[k] ? as : eSc[k] * rel; }
        if (onset) { left = window; for (int k = 0; k < kSpecBands; ++k) capSc[k] = 0.0f; }
        if (left > 0) {
            for (int k = 0; k < kSpecBands; ++k) if (eSc[k] > capSc[k]) capSc[k] = eSc[k];
            if (--left == 0) learn();
        }
    }
    float weight(int band) const noexcept { return w[band]; }
    int hitsLearned() const noexcept { return hits; }
    void flush() noexcept { for (auto& v : x) v.flush(); for (int k = 0; k < kSpecBands; ++k) eSc[k] = flushTiny(eSc[k]); }
    bool finite() const noexcept { return x[0].finite() && x[1].finite() && x[2].finite(); }
    static constexpr float kDefault[kSpecBands] = {1.0f, 0.45f, 0.15f, 0.5f}; // sub/kick, body, mids, click
private:
    void learn() noexcept {
        float mx = 0.0f;
        for (int k = 0; k < kSpecBands; ++k) if (capSc[k] > mx) mx = capSc[k];
        if (!(mx > 1.0e-4f)) return; // not a real hit
        const float a = hits < 4 ? 0.5f : 0.25f;             // learn fast at first, then steady
        for (int k = 0; k < kSpecBands; ++k) {
            float t = std::sqrt(capSc[k] / mx); t = t < 0.05f ? 0.05f : (t > 1.0f ? 1.0f : t);
            w[k] += a * (t - w[k]);
        }
        ++hits;
    }
    LR4Crossover x[kSpecBands - 1];
    float eSc[kSpecBands] {}, capSc[kSpecBands] {}, w[kSpecBands] {};
    float rel = 0.999f;
    int window = 1200, left = 0, hits = 0;
};

} // namespace manna

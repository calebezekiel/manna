// MANNA DSP core - 30 factory gate patterns + musical random (data/message thread only).
#pragma once
#include "MannaEngine.h"
#include <cstdint>

namespace manna {

struct GatePattern {
    const char* category; const char* name;
    uint32_t mask; int steps; Division div;
    uint32_t accent; // 0 = all steps full volume; else non-accented open steps play at 60%
};
constexpr int kNumGatePatterns = 30;
const GatePattern& gatePattern(int index) noexcept; // clamped to [0, 29]
inline float gatePatternLevel(const GatePattern& g, int step) noexcept {
    return (g.accent == 0u || ((g.accent >> step) & 1u)) ? 1.0f : 0.6f;
}

// Musical random pattern: keeps the downbeat, favours on-beats, density 35-70%.
// seed -> same pattern every time. levels: 32 floats out.
uint32_t randomGatePattern(uint32_t seed, int steps, float* levels) noexcept;

} // namespace manna

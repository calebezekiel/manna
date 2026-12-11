// MANNA DSP core - 12 factory presets (data only; applied on the message thread).
// Curve shapes and depths are first drafts, to be tuned by ear before release.
#pragma once
#include "MannaEngine.h"

namespace manna {

struct Preset {
    const char* name;
    Mode mode;
    Division division;
    CurveSpec curve;
    float depth, lowDepth, highDepth, crossoverHz, lengthMs;
    bool kickFocus;
    uint32_t gatePattern; int gateSteps; Division gateDivision; float gateAttackMs, gateReleaseMs;
};

constexpr int kNumPresets = 12;
const Preset& factoryPreset(int index) noexcept;     // index clamped to [0, 11]
void applyPreset(MannaEngine& engine, int index) noexcept; // message thread

} // namespace manna

// MANNA DSP core - 50 factory presets in categories (data only; applied on the message thread).
// Indices 0-11 are the original 0.9 presets (saved sessions store the index).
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
    // 0.11
    const char* category = "Pump";
    float swing = 0.0f, gateHumanize = 0.0f;
    int cutEvery = 0, cutLen = 1, cutStyle = 0;   // plugin choice indices (cutevery / cutlen / cutstyle)
    uint32_t gateAccent = 0;                      // 0 = all steps full; else non-accented steps at 60%
    bool spectral = false;
};

constexpr int kNumPresets = 50;
const Preset& factoryPreset(int index) noexcept;     // index clamped to [0, 49]
void applyPreset(MannaEngine& engine, int index) noexcept; // message thread
inline int cutBarsFromIndex(int i) noexcept { static constexpr int b[4] = {0, 4, 8, 16}; return b[i < 0 ? 0 : (i > 3 ? 3 : i)]; }
inline float cutBeatsFromIndex(int i) noexcept { static constexpr float b[4] = {0.5f, 1.0f, 2.0f, 4.0f}; return b[i < 0 ? 0 : (i > 3 ? 3 : i)]; }

} // namespace manna

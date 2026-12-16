#pragma once
// OMEGA factory presets (specs/omega-presets.md, 2026-12-11). Mapping from the spec's six tonal bands to OMEGA's EQ:
// Low shelf 100 Hz = (Sub + Bass) / 2, Mid 1 kHz = (Low-mid + Mid) / 2, High 4.5 kHz = Presence, Air 14 kHz = Air.
// Glue GR -> compressor AMOUNT (glue dB x 20 %, threshold -20 dB, 2:1, 10 / 150 ms). Console saturation -> Tape.
// Width +x % -> WIDTH 100 + x (OMEGA never widens the bass). Ceiling -1.5 dBTP (Caleb's pick) except Acoustic -1.0.
// Universal is the default: the parameter defaults ARE Universal, so a new instance and "Universal" sound the same.
// Not in 0.4 yet (spec items): multiband compression, mono-below frequency, Phone Bass, clipper, Live mode.
#include <initializer_list>
#include <utility>

namespace omega
{
struct FactoryPreset
{
    const char* name;
    float target, ceiling, eqLow, eqMid, eqHigh, eqAir, compAmount, satDrive; int satType; float width, compRatio = 2.0f;
};

// satType: 0 Tube, 1 Tape, 2 Transform
inline constexpr FactoryPreset factoryPresets[] = {
    { "Universal",                  -11.0f, -1.5f,  0.0f,   0.0f,  0.0f, 0.0f, 30, 15, 1, 105 },
    { "Hip-Hop / Trap",              -9.0f, -1.5f,  1.5f,  -0.75f, 1.0f, 1.0f, 40, 25, 1, 105 },
    { "Drill",                       -9.0f, -1.5f,  1.5f,  -1.25f, 1.5f, 0.5f, 40, 30, 1, 100 },
    { "Pop",                        -10.0f, -1.5f,  0.5f,  -0.5f,  1.0f, 2.0f, 40, 15, 0, 110 },
    { "R&B / Soul",                 -11.0f, -1.5f,  1.25f, -0.25f, 0.0f, 1.5f, 30, 20, 0, 110 },
    { "EDM / House",                 -8.5f, -1.5f,  1.25f, -0.75f, 0.5f, 1.5f, 50, 20, 1, 115 },
    { "Dubstep / Bass Music",        -8.0f, -1.5f,  1.75f, -0.25f, 1.0f, 1.0f, 50, 35, 1, 110 },
    { "Rock / Alt",                  -9.5f, -1.5f,  0.25f,  0.25f, 1.0f, 0.5f, 50, 30, 1, 110 },
    { "Acoustic Singer-Songwriter", -14.0f, -1.0f, -0.75f,  0.0f,  0.5f, 1.5f, 20, 10, 0, 100, 1.5f },
    { "Worship / CCM",              -12.0f, -1.5f,  0.5f,  -0.25f, 0.5f, 2.0f, 30, 15, 0, 115 },
    { "Country (Nashville)",        -10.5f, -1.5f,  0.25f,  0.0f,  1.0f, 1.5f, 40, 20, 1, 110 },
    { "Afrobeats / Latin",           -9.5f, -1.5f,  1.25f, -0.5f,  1.0f, 1.0f, 40, 20, 1, 110 },
    { "Classic (the 0.1 sound)",     -9.0f, -1.5f,  0.0f,   0.0f,  0.0f, 0.0f,  0,  0, 1, 100 },
    { "Metal",                       -9.5f, -1.5f,  0.5f,  -0.75f, -0.5f, 0.5f, 25,  8, 1, 103, 1.7f },
};
inline constexpr int classicFactoryPresetIndex = 12; // keep existing host program IDs stable
inline constexpr int metalFactoryPresetIndex = 13;
inline constexpr int numFactoryPresets = (int) (sizeof (factoryPresets) / sizeof (factoryPresets[0]));

// Every parameter a factory preset sets (all others go back to their defaults, except bypass).
inline float presetValue (const FactoryPreset& p, const char* id, float fallback)
{
    const std::pair<const char*, float> v[] = {
        { "target", p.target }, { "ceiling", p.ceiling }, { "eqLow", p.eqLow }, { "eqMid", p.eqMid }, { "eqHigh", p.eqHigh },
        { "eqAir", p.eqAir }, { "compAmount", p.compAmount }, { "compThresh", -20.0f }, { "compRatio", p.compRatio },
        { "compAttack", 10.0f }, { "compRelease", 150.0f }, { "satDrive", p.satDrive }, { "satType", (float) p.satType },
        { "width", p.width } };
    for (auto& kv : v) { const char* a = kv.first; const char* b = id; while (*a && *a == *b) { ++a; ++b; } if (*a == 0 && *b == 0) return kv.second; }
    return fallback;
}
}

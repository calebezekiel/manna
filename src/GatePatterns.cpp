#include "GatePatterns.h"

namespace manna {

static const GatePattern kPatterns[kNumGatePatterns] = {
    // category  name                 mask         steps div                    accent
    {"Trance",  "Off-Beat 1/8",        0xAAAAu,     8,  Division::Eighth,        0u},
    {"Trance",  "Classic 1/16",        0xDDDDu,     16, Division::Sixteenth,     0x1111u},
    {"Trance",  "Rolling 1/16",        0xEEEEu,     16, Division::Sixteenth,     0u},
    {"Trance",  "Uplifter",            0xB6DBu,     16, Division::Sixteenth,     0x9249u},
    {"Trance",  "Gallop",              0xDB6Du,     16, Division::Sixteenth,     0u},
    {"Trance",  "Psy Triplet",         0x0DB6u,     12, Division::SixteenthTriplet, 0u},
    {"House",   "Chop House",          0x6666u,     16, Division::Sixteenth,     0u},
    {"House",   "Shuffle Stab",        0x4949u,     16, Division::Sixteenth,     0u},
    {"House",   "Organ Bounce",        0x5A5Au,     16, Division::Sixteenth,     0x4242u},
    {"House",   "Disco Pulse",         0xAAAAu,     16, Division::Sixteenth,     0x8888u},
    {"Trap",    "Hi-Hat Roll",         0xFFFFu,     16, Division::ThirtySecond,  0x5555u},
    {"Trap",    "Triplet Flutter",     0x0FFFu,     12, Division::SixteenthTriplet, 0x0249u},
    {"Trap",    "808 Stutter",         0x8C8Cu,     16, Division::Sixteenth,     0u},
    {"Trap",    "Half-Time Chop",      0x1111u,     16, Division::Eighth,        0u},
    {"Dubstep", "Wobble 1/8T",         0x003Fu,     6,  Division::EighthTriplet, 0x0009u},
    {"Dubstep", "Growl Cut",           0x9393u,     16, Division::Sixteenth,     0u},
    {"Dubstep", "Riddim Hold",         0x3333u,     16, Division::Sixteenth,     0u},
    {"Glitch",  "Stutter Chop",        0xB6B5u,     16, Division::Sixteenth,     0u},
    {"Glitch",  "Broken Code",         0xA5C3u,     16, Division::Sixteenth,     0x8101u},
    {"Glitch",  "Morse",               0xD6B5u,     16, Division::ThirtySecond,  0u},
    {"Glitch",  "Scatter 32",          0x92A4D4B5u, 32, Division::ThirtySecond,  0u},
    {"Build",   "Accelerate",          0xFFAA8888u, 32, Division::Sixteenth,     0u},
    {"Build",   "Riser Roll",          0xFFFFAAAAu, 32, Division::Sixteenth,     0xAAAA8888u},
    {"Build",   "Drop Tease",          0x7FFFFFFFu, 32, Division::Sixteenth,     0u},
    {"Build",   "Snare Climb",         0xFFEEAA88u, 32, Division::Sixteenth,     0u},
    {"Groove",  "Clave 3-2",           0x0A49u,     16, Division::Sixteenth,     0u},
    {"Groove",  "Tresillo",            0x0249u,     8,  Division::Sixteenth,     0u},
    {"Groove",  "Reggaeton",           0x4949u,     8,  Division::Sixteenth,     0x0101u},
    {"Groove",  "Afro Swing",          0x5B5Bu,     16, Division::Sixteenth,     0x0909u},
    {"Groove",  "Lazy Quarter",        0x7777u,     16, Division::Sixteenth,     0x1111u},
};

const GatePattern& gatePattern(int index) noexcept {
    index = index < 0 ? 0 : (index >= kNumGatePatterns ? kNumGatePatterns - 1 : index);
    return kPatterns[index];
}

uint32_t randomGatePattern(uint32_t seed, int steps, float* levels) noexcept {
    steps = steps < 1 ? 1 : (steps > 32 ? 32 : steps);
    uint32_t x = seed * 747796405u + 2891336453u;
    auto next = [&x]() noexcept { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return static_cast<float>(x & 0xFFFFFFu) / 16777216.0f; };
    const float density = 0.35f + 0.35f * next();
    uint32_t m = 1u; // downbeat always open
    for (int s = 0; s < 32; ++s) {
        const bool strong = (s % 4) == 0, mid = (s % 2) == 0;
        const float pOpen = strong ? density + 0.3f : (mid ? density : density - 0.12f);
        if (s > 0 && s < steps && next() < pOpen) m |= 1u << s;
        if (levels) levels[s] = strong ? 1.0f : 0.55f + 0.45f * next();
    }
    if (levels) levels[0] = 1.0f;
    return m;
}

} // namespace manna

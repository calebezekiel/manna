#include "Presets.h"
#include <initializer_list>

namespace manna {

static CurveSpec curve(std::initializer_list<CurvePoint> pts, float tension = 0.0f) {
    CurveSpec c; int i = 0;
    for (auto p : pts) if (i < kMaxCurvePoints) c.points[(size_t)i++] = p;
    c.count = i; c.tension = tension;
    return c;
}

static const Preset* table() {
    using M = Mode; using D = Division;
    static const Preset presets[kNumPresets] = {
        // name                         mode      div          curve                                                                        depth low   high  xover len  kick  gate pattern / steps / div / atk / rel
        {"Tight Club Sub",              M::Auto,  D::Quarter,  curve({{0,0},{0.02f,0},{0.22f,0.9f},{0.35f,1},{1,1}}),                       1.0f, 1.0f, 0.15f, 140, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Classic Big Room Pump",       M::Auto,  D::Quarter,  curve({{0,0},{0.05f,0},{0.6f,0.95f},{1,1}}),                                  1.0f, 1.0f, 0.8f,  150, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Transparent Mix Glue",        M::Auto,  D::Quarter,  curve({{0,0},{0.45f,0.9f},{1,1}}),                                            0.3f, 1.0f, 0.6f,  150, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Tech House Groove",           M::Auto,  D::Quarter,  curve({{0,0},{0.08f,0.1f},{0.45f,0.85f},{0.7f,1},{1,1}}),                     1.0f, 0.85f,0.35f, 150, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Psytrance / Techno Lock",     M::Auto,  D::Quarter,  curve({{0,0},{0.03f,0},{0.3f,1},{1,1}}),                                      1.0f, 1.0f, 0.1f,  120, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Ghost Reverb Swell",          M::Sync,  D::Quarter,  curve({{0,0},{0.85f,0.7f},{1,1}}, 0.2f),                                      1.0f, 1.0f, 1.0f,  150, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Future Bass / Dubstep Trigger",M::Auto, D::Quarter,  curve({{0,0},{0.1f,0.05f},{0.7f,0.9f},{1,1}}),                                1.0f, 1.0f, 1.0f,  150, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Snare & Clap Pocket",         M::Sidechain, D::Quarter, curve({{0,0},{0.4f,1},{1,1}}),                                             0.5f, 0.2f, 0.6f,  150, 120, false, 0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"1/8th Off-Beat Trance Gate",  M::Gate,  D::Eighth,   curve({{0,0},{0.05f,0},{0.6f,0.95f},{1,1}}),                                  1.0f, 1.0f, 1.0f,  150, 0,   true,  0xAAAAu, 8,  D::Eighth,     1, 15},
        {"1/16th Stutter Chopper",      M::Gate,  D::Sixteenth,curve({{0,0},{0.05f,0},{0.6f,0.95f},{1,1}}),                                  1.0f, 1.0f, 1.0f,  150, 0,   true,  0xB6B5u, 16, D::Sixteenth, 0.5f, 8},
        {"Dotted 1/8th Poly-Pump",      M::Sync,  D::DottedEighth, curve({{0,0},{0.05f,0},{0.6f,0.95f},{1,1}}),                              1.0f, 1.0f, 0.6f,  150, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
        {"Vocal Presence Pocket",       M::Sync,  D::Eighth,   curve({{0,0.2f},{0.35f,0.9f},{1,1}}),                                         1.0f, 0.2f, 0.45f, 200, 0,   true,  0xAAAAu, 16, D::Sixteenth, 1, 10},
    };
    return presets;
}

const Preset& factoryPreset(int index) noexcept {
    index = index < 0 ? 0 : (index >= kNumPresets ? kNumPresets - 1 : index);
    return table()[index];
}

void applyPreset(MannaEngine& e, int index) noexcept {
    const Preset& pr = factoryPreset(index);
    auto& p = e.params();
    p.mode = static_cast<int>(pr.mode);
    p.division = static_cast<int>(pr.division);
    p.depth = pr.depth; p.lowDepth = pr.lowDepth; p.highDepth = pr.highDepth;
    p.crossoverHz = pr.crossoverHz; p.lengthMs = pr.lengthMs; p.kickFocus = pr.kickFocus;
    p.gatePattern = pr.gatePattern; p.gateSteps = pr.gateSteps;
    p.gateDivision = static_cast<int>(pr.gateDivision);
    p.gateAttackMs = pr.gateAttackMs; p.gateReleaseMs = pr.gateReleaseMs;
    e.setCurve(pr.curve);
}

} // namespace manna

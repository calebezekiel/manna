#include "Presets.h"
#include "Shapes.h"
#include "GatePatterns.h"
#include <initializer_list>

namespace manna {

static CurveSpec curve(std::initializer_list<CurvePoint> pts, float tension = 0.0f) {
    CurveSpec c; int i = 0;
    for (auto p : pts) if (i < kMaxCurvePoints) c.points[(size_t)i++] = p;
    c.count = i; c.tension = tension;
    return c;
}

using M = Mode; using D = Division;
// Pump preset (tempo/sidechain ducking).
static Preset P(const char* cat, const char* name, M m, D d, const CurveSpec& c, float depth, float lo, float hi,
                float xo = 150, float len = 0, bool kick = true) {
    Preset p{name, m, d, c, depth, lo, hi, xo, len, kick, 0xAAAAu, 16, D::Sixteenth, 1, 10};
    p.category = cat; return p;
}
// Gate preset from the factory pattern library.
static Preset G(const char* cat, const char* name, int pattern, float atk, float rel, float human = 0, float swing = 0) {
    const GatePattern& g = gatePattern(pattern);
    Preset p{name, M::Gate, D::Quarter, shape(0).curve, 1.0f, 1.0f, 1.0f, 150, 0, true, g.mask, g.steps, g.div, atk, rel};
    p.category = cat; p.gateAccent = g.accent; p.gateHumanize = human; p.swing = swing; return p;
}
template <typename F> static Preset with(Preset p, F f) { f(p); return p; }

static const Preset* table() {
    static const Preset presets[kNumPresets] = {
        // ---- 0-11: original presets (indices kept) ----
        P("Pump", "Tight Club Sub", M::Auto, D::Quarter, curve({{0,0},{0.02f,0},{0.22f,0.9f},{0.35f,1},{1,1}}), 1.0f, 1.0f, 0.15f, 140),
        P("Pump", "Classic Big Room Pump", M::Auto, D::Quarter, curve({{0,0},{0.05f,0},{0.6f,0.95f},{1,1}}), 1.0f, 1.0f, 0.8f, 150),
        P("Mix & Vocal", "Transparent Mix Glue", M::Auto, D::Quarter, curve({{0,0},{0.45f,0.9f},{1,1}}), 0.3f, 1.0f, 0.6f, 150),
        P("Pump", "Tech House Groove", M::Auto, D::Quarter, curve({{0,0},{0.08f,0.1f},{0.45f,0.85f},{0.7f,1},{1,1}}), 1.0f, 0.85f, 0.35f, 150),
        P("Pump", "Psytrance / Techno Lock", M::Auto, D::Quarter, curve({{0,0},{0.03f,0},{0.3f,1},{1,1}}), 1.0f, 1.0f, 0.1f, 120),
        P("Creative", "Ghost Reverb Swell", M::Sync, D::Quarter, curve({{0,0},{0.85f,0.7f},{1,1}}, 0.2f), 1.0f, 1.0f, 1.0f, 150),
        P("Pump", "Future Bass / Dubstep Trigger", M::Auto, D::Quarter, curve({{0,0},{0.1f,0.05f},{0.7f,0.9f},{1,1}}), 1.0f, 1.0f, 1.0f, 150),
        P("Mix & Vocal", "Snare & Clap Pocket", M::Sidechain, D::Quarter, curve({{0,0},{0.4f,1},{1,1}}), 0.5f, 0.2f, 0.6f, 150, 120, false),
        with(P("Gates", "1/8th Off-Beat Trance Gate", M::Gate, D::Eighth, shape(0).curve, 1, 1, 1), [](Preset& p) { p.gateSteps = 8; p.gateDivision = D::Eighth; p.gateReleaseMs = 15; }),
        with(P("Gates", "1/16th Stutter Chopper", M::Gate, D::Sixteenth, shape(0).curve, 1, 1, 1), [](Preset& p) { p.gatePattern = 0xB6B5u; p.gateAttackMs = 0.5f; p.gateReleaseMs = 8; }),
        P("Triplet & Swing", "Dotted 1/8th Poly-Pump", M::Sync, D::DottedEighth, shape(0).curve, 1.0f, 1.0f, 0.6f, 150),
        P("Mix & Vocal", "Vocal Presence Pocket", M::Sync, D::Eighth, curve({{0,0.2f},{0.35f,0.9f},{1,1}}), 1.0f, 0.2f, 0.45f, 200),
        // ---- 12-49: 0.11 additions ----
        P("Pump", "Slow Breathing Pad", M::Sync, D::Half, shape(14).curve, 0.7f, 1.0f, 0.7f),
        P("Pump", "Snap Back EDM", M::Auto, D::Quarter, shape(6).curve, 1.0f, 1.0f, 0.7f),
        P("Bass & Sub", "Sub Only Duck", M::Auto, D::Quarter, shape(1).curve, 1.0f, 1.0f, 0.0f, 120),
        P("Bass & Sub", "808 Pocket", M::Auto, D::Quarter, shape(6).curve, 1.0f, 1.0f, 0.2f, 100),
        with(P("Bass & Sub", "Rolling Bass Clean (Spectral)", M::Auto, D::Quarter, shape(1).curve, 1.0f, 1.0f, 0.4f), [](Preset& p) { p.spectral = true; }),
        with(P("Bass & Sub", "Kick & Bass Lock (Spectral)", M::Auto, D::Quarter, shape(0).curve, 1.0f, 1.0f, 0.6f), [](Preset& p) { p.spectral = true; }),
        P("Bass & Sub", "Drum & Bass Roller", M::Auto, D::Eighth, shape(1).curve, 1.0f, 1.0f, 0.3f, 130),
        with(P("Bass & Sub", "Garage Bounce", M::Sync, D::Eighth, shape(2).curve, 0.8f, 1.0f, 0.5f), [](Preset& p) { p.swing = 0.35f; }),
        P("Mix & Vocal", "Delay Throw Duck", M::Sidechain, D::Quarter, shape(4).curve, 0.8f, 0.0f, 1.0f, 300, 250, false),
        P("Mix & Vocal", "Gentle Master Glue", M::Auto, D::Quarter, shape(2).curve, 0.2f, 1.0f, 0.8f),
        P("Mix & Vocal", "Pad Make-Room", M::Auto, D::Quarter, shape(11).curve, 1.0f, 1.0f, 1.0f),
        P("Triplet & Swing", "Triplet Pump 1/4T", M::Sync, D::QuarterTriplet, shape(0).curve, 1.0f, 1.0f, 0.7f),
        P("Triplet & Swing", "Triplet Bounce 1/8T", M::Sync, D::EighthTriplet, shape(6).curve, 0.9f, 1.0f, 0.6f),
        with(P("Triplet & Swing", "Swung 1/8 House", M::Sync, D::Eighth, shape(0).curve, 0.8f, 1.0f, 0.6f), [](Preset& p) { p.swing = 0.5f; }),
        with(P("Triplet & Swing", "Shuffle 1/16 Garage", M::Sync, D::Sixteenth, shape(1).curve, 0.6f, 1.0f, 0.5f), [](Preset& p) { p.swing = 0.6f; }),
        P("Triplet & Swing", "Half-Time Trap Pump", M::Sync, D::Half, shape(0).curve, 1.0f, 1.0f, 0.6f),
        P("Triplet & Swing", "Two-Bar Swell", M::Sync, D::TwoBars, shape(4).curve, 1.0f, 1.0f, 1.0f),
        G("Gates", "Classic 1/16 Trance", 1, 1, 12),
        G("Gates", "Uplifter Gate", 3, 1, 10),
        G("Gates", "Gallop Gate", 4, 0.5f, 8),
        G("Gates", "Chop House Gate", 6, 1, 12),
        G("Gates", "Hi-Hat Roll Gate", 10, 0.3f, 5),
        G("Gates", "Triplet Flutter Gate", 11, 0.3f, 6),
        G("Gates", "Wobble 1/8T Gate", 14, 2, 20),
        G("Gates", "Afro Swing Gate (Humanized)", 28, 1, 12, 0.4f, 0.3f),
        with(P("Builds & Cuts", "Drop Every 8 (Last Beat)", M::Auto, D::Quarter, shape(0).curve, 1.0f, 1.0f, 0.8f), [](Preset& p) { p.cutEvery = 2; p.cutLen = 1; }),
        with(P("Builds & Cuts", "4-Bar Bass Kill", M::Auto, D::Quarter, shape(1).curve, 1.0f, 1.0f, 0.3f), [](Preset& p) { p.cutEvery = 1; p.cutLen = 2; p.cutStyle = 1; }),
        with(P("Builds & Cuts", "16-Bar Breakdown Tease", M::Auto, D::Quarter, shape(0).curve, 1.0f, 1.0f, 0.8f), [](Preset& p) { p.cutEvery = 3; p.cutLen = 3; }),
        G("Builds & Cuts", "Riser Roll Gate", 22, 0.5f, 8),
        G("Builds & Cuts", "Accelerate Build", 21, 0.5f, 8),
        G("Builds & Cuts", "Drop Tease Gate", 23, 1, 10),
        G("Builds & Cuts", "Snare Climb Gate", 24, 0.5f, 8),
        P("Creative", "Double Pump", M::Sync, D::Quarter, shape(9).curve, 1.0f, 1.0f, 0.8f),
        P("Creative", "Triple Bounce", M::Sync, D::Half, shape(10).curve, 1.0f, 1.0f, 0.8f),
        P("Creative", "Off-Beat Dip", M::Sync, D::Quarter, shape(13).curve, 1.0f, 1.0f, 1.0f),
        P("Creative", "Stairs Pump", M::Sync, D::Quarter, shape(12).curve, 1.0f, 1.0f, 1.0f),
        P("Creative", "Hard Cut Chop", M::Sync, D::Eighth, shape(3).curve, 1.0f, 1.0f, 1.0f),
        G("Creative", "Humanized Chopper", 18, 0.5f, 10, 0.6f),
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
    p.swing = pr.swing; p.gateHumanize = pr.gateHumanize; p.spectral = pr.spectral;
    p.cutBars = cutBarsFromIndex(pr.cutEvery); p.cutBeats = cutBeatsFromIndex(pr.cutLen); p.cutStyle = pr.cutStyle;
    for (int s = 0; s < 32; ++s) p.gateLevel[s] = (pr.gateAccent == 0u || ((pr.gateAccent >> s) & 1u)) ? 1.0f : 0.6f;
    e.setCurve(pr.curve);
}

} // namespace manna

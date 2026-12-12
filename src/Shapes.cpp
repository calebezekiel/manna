#include "Shapes.h"
#include <initializer_list>

namespace manna {

static CurveSpec mk(std::initializer_list<CurvePoint> pts, float tension = 0.0f) {
    CurveSpec c; int i = 0;
    for (auto p : pts) if (i < kMaxCurvePoints) c.points[(size_t)i++] = p;
    c.count = i; c.tension = tension;
    return c;
}

static const Shape* table() {
    static const Shape s[kNumShapes] = {
        {"Classic Pump",   mk({{0,0},{0.05f,0},{0.6f,0.95f},{1,1}})},
        {"Tight Sub",      mk({{0,0},{0.02f,0},{0.22f,0.9f},{0.35f,1},{1,1}})},
        {"Soft Glue",      mk({{0,0.35f},{0.45f,0.92f},{1,1}})},
        {"Hard Cut",       mk({{0,0},{0.3f,0},{0.32f,1},{1,1}}, 1.0f)},
        {"Slow Swell",     mk({{0,0},{0.85f,0.7f},{1,1}}, 0.2f)},
        {"Exponential",    mk({{0,0},{0.25f,0.08f},{0.5f,0.3f},{0.75f,0.65f},{1,1}})},
        {"Snap Back",      mk({{0,0},{0.1f,0.6f},{0.25f,0.9f},{1,1}})},
        {"Linear Ramp",    mk({{0,0},{1,1}}, 1.0f)},
        {"Late Bloom",     mk({{0,0},{0.4f,0.05f},{0.75f,0.9f},{1,1}})},
        {"Double Pump",    mk({{0,0},{0.03f,0},{0.35f,0.95f},{0.5f,1},{0.52f,0.25f},{0.85f,0.97f},{1,1}})},
        {"Triple Bounce",  mk({{0,0},{0.25f,0.9f},{0.34f,1},{0.36f,0.35f},{0.6f,0.95f},{0.67f,1},{0.69f,0.5f},{0.92f,1},{1,1}})},
        {"Half Duck",      mk({{0,0.5f},{0.05f,0.5f},{0.6f,0.97f},{1,1}})},
        {"Stairs",         mk({{0,0},{0.25f,0},{0.26f,0.33f},{0.5f,0.33f},{0.51f,0.66f},{0.75f,0.66f},{0.76f,1},{1,1}}, 1.0f)},
        {"Off-Beat Dip",   mk({{0,1},{0.4f,1},{0.5f,0.1f},{0.85f,0.95f},{1,1}})},
        {"Breath",         mk({{0,0.2f},{0.5f,0.85f},{1,1}}, 0.0f)},
        {"Chop",           mk({{0,0},{0.12f,0},{0.13f,1},{0.5f,1},{0.51f,0.1f},{0.62f,0.1f},{0.63f,1},{1,1}}, 1.0f)},
    };
    return s;
}

const Shape& shape(int index) noexcept {
    index = index < 0 ? 0 : (index >= kNumShapes ? kNumShapes - 1 : index);
    return table()[index];
}

} // namespace manna

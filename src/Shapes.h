// MANNA DSP core - 16 one-click pump shapes (data only; applied on the message thread).
#pragma once
#include "EnvelopeLUT.h"

namespace manna {

struct Shape { const char* name; CurveSpec curve; };
constexpr int kNumShapes = 16;
const Shape& shape(int index) noexcept; // index clamped to [0, 15]

} // namespace manna

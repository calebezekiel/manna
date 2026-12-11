#include "EnvelopeLUT.h"
#include <cmath>

namespace manna {

LutTripleBuffer::LutTripleBuffer() noexcept {
    for (auto& b : buffers) b.fill(1.0f); // unity gain until a curve is published
}

void rasterizeCurve(const CurveSpec& spec, LutTable& out) noexcept {
    // 1. Copy + insertion-sort by x, clamp to [0,1].
    CurvePoint p[kMaxCurvePoints + 2];
    int n = 0;
    const int count = spec.count < 0 ? 0 : (spec.count > kMaxCurvePoints ? kMaxCurvePoints : spec.count);
    for (int i = 0; i < count; ++i) {
        float x = spec.points[(size_t)i].x, y = spec.points[(size_t)i].y;
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        x = x < 0 ? 0 : (x > 1 ? 1 : x);
        y = y < 0 ? 0 : (y > 1 ? 1 : y);
        int j = n++;
        while (j > 0 && p[j - 1].x > x) { p[j] = p[j - 1]; --j; }
        p[j] = {x, y};
    }
    if (n == 0) { out.fill(1.0f); return; }
    // Extend flat to the edges so the curve covers [0,1].
    if (p[0].x > 0.0f) { for (int j = n; j > 0; --j) p[j] = p[j - 1]; p[0] = {0.0f, p[1].y}; ++n; }
    if (p[n - 1].x < 1.0f) { p[n] = {1.0f, p[n - 1].y}; ++n; }

    // 2. Tangents: Catmull-Rom style (cardinal) in the x-domain. Tension blends
    //    the result toward straight lines (applied in step 4).
    const float tension = spec.tension < 0 ? 0 : (spec.tension > 1 ? 1 : spec.tension);
    float m[kMaxCurvePoints + 2] = {};
    float d[kMaxCurvePoints + 2] = {}; // secant slopes per segment
    for (int k = 0; k < n - 1; ++k) {
        const float dx = p[k + 1].x - p[k].x;
        d[k] = dx > 1e-6f ? (p[k + 1].y - p[k].y) / dx : 0.0f;
    }
    for (int k = 0; k < n; ++k) {
        const bool stepLeft = k > 0 && (p[k].x - p[k - 1].x) <= 1e-6f;
        const bool stepRight = k < n - 1 && (p[k + 1].x - p[k].x) <= 1e-6f;
        if (stepLeft || stepRight) { m[k] = 0.0f; continue; } // vertical step: flat tangent
        if (k == 0) m[k] = d[0];
        else if (k == n - 1) m[k] = d[n - 2];
        else m[k] = (p[k + 1].y - p[k - 1].y) / (p[k + 1].x - p[k - 1].x);
    }
    // 3. Fritsch-Carlson limiting -> monotone per segment, no overshoot.
    for (int k = 0; k < n - 1; ++k) {
        if (d[k] == 0.0f) { m[k] = 0.0f; m[k + 1] = 0.0f; continue; }
        float a = m[k] / d[k], b = m[k + 1] / d[k];
        if (a < 0) { m[k] = 0; a = 0; }
        if (b < 0) { m[k + 1] = 0; b = 0; }
        const float s = a * a + b * b;
        if (s > 9.0f) { const float t = 3.0f / std::sqrt(s); m[k] = t * a * d[k]; m[k + 1] = t * b * d[k]; }
    }
    // 4. Rasterize.
    int seg = 0;
    for (int i = 0; i < kLutSize; ++i) {
        const float x = static_cast<float>(i) / static_cast<float>(kLutSize - 1);
        while (seg < n - 2 && x >= p[seg + 1].x) ++seg;
        const CurvePoint a = p[seg], b = p[seg + 1];
        const float h = b.x - a.x;
        float y;
        if (h <= 1e-6f) y = b.y;
        else {
            const float t = (x - a.x) / h, t2 = t * t, t3 = t2 * t;
            const float herm = (2 * t3 - 3 * t2 + 1) * a.y + (t3 - 2 * t2 + t) * h * m[seg]
                             + (-2 * t3 + 3 * t2) * b.y + (t3 - t2) * h * m[seg + 1];
            const float lin = a.y + t * (b.y - a.y);
            y = herm + tension * (lin - herm); // both monotone per segment -> blend is too
        }
        out[(size_t)i] = y < 0 ? 0 : (y > 1 ? 1 : y);
    }
}

} // namespace manna

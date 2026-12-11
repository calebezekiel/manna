// MANNA DSP core - 2048-sample volume-envelope lookup table.
//
// WHERE THE LUT MATH LIVES:
//  * rasterizeCurve(): message thread. Turns up to 16 control points into a
//    tensioned monotone cubic Hermite curve (cardinal spline tangents with
//    Fritsch-Carlson limiting, so the curve never overshoots outside [0,1]),
//    sampled into 2048 floats.
//  * readLut(): audio thread. Linear interpolation into the table.
//  * LutTripleBuffer: lock-free hand-off from message thread to audio thread.
//    The writer never blocks, the reader never blocks, nothing allocates.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace manna {

constexpr int kLutSize = 2048;
constexpr int kMaxCurvePoints = 16;
using LutTable = std::array<float, kLutSize>;

struct CurvePoint { float x; float y; }; // x = phase 0..1, y = gain 0..1

struct CurveSpec {
    std::array<CurvePoint, kMaxCurvePoints> points{};
    int count = 0;
    float tension = 0.0f; // 0 = Catmull-Rom-like, 1 = linear segments
};

// Message thread only (no allocation, but O(kLutSize)).
void rasterizeCurve(const CurveSpec& spec, LutTable& out) noexcept;

// Audio thread. phase is clamped to [0,1].
inline float readLut(const LutTable& t, float phase) noexcept {
    if (!(phase > 0.0f)) return t[0]; // also catches NaN
    if (phase >= 1.0f) return t[kLutSize - 1];
    const float p = phase * static_cast<float>(kLutSize - 1);
    const std::size_t i = static_cast<std::size_t>(p);
    const float f = p - static_cast<float>(i);
    return t[i] + f * (t[i + 1] - t[i]);
}

// Single-writer (message thread) / single-reader (audio thread) triple buffer.
class LutTripleBuffer {
public:
    LutTripleBuffer() noexcept;
    // Writer side.
    LutTable& backBuffer() noexcept { return buffers[static_cast<std::size_t>(back)]; }
    void publish() noexcept {
        const int prev = state.exchange(back | kDirty, std::memory_order_acq_rel);
        back = prev & kIndexMask;
    }
    // Reader side: returns newest published table (or the current one).
    const LutTable& acquire() noexcept {
        if (state.load(std::memory_order_relaxed) & kDirty) {
            const int prev = state.exchange(front, std::memory_order_acq_rel);
            front = prev & kIndexMask;
        }
        return buffers[static_cast<std::size_t>(front)];
    }
private:
    static constexpr int kDirty = 4, kIndexMask = 3;
    std::array<LutTable, 3> buffers;
    std::atomic<int> state{1};
    int front = 0, back = 2;
    static_assert(std::atomic<int>::is_always_lock_free, "atomic<int> must be lock-free");
};

} // namespace manna

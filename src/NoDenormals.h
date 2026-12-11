// MANNA DSP core - denormal protection.
// Two layers: (1) a scoped CPU flush-to-zero guard set at the top of every
// process() call, and (2) explicit flushing of recursive filter/smoother state
// so the code stays denormal-free even on hosts/CPUs where FTZ is not honoured.
#pragma once
#include <cmath>
#include <cstdint>

#if defined(__SSE__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1)
  #include <xmmintrin.h>
  #define MANNA_HAS_SSE_CSR 1
#endif

namespace manna {

class ScopedNoDenormals {
public:
    explicit ScopedNoDenormals(bool enable = true) noexcept : active(enable) {
        if (!active) return;
#if defined(MANNA_HAS_SSE_CSR)
        prev = _mm_getcsr();
        _mm_setcsr(static_cast<unsigned>(prev) | 0x8040u); // FTZ | DAZ
#elif defined(__aarch64__)
        uint64_t v;
        asm volatile("mrs %0, fpcr" : "=r"(v));
        prev = v;
        asm volatile("msr fpcr, %0" : : "r"(v | (uint64_t(1) << 24))); // FZ
#endif
    }
    ~ScopedNoDenormals() noexcept {
        if (!active) return;
#if defined(MANNA_HAS_SSE_CSR)
        _mm_setcsr(static_cast<unsigned>(prev));
#elif defined(__aarch64__)
        asm volatile("msr fpcr, %0" : : "r"(prev));
#endif
    }
    ScopedNoDenormals(const ScopedNoDenormals&) = delete;
    ScopedNoDenormals& operator=(const ScopedNoDenormals&) = delete;
private:
    bool active;
    uint64_t prev = 0;
};

// Flush tiny recursive state to exact zero (well above FLT_MIN, far below audibility).
inline float flushTiny(float x) noexcept { return (x > -1.0e-15f && x < 1.0e-15f) ? 0.0f : x; }

} // namespace manna

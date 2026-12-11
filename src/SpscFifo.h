// MANNA DSP core - lock-free single-producer/single-consumer FIFO.
// Same contract as juce::AbstractFifo: audio thread pushes downsampled
// waveform/envelope frames, GUI thread pops them. Fixed capacity, no locks,
// no allocation; when full, new frames are dropped (GUI is best-effort).
#pragma once
#include <array>
#include <atomic>
#include <cstddef>

namespace manna {

template <typename T, size_t CapacityPow2>
class SpscFifo {
    static_assert((CapacityPow2 & (CapacityPow2 - 1)) == 0, "capacity must be a power of two");
    static_assert(std::atomic<size_t>::is_always_lock_free, "atomic<size_t> must be lock-free");
public:
    bool push(const T& v) noexcept {
        const size_t w = write.load(std::memory_order_relaxed);
        if (w - read.load(std::memory_order_acquire) >= CapacityPow2) return false;
        data[w & (CapacityPow2 - 1)] = v;
        write.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& out) noexcept {
        const size_t r = read.load(std::memory_order_relaxed);
        if (r == write.load(std::memory_order_acquire)) return false;
        out = data[r & (CapacityPow2 - 1)];
        read.store(r + 1, std::memory_order_release);
        return true;
    }
private:
    std::array<T, CapacityPow2> data{};
    alignas(64) std::atomic<size_t> write{0};
    alignas(64) std::atomic<size_t> read{0};
};

} // namespace manna

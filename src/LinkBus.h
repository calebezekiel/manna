// MANNA DSP core - COVENANT link bus (0.10 feature 1: sidechain with no DAW routing).
// A MANNA set to "Covenant Send" on the kick track publishes every kick it detects, stamped with
// the host timeline position (ppq). Every MANNA set to "Covenant Listen" in the same DAW session
// reads them. The listener runs with a small reported latency (one host block + 10 ms) so every
// hit is already published when its audio is processed, whatever order or thread the host uses
// for the tracks; the host's delay compensation keeps the whole mix aligned.
// Lock-free: one shared ring of 256 hits, seqlock slots, any number of senders and listeners.
// In-process only (all instances of this plugin binary in one host process) - the common case.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>

namespace manna {

struct LinkHit { double ppq = 0.0; double wallSec = 0.0; float strength = 0.0f; };

class LinkBus {
public:
    static constexpr uint64_t kSize = 256;

    static double nowSec() noexcept {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    void publish(double ppq, float strength) noexcept {
        const uint64_t idx = writePos.fetch_add(1, std::memory_order_acq_rel);
        Slot& s = slots[idx & (kSize - 1)];
        // Seqlock without fences (sanitizer-clean): each data store is a release, so a reader that
        // sees new data also sees the odd "being written" tag on its second sequence check.
        s.seq.store(idx * 2 + 1, std::memory_order_relaxed);   // odd = being written
        s.ppq.store(ppq, std::memory_order_release);
        s.wall.store(nowSec(), std::memory_order_release);
        s.strength.store(strength, std::memory_order_release);
        s.seq.store(idx * 2 + 2, std::memory_order_release);   // even = complete, tagged with idx
    }

    // Reads hit `idx` if it is still in the ring and fully written.
    bool read(uint64_t idx, LinkHit& h) const noexcept {
        const Slot& s = slots[idx & (kSize - 1)];
        const uint64_t a = s.seq.load(std::memory_order_acquire);
        if (a != idx * 2 + 2) return false;
        h.ppq = s.ppq.load(std::memory_order_acquire);
        h.wallSec = s.wall.load(std::memory_order_acquire);
        h.strength = s.strength.load(std::memory_order_acquire);
        return s.seq.load(std::memory_order_relaxed) == a;
    }
    uint64_t end() const noexcept { return writePos.load(std::memory_order_acquire); }

    // Heartbeats so each side can show whether the other is there.
    void senderAlive() noexcept { lastSender.store(nowSec(), std::memory_order_relaxed); }
    void listenerAlive() noexcept { lastListener.store(nowSec(), std::memory_order_relaxed); }
    bool hasSender(double withinSec = 1.5) const noexcept { return nowSec() - lastSender.load(std::memory_order_relaxed) < withinSec; }
    bool hasListener(double withinSec = 1.5) const noexcept { return nowSec() - lastListener.load(std::memory_order_relaxed) < withinSec; }

    static LinkBus& shared() noexcept { static LinkBus bus; return bus; }

private:
    struct Slot {
        std::atomic<uint64_t> seq{0};
        std::atomic<double> ppq{0.0}, wall{0.0};
        std::atomic<float> strength{0.0f};
    };
    Slot slots[kSize];
    std::atomic<uint64_t> writePos{0};
    std::atomic<double> lastSender{-1.0e9}, lastListener{-1.0e9};
};

} // namespace manna

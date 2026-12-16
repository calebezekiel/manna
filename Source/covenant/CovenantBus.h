// COVENANT link layer - proof of concept (design spike, not shipping code).
//
// One fixed-size, pointer-free block of memory that every 316 plugin instance on a
// machine maps. It lives either in a plain static (same process) or in a POSIX
// shared-memory segment (separate plugin-host processes). The layout is identical
// in both cases, so the same code serves both.
//
// REAL-TIME CONTRACT
//   publish(), readSuggestion(): audio-thread safe. Wait-free, no allocation, no
//   locks, no system calls, bounded work (kBands + 8 relaxed atomic stores).
//   claimSlot()/releaseSlot(): message thread (prepare / destructor).
//   readSnapshot(), writeSuggestion(): OMEGA's analysis thread (or its audio thread:
//   readSnapshot is lock-free with a bounded retry count and never blocks a writer).
//
// CONSISTENCY
//   Each slot is a seqlock: the single writer (the instance that owns the slot) bumps
//   the sequence to odd, writes the payload, bumps it to even. Readers retry if the
//   sequence was odd or changed. Payload fields are std::atomic<float> (relaxed
//   stores, acquire loads; free on x86/ARM64 apart from one RMW per publish), so
//   there is no data race in the C++ memory model and no fences (clean under TSan).
//   All atomics are required to be always-lock-free, which also makes them
//   address-free and therefore valid in memory shared between processes.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace covenant {

constexpr uint32_t kMagic   = 0x33313643; // "316C"
constexpr uint32_t kVersion = 1;
constexpr int kMaxSlots = 128;   // tracks per link group
constexpr int kBands    = 10;    // PoC: octave bands 31.5 Hz .. 16 kHz (ADR: 31 third-octave bands)
constexpr int kReadRetries = 8;  // reader gives up and keeps its last good copy after this

static_assert(std::atomic<uint32_t>::is_always_lock_free, "need lock-free u32 atomics");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "need lock-free u64 atomics");
static_assert(std::atomic<float>::is_always_lock_free,    "need lock-free float atomics");

enum class Role : uint32_t { Unknown = 0, Kick, Bass, Drums, Vocal, Guitar, Keys, Pad, Fx, Bus };

// Plain copy a reader receives. Never shared, so no atomics.
struct Snapshot {
    uint64_t frame = 0;          // publish counter (also a liveness signal)
    uint32_t role = 0;
    float lufsShort = -100.0f;   // 3 s short-term loudness, LUFS
    float peakDb = -100.0f;      // sample peak since last publish, dBFS
    float crestDb = 0.0f;        // peak-to-RMS, dB (transient vs sustained)
    float gainReductionDb = 0.0f;// what the track's own comp is already doing
    float ppq = 0.0f;            // host transport position (session matching)
    float bandsDb[kBands] = {};  // band energy, dB
};

// What OMEGA asks a track to do. Small, bounded deltas on top of the track's own settings.
struct Suggestion {
    uint64_t serial = 0;         // bumps whenever OMEGA changes its mind
    float bandGainDb[kBands] = {}; // clamped to +-kMaxSuggestDb in writeSuggestion
    float compAmountDelta = 0.0f;  // -0.25 .. +0.25
    float levelDb = 0.0f;          // -6 .. +3
};

constexpr float kMaxSuggestDb = 3.0f;

inline float sanitize(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;          // NaN/Inf never cross the link
    return v < lo ? lo : (v > hi ? hi : v);
}

struct alignas(64) Slot {
    // ownership: 0 = free, else the owner's random 64-bit token
    std::atomic<uint64_t> owner{0};
    std::atomic<uint64_t> heartbeat{0};  // owner writes a monotonic ms clock from its message thread
    std::atomic<uint32_t> pid{0};

    // track -> OMEGA (seqlock, single writer = owner's audio thread)
    std::atomic<uint32_t> seq{0};
    std::atomic<uint64_t> frame{0};
    std::atomic<uint32_t> role{0};
    std::atomic<float> lufsShort{-100.0f}, peakDb{-100.0f}, crestDb{0.0f}, grDb{0.0f}, ppq{0.0f};
    std::atomic<float> bandsDb[kBands];

    // OMEGA -> track (seqlock, single writer = OMEGA)
    alignas(64) std::atomic<uint32_t> sugSeq{0};
    std::atomic<uint64_t> sugSerial{0};
    std::atomic<float> sugBandDb[kBands];
    std::atomic<float> sugComp{0.0f}, sugLevel{0.0f};
};

struct Bus {
    std::atomic<uint32_t> magic{0};
    std::atomic<uint32_t> version{0};
    std::atomic<uint64_t> omegaOwner{0};  // token of the OMEGA instance leading this group (0 = none)
    Slot slots[kMaxSlots];
};

// Shared memory starts zero-filled. All-zero bytes is a valid state for every field
// (std::atomic of integers/floats with value 0), so no constructor has to run in the
// shared segment; init() only stamps the header.
inline void init(Bus& b) noexcept {
    uint32_t expect = 0;
    if (b.magic.compare_exchange_strong(expect, kMagic, std::memory_order_acq_rel))
        b.version.store(kVersion, std::memory_order_release);
}

inline bool compatible(const Bus& b) noexcept {
    return b.magic.load(std::memory_order_acquire) == kMagic &&
           b.version.load(std::memory_order_acquire) == kVersion;
}

// Message thread. Returns slot index or -1 if the group is full.
// A slot whose heartbeat is older than staleMs is treated as abandoned (crashed host).
inline int claimSlot(Bus& b, uint64_t token, uint32_t pid, uint64_t nowMs, uint64_t staleMs = 5000) noexcept {
    for (int i = 0; i < kMaxSlots; ++i) {
        Slot& s = b.slots[i];
        uint64_t cur = s.owner.load(std::memory_order_acquire);
        const bool stale = cur != 0 && nowMs > s.heartbeat.load(std::memory_order_acquire) + staleMs;
        if (cur != 0 && !stale) continue;
        if (s.owner.compare_exchange_strong(cur, token, std::memory_order_acq_rel)) {
            s.heartbeat.store(nowMs, std::memory_order_release);
            s.pid.store(pid, std::memory_order_release);
            s.sugSerial.store(0, std::memory_order_relaxed);
            return i;
        }
    }
    return -1;
}

inline void heartbeat(Bus& b, int slot, uint64_t nowMs) noexcept {
    b.slots[slot].heartbeat.store(nowMs, std::memory_order_release);
}

inline void releaseSlot(Bus& b, int slot, uint64_t token) noexcept {
    uint64_t expect = token;
    b.slots[slot].owner.compare_exchange_strong(expect, 0, std::memory_order_acq_rel);
}

// AUDIO THREAD. Wait-free. Only the slot owner may call this.
inline void publish(Slot& s, const Snapshot& v) noexcept {
    // odd = write in progress. acq_rel RMW keeps the payload stores below it.
    const uint32_t q = s.seq.fetch_add(1, std::memory_order_acq_rel);
    s.frame.store(v.frame, std::memory_order_relaxed);
    s.role.store(v.role, std::memory_order_relaxed);
    s.lufsShort.store(sanitize(v.lufsShort, -100.0f, 20.0f), std::memory_order_relaxed);
    s.peakDb.store(sanitize(v.peakDb, -100.0f, 40.0f), std::memory_order_relaxed);
    s.crestDb.store(sanitize(v.crestDb, 0.0f, 60.0f), std::memory_order_relaxed);
    s.grDb.store(sanitize(v.gainReductionDb, 0.0f, 60.0f), std::memory_order_relaxed);
    s.ppq.store(sanitize(v.ppq, -1.0e9f, 1.0e9f), std::memory_order_relaxed);
    for (int k = 0; k < kBands; ++k)
        s.bandsDb[k].store(sanitize(v.bandsDb[k], -120.0f, 40.0f), std::memory_order_relaxed);
    s.seq.store(q + 2, std::memory_order_release);
}

// Any thread. Lock-free, bounded. Returns false (out untouched) if the writer kept
// the slot busy for every retry; caller keeps its previous copy.
inline bool readSnapshot(const Slot& s, Snapshot& out) noexcept {
    for (int t = 0; t < kReadRetries; ++t) {
        const uint32_t q1 = s.seq.load(std::memory_order_acquire);
        if (q1 & 1u) continue;
        Snapshot tmp;
        tmp.frame = s.frame.load(std::memory_order_acquire);
        tmp.role = s.role.load(std::memory_order_acquire);
        tmp.lufsShort = s.lufsShort.load(std::memory_order_acquire);
        tmp.peakDb = s.peakDb.load(std::memory_order_acquire);
        tmp.crestDb = s.crestDb.load(std::memory_order_acquire);
        tmp.gainReductionDb = s.grDb.load(std::memory_order_acquire);
        tmp.ppq = s.ppq.load(std::memory_order_acquire);
        for (int k = 0; k < kBands; ++k) tmp.bandsDb[k] = s.bandsDb[k].load(std::memory_order_acquire);
        if (s.seq.load(std::memory_order_relaxed) == q1) { out = tmp; return true; }
    }
    return false;
}

// OMEGA side. Clamps every value so a bug in OMEGA can never push a track far.
inline void writeSuggestion(Slot& s, const Suggestion& v) noexcept {
    const uint32_t q = s.sugSeq.fetch_add(1, std::memory_order_acq_rel);
    s.sugSerial.store(v.serial, std::memory_order_relaxed);
    for (int k = 0; k < kBands; ++k)
        s.sugBandDb[k].store(sanitize(v.bandGainDb[k], -kMaxSuggestDb, kMaxSuggestDb), std::memory_order_relaxed);
    s.sugComp.store(sanitize(v.compAmountDelta, -0.25f, 0.25f), std::memory_order_relaxed);
    s.sugLevel.store(sanitize(v.levelDb, -6.0f, 3.0f), std::memory_order_relaxed);
    s.sugSeq.store(q + 2, std::memory_order_release);
}

// AUDIO THREAD of the track. Lock-free, bounded.
inline bool readSuggestion(const Slot& s, Suggestion& out) noexcept {
    for (int t = 0; t < kReadRetries; ++t) {
        const uint32_t q1 = s.sugSeq.load(std::memory_order_acquire);
        if (q1 & 1u) continue;
        Suggestion tmp;
        tmp.serial = s.sugSerial.load(std::memory_order_acquire);
        for (int k = 0; k < kBands; ++k) tmp.bandGainDb[k] = s.sugBandDb[k].load(std::memory_order_acquire);
        tmp.compAmountDelta = s.sugComp.load(std::memory_order_acquire);
        tmp.levelDb = s.sugLevel.load(std::memory_order_acquire);
        if (s.sugSeq.load(std::memory_order_relaxed) == q1) { out = tmp; return true; }
    }
    return false;
}

} // namespace covenant

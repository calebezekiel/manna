// ALPHA - OMEGA link, OMEGA side (COVENANT v1, ADR-001). Framework-free so it is testable without a host.
//
// What OMEGA does on the link:
//   - maps the shared COVENANT block (CovenantShm.h) for its link group,
//   - leads the group (bus.omegaOwner + heartbeat). A second OMEGA, in this host or another, waits on standby and
//     takes over only if the leader goes away or stops its heartbeat for kOmegaStaleMs,
//   - reads every live ALPHA slot (role, ~3 s level, peak, crest, its own compression, 10 octave bands),
//   - once a second, works out bounded level/EQ suggestions for each track and writes them to that track's slot.
//     ALPHA shows them (Suggest, ALPHA's default) or, if that ALPHA has Follow OMEGA on, latches and smooths them.
//
// THREADING: everything here runs on the message thread (register/unregister/settings) or on one worker thread
// per OMEGA binary (~30 Hz). The audio thread never calls into this file, so OMEGA's sound is unchanged by the
// link. The registry mutex is shared by the message thread and the worker only.
//
// SAFETY: missing ALPHA = nothing sent. Stale ALPHA (heartbeat or frame counter stopped for kTrackStaleMs) = left
// out and its last suggestion held. Reused slot (new owner token) = fresh track state. Garbage numbers = ignored.
// Incompatible or unavailable segment = link off, OMEGA works normally. Offline render = no new suggestions, so a
// bounce plays exactly what was latched.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include "covenant/CovenantShm.h"   // Source/ is on the include path (byte-identical copy of ALPHA's)

namespace omega { namespace link {

using covenant::kBands;
using covenant::kMaxSlots;

constexpr uint64_t kTrackStaleMs   = 1500;   // ALPHA publishes ~30 Hz and heartbeats every pass
constexpr uint64_t kDecideEveryMs  = 1000;   // suggestions change at most once a second
constexpr uint64_t kWarmupMs       = 3000;   // a track must be live this long before OMEGA suggests anything
constexpr float    kActiveLufs     = -60.0f; // quieter than this = not playing (held, not counted in the mix)
constexpr float    kStepDb         = 0.5f;   // suggestions are quantised to this and only resent on a change
constexpr float    kMaxMoveDb      = 1.0f;   // per decision, per value, after the first send (Follow then smooths on ALPHA's side)

// ---------------------------------------------------------------------------------------------------------------
// The brain: a pure function of what the tracks published. Deterministic (same input = same output).

struct TrackIn {
    bool active = false;
    uint32_t role = 0;
    float lufs = -100.0f, peakDb = -100.0f, crestDb = 0.0f, grDb = 0.0f;
    float bandsDb[kBands] = {};
};
struct Plan {
    float levelDb = 0.0f;              // -6..+3
    float bandDb[kBands] = {};         // -3..+3 each
};

inline float clampf(float v, float lo, float hi) noexcept { return std::isfinite(v) ? std::min(hi, std::max(lo, v)) : 0.0f; }
inline float quantise(float v) noexcept { return kStepDb * std::round(v / kStepDb); }

// Typical balance: each role's loudness relative to the whole mix (LU). Unknown = no level opinion.
inline bool roleLevelTarget(uint32_t role, float& lu) noexcept {
    using R = covenant::Role;
    switch (static_cast<R>(role)) {
        case R::Kick:   lu = -8.0f;  return true;
        case R::Bass:   lu = -9.0f;  return true;
        case R::Drums:  lu = -6.0f;  return true;
        case R::Vocal:  lu = -5.0f;  return true;
        case R::Guitar: lu = -11.0f; return true;
        case R::Keys:   lu = -11.0f; return true;
        case R::Pad:    lu = -14.0f; return true;
        case R::Fx:     lu = -16.0f; return true;
        case R::Bus:    lu = -4.0f;  return true;
        default: return false;
    }
}

inline void decide(const TrackIn* t, int n, Plan* out) noexcept {
    using R = covenant::Role;
    int live = 0; double pw = 0.0; bool vocal = false, kick = false, bass = false;
    for (int i = 0; i < n; ++i) {
        out[i] = Plan{};
        if (!t[i].active) continue;
        ++live; pw += std::pow(10.0, t[i].lufs / 10.0);
        vocal = vocal || t[i].role == (uint32_t) R::Vocal;
        kick  = kick  || t[i].role == (uint32_t) R::Kick || t[i].role == (uint32_t) R::Drums;
        bass  = bass  || t[i].role == (uint32_t) R::Bass;
    }
    const float mix = pw > 0.0 ? static_cast<float>(10.0 * std::log10(pw)) : -100.0f;
    for (int i = 0; i < n; ++i) {
        const TrackIn& x = t[i];
        if (!x.active) continue;
        Plan& p = out[i];
        const R role = static_cast<R>(x.role);
        // level: half way toward the role's place in the mix, ignore small differences (needs 2+ tracks)
        float lu;
        if (live >= 2 && roleLevelTarget(x.role, lu)) {
            const float err = lu - (x.lufs - mix);
            if (std::fabs(err) > 1.0f) p.levelDb = 0.5f * err;
        }
        // tone: trim lumps (a band well above its neighbours), never the role's own foundation
        const int lo = (role == R::Bass || role == R::Kick) ? 3 : 2;
        for (int k = lo; k <= kBands - 2; ++k) {
            const float dev = x.bandsDb[k] - 0.5f * (x.bandsDb[k - 1] + x.bandsDb[k + 1]);
            if (dev > 4.0f) p.bandDb[k] -= 0.5f * (dev - 4.0f);
        }
        // unmasking: make room for the vocal's presence and for the kick under the bass
        if (vocal && (role == R::Keys || role == R::Guitar || role == R::Pad || role == R::Bus || role == R::Unknown)) {
            p.bandDb[6] -= 1.5f; p.bandDb[7] -= 1.5f;
        }
        if (kick && role == R::Bass && live >= 2) p.bandDb[1] -= 1.0f;
        p.levelDb = quantise(clampf(p.levelDb, -6.0f, 3.0f));
        for (int k = 0; k < kBands; ++k) p.bandDb[k] = quantise(clampf(p.bandDb[k], -covenant::kMaxSuggestDb, covenant::kMaxSuggestDb));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// One OMEGA instance's view of its link group.

enum class Role : int { Off = 0, Leader = 1, Standby = 2 };

struct TrackView {          // for the interface / tests (copied under the registry lock, message thread)
    int slot = -1; uint64_t token = 0; bool live = false; uint32_t role = 0; float lufs = -100.0f;
    Plan sent; uint64_t sentSerial = 0;
};

class Client {
public:
    // Interface-facing state (any thread, lock-free)
    std::atomic<int>  status { (int) covenant::LinkStatus::Off };
    std::atomic<int>  role   { (int) Role::Off };
    std::atomic<int>  liveTracks { 0 };
    std::atomic<uint64_t> sends { 0 };

    // Settings (message thread writes, worker reads)
    std::atomic<bool> enabled { true };
    std::atomic<int>  group { 1 };
    std::atomic<bool> nonRealtime { false };   // host offline render: hold every suggestion

private:
    friend class Hub;
    struct Track {
        uint64_t token = 0, lastFrame = 0, lastFrameMs = 0, lastAudioMs = 0, liveSinceMs = 0, serial = 0;
        double bandPow[kBands] = {};
        bool live = false, everSent = false;
        TrackIn in; Plan sent;
    };
    covenant::SharedBusMapping map;
    int mappedGroup = 0;
    uint64_t token = 0, nextDecideMs = 0, serialBase = 0;
    std::unique_ptr<Track[]> tracks { new Track[kMaxSlots] };
};

class Hub {
public:
    static Hub& get() { static Hub h; return h; }

    // Message thread
    void add(Client* c) {
        std::lock_guard<std::mutex> lk(m);
        for (auto& s : clients) if (s == nullptr) { s = c; c->token = nextToken(); c->serialBase = nowMs() << 16; ++count; break; }
        if (autoThread && count > 0 && !running.load()) { running = true; th = std::thread([this] { loop(); }); }
    }
    void remove(Client* c) {
        bool stop = false;
        {
            std::lock_guard<std::mutex> lk(m);
            for (auto& s : clients) if (s == c) { resign(*c); c->map.close(); s = nullptr; --count; break; }
            stop = count == 0 && running.load();
            if (stop) running = false;
        }
        if (stop && th.joinable()) th.join();
    }
    // Tests drive time themselves and switch the thread off.
    void setAutoThread(bool on) { std::lock_guard<std::mutex> lk(m); autoThread = on; }
    int copyTracks(const Client* c, TrackView* out, int max) {
        std::lock_guard<std::mutex> lk(m);
        int n = 0;
        for (int i = 0; i < kMaxSlots && n < max; ++i) {
            const auto& t = c->tracks[i];
            if (t.token == 0) continue;
            out[n++] = TrackView { i, t.token, t.live, t.in.role, t.in.lufs, t.sent, t.serial };
        }
        return n;
    }
    covenant::SharedBlock* block(const Client* c) { std::lock_guard<std::mutex> lk(m); return c->map.block(); }

    void pollNow() { pollAt(nowMs()); }
    void pollAt(uint64_t now) {
        std::lock_guard<std::mutex> lk(m);
        for (auto* c : clients) if (c != nullptr) pollClient(*c, now);
    }

    static uint64_t nowMs() {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    ~Hub() { running = false; if (th.joinable()) th.join(); }

private:
    Hub() = default;

    void resign(Client& c) {
        if (auto* b = c.map.block()) { uint64_t me = c.token; b->bus.omegaOwner.compare_exchange_strong(me, 0, std::memory_order_acq_rel); }
        c.role.store((int) Role::Off);
    }
    static void resetTracks(Client& c) { for (int i = 0; i < kMaxSlots; ++i) c.tracks[i] = Client::Track{}; c.liveTracks.store(0); }

    void pollClient(Client& c, uint64_t now) {
        const int g = std::min(covenant::kMaxGroups, std::max(1, c.group.load()));
        if (!c.enabled.load()) {
            if (c.map.block() != nullptr) { resign(c); c.map.close(); resetTracks(c); }
            c.mappedGroup = 0; c.status.store((int) covenant::LinkStatus::Off); return;
        }
        if (c.mappedGroup != g) {                                   // first use or group change: (re)map
            resign(c); resetTracks(c);
            c.status.store((int) c.map.open(g));
            c.mappedGroup = g;
        }
        auto* b = c.map.block();
        if (b == nullptr || !covenant::compatible(b->bus)) { c.status.store((int) (b == nullptr ? c.map.status() : covenant::LinkStatus::Incompatible)); c.role.store((int) Role::Off); return; }
        c.status.store((int) covenant::LinkStatus::Ok);

        // leadership: one OMEGA per group; take over a free or silent seat
        uint64_t owner = b->bus.omegaOwner.load(std::memory_order_acquire);
        if (owner != c.token) {
            const uint64_t hb = b->omegaHeartbeat.load(std::memory_order_acquire);
            const bool gone = owner == 0 || now > hb + covenant::kOmegaStaleMs;
            if (!(gone && b->bus.omegaOwner.compare_exchange_strong(owner, c.token, std::memory_order_acq_rel))) {
                if (c.role.load() == (int) Role::Leader) resetTracks(c);
                c.role.store((int) Role::Standby); return;
            }
            resetTracks(c); c.nextDecideMs = 0;
        }
        b->omegaHeartbeat.store(now, std::memory_order_release);
        c.role.store((int) Role::Leader);

        // read every slot
        int live = 0;
        for (int i = 0; i < kMaxSlots; ++i) {
            auto& t = c.tracks[i];
            covenant::Slot& s = b->bus.slots[i];
            const uint64_t tok = s.owner.load(std::memory_order_acquire);
            if (tok != t.token) { t = Client::Track{}; t.token = tok; }  // new ALPHA in this slot (or slot freed)
            if (tok == 0) continue;
            const bool beating = now <= s.heartbeat.load(std::memory_order_acquire) + kTrackStaleMs;
            covenant::Snapshot sn;
            if (beating && covenant::readSnapshot(s, sn) && sn.frame != t.lastFrame) {
                t.lastFrame = sn.frame; t.lastFrameMs = now;
                bool ok = std::isfinite(sn.lufsShort) && std::isfinite(sn.peakDb) && std::isfinite(sn.crestDb) && std::isfinite(sn.gainReductionDb);
                for (int k = 0; k < kBands; ++k) ok = ok && std::isfinite(sn.bandsDb[k]);
                // a window with no samples (transport stopped, or a host block longer than one poll) carries no
                // tone information: ALPHA reports peak/bands at the floor for it. Skip it rather than read silence.
                if (ok && sn.peakDb > -100.0f) {
                    t.lastAudioMs = now;
                    t.in.role = sn.role <= (uint32_t) covenant::Role::Bus ? sn.role : 0;
                    t.in.lufs = sn.lufsShort; t.in.peakDb = sn.peakDb; t.in.crestDb = sn.crestDb; t.in.grDb = sn.gainReductionDb;
                    for (int k = 0; k < kBands; ++k) {                // ~0.7 s power average of the 33 ms windows
                        const double pw = std::pow(10.0, sn.bandsDb[k] / 10.0);
                        t.bandPow[k] = t.bandPow[k] <= 0.0 ? pw : t.bandPow[k] + 0.05 * (pw - t.bandPow[k]);
                        t.in.bandsDb[k] = static_cast<float>(10.0 * std::log10(t.bandPow[k] + 1e-12));
                    }
                }
            }
            const bool fresh = beating && t.lastAudioMs != 0 && now <= t.lastAudioMs + kTrackStaleMs;
            const bool playing = fresh && t.in.lufs > kActiveLufs;
            if (playing && !t.live) t.liveSinceMs = now;
            t.live = playing;
            t.in.active = playing && now >= t.liveSinceMs + kWarmupMs;
            live += t.live ? 1 : 0;
        }
        c.liveTracks.store(live);

        // decide (once a second); never during an offline render
        if (now < c.nextDecideMs || c.nonRealtime.load()) return;
        c.nextDecideMs = now + kDecideEveryMs;
        for (int i = 0; i < kMaxSlots; ++i) ins[i] = c.tracks[i].in;
        decide(ins, kMaxSlots, plans);
        for (int i = 0; i < kMaxSlots; ++i) {
            auto& t = c.tracks[i];
            if (t.token == 0 || !t.in.active) continue;            // silent / stale / warming up: hold what was sent
            Plan next = t.sent; bool changed = !t.everSent;
            // First send to a track goes straight to the plan: OMEGA cannot read what a Follow ALPHA latched last
            // session, and ramping up from 0 would pull a reopened session's tracks away from their saved values
            // for seconds. Later changes move at most kMaxMoveDb per decision.
            const float maxMove = t.everSent ? kMaxMoveDb : 2.0f * covenant::kMaxSuggestDb + 6.0f;
            auto step = [&](float& cur, float target) {
                const float v = quantise(cur + clampf(target - cur, -maxMove, maxMove));
                if (std::fabs(v - cur) >= 0.5f * kStepDb) { cur = v; changed = true; }
            };
            step(next.levelDb, plans[i].levelDb);
            for (int k = 0; k < kBands; ++k) step(next.bandDb[k], plans[i].bandDb[k]);
            if (!changed) continue;
            covenant::Suggestion sg;
            sg.serial = ++c.serialBase;                              // unique across OMEGA restarts (seeded from the clock)
            sg.levelDb = next.levelDb; sg.compAmountDelta = 0.0f;
            for (int k = 0; k < kBands; ++k) sg.bandGainDb[k] = next.bandDb[k];
            covenant::writeSuggestion(b->bus.slots[i], sg);
            t.sent = next; t.serial = sg.serial; t.everSent = true;
            c.sends.fetch_add(1);
        }
    }

    uint64_t nextToken() { uint64_t t = 0; while (t == 0) t = rng(); return t; }
    void loop() { while (running.load()) { pollNow(); std::this_thread::sleep_for(std::chrono::milliseconds(33)); } }

    std::mutex m;
    Client* clients[16] = {};
    int count = 0;
    bool autoThread = true;
    std::thread th;
    std::atomic<bool> running { false };
    std::mt19937_64 rng { std::random_device{}() };
    TrackIn ins[kMaxSlots];
    Plan plans[kMaxSlots];
};

} } // namespace omega::link

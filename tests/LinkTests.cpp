// OMEGA link tests (framework-free). Builds against OMEGA's link code and the real ALPHA engine + LinkWorker
// (ALPHA_SRC, with the 0.18 shared-block patch), so both sides of the COVENANT v1 contract are exercised.
//
//   A  synthetic ALPHA slots, simulated clock (exact and fast): limits, garbage, stale, silence, slot reuse,
//      duplicates, two OMEGAs, crashed OMEGA takeover, offline hold, disconnect/reconnect, incompatible segments,
//      determinism.
//   C  a real ALPHA in a separate process (fork): cross-process link, then kill -9 of that ALPHA.
//   B  four real ALPHA engines in this process + OMEGA, real time: Suggest vs Follow, recall, OMEGA gone/back.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <signal.h>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include "AlphaEngine.h"
#include "LinkWorker.h"
#include "link/OmegaLink.h"

using namespace omega::link;
namespace cv = covenant;

static int passed = 0, failed = 0;
static void check(bool ok, const char* what, const std::string& detail = "") {
    std::printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  -- ", detail.c_str());
    (ok ? passed : failed)++;
}
static std::string fmt(const char* f, double a = 0, double b = 0, double c = 0) { char buf[256]; std::snprintf(buf, sizeof buf, f, a, b, c); return buf; }

static bool inBounds(const cv::Slot& s) {
    cv::Suggestion g; if (!cv::readSuggestion(s, g)) return false;
    bool ok = std::isfinite(g.levelDb) && g.levelDb >= -6.0f && g.levelDb <= 3.0f && g.compAmountDelta == 0.0f;
    for (float b : g.bandGainDb) ok = ok && std::isfinite(b) && std::fabs(b) <= 3.0f && std::fabs(b / 0.5f - std::round(b / 0.5f)) < 1e-6f;
    return ok && std::fabs(g.levelDb / 0.5f - std::round(g.levelDb / 0.5f)) < 1e-6f;
}

// ---------------------------------------------------------------- A: synthetic slots, simulated clock
struct FakeTrack { int slot = -1; uint64_t token = 0, frame = 0; cv::Snapshot s; bool beat = true; };
static FakeTrack fakeTrack(cv::Bus& bus, uint64_t token, uint64_t now, cv::Role role, float lufs, std::initializer_list<float> bands) {
    FakeTrack t; t.token = token; t.slot = cv::claimSlot(bus, token, 1, now);
    t.s.role = (uint32_t) role; t.s.lufsShort = lufs; t.s.peakDb = lufs + 10; t.s.crestDb = 10;
    int k = 0; for (float b : bands) t.s.bandsDb[k++] = b;
    return t;
}
static void tick(cv::Bus& bus, std::vector<FakeTrack*> ts, uint64_t now) {
    for (auto* t : ts) if (t->beat && t->slot >= 0) { cv::heartbeat(bus, t->slot, now); t->s.frame = ++t->frame; cv::publish(bus.slots[t->slot], t->s); }
}
static void clearGroup(int g) { char n[64]; cv::segmentName(g, n, sizeof n); shm_unlink(n); }

static const std::initializer_list<float> kVocal = {-60, -50, -40, -30, -22, -18, -16, -20, -30, -45};
static const std::initializer_list<float> kBass  = {-25, -18, -20, -28, -36, -45, -55, -65, -75, -85};
static const std::initializer_list<float> kKeys  = {-60, -50, -38, -30, -26, -24, -26, -30, -38, -50};
static const std::initializer_list<float> kLumpy = {-60, -50, -40, -30, -30, -2, -30, -30, -40, -50};   // +28 dB lump at 1 kHz

static void testSynthetic() {
    auto& hub = Hub::get(); hub.setAutoThread(false);
    const int G = 5; clearGroup(G);
    uint64_t T = 1000000000ull;
    Client om; om.group = G; hub.add(&om);
    hub.pollAt(T);
    cv::SharedBusMapping alphaSide; alphaSide.open(G);              // the fake ALPHAs map the block themselves
    auto* blk = alphaSide.block(); cv::Bus& bus = blk->bus;
    check(blk != nullptr && hub.block(&om) != nullptr && om.status.load() == (int) cv::LinkStatus::Ok && om.role.load() == (int) Role::Leader && bus.omegaOwner.load() != 0,
          "Link up with no ALPHA: OMEGA maps the shared v1 block and leads its group");
    for (int i = 0; i < 100; ++i) hub.pollAt(T += 33);
    check(om.sends.load() == 0 && om.liveTracks.load() == 0, "No ALPHA: nothing is sent, nothing breaks");

    // three tracks
    FakeTrack v = fakeTrack(bus, 11, T, cv::Role::Vocal, -18, kVocal), b = fakeTrack(bus, 12, T, cv::Role::Bass, -14, kBass),
              k = fakeTrack(bus, 13, T, cv::Role::Keys, -16, kKeys);
    std::vector<FakeTrack*> all { &v, &b, &k };
    uint64_t firstSendAt = 0; float maxFirstMove = 0; const uint64_t startT = T;
    for (int i = 0; i < 30 * 30; ++i) {
        tick(bus, all, T); hub.pollAt(T += 33);
        if (firstSendAt == 0 && om.sends.load() > 0) {
            firstSendAt = T;
            for (auto* t : all) { cv::Suggestion g; cv::readSuggestion(bus.slots[t->slot], g);
                maxFirstMove = std::max(maxFirstMove, std::fabs(g.levelDb)); for (float x : g.bandGainDb) maxFirstMove = std::max(maxFirstMove, std::fabs(x)); }
        }
    }
    bool bounds = true; for (auto* t : all) bounds = bounds && inBounds(bus.slots[t->slot]);
    check(om.liveTracks.load() == 3 && firstSendAt >= startT + 3000, "Warm-up: no suggestion until a track has played 3 s",
          fmt("first send %.2f s after the tracks started", (firstSendAt - startT) / 1000.0));
    check(bounds, "Limits: every suggestion inside -6..+3 dB level / +-3 dB per band, on the 0.5 dB grid (first send = the plan)",
          fmt("largest first move %.1f dB", maxFirstMove));
    // converged plan = decide() on the same data, and then quiet
    TrackView tv[8]; int n = hub.copyTracks(&om, tv, 8);
    TrackIn ins[3]; Plan pl[3]; for (int i = 0; i < 3; ++i) { ins[i].active = true; ins[i].role = all[i]->s.role; ins[i].lufs = all[i]->s.lufsShort; for (int q = 0; q < kBands; ++q) ins[i].bandsDb[q] = all[i]->s.bandsDb[q]; }
    decide(ins, 3, pl);
    bool conv = n == 3;
    for (int i = 0; i < n && i < 3; ++i) { conv = conv && std::fabs(tv[i].sent.levelDb - pl[i].levelDb) < 0.01f; for (int q = 0; q < kBands; ++q) conv = conv && std::fabs(tv[i].sent.bandDb[q] - pl[i].bandDb[q]) < 0.05f; }
    const uint64_t s0 = om.sends.load(); for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(conv && om.sends.load() == s0, "Steady music: suggestions sit on the plan, then nothing more is sent (no flutter)",
          fmt("vocal %.1f dB, bass %.1f dB, keys %.1f dB", tv[0].sent.levelDb, tv[1].sent.levelDb, tv[2].sent.levelDb));
    cv::Suggestion kg; cv::readSuggestion(bus.slots[k.slot], kg);
    check(kg.bandGainDb[6] <= -1.0f && kg.bandGainDb[7] <= -1.0f, "Unmasking: keys get room at 2-4 kHz while a vocal plays", fmt("keys 2k %.1f, 4k %.1f dB", kg.bandGainDb[6], kg.bandGainDb[7]));

    // extremes + garbage
    FakeTrack x = fakeTrack(bus, 14, T, cv::Role::Keys, 20.0f, kLumpy); all.push_back(&x);
    for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    cv::Suggestion xg; cv::readSuggestion(bus.slots[x.slot], xg);
    check(inBounds(bus.slots[x.slot]) && xg.levelDb <= -5.0f && xg.levelDb >= -6.0f && xg.bandGainDb[5] == -3.0f, "Limits at extremes: a +20 LUFS track with a +28 dB lump: level pulled down hard but never below -6 dB, the lump cut capped at -3 dB",
          fmt("level %.1f, 1 kHz %.1f", xg.levelDb, xg.bandGainDb[5]));
    const uint64_t sx = om.sends.load();
    x.s.lufsShort = NAN; x.s.bandsDb[3] = INFINITY;   // publish() sanitises, so also write raw garbage past it
    for (int i = 0; i < 100; ++i) { tick(bus, all, T); bus.slots[x.slot].lufsShort.store(NAN); bus.slots[x.slot].bandsDb[2].store(-INFINITY); bus.slots[x.slot].role.store(999); hub.pollAt(T += 33); }
    bounds = true; for (auto* t : all) bounds = bounds && inBounds(bus.slots[t->slot]);
    check(bounds, "Garbage from a track (NaN / Inf / unknown role written raw into the slot) never produces a bad suggestion", fmt("sends during garbage: %.0f", double(om.sends.load() - sx)));
    x.beat = false; cv::releaseSlot(bus, x.slot, x.token); all.pop_back();

    // stale: one ALPHA stops (host froze, crashed) -> held, others continue
    v.beat = false;
    for (int i = 0; i < 60; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }   // 2 s: past the 1.5 s stale window
    cv::Suggestion vb; cv::readSuggestion(bus.slots[v.slot], vb);
    b.s.lufsShort = -24; k.s.lufsShort = -28;                     // the mix changes while the vocal is gone
    float maxStep = 0; int moves = 0; cv::Suggestion prevB; cv::readSuggestion(bus.slots[b.slot], prevB);
    for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33);
        cv::Suggestion nb; cv::readSuggestion(bus.slots[b.slot], nb);
        if (nb.serial != prevB.serial) { ++moves; maxStep = std::max(maxStep, std::fabs(nb.levelDb - prevB.levelDb)); for (int q = 0; q < kBands; ++q) maxStep = std::max(maxStep, std::fabs(nb.bandGainDb[q] - prevB.bandGainDb[q])); prevB = nb; } }
    check(moves > 0 && maxStep <= kMaxMoveDb + 1e-6f, "Rate limit: once a track has a suggestion, later changes move at most 1 dB per decision", fmt("%.0f moves, largest %.1f dB", moves, maxStep));
    cv::Suggestion va; cv::readSuggestion(bus.slots[v.slot], va);
    n = hub.copyTracks(&om, tv, 8); bool vLive = true; for (int i = 0; i < n; ++i) if (tv[i].slot == v.slot) vLive = tv[i].live;
    check(!vLive && va.serial == vb.serial && om.liveTracks.load() == 2, "Stale ALPHA (no heartbeat 1.5 s): left out of the mix, its last suggestion held untouched");
    v.beat = true;

    // silence: windows with no samples are skipped, so a stopped transport never changes anything
    const uint64_t ss = om.sends.load();
    for (auto* t : all) { t->s.peakDb = -240; for (auto& q : t->s.bandsDb) q = -120; }
    for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(om.sends.load() == ss && om.liveTracks.load() == 0, "Transport stopped (ALPHA sends empty windows): every suggestion held, nothing sent");
    v.s = fakeTrack(bus, 0, T, cv::Role::Vocal, -18, kVocal).s; b.s = fakeTrack(bus, 0, T, cv::Role::Bass, -14, kBass).s; k.s = fakeTrack(bus, 0, T, cv::Role::Keys, -16, kKeys).s;

    // duplicate: the host duplicates the keys track -> its own slot and token, same suggestion
    FakeTrack k2 = fakeTrack(bus, 15, T, cv::Role::Keys, -16, kKeys); all.push_back(&k2);
    for (int i = 0; i < 400; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    cv::Suggestion g1, g2; cv::readSuggestion(bus.slots[k.slot], g1); cv::readSuggestion(bus.slots[k2.slot], g2);
    check(k2.slot != k.slot && g2.serial != 0 && g1.levelDb == g2.levelDb && std::memcmp(g1.bandGainDb, g2.bandGainDb, sizeof g1.bandGainDb) == 0,
          "Duplicated ALPHA: gets its own slot and the same suggestion as its twin", fmt("slots %.0f / %.0f", k.slot, k2.slot));

    // slot reuse: an ALPHA goes away and a new one (new token) lands in the same slot -> fresh track state
    cv::releaseSlot(bus, k2.slot, k2.token); const int reused = k2.slot;
    k2 = fakeTrack(bus, 16, T, cv::Role::Vocal, -18, kVocal);
    n = 0; for (int i = 0; i < 3; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    n = hub.copyTracks(&om, tv, 8); bool fresh = false; for (int i = 0; i < n; ++i) if (tv[i].slot == reused) fresh = tv[i].token == 16 && tv[i].sentSerial == 0;
    check(k2.slot == reused && fresh, "Slot reused by a new ALPHA (new token): OMEGA starts that track from scratch");
    cv::releaseSlot(bus, k2.slot, k2.token); all.pop_back();

    // offline render: hold everything
    om.nonRealtime = true; const uint64_t so = om.sends.load();
    b.s.lufsShort = -6; for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(om.sends.load() == so, "Offline bounce: OMEGA sends nothing new, so the bounce plays exactly what was latched");
    om.nonRealtime = false; for (int i = 0; i < 100; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(om.sends.load() > so, "After the bounce: suggestions resume");

    // two OMEGAs in one group
    Client om2; om2.group = G; hub.add(&om2); hub.pollAt(T += 33);
    const uint64_t s2 = om2.sends.load();
    for (int i = 0; i < 200; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(om2.role.load() == (int) Role::Standby && om2.sends.load() == s2 && om.role.load() == (int) Role::Leader, "Second OMEGA in the same group: waits on standby, writes nothing");
    const uint64_t lastSerial = hub.copyTracks(&om, tv, 8) > 0 ? tv[0].sentSerial : 0;
    hub.remove(&om); hub.pollAt(T += 33);
    for (int i = 0; i < 200; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    n = hub.copyTracks(&om2, tv, 8);
    check(om2.role.load() == (int) Role::Leader && n == 3 && tv[0].sentSerial > lastSerial, "Leader removed: the standby OMEGA takes over at once, with new serials ALPHA will accept");

    // crashed OMEGA in another process: token left behind, heartbeat stops
    hub.remove(&om2);
    bus.omegaOwner.store(777); blk->omegaHeartbeat.store(T);
    Client om3; om3.group = G; hub.add(&om3);
    hub.pollAt(T += 1000);
    const bool waited = om3.role.load() == (int) Role::Standby;
    hub.pollAt(T += 2100);
    check(waited && om3.role.load() == (int) Role::Leader, "Crashed OMEGA (token left, heartbeat stopped): a new OMEGA waits 3 s, then takes the group over");

    // disconnect / reconnect
    om3.enabled = false; hub.pollAt(T += 33);
    const bool off = bus.omegaOwner.load() == 0 && om3.status.load() == (int) cv::LinkStatus::Off;
    om3.enabled = true; for (int i = 0; i < 200; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(off && om3.role.load() == (int) Role::Leader && om3.sends.load() > 0, "Link switched off: OMEGA resigns (ALPHA shows not connected); back on: reconnects and resends");
    hub.remove(&om3);

    // determinism: the same music twice from a fresh OMEGA gives the same suggestions
    auto runOnce = [&](uint64_t t0) {
        clearGroup(4); Client c; c.group = 4; hub.add(&c); hub.pollAt(t0);
        cv::SharedBusMapping side; side.open(4); cv::Bus& bb = side.block()->bus;
        FakeTrack a1 = fakeTrack(bb, 21, t0, cv::Role::Vocal, -18, kVocal), a2 = fakeTrack(bb, 22, t0, cv::Role::Bass, -12, kBass), a3 = fakeTrack(bb, 23, t0, cv::Role::Keys, -15, kLumpy);
        std::string log;
        for (int i = 0; i < 600; ++i) {
            tick(bb, { &a1, &a2, &a3 }, t0); hub.pollAt(t0 += 33);
            for (auto* t : { &a1, &a2, &a3 }) { cv::Suggestion g; cv::readSuggestion(bb.slots[t->slot], g); log += fmt("%.1f,", g.levelDb); for (float q : g.bandGainDb) log += fmt("%.1f,", q); }
        }
        hub.remove(&c); return log;
    };
    const std::string r1 = runOnce(2000000000ull), r2 = runOnce(3000000000ull);
    check(r1 == r2 && !r1.empty(), "Determinism: same music, fresh OMEGA, same suggestions at every step (so a reloaded session lands on the same values)");

    // incompatible segments
    {
        clearGroup(8); char nm[64]; cv::segmentName(8, nm, sizeof nm);
        const int fd = shm_open(nm, O_RDWR | O_CREAT, 0600); const int tr = ftruncate(fd, 4096); close(fd);
        Client c; c.group = 8; hub.add(&c); hub.pollAt(T += 33);
        const bool inc = tr == 0 && c.status.load() == (int) cv::LinkStatus::Incompatible && c.role.load() == (int) Role::Off;
        hub.remove(&c); clearGroup(8);
        clearGroup(6); cv::SharedBusMapping mm; mm.open(6); mm.block()->bus.version.store(2);   // a "v2" user holds the block
        Client d; d.group = 6; hub.add(&d); hub.pollAt(T += 33);
        const bool inc2 = d.status.load() == (int) cv::LinkStatus::Incompatible && d.role.load() == (int) Role::Off && mm.block()->bus.omegaOwner.load() == 0;
        hub.remove(&d); mm.close(); clearGroup(6);
        check(inc && inc2, "Incompatible link (other size, or protocol version 2): link stays off, OMEGA never writes");
    }
    clearGroup(G); clearGroup(4);
}

// ---------------------------------------------------------------- real ALPHA signals
static void fill(std::vector<float>& buf, alpha::Role role, double fs, size_t& ph) {
    for (auto& x : buf) {
        const double t = double(ph++) / fs;
        switch (role) {
            case alpha::Role::Vocal: { double v = 0; for (int h = 1; h <= 14; ++h) v += std::sin(2 * M_PI * 220 * h * t) * (h >= 4 && h <= 12 ? 0.6 : 0.25) / h; x = float(0.35 * v * (0.6 + 0.4 * std::sin(2 * M_PI * 3 * t))); break; }
            case alpha::Role::Bass:  x = float(0.45 * std::sin(2 * M_PI * 55 * t) + 0.12 * std::sin(2 * M_PI * 110 * t)); break;
            case alpha::Role::Drums: { const double bt = std::fmod(t, 0.5); x = float(0.8 * std::exp(-bt * 30) * std::sin(2 * M_PI * (50 + 120 * std::exp(-bt * 40)) * bt) + 0.08 * std::exp(-std::fmod(t, 0.25) * 60) * std::sin(t * 91234.5)); break; }
            default: x = float(0.12 * (std::sin(2 * M_PI * 261.6 * t) + std::sin(2 * M_PI * 329.6 * t) + std::sin(2 * M_PI * 392 * t) + 0.5 * std::sin(2 * M_PI * 1046 * t)));
        }
    }
}
struct RealAlpha {
    alpha::AlphaEngine e; alpha::Role role; size_t ph = 0; std::vector<float> l, r;
    explicit RealAlpha(alpha::Role ro) : role(ro) { e.prepare(48000, 2048, 2); e.params().roleMode = (int) ro; e.reset(); }
    void run(int n) { l.resize((size_t) n); fill(l, role, 48000, ph); r = l; float* io[2] = { l.data(), r.data() }; e.process(io, 2, n); }
};
static void b5(const Plan& p, float* o) {   // ALPHA 0.17's mapping of the 10 bands onto its 5 Auto EQ bands
    o[0] = 0.5f * (p.bandDb[1] + p.bandDb[2]); o[1] = p.bandDb[3]; o[2] = 0.5f * (p.bandDb[4] + p.bandDb[5]);
    o[3] = 0.5f * (p.bandDb[6] + p.bandDb[7]); o[4] = 0.5f * (p.bandDb[8] + p.bandDb[9]);
}

// ---------------------------------------------------------------- C: separate host sessions never cross-link
// Each host process is one DAW session. Here: this process (session P) plus two other processes on the same machine:
// session A (its own ALPHA + OMEGA, e.g. a second DAW) and session R (ALPHA only, e.g. a separate bounce/render
// process). Every one of them uses link group 1.
static bool segmentExists(uint32_t pid, int g) {   // portable (macOS has no /dev/shm): open without O_CREAT
    char n[64]; cv::segmentName(g, n, sizeof n, pid); const int fd = shm_open(n, O_RDONLY, 0); if (fd < 0) return false; close(fd); return true; }

static void testSessions() {
    auto& hub = Hub::get(); hub.setAutoThread(true);
    auto* res = static_cast<std::atomic<int>*>(mmap(nullptr, 256, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    for (int i = 0; i < 16; ++i) res[i] = 0;
    // res: [0] A ALPHA got its OMEGA's suggestion, [1] A OMEGA max live tracks, [2] A OMEGA led, [3] R ALPHA ever saw an OMEGA,
    //      [4] R ALPHA ever got a suggestion, [5] parent says done, [6] A ready, [7] R ready
    const pid_t a = fork();
    if (a == 0) {
        RealAlpha al(alpha::Role::Vocal), al2(alpha::Role::Instrument); auto& lw = alpha::LinkWorker::get(); lw.add(&al.e); lw.add(&al2.e);
        Client om; om.group = 1; Hub::get().setAutoThread(true); Hub::get().add(&om); res[6] = 1;
        for (int i = 0; i < 400 && res[5].load() == 0; ++i) {
            al.run(1600); al2.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33));
            res[1] = std::max(res[1].load(), om.liveTracks.load());
            if (om.role.load() == (int) Role::Leader) res[2] = 1;
            if (al2.e.linkConnected.load() && al2.e.sugBandDb[3].load() != 0.0f) res[0] = 1;   // keys: room made for A's vocal
        }
        Hub::get().remove(&om); lw.remove(&al.e); lw.remove(&al2.e); _exit(0);
    }
    const pid_t r = fork();
    if (r == 0) {
        RealAlpha al(alpha::Role::Bass); auto& lw = alpha::LinkWorker::get(); lw.add(&al.e); res[7] = 1;
        for (int i = 0; i < 400 && res[5].load() == 0; ++i) {
            al.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33));
            if (al.e.linkConnected.load()) res[3] = 1;
            if (al.e.sugLevelDb.load() != 0.0f) res[4] = 1;
            for (int q = 0; q < 5; ++q) if (al.e.sugBandDb[q].load() != 0.0f) res[4] = 1;
        }
        lw.remove(&al.e); _exit(0);
    }
    RealAlpha mine(alpha::Role::Bass), mine2(alpha::Role::Instrument); auto& lw = alpha::LinkWorker::get(); lw.add(&mine.e); lw.add(&mine2.e);
    Client om; om.group = 1; hub.add(&om);
    while (res[6].load() == 0 || res[7].load() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    int maxLive = 0; bool mineGot = false;
    for (int i = 0; i < 300; ++i) {
        mine.run(1600); mine2.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33));
        maxLive = std::max(maxLive, om.liveTracks.load());
        mineGot = mineGot || (mine.e.linkConnected.load() && (mine.e.sugLevelDb.load() != 0.0f || mine.e.sugBandDb[0].load() != 0.0f));
        if (i > 200 && res[0].load() == 1 && mineGot) break;
    }
    const bool parentLeads = om.role.load() == (int) Role::Leader;
    res[5] = 1; waitpid(a, nullptr, 0); waitpid(r, nullptr, 0);
    check(cv::processId() != (uint32_t) a && segmentExists(cv::processId(), 1), "Each host process has its own link block (name carries the process id)");
    check(parentLeads && res[2].load() == 1 && maxLive == 2 && mineGot,
          "Session P: its OMEGA leads and sees only its own 2 ALPHAs (not session A's or the render process's)", fmt("max live tracks seen %.0f", maxLive));
    check(res[0].load() == 1 && res[1].load() == 2 && res[2].load() == 1,
          "Session A (second DAW, same group): its OMEGA also leads, sees only its own 2 ALPHAs, which get its suggestions", fmt("A's OMEGA max live tracks %.0f", res[1].load()));
    check(res[3].load() == 0 && res[4].load() == 0, "Separate render process with ALPHA only: never sees either OMEGA, never gets a suggestion");
    check(!segmentExists((uint32_t) a, 1) && !segmentExists((uint32_t) r, 1), "Sessions that closed normally leave no shared block behind");
    // a session that crashes (kill -9) cannot disturb this one
    const pid_t k = fork();
    if (k == 0) { RealAlpha al(alpha::Role::Vocal); alpha::LinkWorker::get().add(&al.e); Client o; o.group = 1; Hub::get().add(&o); for (;;) { al.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); } }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500)); kill(k, SIGKILL); waitpid(k, nullptr, 0);
    for (int i = 0; i < 70; ++i) { mine.run(1600); mine2.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); }
    const bool crashedLeft = segmentExists((uint32_t) k, 1);
    check(om.liveTracks.load() == 2 && om.role.load() == (int) Role::Leader, "Another session killed with -9 next to this one: no effect here",
          crashedLeft ? "its block stays in /dev/shm until reboot (~50 KB)" : "");
    { char n[64]; cv::segmentName(1, n, sizeof n, (uint32_t) k); shm_unlink(n); }
    // same process, two mappings: the last close removes the name, and a reopen starts clean
    hub.remove(&om); lw.remove(&mine.e); lw.remove(&mine2.e);
    { cv::SharedBusMapping m1, m2; m1.open(2); m2.open(2); const bool same = m1.block() != nullptr && m2.block() != nullptr && m1.block()->refs.load() == 2;
      m1.close(); const bool still = segmentExists(cv::processId(), 2); m2.close(); const bool gone = !segmentExists(cv::processId(), 2);
      cv::SharedBusMapping m3; m3.open(2); const bool fresh = m3.block() != nullptr && m3.block()->refs.load() == 1 && m3.block()->closing.load() == 0; m3.close();
      check(same && still && gone && fresh, "Block lifetime: shared while anyone in the process uses it, removed by the last close, reopened clean"); }
    munmap(res, 256);
}

// ---------------------------------------------------------------- B: four real ALPHAs, Suggest vs Follow, recall
static void testRealAlphas() {
    auto& hub = Hub::get(); hub.setAutoThread(true); auto& lw = alpha::LinkWorker::get();
    RealAlpha voc(alpha::Role::Vocal), bas(alpha::Role::Bass), drm(alpha::Role::Drums), key(alpha::Role::Instrument);
    RealAlpha* all[4] = { &voc, &bas, &drm, &key };
    bas.e.params().linkFollow = true;                                   // Follow is opt-in per ALPHA: only the bass
    for (auto* a : all) lw.add(&a->e);
    check(lw.transport() == cv::LinkStatus::Ok, "ALPHA 0.18 patch: ALPHA maps the same shared block (not a private static)");
    Client om; om.group = 1; hub.add(&om);
    for (int i = 0; i < 9000 / 33; ++i) { for (auto* a : all) a->run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); }
    TrackView tv[8]; const int n = hub.copyTracks(&om, tv, 8);
    auto viewOf = [&](RealAlpha& a) { const int s = lw.slotOf(&a.e); for (int i = 0; i < n; ++i) if (tv[i].slot == s) return tv[i]; return TrackView{}; };
    std::string roles; for (auto* a : all) roles += std::to_string(viewOf(*a).role) + " ";
    int liveViews = 0; for (int i = 0; i < n; ++i) liveViews += tv[i].live ? 1 : 0;   // n also counts a crashed ALPHA's slot until reclaimed
    check(liveViews == 4 && om.liveTracks.load() == 4 && viewOf(voc).role == (uint32_t) cv::Role::Vocal && viewOf(bas).role == (uint32_t) cv::Role::Bass
          && viewOf(drm).role == (uint32_t) cv::Role::Drums && viewOf(key).role == (uint32_t) cv::Role::Keys,
          "Four real ALPHAs: OMEGA receives each track's role, level and tone", "roles " + roles + fmt("(slots held %.0f, live %.0f)", n, liveViews));
    bool shown = true, suggestUntouched = true;
    for (auto* a : all) {
        const TrackView t = viewOf(*a); float m[5]; b5(t.sent, m);
        shown = shown && a->e.linkConnected.load() && t.sentSerial != 0 && std::fabs(a->e.sugLevelDb.load() - t.sent.levelDb) < 1e-6f;
        for (int q = 0; q < 5; ++q) shown = shown && std::fabs(a->e.sugBandDb[q].load() - m[q]) < 1e-6f;
        if (a != &bas) { suggestUntouched = suggestUntouched && a->e.params().linkLevelDb.load() == 0.0f; for (int q = 0; q < 5; ++q) suggestUntouched = suggestUntouched && a->e.params().linkBandDb[q].load() == 0.0f; }
    }
    check(shown, "Every ALPHA shows exactly what OMEGA sent (level + its 5 EQ bands)", fmt("vocal %.1f dB, bass %.1f dB, keys %.1f dB", viewOf(voc).sent.levelDb, viewOf(bas).sent.levelDb, viewOf(key).sent.levelDb));
    check(suggestUntouched, "Suggest (default): vocal, drums and keys ALPHAs keep their sound, no link offset applied");
    const TrackView tb = viewOf(bas); float mb[5]; b5(tb.sent, mb);
    bool follow = std::fabs(bas.e.params().linkLevelDb.load() - tb.sent.levelDb) < 1e-6f;
    for (int q = 0; q < 5; ++q) follow = follow && std::fabs(bas.e.params().linkBandDb[q].load() - mb[q]) < 1e-6f;
    check(follow && (tb.sent.levelDb != 0.0f || mb[0] != 0.0f), "Follow (bass only): OMEGA's level and EQ latched into that ALPHA's link layer",
          fmt("bass level %.1f dB, 80 Hz %.2f dB", tb.sent.levelDb, mb[0]));
    // OMEGA goes away: Follow values stay, the ALPHAs show 'not connected'
    hub.remove(&om);
    for (int i = 0; i < 10; ++i) { for (auto* a : all) a->run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); }
    const float keptLevel = bas.e.params().linkLevelDb.load();
    check(!voc.e.linkConnected.load() && !bas.e.linkConnected.load() && keptLevel == tb.sent.levelDb, "OMEGA removed: ALPHAs show not connected, the bass keeps its latched Follow values");
    // session recall: save + reload the Follow ALPHA
    const std::string st = bas.e.getState(); alpha::AlphaEngine re; re.prepare(48000, 2048, 2); const bool ok = re.setState(st);
    bool same = ok && re.params().linkFollow.load() && re.params().linkLevelDb.load() == keptLevel;
    for (int q = 0; q < 5; ++q) same = same && re.params().linkBandDb[q].load() == bas.e.params().linkBandDb[q].load();
    check(same, "Session recall: the Follow ALPHA reloads with Follow on and the same latched values");
    // reconnect: a new OMEGA (e.g. the session reopened) leads again and lands on the same values
    Client om2; om2.group = 1; hub.add(&om2);
    float worstDev = 0.0f;                                    // how far the Follow ALPHA's latched level wanders while relinking
    for (int i = 0; i < 9000 / 33; ++i) { for (auto* a : all) a->run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33));
        worstDev = std::max(worstDev, std::fabs(bas.e.params().linkLevelDb.load() - keptLevel)); }
    TrackView tv2[8]; const int n2 = hub.copyTracks(&om2, tv2, 8); TrackView b2{}; for (int i = 0; i < n2; ++i) if (tv2[i].slot == lw.slotOf(&bas.e)) b2 = tv2[i];
    check(voc.e.linkConnected.load() && b2.sentSerial > tb.sentSerial && std::fabs(b2.sent.levelDb - tb.sent.levelDb) <= 0.5f,
          "Reconnect: a new OMEGA leads, its serials are accepted, and the bass lands within one 0.5 dB step of before",
          fmt("before %.1f dB, after %.1f dB", tb.sent.levelDb, b2.sent.levelDb));
    check(worstDev <= 0.5f + 1e-6f, "Reconnect (session reopened): the Follow ALPHA's latched level never wanders more than one 0.5 dB step on the way",
          fmt("worst detour %.1f dB from the saved %.1f dB", worstDev, keptLevel));
    hub.remove(&om2); for (auto* a : all) lw.remove(&a->e);
}

// Worker-thread cost (OMEGA's link thread, never the audio thread): one ~30 Hz pass, 4 and 128 live ALPHAs.
static void benchWorker() {
    auto& hub = Hub::get(); hub.setAutoThread(false);
    for (int nTracks : { 4, 128 }) {
        clearGroup(3); Client om; om.group = 3; hub.add(&om); uint64_t T = 5000000000ull; hub.pollAt(T);
        cv::SharedBusMapping side; side.open(3); cv::Bus& bus = side.block()->bus;
        std::vector<FakeTrack> ts; ts.reserve(128);
        for (int i = 0; i < nTracks; ++i) ts.push_back(fakeTrack(bus, 100 + (uint64_t) i, T, i % 2 ? cv::Role::Keys : cv::Role::Vocal, -18.0f - float(i % 7), kKeys));
        std::vector<FakeTrack*> ptr; for (auto& t : ts) ptr.push_back(&t);
        double busy = 0; const int passes = 3000;
        for (int i = 0; i < passes; ++i) {
            tick(bus, ptr, T);
            const auto t0 = std::chrono::steady_clock::now(); hub.pollAt(T += 33);
            busy += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        }
        std::printf("[INFO] link worker, %3d live ALPHAs: %.1f us per pass = %.3f %% of one core at 30 passes/s (audio thread: 0)\n",
                    nTracks, 1e6 * busy / passes, 100.0 * busy / passes * 30.0);
        hub.remove(&om); clearGroup(3);
    }
}

int main() {
    testSynthetic();
    testSessions();
    testRealAlphas();
    benchWorker();
    std::printf("\n%d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}

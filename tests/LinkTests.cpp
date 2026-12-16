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
    check(bounds && maxFirstMove <= kMaxMoveDb + 1e-6f, "Limits: every suggestion inside -6..+3 dB level / +-3 dB per band, on the 0.5 dB grid, first move <= 1 dB",
          fmt("largest first move %.1f dB", maxFirstMove));
    // converged plan = decide() on the same data, and then quiet
    TrackView tv[8]; int n = hub.copyTracks(&om, tv, 8);
    TrackIn ins[3]; Plan pl[3]; for (int i = 0; i < 3; ++i) { ins[i].active = true; ins[i].role = all[i]->s.role; ins[i].lufs = all[i]->s.lufsShort; for (int q = 0; q < kBands; ++q) ins[i].bandsDb[q] = all[i]->s.bandsDb[q]; }
    decide(ins, 3, pl);
    bool conv = n == 3;
    for (int i = 0; i < n && i < 3; ++i) { conv = conv && std::fabs(tv[i].sent.levelDb - pl[i].levelDb) < 0.01f; for (int q = 0; q < kBands; ++q) conv = conv && std::fabs(tv[i].sent.bandDb[q] - pl[i].bandDb[q]) < 0.05f; }
    const uint64_t s0 = om.sends.load(); for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
    check(conv && om.sends.load() == s0, "Steady music: suggestions converge to the plan, then nothing more is sent (no flutter)",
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
    for (int i = 0; i < 300; ++i) { tick(bus, all, T); hub.pollAt(T += 33); }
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
        clearGroup(6); { cv::SharedBusMapping mm; mm.open(6); mm.block()->bus.version.store(2); }
        Client d; d.group = 6; hub.add(&d); hub.pollAt(T += 33);
        const bool inc2 = d.status.load() == (int) cv::LinkStatus::Incompatible && d.role.load() == (int) Role::Off;
        hub.remove(&d); clearGroup(6);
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

// ---------------------------------------------------------------- C: ALPHA in another process
static void testCrossProcess() {
    auto& hub = Hub::get(); hub.setAutoThread(true);
    auto* res = static_cast<std::atomic<int>*>(mmap(nullptr, 64, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    res[0] = 0; res[1] = 0;
    const pid_t kid = fork();
    if (kid == 0) {   // the "other host process": one ALPHA, its own mapping of the shared block
        RealAlpha a(alpha::Role::Vocal); auto& lw = alpha::LinkWorker::get(); lw.add(&a.e);
        res[1] = lw.transport() == cv::LinkStatus::Ok ? 1 : 0;
        for (int i = 0; i < 400; ++i) { a.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); if (a.e.linkConnected.load() && a.e.sugLevelDb.load() != 0.0f) res[0] = 1; }
        lw.remove(&a.e); _exit(0);
    }
    RealAlpha mine(alpha::Role::Bass); auto& lw = alpha::LinkWorker::get(); lw.add(&mine.e);
    Client om; om.group = 1; hub.add(&om);
    for (int i = 0; i < 300 && res[0].load() == 0; ++i) { mine.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); }
    const int liveBefore = om.liveTracks.load();
    check(res[1].load() == 1 && res[0].load() == 1 && liveBefore == 2,
          "Cross-process: an ALPHA in another process links through the shared block and receives OMEGA's suggestion", fmt("live tracks %.0f", liveBefore));
    kill(kid, SIGKILL); waitpid(kid, nullptr, 0);   // that host crashes: its slot keeps its owner, the heartbeat stops
    for (int i = 0; i < 70; ++i) { mine.run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); }
    check(om.liveTracks.load() == 1 && om.role.load() == (int) Role::Leader, "kill -9 of that ALPHA's process: OMEGA drops it within 1.5 s, keeps serving the rest");
    hub.remove(&om); lw.remove(&mine.e);
    munmap(res, 64);
}

// ---------------------------------------------------------------- B: four real ALPHAs, Suggest vs Follow, recall
static void testRealAlphas() {
    auto& hub = Hub::get(); hub.setAutoThread(true); auto& lw = alpha::LinkWorker::get();
    check(lw.transport() == cv::LinkStatus::Ok, "ALPHA 0.18 patch: ALPHA maps the same shared block (not a private static)");
    RealAlpha voc(alpha::Role::Vocal), bas(alpha::Role::Bass), drm(alpha::Role::Drums), key(alpha::Role::Instrument);
    RealAlpha* all[4] = { &voc, &bas, &drm, &key };
    bas.e.params().linkFollow = true;                                   // Follow is opt-in per ALPHA: only the bass
    for (auto* a : all) lw.add(&a->e);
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
    for (int i = 0; i < 9000 / 33; ++i) { for (auto* a : all) a->run(1600); std::this_thread::sleep_for(std::chrono::milliseconds(33)); }
    TrackView tv2[8]; const int n2 = hub.copyTracks(&om2, tv2, 8); TrackView b2{}; for (int i = 0; i < n2; ++i) if (tv2[i].slot == lw.slotOf(&bas.e)) b2 = tv2[i];
    check(voc.e.linkConnected.load() && b2.sentSerial > tb.sentSerial && std::fabs(b2.sent.levelDb - tb.sent.levelDb) <= 0.5f,
          "Reconnect: a new OMEGA leads, its serials are accepted, and the bass lands within one 0.5 dB step of before",
          fmt("before %.1f dB, after %.1f dB", tb.sent.levelDb, b2.sent.levelDb));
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
    testCrossProcess();
    testRealAlphas();
    benchWorker();
    std::printf("\n%d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}

// MANNA DSP core - automated test suite (no framework dependency).
// Every check prints PASS/FAIL with the measured number, so the log is the proof.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include "../src/MannaEngine.h"
#include "../src/Presets.h"
#include "../src/Shapes.h"
#include "../src/GatePatterns.h"

// ---------------- allocation tracker (proves zero allocs in process) ----------------
static std::atomic<long> gAllocs{0};
static std::atomic<bool> gTrack{false};
void* operator new(std::size_t s) {
    if (gTrack.load(std::memory_order_relaxed)) gAllocs.fetch_add(1);
    if (void* p = std::malloc(s ? s : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void* operator new[](std::size_t s) { return operator new(s); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace manna;
static int gFail = 0, gPass = 0;
static void check(bool ok, const char* name, const std::string& detail = "") {
    std::printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : "  -- ", detail.c_str());
    ok ? ++gPass : ++gFail;
}
static std::string fmt(const char* f, double a, double b = 0, double c = 0) {
    char buf[256]; std::snprintf(buf, sizeof buf, f, a, b, c); return buf;
}
static const double kPi = 3.14159265358979323846;

// ---------------- signal helpers ----------------
static std::vector<float> sine(double fs, double hz, double sec, float amp) {
    std::vector<float> v((size_t)(fs * sec));
    for (size_t i = 0; i < v.size(); ++i) v[i] = amp * (float)std::sin(2 * kPi * hz * i / fs);
    return v;
}
// Synthetic kick: 55 Hz sine burst with exponential decay (tau seconds) at given times.
static std::vector<float> kicks(double fs, double sec, const std::vector<double>& times, double tau = 0.06, double hz = 55.0) {
    std::vector<float> v((size_t)(fs * sec), 0.f);
    for (double t0 : times) {
        size_t s0 = (size_t)std::llround(t0 * fs);
        for (size_t i = s0; i < v.size(); ++i) {
            double t = (i - s0) / fs; if (t > 12 * tau) break;
            v[i] += 0.9f * (float)(std::exp(-t / tau) * std::sin(2 * kPi * hz * t));
        }
    }
    return v;
}
static std::vector<double> beatTimes(double bpm, double sec, double offsetBeats = 0) {
    std::vector<double> t; for (double b = offsetBeats; b * 60 / bpm < sec - 0.05; b += 1) t.push_back(b * 60 / bpm); return t;
}

struct RunOut { std::vector<float> l, r, gL, gH; };
// Runs mono-to-stereo input through the engine in blocks, with host transport playing from ppq 0.
static RunOut run(MannaEngine& e, double fs, const std::vector<float>& in, const std::vector<float>* sc,
                  int block, double bpm = 120.0, const std::vector<int>* midiAbs = nullptr,
                  void (*perBlock)(MannaEngine&, size_t, std::mt19937&) = nullptr, unsigned seed = 1, bool playing = true) {
    RunOut o; o.l = in; o.r = in; o.gL.assign(in.size(), 0); o.gH.assign(in.size(), 0);
    std::mt19937 rng(seed);
    std::vector<int> offs; offs.reserve(4096);
    for (size_t pos = 0; pos < in.size(); pos += block) {
        int n = (int)std::min<size_t>(block, in.size() - pos);
        if (perBlock) perBlock(e, pos, rng);
        float* io[2] = {o.l.data() + pos, o.r.data() + pos};
        const float* scp[2] = {nullptr, nullptr};
        if (sc) { scp[0] = sc->data() + pos; scp[1] = sc->data() + pos; }
        offs.clear();
        if (midiAbs) for (int m : *midiAbs) if (m >= (int)pos && m < (int)pos + n) offs.push_back(m - (int)pos);
        TransportInfo tr; tr.hasTempo = true; tr.playing = playing; tr.bpm = bpm; tr.ppqAtBlockStart = pos * bpm / 60.0 / fs;
        e.process(io, 2, sc ? scp : nullptr, sc ? 2 : 0, n, tr, offs.data(), (int)offs.size(), o.gL.data() + pos, o.gH.data() + pos);
    }
    return o;
}
static CurveSpec sharpCurve() { // instant duck at phase 0, recover by 0.5
    CurveSpec c; c.points[0] = {0, 0}; c.points[1] = {0.5f, 1}; c.points[2] = {1, 1}; c.count = 3; return c;
}
static CurveSpec flatZero() { CurveSpec c; c.points[0] = {0, 0}; c.points[1] = {1, 0}; c.count = 2; return c; }
static double rms(const std::vector<float>& v, size_t from) { double s = 0; for (size_t i = from; i < v.size(); ++i) s += double(v[i]) * v[i]; return std::sqrt(s / (v.size() - from)); }
static double db(double x) { return 20 * std::log10(std::max(x, 1e-30)); }
static float maxStep(const std::vector<float>& v) { float m = 0; for (size_t i = 1; i < v.size(); ++i) m = std::max(m, std::fabs(v[i] - v[i - 1])); return m; }
static bool allFinite(const std::vector<float>& v) { for (float x : v) if (!std::isfinite(x)) return false; return true; }
static float slewBound(double fs) { return (float)(1.0 - std::exp(-1.0 / (0.002 * fs))) + 1e-5f; }

// =====================================================================
static void testLut() {
    LutTable t;
    CurveSpec c; c.points[0] = {0, 0}; c.points[1] = {0.1f, 1}; c.points[2] = {0.2f, 0.2f}; c.points[3] = {1, 1}; c.count = 4;
    rasterizeCurve(c, t);
    float lo = 1, hi = 0; for (float v : t) { lo = std::min(lo, v); hi = std::max(hi, v); }
    check(lo >= 0 && hi <= 1, "LUT: zig-zag curve stays inside [0,1] (no spline overshoot)", fmt("min %.4f max %.4f", lo, hi));
    check(std::fabs(t[0]) < 1e-6 && std::fabs(t[kLutSize - 1] - 1) < 1e-6, "LUT: endpoints exact");
    CurveSpec m; m.points[0] = {0, 0}; m.points[1] = {0.3f, 0.5f}; m.points[2] = {0.6f, 0.9f}; m.points[3] = {1, 1}; m.count = 4;
    rasterizeCurve(m, t);
    bool mono = true; for (int i = 1; i < kLutSize; ++i) if (t[i] < t[i - 1] - 1e-7f) mono = false;
    check(mono, "LUT: monotone control points give a monotone curve");
    check(std::fabs(readLut(t, 0.3f) - 0.5f) < 2e-3f, "LUT: passes through control points", fmt("lut(0.3)=%.4f", readLut(t, 0.3f)));
    CurveSpec s; s.points[0] = {0, 1}; s.points[1] = {0.5f, 1}; s.points[2] = {0.5f, 0}; s.points[3] = {1, 0}; s.count = 4;
    rasterizeCurve(s, t);
    check(readLut(t, 0.49f) > 0.99f && readLut(t, 0.51f) < 0.01f, "LUT: vertical step supported (duplicate x)");
    check(readLut(t, -1.f) == t[0] && readLut(t, 5.f) == t[kLutSize - 1] && readLut(t, NAN) == t[0], "LUT: out-of-range/NaN phase clamps");
    CurveSpec lin; lin.points[0] = {0, 0}; lin.points[1] = {1, 1}; lin.count = 2; lin.tension = 1;
    rasterizeCurve(lin, t);
    check(std::fabs(readLut(t, 0.25f) - 0.25f) < 1e-3f, "LUT: tension 1 = linear");
    LutTripleBuffer tb; tb.backBuffer().fill(0.25f); tb.publish();
    check(tb.acquire()[100] == 0.25f, "LUT triple buffer: reader sees published table");
}

static void testCrossover() {
    const double fs = 48000;
    MannaEngine e; e.prepare(fs, 512, 2);
    e.params().autoGain = false; // measuring the crossover itself
    e.params().mode = (int)Mode::Sync; e.params().depth = 1.f; e.params().lowDepth = 1.f; e.params().highDepth = 0.f; e.params().crossoverHz = 150.f;
    { CurveSpec one; one.points[0] = {0, 1}; one.points[1] = {1, 1}; one.count = 2; e.setCurve(one); } // no duck, split active
    double worst = 0;
    for (double hz : {30.0, 100.0, 150.0, 220.0, 1000.0, 8000.0}) {
        auto x = sine(fs, hz, 1.0, 0.5f); e.reset();
        auto o = run(e, fs, x, nullptr, 256);
        worst = std::max(worst, std::fabs(db(rms(o.l, 24000) / rms(x, 24000))));
    }
    check(worst < 0.05, "Crossover: LR4 low+high sums flat (split active, no duck, 30 Hz..8 kHz)", fmt("worst %.4f dB", worst));

    e.setCurve(flatZero());
    auto x40 = sine(fs, 40, 1.0, 0.5f); e.reset(); auto o40 = run(e, fs, x40, nullptr, 256);
    auto x3k = sine(fs, 3000, 1.0, 0.5f); e.reset(); auto o3k = run(e, fs, x3k, nullptr, 256);
    double a40 = db(rms(o40.l, 24000) / rms(x40, 24000)), a3k = db(rms(o3k.l, 24000) / rms(x3k, 24000));
    check(a40 < -30, "Crossover: low band ducks independently (40 Hz, low depth 1)", fmt("%.1f dB", a40));
    check(std::fabs(a3k) < 0.1, "Crossover: high band stays open (3 kHz, high depth 0)", fmt("%.3f dB", a3k));
    e.params().depth = 0.f; e.params().soloLow = true; e.reset(); auto os = run(e, fs, x3k, nullptr, 256);
    double s3k = db(rms(os.l, 24000) / rms(x3k, 24000));
    e.reset(); auto os40 = run(e, fs, x40, nullptr, 256);
    double s40 = db(rms(os40.l, 24000) / rms(x40, 24000));
    check(s3k < -40 && std::fabs(s40) < 0.3, "Crossover: Solo Low passes lows, removes highs", fmt("3k %.1f dB, 40 Hz %.2f dB", s3k, s40));
    e.params().soloLow = false;
}

static void testSyncTimingAndPreDuck() {
    const double fs = 48000, bpm = 120; // beat = 24000 samples
    MannaEngine e; e.prepare(fs, 512, 2); e.setCurve(sharpCurve());
    e.params().mode = (int)Mode::Sync; e.params().depth = 1; e.params().lowDepth = 1; e.params().highDepth = 1;
    e.params().autoPreDuck = false; e.reset();
    auto x = sine(fs, 50, 4.0, 0.5f);
    auto o = run(e, fs, x, nullptr, 512, bpm);
    float gAtBeatNo = o.gL[24000 * 2];
    e.params().autoPreDuck = true; e.reset();
    auto o2 = run(e, fs, x, nullptr, 512, bpm);
    float gAtBeatPre = o2.gL[24000 * 2];
    check(std::fabs(e.preDuckMsInUse() - 3.0f) < 1e-4f, "Pre-duck: auto offset is 3 ms at full low-band depth", fmt("%.3f ms", e.preDuckMsInUse()));
    check(gAtBeatNo > 0.5f && gAtBeatPre < 0.25f, "Pre-duck: gain already down when the beat lands",
          fmt("gain at beat: no pre-duck %.3f, with pre-duck %.3f", gAtBeatNo, gAtBeatPre));
    // Divisions: count dips (gain < 0.05) onsets over 4 s for each division.
    struct { Division d; int expect; const char* n; } cases[] = {{Division::Quarter, 8, "1/4"}, {Division::Eighth, 16, "1/8"}, {Division::Sixteenth, 32, "1/16"}, {Division::DottedEighth, 11, "1/8D"}};
    for (auto& c : cases) {
        e.params().division = (int)c.d; e.params().autoPreDuck = false; e.reset();
        auto oo = run(e, fs, x, nullptr, 512, bpm);
        int dips = 0; bool in = false;
        for (float g : oo.gL) { if (!in && g < 0.3f) { ++dips; in = true; } else if (g > 0.7f) in = false; }
        check(dips == c.expect, (std::string("Sync division ") + c.n + ": correct number of ducks in 4 s @120 BPM").c_str(), fmt("%.0f ducks (expected %.0f)", dips, c.expect));
    }
    e.params().division = (int)Division::Quarter;
}

static void testClicks() {
    for (double fs : {44100.0, 48000.0, 96000.0}) {
        const float bound = slewBound(fs);
        MannaEngine e; e.prepare(fs, 512, 2); e.setCurve(sharpCurve());
        e.params().mode = (int)Mode::Sync; e.params().division = (int)Division::Sixteenth;
        e.params().autoPreDuck = false; e.reset();
        auto x = sine(fs, 40, 3.0, 0.8f);
        auto o = run(e, fs, x, nullptr, 256, 174);
        float st = std::max(maxStep(o.gL), maxStep(o.gH));
        check(st <= bound, ("Clicks: instant-duck curve, 1/16 @174 BPM, gain slew <= 2 ms bound @" + std::to_string((int)fs)).c_str(), fmt("max step %.5f, bound %.5f", st, bound));
        float dx = maxStep(x), dy = maxStep(o.l);
        check(dy <= dx + 0.8f * bound * 1.05f, "Clicks: output sample delta stays within sine slope + smoothed-gain slope", fmt("max |dy| %.5f vs |dx| %.5f", dy, dx));
    }
    // Random mode/preset/solo/depth changes every block: gain must still obey the slew bound.
    const double fs = 48000; const float bound = slewBound(fs);
    MannaEngine e; e.prepare(fs, 512, 2);
    auto x = sine(fs, 60, 8.0, 0.5f);
    auto k = kicks(fs, 8.0, beatTimes(128, 8.0));
    auto chaos = [](MannaEngine& en, size_t, std::mt19937& r) {
        if (r() % 6 == 0) en.params().mode = (int)(r() % 5);
        if (r() % 10 == 0) applyPreset(en, (int)(r() % kNumPresets));
        if (r() % 8 == 0) en.params().soloLow = (r() & 1) != 0;
        if (r() % 8 == 0) en.params().depth = (r() % 100) / 99.f;
        if (r() % 8 == 0) en.params().division = (int)(r() % 4);
    };
    auto o = run(e, fs, x, &k, 128, 128, nullptr, chaos, 7);
    float st = std::max(maxStep(o.gL), maxStep(o.gH));
    check(st <= bound, "Clicks: random mode/preset/solo/depth switching every block stays click-free", fmt("max step %.5f, bound %.5f", st, bound));
}

static void testSidechainAndAuto() {
    const double fs = 48000, bpm = 120;
    MannaEngine e; e.prepare(fs, 512, 2); e.setCurve(sharpCurve());
    e.params().mode = (int)Mode::Sidechain; e.params().autoPreDuck = false; e.params().lengthMs = 200;
    // Kicks off-grid (0.37 beat late) so sync and trigger behaviour are distinguishable.
    auto times = beatTimes(bpm, 6.0, 0.37);
    auto k = kicks(fs, 6.0, times);
    auto x = sine(fs, 50, 6.0, 0.5f);
    e.reset(); auto o = run(e, fs, x, &k, 256, bpm);
    int good = 0;
    for (double t : times) { size_t i = (size_t)(t * fs + 0.004 * fs); if (i < o.gL.size() && o.gL[i] < 0.3f) ++good; }
    check(good == (int)times.size(), "Sidechain: every kick ducks within 4 ms", fmt("%.0f / %.0f kicks", good, times.size()));
    // Detector latency
    double worstLat = 0;
    for (double t : times) { size_t s0 = (size_t)(t * fs); size_t i = s0; while (i < o.gL.size() && o.gL[i] > 0.5f) ++i; worstLat = std::max(worstLat, (i - s0) * 1000.0 / fs); }
    check(worstLat < 3.0, "Sidechain: worst onset-to-half-duck latency", fmt("%.2f ms", worstLat));

    // MIDI
    e.params().mode = (int)Mode::Midi; e.reset();
    std::vector<int> midi; for (double t : times) midi.push_back((int)(t * fs));
    auto om = run(e, fs, x, nullptr, 256, bpm, &midi);
    int mg = 0; for (int m : midi) if (om.gL[m + 200] < 0.3f) ++mg;
    check(mg == (int)midi.size(), "MIDI: every note-on ducks (sample accurate)", fmt("%.0f / %.0f", mg, midi.size()));

    // AUTO: 0-4 s no sidechain (follows grid), 4-10 s kicks off-grid (follows kicks), 10-16 s silence on SC (back to grid).
    e.params().mode = (int)Mode::Auto; e.reset();
    std::vector<double> mid; for (double t : beatTimes(bpm, 10.0, 0.37)) if (t > 4.0) mid.push_back(t);
    auto ka = kicks(fs, 16.0, mid);
    auto xa = sine(fs, 50, 16.0, 0.5f);
    auto oa = run(e, fs, xa, &ka, 256, bpm);
    auto at = [&](double t) { return oa.gL[(size_t)(t * fs)]; };
    bool phase1 = at(2.0 + 0.004) < 0.3f && at(2.0 + 0.37 * 0.5 + 0.004) > 0.5f;    // ducks on the grid
    bool phase2 = at(7.0 + 0.37 * 0.5 + 0.004) < 0.3f && at(7.0 + 0.004) > 0.5f;    // ducks on the kick, not the grid
    bool phase3 = at(14.0 + 0.004) < 0.3f;                                             // back on the grid
    check(phase1 && phase2 && phase3, "AUTO: grid -> follows sidechain kicks -> back to grid after kicks stop",
          fmt("grid %.0f, kicks %.0f, return %.0f", phase1, phase2, phase3));
    float st = std::max(maxStep(oa.gL), maxStep(oa.gH));
    check(st <= slewBound(fs), "AUTO: source switches are click-free", fmt("max step %.5f", st));
}

static void testAutoFit() {
    for (double tau : {0.03, 0.06, 0.1}) {
        const double fs = 48000;
        MannaEngine e; e.prepare(fs, 512, 2); e.params().mode = (int)Mode::Sidechain;
        auto times = beatTimes(120, 4.0);
        auto k = kicks(fs, 4.0, times, tau, 55.0);
        auto x = sine(fs, 50, 4.0, 0.3f);
        e.requestAutoFit(4);
        run(e, fs, x, &k, 512);
        AutoFitResult r; bool got = e.pollAutoFit(r);
        double expect = tau * std::log(std::pow(10.0, 1.5)) * 1000.0; // -30 dB time of the envelope
        check(got && std::fabs(r.decayMs - expect) / expect < 0.1, "Auto-Fit Kick: measured -30 dB decay within 10%",
              fmt("measured %.1f ms, true %.1f ms, f0 %.1f Hz", r.decayMs, expect, r.fundamentalHz));
        if (tau == 0.06) check(got && std::fabs(r.fundamentalHz - 55) < 11 && r.suggestedCrossoverHz >= 80 && r.suggestedCrossoverHz <= 250,
              "Auto-Fit Kick: fundamental estimate within 20% and crossover suggestion in range", fmt("f0 %.1f Hz -> crossover %.0f Hz", r.fundamentalHz, r.suggestedCrossoverHz));
    }
}

static void testGate() {
    const double fs = 48000, bpm = 120; // 1/8 = 12000 samples
    MannaEngine e; e.prepare(fs, 512, 2); applyPreset(e, 8); // 1/8th Off-Beat Trance Gate
    e.reset();
    auto x = sine(fs, 300, 4.0, 0.5f);
    auto o = run(e, fs, x, nullptr, 512, bpm);
    bool ok = true;
    for (int s = 0; s < 15; ++s) { float g = o.gL[s * 12000 + 6000]; bool open = s & 1; if (open ? g < 0.95f : g > 0.05f) ok = false; }
    check(ok, "Gate: 1/8 off-beat pattern closed on beats, open on off-beats");
    check(std::max(maxStep(o.gL), maxStep(o.gH)) <= slewBound(fs), "Gate: edges are click-free");
}

static std::vector<float> blockRun(int block, double fs, Mode m) {
    MannaEngine e; e.prepare(fs, 4096, 2); applyPreset(e, 1); e.params().mode = (int)m; e.reset();
    auto x = sine(fs, 70, 6.0, 0.5f);
    auto k = kicks(fs, 6.0, beatTimes(126, 6.0, 0.25));
    for (size_t i = 0; i < x.size(); ++i) x[i] += 0.2f * (float)std::cos(2 * kPi * 2500 * i / fs); // cos: no exactly-silent first sample
    return run(e, fs, x, &k, block, 126).l;
}

static void testBlockSizeInvariance() {
    for (Mode m : {Mode::Sync, Mode::Auto, Mode::Gate}) {
        auto ref = blockRun(4096, 48000, m);
        double worst = 0;
        for (int b : {1, 7, 64, 333, 512, 1024}) {
            auto o = blockRun(b, 48000, m);
            for (size_t i = 0; i < o.size(); ++i) worst = std::max(worst, (double)std::fabs(o[i] - ref[i]));
        }
        check(worst < 1e-5, ("Block-size invariance (1..4096 samples), mode " + std::to_string((int)m)).c_str(), fmt("max diff %.2e", worst));
    }
}

static void testSampleRateInvariance() {
    for (Mode m : {Mode::Sync, Mode::Sidechain, Mode::Gate}) {
        std::vector<std::vector<float>> curves; std::vector<double> rates = {44100, 48000, 88200, 96000, 192000};
        for (double fs : rates) {
            MannaEngine e; e.prepare(fs, 512, 2); applyPreset(e, 1);
            if (m == Mode::Gate) applyPreset(e, 9);
            e.params().mode = (int)m; e.reset();
            auto x = sine(fs, 50, 4.0, 0.5f);
            auto k = kicks(fs, 4.0, beatTimes(128, 4.0, 0.1));
            auto o = run(e, fs, x, &k, 512, 128);
            std::vector<float> perMs; for (int t = 0; t < 4000; ++t) perMs.push_back(o.gL[(size_t)(t * fs / 1000.0)]);
            curves.push_back(perMs);
        }
        double worst = 0; // compare against 48k reference, mean abs over the curve + max
        double meanWorst = 0;
        for (size_t r = 0; r < curves.size(); ++r) {
            double s = 0; for (int t = 0; t < 4000; ++t) { double d = std::fabs(curves[r][t] - curves[1][t]); worst = std::max(worst, d); s += d; }
            meanWorst = std::max(meanWorst, s / 4000);
        }
        check(meanWorst < 0.005 && worst < 0.1, ("Sample-rate invariance 44.1k..192k (gain vs time), mode " + std::to_string((int)m)).c_str(),
              fmt("mean diff %.4f, max diff %.4f", meanWorst, worst));
    }
}

static void testFuzzNaNInf() {
    std::mt19937 r(1234);
    bool finite = true, bounded = true; double worstRatio = 0;
    for (int trial = 0; trial < 40; ++trial) {
        double fs = std::vector<double>{22050, 44100, 48000, 96000, 192000}[r() % 5];
        MannaEngine e; e.prepare(fs, 4096, 2); applyPreset(e, r() % kNumPresets);
        e.params().crossoverHz = std::vector<float>{0.f, 5.f, 20.f, 150.f, 20000.f, 1e9f, -50.f}[r() % 7];
        e.params().lengthMs = (r() % 3) ? 0.f : (float)(r() % 5000);
        e.params().userOffsetMs = (float)((int)(r() % 100) - 50);
        e.params().scThresholdDb = (float)(-(int)(r() % 120));
        std::uniform_real_distribution<float> u(-1, 1);
        size_t len = (size_t)(fs * 1.0); std::vector<float> x(len), k(len);
        float amp = std::vector<float>{1e-7f, 0.5f, 1.f, 4.f, 1000.f}[r() % 5];
        for (size_t i = 0; i < len; ++i) { x[i] = amp * u(r); k[i] = 4.f * u(r) * ((i / 2000) % 7 == 0); }
        double bpm = std::vector<double>{0, 20, 60, 174, 999, 5000, -10}[r() % 7];
        MannaEngine& en = e; size_t pos = 0; std::vector<float> l = x, rr = x;
        while (pos < len) {
            int n = 1 + (int)(r() % 2048); n = (int)std::min<size_t>(n, len - pos);
            if (r() % 4 == 0) en.params().mode = (int)(r() % 5);
            float* io[2] = {l.data() + pos, rr.data() + pos}; const float* sc[2] = {k.data() + pos, k.data() + pos};
            TransportInfo tr; tr.hasTempo = r() & 1; tr.playing = r() & 1; tr.bpm = bpm; tr.ppqAtBlockStart = (r() % 5 == 0) ? NAN : pos / fs * 2;
            int trig[3] = {0, n / 2, n - 1};
            en.process(io, 2, (r() & 1) ? sc : nullptr, 2, n, tr, trig, (r() & 1) ? 3 : 0);
            pos += n;
        }
        for (size_t i = 0; i < len; ++i) {
            if (!std::isfinite(l[i]) || !std::isfinite(rr[i])) finite = false;
            double ratio = std::fabs(l[i]) / amp; worstRatio = std::max(worstRatio, ratio);
            if (ratio > 3.0) bounded = false;
        }
    }
    check(finite, "Fuzz: 40 random configs (rates, extreme params/tempo/NaN ppq, random blocks) -> no NaN/Inf");
    check(bounded, "Fuzz: output bounded (< 3x input peak even with white noise at extreme crossover settings)", fmt("worst |y|/peak %.3f", worstRatio));

    // Realistic headroom: 0-depth crossover (150 Hz) peak change on musical material.
    {
        const double fs = 48000; MannaEngine e; e.prepare(fs, 512, 2);
        e.params().mode = (int)Mode::Sync; e.params().depth = 0.f; e.reset();
        std::vector<float> m((size_t)fs * 4);
        for (size_t i = 0; i < m.size(); ++i) {
            double t = i / fs;
            m[i] = (float)(0.35 * std::sin(2 * kPi * 55 * t) + 0.25 * (std::sin(2 * kPi * 220 * t) > 0 ? 1 : -1) + 0.1 * std::sin(2 * kPi * 3300 * t));
        }
        auto k = kicks(fs, 4.0, beatTimes(128, 4.0)); for (size_t i = 0; i < m.size(); ++i) m[i] += 0.5f * k[i];
        auto o = run(e, fs, m, nullptr, 512);
        float ip = 0, op = 0; for (size_t i = 0; i < m.size(); ++i) { ip = std::max(ip, std::fabs(m[i])); op = std::max(op, std::fabs(o.l[i])); }
        bool exact = true; for (size_t i = 0; i < m.size(); ++i) if (o.l[i] != m[i]) exact = false;
        check(exact, "Headroom: 0 depth (or equal band depths at rest) is bit-transparent", fmt("peak change %+.3f dB", db(op / ip)));
        e.params().depth = 1.f; e.params().lowDepth = 1.f; e.params().highDepth = 0.5f;
        CurveSpec one; one.points[0] = {0, 1}; one.points[1] = {1, 1}; one.count = 2; e.setCurve(one); e.reset();
        auto o2 = run(e, fs, m, nullptr, 512);
        float op2 = 0; for (size_t i = 0; i < m.size(); ++i) op2 = std::max(op2, std::fabs(o2.l[i]));
        std::printf("[INFO] Split path (different low/high depths), no duck: LR4 phase rotation peak change %+.2f dB on kick+bass+square mix\n", db(op2 / ip));
    }
    // NaN injection recovery
    MannaEngine e; e.prepare(48000, 512, 2);
    auto x = sine(48000, 100, 1.0, 0.5f); x[1000] = NAN; x[1001] = INFINITY;
    auto o = run(e, 48000, x, &x, 512);
    bool rec = true; for (size_t i = 2048; i < o.l.size(); ++i) if (!std::isfinite(o.l[i])) rec = false;
    check(rec, "NaN/Inf from host: engine state recovers by the next block");
}

static void testDenormals() {
    MannaEngine e; e.prepare(48000, 512, 2); e.setCpuDenormalGuard(false); // prove code-level flushing, CPU FTZ off
    e.params().mode = (int)Mode::Sync;
    std::vector<float> x(48000 * 20, 0.f); x[10] = 1.0f; // impulse then 20 s of zeros on the main input
    std::vector<float> sc(x.size()); for (size_t i = 0; i < sc.size(); ++i) sc[i] = 1e-3f * (float)std::sin(i * 0.01); // keeps full path active
    auto o = run(e, 48000, x, &sc, 512);
    int sub = 0; for (float v : o.l) if (std::fpclassify(v) == FP_SUBNORMAL) ++sub;
    check(sub == 0 && !e.hasSubnormalState(), "Denormals: impulse + 20 s decay with CPU FTZ disabled -> no subnormal output or state", fmt("%.0f subnormal samples", sub));
}

static void testSilenceAndVisuals() {
    MannaEngine e; e.prepare(48000, 512, 2);
    std::vector<float> z(48000, 0.f);
    auto o = run(e, 48000, z, &z, 512);
    bool zero = true; for (float v : o.l) if (v != 0.f) zero = false;
    check(zero, "Silence: silent input + silent sidechain stays exactly silent (fast path)");
    VisualFrame f; int frames = 0; while (e.popVisual(f)) ++frames;
    // first 4 blocks (2048 samples < 50 ms) take the full path: 32 frames; then 90 fast-path blocks: 1 frame each
    check(frames == 122, "Visual FIFO: frames delivered lock-free (full path, then fast path after 50 ms silence)", fmt("%.0f frames (expect 122)", frames));
    auto x = sine(48000, 100, 1.0, 0.5f); run(e, 48000, x, nullptr, 512);
    frames = 0; while (e.popVisual(f)) ++frames;
    check(frames == 750, "Visual FIFO: one frame per 64 samples when active", fmt("%.0f frames (expect 750)", frames));
}

static void testPresetsAndHeadroom() {
    const double fs = 48000;
    for (int p = 0; p < kNumPresets; ++p) {
        MannaEngine e; e.prepare(fs, 512, 2); applyPreset(e, p); e.reset();
        auto x = sine(fs, 55, 4.0, 0.5f); auto h = sine(fs, 1800, 4.0, 0.3f);
        for (size_t i = 0; i < x.size(); ++i) x[i] += h[i];
        auto k = kicks(fs, 4.0, beatTimes(128, 4.0));
        auto o = run(e, fs, x, &k, 512, 128);
        float inPk = 0, outPk = 0, gmin = 1, gmax = 0;
        for (size_t i = 0; i < x.size(); ++i) { inPk = std::max(inPk, std::fabs(x[i])); outPk = std::max(outPk, std::fabs(o.l[i])); gmin = std::min({gmin, o.gL[i], o.gH[i]}); gmax = std::max({gmax, o.gL[i], o.gH[i]}); }
        bool ok = allFinite(o.l) && gmin >= 0 && gmax <= 1.0f && outPk <= inPk * 1.06f && gmin < 0.9f; // auto gain on: <= +0.5 dB over dry peak
        check(ok, (std::string("Preset ") + std::to_string(p + 1) + " '" + factoryPreset(p).name + "': finite, gains in [0,1], ducks, headroom kept").c_str(),
              fmt("min gain %.2f, out/in peak %.3f", gmin, outPk / inPk));
    }
}

static void testAutoGain() {
    const double fs = 48000; const double sec = 14.0;
    std::vector<float> m((size_t)(fs * sec));
    for (size_t i = 0; i < m.size(); ++i) {
        double t = i / fs;
        m[i] = (float)(0.3 * std::sin(2 * kPi * 55 * t) + 0.2 * (std::sin(2 * kPi * 220 * t) > 0 ? 1 : -1) + 0.1 * std::sin(2 * kPi * 3300 * t));
    }
    auto k = kicks(fs, sec, beatTimes(128, sec));
    for (int p : {1, 2, 5, 11}) {
        for (bool ag : {false, true}) {
            MannaEngine e; e.prepare(fs, 512, 2); applyPreset(e, p); e.params().autoGain = ag; e.reset();
            auto o = run(e, fs, m, &k, 512, 128);
            size_t from = (size_t)(8 * fs);
            float ip = 0, op = 0; for (size_t i = from; i < m.size(); ++i) { ip = std::max(ip, std::fabs(m[i])); op = std::max(op, std::fabs(o.l[i])); }
            double rmsDiff = db(rms(o.l, from) / rms(m, from));
            if (!ag) { std::printf("[INFO] Auto gain OFF, preset %d '%s': peak %+.2f dB, RMS %+.2f dB vs dry\n", p + 1, factoryPreset(p).name, db(op / ip), rmsDiff); continue; }
            check(db(op / ip) <= 0.25 && e.autoGainDb() >= -3.01f && e.autoGainDb() <= 6.01f,
                  (std::string("Auto gain ON, preset ") + std::to_string(p + 1) + ": square-wave torture mix, settled peak within +0.25 dB of dry, gain -3..+6 dB").c_str(),
                  fmt("peak %+.2f dB, RMS %+.2f dB vs dry, auto gain %+.2f dB", db(op / ip), rmsDiff, e.autoGainDb()));
        }
    }
}

static void testNoAllocations() {
    MannaEngine e; e.prepare(48000, 512, 2);
    auto x = sine(48000, 60, 6.0, 0.5f); auto k = kicks(48000, 6.0, beatTimes(128, 6.0));
    std::vector<float> z(x.size(), 0.f);
    std::vector<int> midi = {1000, 30000, 90000};
    auto chaos = [](MannaEngine& en, size_t, std::mt19937& r) { if (r() % 5 == 0) en.params().mode = (int)(r() % 5); };
    RunOut pre; pre.l.reserve(1); // warm vectors outside tracking
    e.requestAutoFit(2);
    // Track only the engine calls: run() allocates its own vectors, so drive the engine directly.
    std::vector<float> l = x, r = x, g(x.size()); int offs[1] = {10};
    gAllocs = 0; gTrack = true;
    for (size_t pos = 0; pos + 256 <= x.size(); pos += 256) {
        if (pos % 7680 == 0) e.params().mode = (int)((pos / 7680) % 5);
        float* io[2] = {l.data() + pos, r.data() + pos}; const float* sc[2] = {k.data() + pos, k.data() + pos};
        const float* scz[2] = {z.data() + pos, z.data() + pos};
        TransportInfo tr; tr.hasTempo = true; tr.playing = true; tr.bpm = 128; tr.ppqAtBlockStart = pos / 48000.0 * 128 / 60;
        e.process(io, 2, (pos / 48000) % 2 ? sc : scz, 2, 256, tr, offs, (pos % 2048) == 0 ? 1 : 0, g.data() + pos);
        VisualFrame f; while (e.popVisual(f)) {}
        AutoFitResult a; e.pollAutoFit(a);
    }
    gTrack = false;
    (void)midi; (void)chaos;
    check(gAllocs.load() == 0, "Real-time safety: zero heap allocations across all modes, triggers, auto-fit, FIFO", fmt("%.0f allocations", gAllocs.load()));
}

static void testConcurrency() {
    // Message thread hammers curves/presets/params while the audio thread runs.
    MannaEngine e; e.prepare(48000, 256, 2);
    std::atomic<bool> stop{false};
    std::thread ui([&] {
        int i = 0;
        while (!stop.load()) {
            applyPreset(e, i % kNumPresets);
            e.params().depth = (i % 10) / 9.f;
            VisualFrame f; while (e.popVisual(f)) {}
            AutoFitResult a; e.pollAutoFit(a);
            if (i % 50 == 0) e.requestAutoFit(2);
            ++i;
        }
    });
    auto x = sine(48000, 60, 10.0, 0.5f); auto k = kicks(48000, 10.0, beatTimes(128, 10.0));
    auto o = run(e, 48000, x, &k, 256, 128);
    stop = true; ui.join();
    float gmax = 0, gmin = 1; for (float g : o.gL) { gmax = std::max(gmax, g); gmin = std::min(gmin, g); }
    check(allFinite(o.l) && gmax <= 1.f && gmin >= 0.f, "Concurrency: UI thread swapping presets/curves during playback -> valid output");
}

static void testSpectral() {
    const double fs = 48000, bpm = 120;
    // 1. The 4-band split sums to a flat-magnitude allpass
    {
        double worst = 0;
        for (double hz : {30.0, 80.0, 140.0, 200.0, 600.0, 2500.0, 8000.0}) {
            SpectralSplit sp; sp.prepare(fs);
            auto x = sine(fs, hz, 1.0, 0.5f); std::vector<float> y(x.size());
            for (size_t i = 0; i < x.size(); ++i) { float b[kSpecBands]; sp.process(x[i], b); y[i] = b[0] + b[1] + b[2] + b[3]; }
            worst = std::max(worst, std::fabs(db(rms(y, 24000) / rms(x, 24000))));
        }
        check(worst < 0.02, "Spectral: 4 bands sum flat (30 Hz..8 kHz)", fmt("worst %.4f dB", worst));
    }
    auto times = beatTimes(bpm, 8.0, 0.0);
    auto k = kicks(fs, 8.0, times);
    auto setup = [&](MannaEngine& e, bool spectral, Mode m) {
        e.prepare(fs, 512, 2); e.setCurve(sharpCurve());
        auto& p = e.params(); p.mode = (int)m; p.autoPreDuck = false; p.lengthMs = 200; p.autoGain = false;
        p.depth = 1.0f; p.lowDepth = 1.0f; p.highDepth = 1.0f; p.spectral = spectral; e.reset();
    };
    auto duckDb = [&](const RunOut& o, const std::vector<float>& x) { // mean reduction 5..25 ms after kicks 5+
        double sum = 0; int n = 0;
        for (size_t j = 4; j < times.size(); ++j) {
            size_t a = (size_t)((times[j] + 0.005) * fs), b = (size_t)((times[j] + 0.025) * fs);
            double so = 0, si = 0; for (size_t i = a; i < b; ++i) { so += double(o.l[i]) * o.l[i]; si += double(x[i]) * x[i]; }
            sum += db(std::sqrt(so / (si + 1e-30))); ++n;
        }
        return sum / std::max(1, n);
    };
    auto sub = sine(fs, 50, 8.0, 0.5f), mid = sine(fs, 1000, 8.0, 0.5f);
    MannaEngine e;
    setup(e, true, Mode::Sidechain); auto oSub = run(e, fs, sub, &k, 256, bpm); const double rSub = duckDb(oSub, sub);
    setup(e, true, Mode::Sidechain); auto oMid = run(e, fs, mid, &k, 256, bpm); const double rMid = duckDb(oMid, mid);
    check(rSub < -11.0 && rMid > -3.0, "Spectral: kick band ducks >= 11 dB, mids <= 3 dB",
          fmt("50 Hz %.1f dB, 1 kHz %.1f dB", rSub, rMid));
    setup(e, false, Mode::Sidechain); auto oMidOff = run(e, fs, mid, &k, 256, bpm); const double rMidOff = duckDb(oMidOff, mid);
    check(rMidOff < -15.0, "Spectral off: full-band duck (control)", fmt("1 kHz %.1f dB", rMidOff));
    check(e.spectralHits() == 0, "Spectral off: learner idle (no CPU)", fmt("%.0f hits", e.spectralHits()));
    {
        MannaEngine f; setup(f, true, Mode::Sidechain);
        auto both = sub; for (size_t i = 0; i < both.size(); ++i) both[i] = 0.5f * (sub[i] + mid[i]);
        run(f, fs, both, &k, 256, bpm);
        check(f.spectralHits() >= 10 && f.spectralWeight(0) > 0.9f && f.spectralWeight(2) < 0.3f, "Spectral: learns the kick's bands from the sidechain",
              fmt("hits %.0f, w(sub) %.2f, w(mids) %.2f", f.spectralHits(), f.spectralWeight(0), f.spectralWeight(2)));
    }
    // 2. No sidechain: kick-shaped default (sub ducks, bass body ducks less)
    auto body = sine(fs, 140, 8.0, 0.5f);
    setup(e, true, Mode::Sync); auto sSub = run(e, fs, sub, nullptr, 256, bpm); const double dSub = duckDb(sSub, sub);
    setup(e, true, Mode::Sync); auto sBody = run(e, fs, body, nullptr, 256, bpm); const double dBody = duckDb(sBody, body);
    check(dSub < dBody - 6.0, "Spectral (no sidechain): bass body keeps more than the sub", fmt("sub %.1f dB, body %.1f dB", dSub, dBody));
    // 3. Block-size invariance + finite
    {
        auto x = sine(fs, 70, 4.0, 0.5f); auto kk = kicks(fs, 4.0, beatTimes(bpm, 4.0, 0.37));
        setup(e, true, Mode::Auto); auto ref = run(e, fs, x, &kk, 4096, bpm);
        double worst = 0;
        for (int b : {1, 64, 333}) { setup(e, true, Mode::Auto); auto o = run(e, fs, x, &kk, b, bpm); for (size_t i = 0; i < o.l.size(); ++i) worst = std::max(worst, (double)std::fabs(o.l[i] - ref.l[i])); }
        check(worst < 1e-5 && allFinite(ref.l), "Spectral: block-size invariant and finite", fmt("max diff %.2e", worst));
    }
    // 4. Toggling spectral on/off while playing is click-free
    {
        setup(e, false, Mode::Sync);
        auto x = sine(fs, 50, 4.0, 0.5f);
        auto o = run(e, fs, x, nullptr, 256, bpm, nullptr, [](MannaEngine& en, size_t pos, std::mt19937&) { en.params().spectral = ((pos / 12000) % 2) == 1; });
        check(maxStep(o.l) < 0.01f && allFinite(o.l), "Spectral: on/off switching is click-free", fmt("max step %.4f", maxStep(o.l)));
    }
    // 5. Zero depth stays bit-transparent with spectral on; no allocations
    {
        setup(e, true, Mode::Sidechain); e.params().depth = 0.0f; e.reset();
        auto x = sine(fs, 90, 1.0, 0.5f); auto o = run(e, fs, x, &k, 512, bpm);
        bool same = true; for (size_t i = 0; i < x.size(); ++i) if (o.l[i] != x[i]) { same = false; break; }
        check(same, "Spectral: 0 depth is bit-transparent");
        setup(e, true, Mode::Sidechain);
        std::vector<float> l(x), r(x); TransportInfo tr; tr.hasTempo = true; tr.playing = true; tr.bpm = bpm;
        gAllocs = 0; gTrack = true;
        for (size_t pos = 0; pos + 512 <= x.size(); pos += 512) {
            float* io[2] = {l.data() + pos, r.data() + pos}; const float* scp[2] = {k.data() + pos, k.data() + pos};
            tr.ppqAtBlockStart = pos * bpm / 60.0 / fs; e.process(io, 2, scp, 2, 512, tr);
        }
        gTrack = false;
        check(gAllocs.load() == 0, "Spectral: zero allocations in process", fmt("%.0f allocs", (double)gAllocs.load()));
    }
}

// Runs a kick-track sender and a bass-track listener block by block over one private link bus.
struct LinkRun { std::vector<float> kickOut, bassOut, gL; int latency = 0; int hits = 0; };
static LinkRun runLink(int block, bool listenerFirst, double sec = 6.0, double loopAt = -1.0) {
    const double fs = 48000, bpm = 120;
    auto busA = std::make_unique<LinkBus>(); LinkBus* bus = busA.get();
    MannaEngine snd, lis;
    for (MannaEngine* e : {&snd, &lis}) { e->setLinkBus(bus); e->prepare(fs, 1024, 2); e->setCurve(sharpCurve()); e->params().autoPreDuck = false; e->params().lengthMs = 200; e->params().autoGain = false; }
    snd.params().mode = (int)Mode::LinkSend; lis.params().mode = (int)Mode::LinkListen;
    snd.reset(); lis.reset();
    auto k = kicks(fs, sec, beatTimes(bpm, sec, 0.0)); auto x = sine(fs, 50, sec, 0.5f);
    LinkRun o; o.kickOut = k; o.bassOut = x; o.gL.assign(x.size(), 0.f); o.latency = lis.linkLatencySamples();
    std::vector<float> kr(k), xr(x);
    for (size_t pos = 0; pos < x.size(); pos += block) {
        const int n = (int)std::min<size_t>(block, x.size() - pos);
        double ppq = pos * bpm / 60.0 / fs;
        if (loopAt > 0 && pos / fs >= loopAt) ppq -= loopAt * bpm / 60.0; // host loops back
        TransportInfo tr; tr.hasTempo = true; tr.playing = true; tr.bpm = bpm; tr.ppqAtBlockStart = ppq;
        float* kio[2] = {o.kickOut.data() + pos, kr.data() + pos};
        float* bio[2] = {o.bassOut.data() + pos, xr.data() + pos};
        auto doSend = [&] { snd.process(kio, 2, nullptr, 0, n, tr); };
        auto doListen = [&] { lis.process(bio, 2, nullptr, 0, n, tr, nullptr, 0, o.gL.data() + pos); };
        if (listenerFirst) { doListen(); doSend(); } else { doSend(); doListen(); }
    }
    o.hits = lis.linkHitsReceived();
    return o;
}

static void testLink() {
    const double fs = 48000, bpm = 120;
    // 1. Bus: publish/read, wrap-around, stale slots rejected
    {
        LinkBus b; LinkHit h; bool ok = true;
        for (int i = 0; i < 600; ++i) b.publish(i * 0.25, 1.0f);
        ok = ok && b.end() == 600 && b.read(599, h) && std::fabs(h.ppq - 149.75) < 1e-9 && !b.read(10, h) && !b.read(600, h);
        check(ok, "Link bus: publish/read, ring wrap, stale + future slots rejected");
        // 2 senders + 1 listener hammering the bus: never a torn hit
        LinkBus c; std::atomic<bool> go{true}; long torn = 0, seen = 0;
        auto writer = [&](int id) { for (int i = 0; i < 20000; ++i) { const double v = id * 100000.0 + i; c.publish(v, (float)std::fmod(v, 1000.0)); } };
        std::thread w1(writer, 1), w2(writer, 2);
        std::thread rd([&] { uint64_t next = 0; while (go.load()) { const uint64_t e = c.end(); for (uint64_t i = e > 256 ? std::max(next, e - 256) : next; i < e; ++i) { LinkHit h; if (c.read(i, h)) { ++seen; if ((float)std::fmod(h.ppq, 1000.0) != h.strength) ++torn; } } next = e; } });
        w1.join(); w2.join(); go = false; rd.join();
        check(torn == 0 && seen > 0 && c.end() == 40000, "Link bus: concurrent senders/listener, no torn hits", fmt("%.0f read, %.0f torn", (double)seen, (double)torn));
    }
    // 2. Sender passes audio untouched
    auto a = runLink(256, false);
    {
        auto k = kicks(fs, 6.0, beatTimes(bpm, 6.0, 0.0)); bool same = true;
        for (size_t i = 0; i < k.size(); ++i) if (a.kickOut[i] != k[i]) { same = false; break; }
        check(same, "Link send: kick track audio is bit-transparent");
    }
    // 3. Listener ducks on every kick, on the delayed timeline, no routing
    {
        int good = 0, total = 0;
        for (double t : beatTimes(bpm, 6.0, 0.0)) {
            if (t < 0.4) continue; ++total;
            const size_t i = (size_t)(t * fs) + (size_t)a.latency + (size_t)(0.004 * fs);
            if (i < a.gL.size() && a.gL[i] < 0.3f) ++good;
        }
        check(good == total && a.hits >= total, "Link listen: every kick ducks the bass with no sidechain routing",
              fmt("%.0f / %.0f kicks, latency %.0f samples", good, total, a.latency));
        // nothing ducks between kicks (no ghost triggers)
        int ghosts = 0;
        for (double t : beatTimes(bpm, 6.0, 0.0)) { if (t < 0.4) continue; const size_t m = (size_t)((t + 0.35) * fs) + (size_t)a.latency; if (m < a.gL.size() && a.gL[m] < 0.9f) ++ghosts; }
        check(ghosts == 0, "Link listen: no ducks between kicks", fmt("%.0f ghost ducks", ghosts));
    }
    // 4. Track processing order does not matter (hosts run tracks in any order / thread)
    {
        auto b = runLink(256, true); double worst = 0;
        for (size_t i = 0; i < a.bassOut.size(); ++i) worst = std::max(worst, (double)std::fabs(a.bassOut[i] - b.bassOut[i]));
        check(worst == 0.0, "Link: identical result whichever track the host processes first", fmt("max diff %.2e", worst));
    }
    // 5. Block-size invariance
    {
        double worst = 0;
        for (int blk : {64, 333, 1024}) { auto o = runLink(blk, blk == 333); for (size_t i = 0; i < o.bassOut.size(); ++i) worst = std::max(worst, (double)std::fabs(o.bassOut[i] - a.bassOut[i])); }
        check(worst < 1e-5, "Link: block-size invariant (64, 333, 1024 vs 256)", fmt("max diff %.2e", worst));
    }
    // 6. Host loop (jump back) keeps one duck per kick
    {
        auto o = runLink(256, false, 8.0, 4.0); int ghosts = 0, good = 0, total = 0;
        for (double t = 0.5; t < 7.9; t += 0.5) {
            ++total; const size_t i = (size_t)(t * fs) + (size_t)o.latency + (size_t)(0.004 * fs); if (i < o.gL.size() && o.gL[i] < 0.3f) ++good;
            const size_t m = (size_t)((t + 0.35) * fs) + (size_t)o.latency; if (m < o.gL.size() && o.gL[m] < 0.9f) ++ghosts;
        }
        check(good >= total - 1 && ghosts == 0, "Link: host loop jump keeps one clean duck per kick", fmt("%.0f / %.0f ducks, %.0f ghosts", good, total, ghosts));
        check(allFinite(o.bassOut), "Link: output finite");
    }
}

static int countDips(const std::vector<float>& g) {
    int dips = 0; bool in = false;
    for (float v : g) { if (!in && v < 0.3f) { ++dips; in = true; } else if (v > 0.7f) in = false; }
    return dips;
}
static std::vector<float> swingRun(int block, Mode m) {
    MannaEngine e; e.prepare(48000, 4096, 2); e.setCurve(sharpCurve());
    e.params().mode = (int)m; e.params().division = (int)Division::Eighth; e.params().swing = 0.6f;
    e.params().gateDivision = (int)Division::Sixteenth; e.params().gatePattern = 0xB6B5u; e.reset();
    auto x = sine(48000, 70, 4.0, 0.5f);
    for (size_t i = 0; i < x.size(); ++i) x[i] += 0.2f * (float)std::cos(2 * kPi * 2500 * i / 48000.0);
    return run(e, 48000, x, nullptr, block, 123).l;
}
static void testRhythm() {
    const double fs = 48000, bpm = 120; // beat = 24000 samples
    MannaEngine e; e.prepare(fs, 512, 2); e.setCurve(sharpCurve());
    e.params().mode = (int)Mode::Sync; e.params().autoPreDuck = false;
    auto x = sine(fs, 50, 4.0, 0.5f);
    struct { Division d; int expect; const char* n; } cases[] = {{Division::QuarterTriplet, 12, "1/4T"}, {Division::EighthTriplet, 24, "1/8T"},
                                                                 {Division::SixteenthTriplet, 48, "1/16T"}, {Division::TwoBars, 1, "2 BARS"}};
    for (auto& c : cases) {
        e.params().division = (int)c.d; e.reset();
        const int dips = countDips(run(e, fs, x, nullptr, 512, bpm).gL);
        check(dips == c.expect, (std::string("Sync division ") + c.n + ": correct number of ducks in 4 s @120 BPM").c_str(), fmt("%.0f ducks (expected %.0f)", dips, c.expect));
    }
    // Swing 100% on 1/8: the off-beat duck moves from 50% to 75% of the beat.
    e.params().division = (int)Division::Eighth; e.params().swing = 1.0f; e.reset();
    auto o = run(e, fs, x, nullptr, 512, bpm);
    const float atHalf = o.gL[24000 + 12000 + 200], atThreeQ = o.gL[24000 + 18000 + 200];
    check(atHalf > 0.9f && atThreeQ < 0.2f && countDips(o.gL) == 16, "Swing 100%: off-beat duck lands at 75% of the beat, same duck count",
          fmt("gain at 50%% %.3f, at 75%% %.3f", atHalf, atThreeQ));
    // Swing on the gate: 1/8 off-beat pattern opens at 75% instead of 50%.
    MannaEngine g; g.prepare(fs, 512, 2); applyPreset(g, 8); g.params().swing = 1.0f; g.reset();
    auto og = run(g, fs, sine(fs, 300, 4.0, 0.5f), nullptr, 512, bpm);
    check(og.gL[24000 + 15000] < 0.05f && og.gL[24000 + 20000] > 0.95f, "Swing 100%: gate off-beat step opens at 75% of the beat",
          fmt("gain at 62%% %.3f, at 83%% %.3f", og.gL[24000 + 15000], og.gL[24000 + 20000]));
    check(std::max(maxStep(o.gL), maxStep(og.gL)) <= slewBound(fs), "Swing: ducks and gate edges stay click-free");
    for (Mode m : {Mode::Sync, Mode::Gate}) {
        auto ref = swingRun(4096, m); double worst = 0;
        for (int b : {1, 7, 333, 512}) { auto r = swingRun(b, m); for (size_t i = 0; i < r.size(); ++i) worst = std::max(worst, (double)std::fabs(r[i] - ref[i])); }
        check(worst < 1e-5, ("Swing 60%: block-size invariance, mode " + std::to_string((int)m)).c_str(), fmt("max diff %.2e", worst));
    }
    // Shape gallery: every shape rasterizes inside [0,1] and runs clean.
    bool shapesOk = true; float worstStep = 0;
    for (int i = 0; i < kNumShapes; ++i) {
        LutTable t; rasterizeCurve(shape(i).curve, t);
        for (float v : t) if (!(v >= 0.0f && v <= 1.0f)) shapesOk = false;
        MannaEngine s; s.prepare(fs, 512, 2); s.setCurve(shape(i).curve); s.params().mode = (int)Mode::Sync; s.reset();
        auto so = run(s, fs, sine(fs, 60, 2.0, 0.5f), nullptr, 512, bpm);
        if (!allFinite(so.l)) shapesOk = false;
        worstStep = std::max(worstStep, maxStep(so.gL));
    }
    check(shapesOk && worstStep <= slewBound(fs), "Shape gallery: 16 shapes stay in range, finite and click-free", fmt("worst gain step %.4f", worstStep));
}

static std::vector<float> humanRun(int block) {
    MannaEngine e; e.prepare(48000, 4096, 2); e.params().mode = (int)Mode::Gate;
    e.params().gatePattern = 0xF0F0F00Fu; e.params().gateSteps = 32; e.params().gateHumanize = 1.0f;
    for (int s = 0; s < 32; ++s) e.params().gateLevel[s] = 0.3f + 0.02f * s;
    e.reset();
    auto x = sine(48000, 70, 4.0, 0.5f);
    for (size_t i = 0; i < x.size(); ++i) x[i] += 0.2f * (float)std::cos(2 * kPi * 2500 * i / 48000.0);
    return run(e, 48000, x, nullptr, block, 128).gL;
}
static void testGateUpgrade() {
    const double fs = 48000, bpm = 120; // 1/16 = 6000 samples
    MannaEngine e; e.prepare(fs, 512, 2); e.params().mode = (int)Mode::Gate;
    e.params().gatePattern = 0xFFFFFFFFu; e.params().gateSteps = 32; e.params().gateDivision = (int)Division::Sixteenth;
    for (int s = 0; s < 32; ++s) e.params().gateLevel[s] = (s % 4 == 0) ? 1.0f : 0.5f;
    e.params().gateLevel[31] = 0.0f; e.reset();
    auto o = run(e, fs, sine(fs, 300, 5.0, 0.5f), nullptr, 512, bpm);
    const float acc = o.gL[3000], soft = o.gL[6000 + 3000], last = o.gL[31 * 6000 + 3000], wrap = o.gL[32 * 6000 + 3000];
    check(std::fabs(acc - 1.0f) < 3e-3f && std::fabs(soft - 0.5f) < 3e-3f && last < 3e-3f && std::fabs(wrap - 1.0f) < 3e-3f,
          "Gate volumes: per-step levels, step 32 plays, pattern wraps after 32", fmt("accent %.3f, soft %.3f, step32 %.3f", acc, soft, last));
    check(maxStep(o.gL) <= slewBound(fs), "Gate volumes: level changes are click-free");
    auto ref = humanRun(4096); double worst = 0;
    for (int b : {1, 7, 333, 512}) { auto r = humanRun(b); for (size_t i = 0; i < r.size(); ++i) worst = std::max(worst, (double)std::fabs(r[i] - ref[i])); }
    check(worst < 1e-6, "Humanize: identical for every block size and every playback", fmt("max diff %.2e", worst));
    // Humanize actually varies the steps (but stays within -3.7 dB of the set level).
    float lo = 1, hi = 0; for (int s = 0; s < 64; ++s) { float g = ref[(size_t)(s * 5625 + 4000)]; if (g > 0.01f) { lo = std::min(lo, g); hi = std::max(hi, g); } }
    check(hi - lo > 0.05f && allFinite(ref), "Humanize: steps drift in level", fmt("open-step gain range %.3f..%.3f", lo, hi));
    bool pOk = true;
    for (int i = 0; i < kNumGatePatterns; ++i) { const auto& g = gatePattern(i); if (g.steps < 1 || g.steps > 32 || !(g.mask & ((g.steps == 32) ? 0xFFFFFFFFu : ((1u << g.steps) - 1u)))) pOk = false; }
    float lv1[32], lv2[32];
    const uint32_t r1 = randomGatePattern(1234, 16, lv1), r2 = randomGatePattern(1234, 16, lv2);
    bool rOk = r1 == r2 && (r1 & 1u) && !(r1 >> 16);
    for (int s = 0; s < 32; ++s) if (lv1[s] != lv2[s] || !(lv1[s] >= 0.5f && lv1[s] <= 1.0f)) rOk = false;
    check(pOk && rOk, "Gate library: 30 valid patterns; musical random is repeatable, keeps the downbeat, stays in length");
}

static std::vector<float> cutRun(int block, int style) {
    MannaEngine e; e.prepare(48000, 4096, 2); applyPreset(e, 1); e.params().mode = (int)Mode::Sync;
    e.params().cutBars = 4; e.params().cutBeats = 2.0f; e.params().cutStyle = style; e.reset();
    auto x = sine(48000, 70, 9.0, 0.5f);
    for (size_t i = 0; i < x.size(); ++i) x[i] += 0.2f * (float)std::cos(2 * kPi * 2500 * i / 48000.0);
    return run(e, 48000, x, nullptr, block, 131).l;
}
static void testCutOuts() {
    const double fs = 48000, bpm = 120; // bar = 2 s; 4 bars = 8 s
    MannaEngine e; e.prepare(fs, 512, 2); e.params().depth = 0.0f; e.params().mode = (int)Mode::Sync;
    e.params().cutBars = 4; e.params().cutBeats = 1.0f; e.reset();
    auto x = sine(fs, 1000, 9.0, 0.5f);
    auto o = run(e, fs, x, nullptr, 512, bpm);
    auto rmsAt = [&](const std::vector<float>& v, double t0, double t1) { double s = 0; size_t a = (size_t)(t0 * fs), b = (size_t)(t1 * fs); for (size_t i = a; i < b; ++i) s += double(v[i]) * v[i]; return std::sqrt(s / double(b - a)); };
    const double before = rmsAt(o.l, 7.0, 7.45), during = rmsAt(o.l, 7.53, 7.97), after = rmsAt(o.l, 8.03, 8.5);
    check(db(during / before) < -80 && std::fabs(db(after / before)) < 0.1, "Cut-outs: last beat of every 4 bars drops out, then comes straight back",
          fmt("during %.1f dB, after %.2f dB", db(during / before), db(after / before)));
    check(maxStep(o.l) < 0.5f * 2.0f * (float)(2 * kPi * 1000 / fs) + slewBound(fs) * 0.5f + 0.02f && allFinite(o.l), "Cut-outs: drop edges are click-free (2 ms ramp)");
    // Kill lows: sub dies, highs stay.
    MannaEngine k; k.prepare(fs, 512, 2); k.params().depth = 0.0f; k.params().mode = (int)Mode::Sync;
    k.params().cutBars = 4; k.params().cutBeats = 1.0f; k.params().cutStyle = 1; k.reset();
    auto lo = run(k, fs, sine(fs, 50, 9.0, 0.5f), nullptr, 512, bpm); k.reset();
    auto hi = run(k, fs, sine(fs, 3000, 9.0, 0.5f), nullptr, 512, bpm);
    const double loD = db(rmsAt(lo.l, 7.6, 7.97) / rmsAt(lo.l, 7.0, 7.45)), hiD = db(rmsAt(hi.l, 7.6, 7.97) / rmsAt(hi.l, 7.0, 7.45));
    check(loD < -30 && std::fabs(hiD) < 0.5, "Cut-outs Kill Lows: sub drops out, highs keep playing", fmt("50 Hz %.1f dB, 3 kHz %.2f dB", loD, hiD));
    for (int style : {0, 1}) {
        auto ref = cutRun(4096, style); double worst = 0;
        for (int b : {1, 7, 333, 512}) { auto r = cutRun(b, style); for (size_t i = 0; i < r.size(); ++i) worst = std::max(worst, (double)std::fabs(r[i] - ref[i])); }
        check(worst < 1e-5, ("Cut-outs: block-size invariance, style " + std::to_string(style)).c_str(), fmt("max diff %.2e", worst));
    }
    // Groove learning: kicks on 1/16 steps 0, 6, 8, 14 at 120 BPM over 4 bars.
    std::vector<double> t; for (int bar = 0; bar < 5; ++bar) for (int s : {0, 6, 8, 14}) t.push_back(bar * 2.0 + s * 0.125);
    auto sc = kicks(fs, 10.0, t);
    MannaEngine g; g.prepare(fs, 512, 2); g.params().mode = (int)Mode::Sidechain; g.reset();
    g.startGrooveLearn(2);
    auto xin = sine(fs, 70, 10.0, 0.3f);
    run(g, fs, xin, &sc, 512, bpm);
    uint32_t h[16] = {}; const bool got = g.pollGroove(h);
    bool okG = got && !g.grooveBusy();
    for (int s = 0; s < 16; ++s) { const bool want = s == 0 || s == 6 || s == 8 || s == 14; if (want ? h[s] < 2 : h[s] > 0) okG = false; }
    check(okG, "Groove learning: finds the drum hits on the right 1/16 steps", fmt("steps 0/6/8/14 counts %.0f/%.0f/%.0f", h[0], h[6], h[8]));
}

static std::vector<double> livePattern(double sec) { // 2-bar loop @120: bar A on the beats, bar B adds the "and" of 3
    std::vector<double> t;
    for (int bar = 0; bar * 2.0 < sec; ++bar) {
        for (double b : {0.0, 1.0, 2.0, 3.0}) t.push_back(bar * 2.0 + b * 0.5);
        if (bar & 1) t.push_back(bar * 2.0 + 2.5 * 0.5);
    }
    std::vector<double> o; for (double x : t) if (x < sec - 0.05) o.push_back(x);
    return o;
}
static LinkRun runLive(int block, bool listenerFirst, double sec, double loopAt = -1.0) {
    const double fs = 48000, bpm = 120;
    auto busA = std::make_unique<LinkBus>(); LinkBus* bus = busA.get();
    MannaEngine snd, lis;
    for (MannaEngine* e : {&snd, &lis}) { e->setLinkBus(bus); e->prepare(fs, 1024, 2); e->setCurve(sharpCurve()); e->params().autoPreDuck = false; e->params().lengthMs = 200; e->params().autoGain = false; }
    snd.params().mode = (int)Mode::LinkSend; lis.params().mode = (int)Mode::LinkLive;
    snd.reset(); lis.reset();
    std::vector<double> times = livePattern(loopAt > 0 ? loopAt : sec);
    if (loopAt > 0) { auto rep = times; for (double x : rep) if (x + loopAt < sec - 0.05) times.push_back(x + loopAt); }
    auto k = kicks(fs, sec, times); auto x = sine(fs, 50, sec, 0.5f);
    LinkRun o; o.kickOut = k; o.bassOut = x; o.gL.assign(x.size(), 0.f);
    std::vector<float> kr(k), xr(x);
    for (size_t pos = 0; pos < x.size(); pos += block) {
        const int n = (int)std::min<size_t>(block, x.size() - pos);
        double ppq = pos * bpm / 60.0 / fs;
        if (loopAt > 0 && pos / fs >= loopAt) ppq -= loopAt * bpm / 60.0;
        TransportInfo tr; tr.hasTempo = true; tr.playing = true; tr.bpm = bpm; tr.ppqAtBlockStart = ppq;
        float* kio[2] = {o.kickOut.data() + pos, kr.data() + pos};
        float* bio[2] = {o.bassOut.data() + pos, xr.data() + pos};
        auto doSend = [&] { snd.process(kio, 2, nullptr, 0, n, tr); };
        auto doListen = [&] { lis.process(bio, 2, nullptr, 0, n, tr, nullptr, 0, o.gL.data() + pos); };
        if (listenerFirst) { doListen(); doSend(); } else { doSend(); doListen(); }
    }
    o.hits = lis.linkHitsReceived(); o.latency = lis.linkPredictedFires(); // latency field reused: predicted fire count
    return o;
}
static void testLive() {
    const double fs = 48000;
    MannaEngine probe; probe.prepare(fs, 512, 2); probe.params().mode = (int)Mode::LinkLive;
    for (bool lf : {false, true}) for (int block : {64, 512}) {
        auto o = runLive(block, lf, 10.0);
        int onTime = 0, total = 0, early = 0; float worst = 0;
        for (double t : livePattern(10.0)) {
            if (t < 4.5) continue;
            const size_t at = (size_t)std::llround(t * fs);
            ++total; const float g = o.gL[at + 144]; // 3 ms in (detector timing + 2 ms smoother) worst = std::max(worst, g);
            if (g < 0.3f) ++onTime;
            if (o.gL[at - 1440] < 0.3f) ++early; // 30 ms before a kick nothing should be ducking
        }
        check(onTime == total && early == 0 && o.latency > 0,
              ("Covenant Live: zero latency, every kick ducked on time from bar 3 (2-bar pattern), block " + std::to_string(block) + (lf ? ", listener first" : ", sender first")).c_str(),
              fmt("%.0f/%.0f on time, worst gain at kick %.3f", onTime, total, worst));
    }
    auto o = runLive(512, false, 3.0);
    const size_t k0 = (size_t)std::llround(0.5 * fs);
    check(o.gL[k0 + 512 + 96] < 0.3f, "Covenant Live: a kick nobody predicted (new pattern) still ducks within one block", fmt("gain %.3f", o.gL[k0 + 512 + 96]));
    auto lp = runLive(512, false, 12.0, 8.0); int ok = 0, tot = 0;
    for (double t : livePattern(4.0)) { if (t > 0.3 && t < 3.9) { ++tot; if (lp.gL[(size_t)std::llround((t + 8.0) * fs) + 96] < 0.3f) ++ok; } }
    check(ok == tot && allFinite(lp.gL), "Covenant Live: keeps predicting through a loop jump", fmt("%.0f/%.0f on time after the loop", ok, tot));
}

int main() {
    std::printf("MANNA DSP core test suite\n=========================\n");
    testLut(); testCrossover(); testSyncTimingAndPreDuck(); testClicks(); testSidechainAndAuto();
    testAutoFit(); testGate(); testBlockSizeInvariance(); testRhythm(); testGateUpgrade(); testCutOuts(); testSampleRateInvariance();
    testFuzzNaNInf(); testDenormals(); testSilenceAndVisuals(); testPresetsAndHeadroom(); testAutoGain(); testSpectral(); testLink(); testLive();
    testNoAllocations(); testConcurrency();
    std::printf("=========================\n%d passed, %d failed\n", gPass, gFail);
    return gFail ? 1 : 0;
}

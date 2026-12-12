#include "MannaEngine.h"
#include <algorithm>
#include <cmath>

namespace manna {

void MannaEngine::startGrooveLearn(int bars) noexcept {
    for (auto& h : grooveHist) h.store(0u, std::memory_order_relaxed);
    grooveTarget = bars < 1 ? 1 : (bars > 16 ? 16 : bars);
    grooveBarsSeen = -1; grooveDone.store(false, std::memory_order_relaxed);
    grooveArmed.store(true, std::memory_order_release);
}
bool MannaEngine::pollGroove(uint32_t* hist16) noexcept {
    if (!grooveDone.exchange(false, std::memory_order_acq_rel)) return false;
    for (int i = 0; i < 16; ++i) hist16[i] = grooveHist[i].load(std::memory_order_relaxed);
    return true;
}

double divisionBeats(Division d) noexcept {
    switch (d) {
        case Division::Quarter:      return 1.0;
        case Division::Eighth:       return 0.5;
        case Division::Sixteenth:    return 0.25;
        case Division::DottedEighth: return 0.75;
        case Division::Half:         return 2.0;
        case Division::Bar:          return 4.0;
        case Division::ThirtySecond: return 0.125;
        case Division::QuarterTriplet:   return 2.0 / 3.0;
        case Division::EighthTriplet:    return 1.0 / 3.0;
        case Division::SixteenthTriplet: return 1.0 / 6.0;
        case Division::TwoBars:          return 8.0;
    }
    return 1.0;
}

static inline float clampf(float v, float lo, float hi) noexcept {
    return !(v == v) ? lo : (v < lo ? lo : (v > hi ? hi : v));
}

MannaEngine::MannaEngine() {
    // Default curve: classic pump (full duck at the beat, smooth recovery).
    CurveSpec c;
    c.points[0] = {0.0f, 0.0f}; c.points[1] = {0.05f, 0.0f};
    c.points[2] = {0.55f, 0.95f}; c.points[3] = {1.0f, 1.0f};
    c.count = 4; c.tension = 0.0f;
    setCurve(c);
    prepare(48000.0, 512, 2);
}

void MannaEngine::prepare(double sampleRate, int maxBlockSize, int /*numChannels*/) noexcept {
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    // Link listener latency: one host block + 10 ms, so every hit is published before its audio is due.
    const int blk = maxBlockSize > 0 ? (maxBlockSize < 8192 ? maxBlockSize : 8192) : 512;
    linkLatency = blk + static_cast<int>(0.010 * sr + 0.5);
    dly.assign(static_cast<size_t>(kMaxChannels) * static_cast<size_t>(linkLatency), 0.0f);
    for (auto& x : xover) x.prepare(sr);
    for (auto& x : specSplit) x.prepare(sr);
    kickSpec.prepare(sr);
    for (auto& gb : gBand) gb.prepare(sr, 2.0);
    detector.prepare(sr);
    gainLow.prepare(sr, 2.0);   // 2.0 ms slew (spec)
    cutSm.prepare(sr, 2.0); humSm.prepare(sr, 2.0);
    gainHigh.prepare(sr, 2.0);
    gate.prepare(sr, 1.0, 10.0);
    mixStep = static_cast<float>(1.0 / (0.020 * sr)); // 20 ms AUTO crossfade
    presenceHold = static_cast<int64_t>(2.0 * sr);
    silenceHoldSamples = static_cast<int64_t>(0.05 * sr);
    agMsCoef = static_cast<float>(1.0 - std::exp(-1.0 / (3.0 * sr)));   // 3 s loudness window
    agPkDecay = static_cast<float>(std::exp(-1.0 / (1.5 * sr)));        // release after the hold
    agHoldSamples = static_cast<int>(3.0 * sr);                          // 3 s peak hold
    agSmooth = static_cast<float>(1.0 - std::exp(-1.0 / (1.0 * sr)));   // 1 s upward glide
    agFall = static_cast<float>(1.0 - std::exp(-1.0 / (0.02 * sr)));    // 20 ms downward
    reset();
}

void MannaEngine::reset() noexcept {
    for (auto& x : xover) x.reset();
    for (auto& x : specSplit) x.reset();
    kickSpec.reset();
    for (auto& gb : gBand) gb.reset(1.0f);
    detector.reset();
    gainLow.reset(1.0f); gainHigh.reset(1.0f); gate.reset(1.0f); cutSm.reset(1.0f); humSm.reset(1.0f);
    beatPos = 0.0;
    sinceTrigger = sinceAnyHit = int64_t(1) << 40;
    const Mode m = static_cast<Mode>(p.mode.load());
    trigMix = (m == Mode::Sidechain || m == Mode::Midi) ? 1.0f : 0.0f;
    gateMix = (m == Mode::Gate) ? 1.0f : 0.0f;
    {
        const float d = p.depth.load(), dl = d * p.lowDepth.load(), dh = d * p.highDepth.load();
        splitMix = (p.soloLow.load() || std::fabs(dl - dh) > 1e-6f) ? 1.0f : 0.0f;
        specMix = (p.spectral.load() && !p.soloLow.load() && (dl > 0.0f || dh > 0.0f)) ? 1.0f : 0.0f;
    }
    visCount = 0; visIn = visSc = visOut = 0;
    std::fill(dly.begin(), dly.end(), 0.0f); dlyPos = 0; pendCount = 0; lastBlockPpq = -1.0e18; wasListen = false;
    linkNext = bus->end(); linkHits = 0; linkSince = 0.0;
    agMsIn = agMsOut = agPkIn = agPkOut = 0; agTarget = agGain = 1; sampleCounter = 0; agHoldIn = agHoldOut = 0; agWarm = 0; silentRun = 0;
}

void MannaEngine::setCurve(const CurveSpec& spec) noexcept {
    rasterizeCurve(spec, lut.backBuffer());
    lut.publish();
}

bool MannaEngine::hasSubnormalState() const noexcept {
    for (const auto& x : xover) if (x.hasSubnormal()) return true;
    auto sub = [](float v) { return std::fpclassify(v) == FP_SUBNORMAL; };
    return sub(gainLow.current()) || sub(gainHigh.current()) || sub(gate.current()) || sub(detector.envelope());
}

void MannaEngine::recoverIfNonFinite() noexcept {
    // A NaN/Inf from the host must not poison recursive state forever.
    for (auto& x : xover) { if (!x.finite()) x.reset(); else x.flush(); }
    for (auto& x : specSplit) { if (!x.finite()) x.reset(); else x.flush(); }
    if (!kickSpec.finite()) kickSpec.reset(); else kickSpec.flush();
    for (auto& gb : gBand) if (!std::isfinite(gb.current())) gb.reset(1.0f);
    if (!detector.finite()) detector.reset(); else detector.flush();
    if (!std::isfinite(gainLow.current())) gainLow.reset(1.0f);
    if (!std::isfinite(gainHigh.current())) gainHigh.reset(1.0f);
    if (!std::isfinite(beatPos)) beatPos = 0.0;
    if (!std::isfinite(agMsIn) || !std::isfinite(agMsOut) || !std::isfinite(agPkIn) || !std::isfinite(agPkOut) || !std::isfinite(agGain)) {
        agMsIn = agMsOut = agPkIn = agPkOut = 0; agTarget = agGain = 1;
    }
    agMsIn = flushTiny(agMsIn); agMsOut = flushTiny(agMsOut); agPkIn = flushTiny(agPkIn); agPkOut = flushTiny(agPkOut);
}

void MannaEngine::process(float* const* io, int numChannels,
                          const float* const* sc, int numSc,
                          int n, const TransportInfo& tr,
                          const int* trig, int numTrig, float* gainOut, float* gainHighOut) noexcept {
    if (n <= 0 || io == nullptr) return;
    ScopedNoDenormals ftz(cpuDenormalGuard);
    const int nch = numChannels < 0 ? 0 : (numChannels > kMaxChannels ? kMaxChannels : numChannels);
    const int nsc = (sc == nullptr || numSc < 0) ? 0 : (numSc > kMaxChannels ? kMaxChannels : numSc);
    if (trig == nullptr) numTrig = 0;

    // ---- Block-rate parameter snapshot (relaxed atomics: lock-free) ----
    const LutTable& table = lut.acquire();
    const Mode mode = static_cast<Mode>(p.mode.load(std::memory_order_relaxed));
    const int divIdx = p.division.load(std::memory_order_relaxed);
    const double divBeats = divisionBeats(static_cast<Division>(divIdx < 0 || divIdx >= kNumDivisions ? 0 : divIdx));
    const float depth = clampf(p.depth.load(std::memory_order_relaxed), 0.f, 1.f);
    const float dLow = depth * clampf(p.lowDepth.load(std::memory_order_relaxed), 0.f, 1.f);
    const float dHigh = depth * clampf(p.highDepth.load(std::memory_order_relaxed), 0.f, 1.f);
    const bool soloLow = p.soloLow.load(std::memory_order_relaxed);
    const float xoHz = p.crossoverHz.load(std::memory_order_relaxed);
    for (int c = 0; c < nch; ++c) xover[c].setFrequency(xoHz);
    detector.setThresholdDb(clampf(p.scThresholdDb.load(std::memory_order_relaxed), -80.f, 0.f));
    detector.setKickFocus(p.kickFocus.load(std::memory_order_relaxed));
    detector.beginBlock();

    double bpm = (tr.hasTempo && tr.bpm >= 20.0 && tr.bpm <= 999.0) ? tr.bpm : 120.0;
    if (tr.playing && std::isfinite(tr.ppqAtBlockStart)) beatPos = tr.ppqAtBlockStart; // follow host
    // (transport stopped: internal clock free-runs so live input/auditioning still pumps)
    const double beatInc = bpm / 60.0 / sr;
    const double secPerBeat = 60.0 / bpm;

    // Envelope length (Auto-Fit writes lengthMs). Never longer than one division.
    const double lenMs = clampf(p.lengthMs.load(std::memory_order_relaxed), 0.f, 4000.f);
    const double divMs = divBeats * secPerBeat * 1000.0;
    const double effLenMs = (lenMs > 0.0 && lenMs < divMs) ? lenMs : divMs;
    const double lenOverDiv = effLenMs / divMs;            // (0,1]
    const float invLenSamples = static_cast<float>(1.0 / (effLenMs * 0.001 * sr));

    // Pre-duck: shift the synced envelope early so the gain is already down
    // when the kick transient lands. Auto amount scales with low-band depth.
    const float autoPre = p.autoPreDuck.load(std::memory_order_relaxed) ? 3.0f * clampf(dLow * 2.0f, 0.f, 1.f) : 0.0f;
    const float preMs = autoPre + clampf(p.userOffsetMs.load(std::memory_order_relaxed), -20.f, 20.f);
    lastPreDuckMs = preMs;
    const double offsetBeatsBase = preMs * 0.001 / secPerBeat;

    // Gate
    const uint32_t gPattern = p.gatePattern.load(std::memory_order_relaxed);
    int gSteps = p.gateSteps.load(std::memory_order_relaxed);
    gSteps = gSteps < 1 ? 1 : (gSteps > 32 ? 32 : gSteps);
    const int gDivIdx = p.gateDivision.load(std::memory_order_relaxed);
    const double gStepBeats = divisionBeats(static_cast<Division>(gDivIdx < 0 || gDivIdx >= kNumDivisions ? 2 : gDivIdx));
    gate.setTimes(clampf(p.gateAttackMs.load(std::memory_order_relaxed), 0.f, 100.f),
                  clampf(p.gateReleaseMs.load(std::memory_order_relaxed), 0.f, 500.f));

    // Swing: pairs of divisions/steps split (1+s):(1-s) instead of 1:1. s = 0 keeps the
    // original straight math exactly (bit-identical to 0.10).
    const double swingS = 0.5 * clampf(p.swing.load(std::memory_order_relaxed), 0.f, 1.f);
    auto syncPhase = [&](double cyc) noexcept -> float {
        if (swingS <= 0.0) return static_cast<float>((cyc - std::floor(cyc)) / lenOverDiv);
        const double pr = std::floor(cyc * 0.5), r = cyc - 2.0 * pr, a = 1.0 + swingS;
        const double el = r < a ? r : r - a, len = r < a ? a : 2.0 - a;
        return static_cast<float>(el / (lenOverDiv < len ? lenOverDiv : len)); // short (swung) cycles squeeze the shape
    };
    float gLev[32];
    for (int s = 0; s < 32; ++s) gLev[s] = clampf(p.gateLevel[s].load(std::memory_order_relaxed), 0.f, 1.f);
    const float human = clampf(p.gateHumanize.load(std::memory_order_relaxed), 0.f, 1.f);
    auto gateStepAt = [&](double beat) noexcept -> int {
        const double u = beat / gStepBeats;
        double gs = std::floor(u);
        if (swingS > 0.0) { const double pr = std::floor(u * 0.5); gs = 2.0 * pr + ((u - 2.0 * pr) < 1.0 + swingS ? 0.0 : 1.0); }
        return static_cast<int>(gs - std::floor(gs / gSteps) * gSteps);
    };
    // Gate target for the step under `beat`: pattern bit x step volume, humanized by a hash of the
    // absolute step number (same result for every block size and on every playback).
    auto gateTargetAt = [&](double beat) noexcept -> float {
        const int step = gateStepAt(beat);
        if (!((gPattern >> step) & 1u)) return 0.0f;
        float lv = gLev[step];
        if (human > 0.0f) {
            const double u = beat / gStepBeats, si = std::floor(u);
            uint32_t hsh = static_cast<uint32_t>(static_cast<int64_t>(si)) * 2654435761u;
            hsh ^= hsh >> 15; hsh *= 2246822519u; hsh ^= hsh >> 13;
            const float r1 = static_cast<float>(hsh & 0xFFFFu) * (1.0f / 65536.0f);
            const float r2 = static_cast<float>(hsh >> 16) * (1.0f / 65536.0f);
            (void)r1;                                                          // level drift: see humanAt()
            if (swingS <= 0.0 && static_cast<float>(u - si) < 0.2f * human * r2) return 0.0f; // late start, up to 20% of a step
        }
        return lv;
    };
    // Humanize level drift (up to -3.7 dB per step), applied as its own smoothed multiplier so auto
    // gain can measure around it: drift never earns a boost, so headroom is guaranteed.
    auto humanAt = [&](double beat) noexcept -> float {
        if (human <= 0.0f) return 1.0f;
        const double si = std::floor(beat / gStepBeats);
        uint32_t hsh = static_cast<uint32_t>(static_cast<int64_t>(si)) * 2654435761u;
        hsh ^= hsh >> 15; hsh *= 2246822519u; hsh ^= hsh >> 13;
        return 1.0f - 0.35f * human * static_cast<float>(hsh & 0xFFFFu) * (1.0f / 65536.0f);
    };

    // Band split only when the bands are treated differently. Equal depths (incl. 0 depth)
    // = full-band path: bit-transparent, no LR4 phase rotation/peak overshoot, less CPU.
    const int cutBars = p.cutBars.load(std::memory_order_relaxed);
    const double cutCycle = 4.0 * (cutBars < 0 ? 0 : (cutBars > 64 ? 64 : cutBars));
    const double cutLen = std::min(cutCycle, static_cast<double>(clampf(p.cutBeats.load(std::memory_order_relaxed), 0.0625f, 16.f)));
    const bool cutLows = p.cutStyle.load(std::memory_order_relaxed) == 1;
    auto cutAt = [&](double beat) noexcept -> bool { return cutCycle > 0.0 && (beat - std::floor(beat / cutCycle) * cutCycle) >= cutCycle - cutLen; };
    const float splitTarget = (soloLow || std::fabs(dLow - dHigh) > 1e-6f || (cutCycle > 0.0 && cutLows)) ? 1.0f : 0.0f;

    // Spectral ducking path (crossfaded 20 ms against the normal path). 0 depth stays bit-transparent.
    const bool specOn = p.spectral.load(std::memory_order_relaxed) && !soloLow && (dLow > 0.0f || dHigh > 0.0f);
    const float specTarget = specOn ? 1.0f : 0.0f;

    const bool autoGainOn = p.autoGain.load(std::memory_order_relaxed);
    const bool useSc = (mode == Mode::Sidechain || mode == Mode::Auto);
    const bool useMidi = (mode == Mode::Midi || mode == Mode::Auto);
    const float gateTarget = (mode == Mode::Gate) ? 1.0f : 0.0f;
    const bool listen = mode == Mode::LinkListen, send = mode == Mode::LinkSend, live = mode == Mode::LinkLive;

    // ---- COVENANT send: pass audio untouched, publish the kicks this track plays ----
    if (send) {
        bus->senderAlive();
        constexpr double kDetectorDelaySec = 0.001; // onset detector fires ~1 ms after the transient
        float pk = 0.f;
        for (int i = 0; i < n; ++i) {
            float s = 0.f;
            for (int c = 0; c < nch; ++c) s += io[c][i];
            s *= nch > 0 ? 1.0f / static_cast<float>(nch) : 0.0f;
            const float as = std::fabs(s); if (as > pk) pk = as; if (as > visSc) visSc = as;
            if (detector.process(s) && tr.playing)
                bus->publish(beatPos + i * beatInc - kDetectorDelaySec / secPerBeat, as);
            if (++visCount >= 64) { visuals.push({visSc, visSc, visSc, 1.0f}); visCount = 0; visSc = 0.f; }
        }
        beatPos += n * beatInc;
        sampleCounter += static_cast<uint64_t>(n);
        if (!detector.finite()) detector.reset(); else detector.flush();
        return;
    }

    // ---- COVENANT listen: collect hits, schedule them on the delayed timeline ----
    int linkIdx[32]; int linkLate[32]; int numLink = 0;
    if (live) {
        // ---- COVENANT live: zero latency. Learn the kick's positions per bar, fire predicted hits on
        // time; a hit nobody predicted (new pattern) still ducks, one block late.
        bus->listenerAlive();
        const double now = LinkBus::nowSec();
        if (!wasLive) {
            const uint64_t e = bus->end(); linkNext = e > LinkBus::kSize ? e - LinkBus::kSize : 0; linkSince = now - 0.25;
            liveRing[0] = liveRing[1] = liveBuild = BarHits{}; liveBuildBar = INT64_MIN; pendCount = 0; wasLive = true;
        }
        const int64_t curBar = static_cast<int64_t>(std::floor(beatPos * 0.25));
        if (tr.playing && liveBuildBar != INT64_MIN && curBar != liveBuildBar) { // bar finished (or loop jump): commit it
            liveBuild.valid = true; liveRing[liveBuildBar & 1] = liveBuild; liveBuild = BarHits{};
        }
        if (tr.playing) liveBuildBar = curBar;
        const double tol = 0.04 / secPerBeat; // 40 ms
        auto addHit = [&](BarHits& b, float off) noexcept {
            for (int k = 0; k < b.count; ++k) if (std::fabs(b.off[k] - off) < 0.06f) return;
            if (b.count < 16) b.off[b.count++] = off;
        };
        const uint64_t endIdx = bus->end();
        uint64_t idx = endIdx > LinkBus::kSize && linkNext < endIdx - LinkBus::kSize ? endIdx - LinkBus::kSize : linkNext;
        for (; idx < endIdx; ++idx) {
            LinkHit h;
            if (!bus->read(idx, h) || now - h.wallSec > 2.0 || h.wallSec < linkSince) continue;
            ++linkHits;
            if (tr.playing) {
                const int64_t hb = static_cast<int64_t>(std::floor(h.ppq * 0.25));
                const float off = static_cast<float>(h.ppq - 4.0 * static_cast<double>(hb));
                if (hb == liveBuildBar) addHit(liveBuild, off);
                else if (hb == liveBuildBar - 1 && liveRing[hb & 1].valid) addHit(liveRing[hb & 1], off); // arrived just after the bar line
            }
            bool predicted = false;
            for (double pp : livePred) if (std::fabs(pp - h.ppq) < tol) predicted = true;
            if (!predicted && pendCount < 32) pendPpq[pendCount++] = h.ppq; // fallback: duck now
        }
        linkNext = endIdx;
        const double preSamples = preMs * 0.001 * sr;
        // fallback hits fire immediately (they are already late)
        for (int k = 0; k < pendCount && numLink < 32; ++k) {
            const double lateS = tr.playing ? (beatPos - pendPpq[k]) / beatInc + preSamples : 0.0;
            if (lateS < 0.5 * sr) { linkIdx[numLink] = 0; linkLate[numLink] = lateS > 0.0 ? static_cast<int>(lateS) : 0; ++numLink; }
        }
        pendCount = 0;
        if (tr.playing && bus->hasSender()) {
            const double blockEnd = beatPos + n * beatInc, preBeats = preSamples * beatInc;
            for (int64_t b = curBar; b <= curBar + 1; ++b) {
                const BarHits& src = liveRing[b & 1].valid ? liveRing[b & 1] : liveRing[(b + 1) & 1];
                if (!src.valid) continue;
                for (int k = 0; k < src.count && numLink < 32; ++k) {
                    const double hp = 4.0 * static_cast<double>(b) + src.off[k];
                    const double t = hp - preBeats;
                    if (t >= beatPos && t < blockEnd) {
                        const double fr = std::floor((t - beatPos) / beatInc + 0.5);
                        const int at = fr < 0.0 ? 0 : (fr >= n ? n - 1 : static_cast<int>(fr));
                        linkIdx[numLink] = at; linkLate[numLink] = 0; ++numLink; ++livePredicted;
                        livePred[livePredPos] = hp; livePredPos = (livePredPos + 1) & 7;
                    }
                }
            }
        }
        for (int a = 1; a < numLink; ++a)
            for (int b = a; b > 0 && linkIdx[b] < linkIdx[b - 1]; --b) { std::swap(linkIdx[b], linkIdx[b - 1]); std::swap(linkLate[b], linkLate[b - 1]); }
    } else if (wasLive) wasLive = false;
    if (listen) {
        bus->listenerAlive();
        const double now = LinkBus::nowSec();
        if (!wasListen) { // just switched on: take hits from the last 250 ms (sender may have run first)
            std::fill(dly.begin(), dly.end(), 0.0f); dlyPos = 0; pendCount = 0;
            const uint64_t e = bus->end(); linkNext = e > LinkBus::kSize ? e - LinkBus::kSize : 0; linkSince = now - 0.25; wasListen = true;
        }
        if (tr.playing && beatPos < lastBlockPpq - 1.0e-6) pendCount = 0; // loop/jump: drop scheduled hits
        lastBlockPpq = beatPos;
        const uint64_t endIdx = bus->end();
        uint64_t idx = endIdx > LinkBus::kSize && linkNext < endIdx - LinkBus::kSize ? endIdx - LinkBus::kSize : linkNext;
        for (; idx < endIdx; ++idx) {
            LinkHit h;
            if (!bus->read(idx, h) || now - h.wallSec > 2.0 || h.wallSec < linkSince || pendCount >= 32) continue;
            pendPpq[pendCount++] = h.ppq; ++linkHits;
        }
        linkNext = endIdx;
        if (tr.playing) {
            const double preSamples = preMs * 0.001 * sr;
            int w = 0;
            for (int k = 0; k < pendCount; ++k) {
                const double fi = (pendPpq[k] - beatPos) / beatInc + linkLatency - preSamples;
                const double fr = std::floor(fi + 0.5); // nearest sample: stable for every block size
                if (fr < static_cast<double>(n)) {
                    if (numLink < 32 && fi > -0.5 * sr) { // older than 0.5 s late: ignore
                        const int at = fr <= 0.0 ? 0 : static_cast<int>(fr);
                        linkIdx[numLink] = at < n ? at : n - 1; linkLate[numLink] = fr < 0.0 ? static_cast<int>(-fr) : 0; ++numLink;
                    }
                } else pendPpq[w++] = pendPpq[k]; // still in the future
            }
            pendCount = w;
            for (int a = 1; a < numLink; ++a) // insertion sort by index (tiny)
                for (int b = a; b > 0 && linkIdx[b] < linkIdx[b - 1]; --b) { std::swap(linkIdx[b], linkIdx[b - 1]); std::swap(linkLate[b], linkLate[b - 1]); }
        } else pendCount = 0;
    } else if (wasListen) wasListen = false;
    // the listener's audio (and its grid) runs linkLatency samples behind the host timeline
    const double gridShift = listen ? linkLatency * beatInc : 0.0;
    const double offsetBeats = offsetBeatsBase - gridShift;

    // ---- Silence detection (-120 dBFS) ----
    constexpr float kSilence = 1.0e-6f;
    float inPeak = 0.f, scPeak = 0.f;
    for (int c = 0; c < nch; ++c) for (int i = 0; i < n; ++i) { const float a = std::fabs(io[c][i]); if (a > inPeak) inPeak = a; }
    for (int c = 0; c < nsc; ++c) for (int i = 0; i < n; ++i) { const float a = std::fabs(sc[c][i]); if (a > scPeak) scPeak = a; }
    const bool scActive = nsc > 0 && !(scPeak < kSilence); // NaN counts as active (then recovered)

    // Only after >= 50 ms of continuous silence: a lone zero sample (or a short gap) is not
    // silence, and this keeps output identical for every host block size on real material.
    const bool blockSilent = inPeak < kSilence && !scActive && numTrig == 0;
    silentRun = blockSilent ? silentRun + n : 0;
    if (blockSilent && silentRun >= silenceHoldSamples + (listen ? linkLatency : 0)) {
        // Fast path: nothing to shape. Advance clocks, let state rest, snap
        // smoothers to the end-of-block target (inaudible: the signal is silent).
        beatPos += n * beatInc;
        sampleCounter += static_cast<uint64_t>(n);
        if (sinceTrigger < (int64_t(1) << 40)) sinceTrigger += n;
        if (sinceAnyHit < (int64_t(1) << 40)) sinceAnyHit += n;
        detector.skipSilence(n);
        for (int c = 0; c < nch; ++c) { xover[c].reset(); specSplit[c].reset(); }
        kickSpec.resetFilters();
        specMix = specTarget;
        const float tm = (mode == Mode::Sidechain || mode == Mode::Midi) ? 1.f
                       : ((mode == Mode::Auto || mode == Mode::LinkListen || mode == Mode::LinkLive) && sinceAnyHit < presenceHold) ? 1.f : 0.f;
        trigMix = tm; gateMix = gateTarget; splitMix = splitTarget;
        const float eSync = readLut(table, syncPhase((beatPos + offsetBeats) / divBeats));
        const float eTrig = readLut(table, static_cast<float>(sinceTrigger) * invLenSamples);
        gate.reset(gateTargetAt(beatPos));
        float env = eSync + trigMix * (eTrig - eSync);
        env = env + gateMix * (gate.current() - env);
        gainLow.reset(1.f - dLow * (1.f - env));
        cutSm.reset(cutAt(beatPos) ? 0.f : 1.f);
        humSm.reset(1.f + gateMix * (humanAt(beatPos) - 1.f));
        gainHigh.reset(soloLow ? 0.f : 1.f - dHigh * (1.f - env));
        for (int b = 0; b < kSpecBands; ++b) gBand[b].reset(1.f - (b < 2 ? dLow : dHigh) * kickSpec.weight(b) * (1.f - env));
        if (gainOut) for (int i = 0; i < n; ++i) gainOut[i] = gainLow.current();
        if (gainHighOut) for (int i = 0; i < n; ++i) gainHighOut[i] = gainHigh.current();
        visuals.push({0.f, 0.f, 0.f, gainLow.current()});
        return;
    }

    // ---- Main per-sample loop ----
    int ti = 0, li = 0;
    const size_t L = static_cast<size_t>(linkLatency);
    for (int i = 0; i < n; ++i) {
        // 0. Link listener: audio runs linkLatency samples late (reported to the host)
        if (listen) {
            for (int c = 0; c < nch; ++c) {
                float& d = dly[static_cast<size_t>(c) * L + static_cast<size_t>(dlyPos)];
                const float in = io[c][i]; io[c][i] = d; d = in;
            }
            if (++dlyPos >= linkLatency) dlyPos = 0;
        }
        // 1. Triggers (sample accurate)
        bool fire = false, onset = false;
        float scMono = 0.f;
        if (scActive) {
            for (int c = 0; c < nsc; ++c) scMono += sc[c][i];
            scMono *= 1.0f / static_cast<float>(nsc);
            const float as = std::fabs(scMono); if (as > visSc) visSc = as;
            if (detector.process(scMono)) { onset = true; sinceAnyHit = 0; if (useSc) fire = true; }
        }
        while (ti < numTrig && trig[ti] <= i) { sinceAnyHit = 0; if (useMidi) fire = true; ++ti; }
        int late = 0;
        while (li < numLink && linkIdx[li] <= i) { sinceAnyHit = 0; fire = true; late = linkLate[li] > late ? linkLate[li] : late; visSc = 0.9f; ++li; }
        if (fire) sinceTrigger = late;

        // 2. Envelope sources
        // +1e-9 beat (~0.5 us): keeps sample-exact boundaries on the same side regardless of
        // how the host's ppq was rounded, so output is identical for every block size.
        const double beat = beatPos + i * beatInc + 1e-9;
        const float eSync = readLut(table, syncPhase((beat + offsetBeats) / divBeats));
        const float eTrig = readLut(table, static_cast<float>(sinceTrigger) * invLenSamples);
        const float eGate = gate.process(gateTargetAt(beat));
        if (grooveArmed.load(std::memory_order_acquire)) {
            const int64_t bar = static_cast<int64_t>(std::floor(beat * 0.25));
            if (grooveBarsSeen < 0) { grooveBarsSeen = 0; grooveLastBar = bar; }
            else if (bar != grooveLastBar) { grooveLastBar = bar; ++grooveBarsSeen; }
            if (grooveBarsSeen >= 1 && onset) { // start counting on the first full bar
                const double inBar = beat - 4.0 * static_cast<double>(bar);
                const int s16 = static_cast<int>(std::floor(inBar * 4.0 + 0.5)) & 15;  // nearest 1/16
                grooveHist[s16].fetch_add(1u, std::memory_order_relaxed);
            }
            if (grooveBarsSeen > grooveTarget) { grooveArmed.store(false, std::memory_order_release); grooveDone.store(true, std::memory_order_release); }
        }
        if (sinceTrigger < (int64_t(1) << 40)) ++sinceTrigger;
        if (sinceAnyHit < (int64_t(1) << 40)) ++sinceAnyHit;

        // 3. Source selection with click-free crossfades (AUTO = seamless switch)
        const float tmTarget = (mode == Mode::Sidechain || mode == Mode::Midi) ? 1.f
                             : ((mode == Mode::Auto || mode == Mode::LinkListen || mode == Mode::LinkLive) && sinceAnyHit < presenceHold) ? 1.f : 0.f;
        if (trigMix < tmTarget) { trigMix += mixStep; if (trigMix > tmTarget) trigMix = tmTarget; }
        else if (trigMix > tmTarget) { trigMix -= mixStep; if (trigMix < tmTarget) trigMix = tmTarget; }
        if (gateMix < gateTarget) { gateMix += mixStep; if (gateMix > gateTarget) gateMix = gateTarget; }
        else if (gateMix > gateTarget) { gateMix -= mixStep; if (gateMix < gateTarget) gateMix = gateTarget; }
        float env = eSync + trigMix * (eTrig - eSync);
        env = env + gateMix * (eGate - env);

        // 4. Gains through the 2 ms smoother
        // Smart cut-out (phrase drop): one 2 ms-smoothed multiplier; exactly 1 when off.
        const bool cutNow = cutAt(beat);
        const float hm = humSm.process(1.f + gateMix * (humanAt(beat) - 1.f));
        const float cg = cutSm.process(cutNow ? 0.f : 1.f) * hm;
        lastCut = cutNow;
        const float gL = gainLow.process(1.f - dLow * (1.f - env)) * cg;
        const float gH = gainHigh.process(soloLow ? 0.f : 1.f - dHigh * (1.f - env)) * (cutLows ? hm : cg);
        if (gainOut) gainOut[i] = gL;
        if (gainHighOut) gainHighOut[i] = gH;

        // 5. Audio: full-band gain, or LR4 split with per-band gains (20 ms crossfade between)
        if (splitMix < splitTarget) { splitMix += mixStep; if (splitMix > splitTarget) splitMix = splitTarget; }
        else if (splitMix > splitTarget) { splitMix -= mixStep; if (splitMix < splitTarget) splitMix = splitTarget; }
        if (specMix < specTarget) { specMix += mixStep; if (specMix > specTarget) specMix = specTarget; }
        else if (specMix > specTarget) { specMix -= mixStep; if (specMix < specTarget) specMix = specTarget; }
        const bool specRun = specMix > 0.0f;
        float gB[kSpecBands] = {1.f, 1.f, 1.f, 1.f};
        if (specRun)
            for (int b = 0; b < kSpecBands; ++b) gB[b] = gBand[b].process(1.f - (b < 2 ? dLow : dHigh) * kickSpec.weight(b) * (1.f - env)) * ((b < 2 || !cutLows) ? cg : hm);
        // spectral blend for one channel (the learner listens to the sidechain only)
        if (specRun && scActive) kickSpec.process(scMono, onset);
        auto specBlend = [&](int c, float x, float y) noexcept {
            if (!specRun) return y;
            float bands[kSpecBands];
            specSplit[c].process(x, bands);
            const float ys = bands[0] * gB[0] + bands[1] * gB[1] + bands[2] * gB[2] + bands[3] * gB[3];
            return specMix >= 1.0f ? ys : y + specMix * (ys - y);
        };
        float outPk = 0.f, xPk = 0.f, xSq = 0.f, ySq = 0.f;
        if (specMix >= 1.0f && specTarget >= 1.0f) { // fully spectral: skip the normal path entirely
            for (int c = 0; c < nch; ++c) {
                const float x = io[c][i];
                float bands[kSpecBands];
                specSplit[c].process(x, bands);
                const float y = bands[0] * gB[0] + bands[1] * gB[1] + bands[2] * gB[2] + bands[3] * gB[3];
                io[c][i] = y;
                xSq += x * x; ySq += y * y;
                const float ax = std::fabs(x); if (ax > xPk) xPk = ax;
                const float ay = std::fabs(y); if (ay > outPk) outPk = ay;
            }
        } else if (splitMix <= 0.0f) {
            for (int c = 0; c < nch; ++c) {
                const float x = io[c][i];
                const float y = specBlend(c, x, x * gL);
                io[c][i] = y;
                xSq += x * x; ySq += y * y;
                const float ax = std::fabs(x); if (ax > xPk) xPk = ax;
                const float ay = std::fabs(y); if (ay > outPk) outPk = ay;
            }
        } else {
            for (int c = 0; c < nch; ++c) {
                const float x = io[c][i];
                float lo, hi;
                xover[c].process(x, lo, hi);
                const float split = lo * gL + hi * gH;
                const float y = specBlend(c, x, (splitMix >= 1.0f) ? split : x * gL + splitMix * (split - x * gL));
                io[c][i] = y;
                xSq += x * x; ySq += y * y;
                const float ax = std::fabs(x); if (ax > xPk) xPk = ax;
                const float ay = std::fabs(y); if (ay > outPk) outPk = ay;
            }
            if (splitMix <= 0.0f) for (int c = 0; c < nch; ++c) xover[c].reset(); // restart clean next time
        }

        if (specRun) specPrimed = true;
        else if (specPrimed) { // left the spectral path: restart it clean next time
            for (int c = 0; c < nch; ++c) specSplit[c].reset();
            for (auto& gb : gBand) gb.reset(1.0f);
            specPrimed = false;
        }

        // 5b. Auto gain (headroom): loudness match capped by peak, slow glide, -3..+6 dB.
        float outPkAg = outPk;
        { const float ih = 1.0f / hm; ySq *= ih * ih; outPkAg *= ih; } // auto gain sees the un-humanized level
        if (cg > 0.999f * hm) { // a phrase drop is intentional: don't let auto gain chase it
            agMsIn += agMsCoef * (xSq - agMsIn);
            agMsOut += agMsCoef * (ySq - agMsOut);
        }
        // peak hold (3 s) then release, so a peak every beat/bar is never forgotten in between
        if (xPk >= agPkIn) { agPkIn = xPk; agHoldIn = agHoldSamples; } else if (agHoldIn > 0) --agHoldIn; else agPkIn *= agPkDecay;
        if (outPkAg >= agPkOut) { agPkOut = outPkAg; agHoldOut = agHoldSamples; } else if (agHoldOut > 0) --agHoldOut; else agPkOut *= agPkDecay;
        if ((sampleCounter++ & 31u) == 0u) {
            if (!autoGainOn) agTarget = 1.0f;
            else if (agWarm >= agHoldSamples && agMsIn > 1.0e-10f && agMsOut > 1.0e-10f && agPkOut > 1.0e-6f) {
                float t = std::sqrt(agMsIn / agMsOut);
                const float pk = agPkIn / agPkOut;
                if (pk < t) t = pk;
                if (t > 1.0f) { const float safe = 0.98f * pk; t = safe < 1.0f ? 1.0f : (safe < t ? safe : t); } // boost keeps 0.18 dB margin
                agTarget = t < 0.70794578f ? 0.70794578f : (t > 1.99526231f ? 1.99526231f : t);
            }
        }
        if (agWarm < agHoldSamples && xPk > 1.0e-6f) ++agWarm; // stats need one full hold window of signal
        agGain += (agTarget < agGain ? agFall : agSmooth) * (agTarget - agGain); // fast down, slow up
        if (std::fabs(agGain - agTarget) < 1.0e-7f) agGain = agTarget;
        if (agGain != 1.0f) {
            for (int c = 0; c < nch; ++c) io[c][i] *= agGain;
            outPk *= agGain;
        }

        // 6. Downsampled visual frames (lock-free, drop if GUI is slow)
        visOut = outPk > visOut ? outPk : visOut;
        visIn = xPk > visIn ? xPk : visIn;
        if (++visCount >= 64) {
            visuals.push({visIn, visSc, visOut, gL});
            visCount = 0; visOut = visIn = visSc = 0.f;
        }
    }
    beatPos += n * beatInc;
    recoverIfNonFinite();
}

} // namespace manna

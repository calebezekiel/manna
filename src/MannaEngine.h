// MANNA DSP core - the engine.
//
// Framework-free C++17 so it can drop into the shared 316 plugin core (OMEGA)
// or a thin JUCE 8 AudioProcessor. The JUCE adapter maps:
//   AudioPlayHead::PositionInfo -> TransportInfo
//   MidiBuffer note-ons         -> triggerOffsets[]
//   APVTS parameters            -> EngineParams atomics (message/any thread)
//   Curve editor / presets      -> setCurve()  (message thread)
//
// THREADING CONTRACT
//   prepare(), setCurve(), requestAutoFit(), pollAutoFit(), popVisual(): message thread.
//   process(): audio thread. No allocation, no locks, no blocking, no I/O.
//   params(): atomics, any thread.
//
// SIGNAL FLOW (per sample, see process())
//   envelope source  : Sync LFO (LUT @ host beat phase + pre-duck)
//                      Trigger (LUT @ time since sidechain/MIDI hit)
//                      Gate (step pattern with attack/release)
//   AUTO             : 20 ms crossfade Sync <-> Trigger when a sidechain/MIDI
//                      hit has been seen in the last 2 s
//   gains            : gLow = 1 - depth*lowDepth*(1-env), gHigh likewise,
//                      each through a 2 ms one-pole smoother (anti-click)
//   audio            : equal band depths -> x*gain (transparent, no crossover)
//                      else LR4 split -> low*gLow + high*gHigh (Solo Low mutes high)
//                      20 ms crossfade between the two paths
// Shaping gains are always <= 1. Auto gain (default on) then trims level slowly
// (-3..+6 dB) toward the dry RMS, capped so long-term output peak <= dry peak.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include "Crossover.h"
#include "EnvelopeLUT.h"
#include "Smoother.h"
#include "SpscFifo.h"
#include "TriggerDetector.h"
#include "Spectral.h"
#include "LinkBus.h"
#include <vector>
#include <climits>

namespace manna {

constexpr int kMaxChannels = 8;

// LinkListen: ducks to kicks published over the COVENANT link (no routing; adds linkLatencySamples()).
// LinkSend: passes audio untouched and publishes the kicks it hears to the link.
// LinkLive: zero latency; predicts the kick from the last bars it heard over the link (for live looping).
enum class Mode : int { Sync = 0, Sidechain = 1, Midi = 2, Auto = 3, Gate = 4, LinkListen = 5, LinkSend = 6, LinkLive = 7 };
// Appended values only (saved states store the index).
enum class Division : int { Quarter = 0, Eighth, Sixteenth, DottedEighth, Half, Bar, ThirtySecond,
                            QuarterTriplet, EighthTriplet, SixteenthTriplet, TwoBars };
constexpr int kNumDivisions = 11;

double divisionBeats(Division d) noexcept;

struct TransportInfo {
    bool hasTempo = false;      // host supplied a tempo
    bool playing = false;       // host transport running (ppq valid)
    double bpm = 120.0;
    double ppqAtBlockStart = 0.0;
};

struct EngineParams {
    std::atomic<int>   mode{static_cast<int>(Mode::Auto)};
    std::atomic<int>   division{static_cast<int>(Division::Quarter)};
    std::atomic<float> depth{1.0f};          // master 0..1
    std::atomic<float> lowDepth{1.0f};       // 0..1
    std::atomic<float> highDepth{0.5f};      // 0..1
    std::atomic<float> crossoverHz{150.0f};
    std::atomic<bool>  soloLow{false};
    std::atomic<float> lengthMs{0.0f};       // 0 = one full division; else envelope plays over this time (Auto-Fit writes it)
    std::atomic<bool>  autoPreDuck{true};    // ~3 ms early when the low band ducks hard
    std::atomic<float> userOffsetMs{0.0f};   // -20..+20 ms, positive = earlier
    std::atomic<float> scThresholdDb{-40.0f};
    std::atomic<bool>  kickFocus{true};
    // Gate
    std::atomic<uint32_t> gatePattern{0xAAAAu}; // bit i = step i open
    std::atomic<int>   gateSteps{16};            // 1..32
    std::atomic<int>   gateDivision{static_cast<int>(Division::Sixteenth)};
    std::atomic<float> gateAttackMs{1.0f};
    std::atomic<float> gateReleaseMs{10.0f};
    // Headroom (316 rule): slow auto gain that keeps level consistent with the dry
    // input but never lets the long-term output peak exceed the dry peak.
    std::atomic<bool>  autoGain{true};
    // Spectral ducking: duck each of 4 bands by how much of it the kick owns (learned from the sidechain).
    std::atomic<bool>  spectral{false};
    // Swing 0..1: every second division (and gate step) lands later; 1 = offbeat at 75% of the pair.
    std::atomic<float> swing{0.0f};
    // Gate step volumes 0..1 and humanize 0..1 (deterministic per-step level/timing drift).
    std::atomic<float> gateLevel[32];
    std::atomic<float> gateHumanize{0.0f};
    // Smart cut-outs: drop out the last cutBeats of every cutBars bars (4/4). 0 = off.
    std::atomic<int>   cutBars{0};
    std::atomic<float> cutBeats{1.0f};
    std::atomic<int>   cutStyle{0};              // 0 = mute, 1 = kill lows (below the crossover)
    EngineParams() noexcept { for (auto& l : gateLevel) l.store(1.0f, std::memory_order_relaxed); }
};

struct VisualFrame { float inPeak, scPeak, outPeak, gainLow; }; // one per 64 samples

class MannaEngine {
public:
    MannaEngine();
    void prepare(double sampleRate, int maxBlockSize, int numChannels) noexcept;
    void reset() noexcept;

    EngineParams& params() noexcept { return p; }
    const EngineParams& params() const noexcept { return p; }
    void setCurve(const CurveSpec& spec) noexcept;   // message thread
    void requestAutoFit(int hits = 4) noexcept { detector.requestAutoFit(hits); }
    bool pollAutoFit(AutoFitResult& r) noexcept { return detector.pollAutoFit(r); }
    bool autoFitBusy() const noexcept { return detector.autoFitBusy(); }
    bool popVisual(VisualFrame& f) noexcept { return visuals.pop(f); }

    // Audio thread. io: numChannels in-place buffers. sidechain may be null.
    // triggerOffsets: sorted sample offsets of MIDI note-ons in this block.
    // gainOut / gainHighOut (optional, n floats): smoothed band gains, for tests/metering.
    void process(float* const* io, int numChannels,
                 const float* const* sidechain, int numSidechainChannels,
                 int numSamples, const TransportInfo& transport,
                 const int* triggerOffsets = nullptr, int numTriggers = 0,
                 float* gainOut = nullptr, float* gainHighOut = nullptr) noexcept;

    // Test hooks
    void setCpuDenormalGuard(bool on) noexcept { cpuDenormalGuard = on; }
    bool hasSubnormalState() const noexcept;
    float preDuckMsInUse() const noexcept { return lastPreDuckMs; }
    float spectralWeight(int band) const noexcept { return kickSpec.weight(band); }
    int spectralHits() const noexcept { return kickSpec.hitsLearned(); }
    // COVENANT link
    int linkLatencySamples() const noexcept { return linkLatency; }   // reported only in LinkListen mode
    void setLinkBus(LinkBus* b) noexcept { bus = b ? b : &LinkBus::shared(); } // tests use a private bus
    LinkBus& linkBus() const noexcept { return *bus; }
    int linkHitsReceived() const noexcept { return linkHits; }
    int linkPredictedFires() const noexcept { return livePredicted; }
    // Groove learning (message thread arms, audio thread counts sidechain onsets per 1/16 of the bar).
    void startGrooveLearn(int bars) noexcept;
    bool grooveBusy() const noexcept { return grooveArmed.load(std::memory_order_acquire); }
    bool pollGroove(uint32_t* hist16) noexcept;          // true once, when learning finished
    bool cutActive() const noexcept { return lastCut; }

private:
    void recoverIfNonFinite() noexcept;

    EngineParams p;
    LutTripleBuffer lut;
    LR4Crossover xover[kMaxChannels];
    TriggerDetector detector;
    OnePoleSmoother gainLow, gainHigh, cutSm, humSm;
    std::atomic<uint32_t> grooveHist[16] = {};
    std::atomic<bool> grooveArmed{false}, grooveDone{false};
    struct BarHits { float off[16]; int count = 0; bool valid = false; };
    BarHits liveRing[2], liveBuild; int64_t liveBuildBar = INT64_MIN; double livePred[8] = {}; int livePredPos = 0; int livePredicted = 0; bool wasLive = false;
    int grooveTarget = 2, grooveBarsSeen = -1; int64_t grooveLastBar = 0; bool lastCut = false;
    SpectralSplit specSplit[kMaxChannels];
    KickSpectrum kickSpec;
    OnePoleSmoother gBand[kSpecBands];
    float specMix = 0.0f;
    // COVENANT link state
    LinkBus* bus = &LinkBus::shared();
    int linkLatency = 1024, dlyPos = 0, linkHits = 0;
    std::vector<float> dly;                 // kMaxChannels * linkLatency, allocated in prepare()
    uint64_t linkNext = 0;
    double pendPpq[32] {}; int pendCount = 0;
    double lastBlockPpq = -1.0e18, linkSince = 0.0;
    bool wasListen = false;
    bool specPrimed = false;
    AttackReleaseSmoother gate;
    SpscFifo<VisualFrame, 1024> visuals;

    double sr = 48000.0;
    double beatPos = 0.0;          // internal musical clock (beats)
    int64_t sinceTrigger = int64_t(1) << 40;     // samples since last applied trigger
    int64_t sinceAnyHit = int64_t(1) << 40;      // samples since any SC/MIDI hit (AUTO presence)
    float trigMix = 0.0f, gateMix = 0.0f, splitMix = 1.0f, mixStep = 0.0f;
    int64_t presenceHold = 96000;
    int64_t silentRun = 0, silenceHoldSamples = 2400;
    bool cpuDenormalGuard = true;
    float lastPreDuckMs = 0.0f;
    // auto gain state (per-sample stats, target refreshed every 32 samples of a global counter
    // so the result is identical for every host block size)
    float agMsIn = 0, agMsOut = 0, agPkIn = 0, agPkOut = 0, agTarget = 1, agGain = 1;
    float agMsCoef = 0, agPkDecay = 0, agSmooth = 0;
    int agHoldSamples = 0, agHoldIn = 0, agHoldOut = 0, agWarm = 0;
    float agFall = 0;
    uint64_t sampleCounter = 0;
public:
    float autoGainDb() const noexcept { return 20.0f * std::log10(agGain); }
private:
    // visual accumulators
    int visCount = 0; float visIn = 0, visSc = 0, visOut = 0;
};

} // namespace manna

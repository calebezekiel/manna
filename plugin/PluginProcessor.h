// MANNA plugin layer (JUCE 8). Thin by design: all DSP lives in ../src (framework-free
// MannaEngine), so this file can later move onto the shared 316 core with no DSP changes.
//
// WHERE THINGS LIVE
//   Parameters (APVTS)          -> createLayout(), pushed to EngineParams atomics each block
//   Curve points, gate pattern,
//   preset index, UI size/view  -> ValueTree properties in the saved state
//   Sidechain bus / MIDI / host  -> processBlock() -> MannaEngine::process()
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "MannaEngine.h"
#include "Presets.h"
#include "Shapes.h"
#include "GatePatterns.h"
#include "Smoother.h"

class MannaProcessor : public juce::AudioProcessor, private juce::AsyncUpdater,
                       private juce::AudioProcessorValueTreeState::Listener {
public:
    MannaProcessor();
    ~MannaProcessor() override;

    // AudioProcessor
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "MANNA"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return manna::kNumPresets; }
    int getCurrentProgram() override { return currentPreset.load(); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;
    void getSoundState(juce::MemoryBlock&);       // message thread: state without UI size (undo/redo)
    void setSoundState(const juce::MemoryBlock&);

    // Message-thread API for the editor
    juce::AudioProcessorValueTreeState apvts;
    manna::MannaEngine& engine() noexcept { return eng; }
    std::vector<manna::CurvePoint> getCurvePoints() const;
    void setCurvePoints(const std::vector<manna::CurvePoint>& pts);
    void applyShape(int index); // message thread: one-click shape from the gallery
    float getCurveTension() const { return curveTension; }
    uint32_t getGatePattern() const { return static_cast<uint32_t>(gatePattern.load()); }
    void setGatePattern(uint32_t pattern);
    float getGateLevel(int step) const;          // 0..1, 32 steps
    void setGateLevel(int step, float level);
    void applyGatePattern(int index);            // message thread: factory pattern (mask, steps, division, volumes)
    void randomizeGate();
    void startGrooveLearn(bool cutOnHits);       // listens to the sidechain drums for 2 bars
    bool grooveBusy() const { return eng.grooveBusy(); }
    bool finishGrooveIfReady();                  // message thread (editor timer): builds the gate from the groove                        // message thread: musical random pattern at the current length
    void setParamPlain(const char* id, float plain);
    void startAutoFit() { eng.requestAutoFit(4); }
    bool autoFitBusy() const { return eng.autoFitBusy(); }
    bool pollAutoFitAndApply(manna::AutoFitResult& r);   // writes Length + Crossover params
    bool sidechainConnected() const noexcept { return scConnected.load(); }

    // UI size / view, persisted in the state
    double uiScale = 1.0;
    bool uiExpanded = false;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    // COVENANT Listen reports its link latency to the host; other modes report 0.
    void updateLatency();
    void handleAsyncUpdate() override { updateLatency(); }
    void parameterChanged(const juce::String&, float) override { triggerAsyncUpdate(); }
    void pushCurveToEngine();
    void syncGatePatternToEngine() { eng.params().gatePattern.store(static_cast<uint32_t>(gatePattern.load())); }

    manna::MannaEngine eng;
    juce::SpinLock curveLock; // message/host threads only; never taken on the audio thread
    std::vector<manna::CurvePoint> curve;
    float curveTension = 0.0f;
    std::atomic<int> gatePattern{0xAAAA};
    std::atomic<int> currentPreset{1};
    std::atomic<bool> scConnected{false};
    std::array<int, 512> midiOffsets{};

    // cached raw parameter pointers (lock-free reads on the audio thread)
    std::atomic<float>* pMode = nullptr; std::atomic<float>* pDivision = nullptr;
    std::atomic<float>* pDepth = nullptr; std::atomic<float>* pLow = nullptr; std::atomic<float>* pHigh = nullptr;
    std::atomic<float>* pXover = nullptr; std::atomic<float>* pSolo = nullptr; std::atomic<float>* pLength = nullptr;
    std::atomic<float>* pPreDuck = nullptr; std::atomic<float>* pOffset = nullptr; std::atomic<float>* pThresh = nullptr;
    std::atomic<float>* pKickFocus = nullptr; std::atomic<float>* pGateSteps = nullptr; std::atomic<float>* pGateDiv = nullptr;
    std::atomic<float>* pGateAtk = nullptr; std::atomic<float>* pGateRel = nullptr; std::atomic<float>* pAutoGain = nullptr; std::atomic<float>* pOutput = nullptr; std::atomic<float>* pSpectral = nullptr; std::atomic<float>* pSwing = nullptr; std::atomic<float>* pGateHuman = nullptr; std::atomic<float>* pCutEvery = nullptr; std::atomic<float>* pCutLen = nullptr; std::atomic<float>* pCutStyle = nullptr; bool grooveInverse = false;
    manna::OnePoleSmoother outSmoother;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MannaProcessor)
};

// Mode choice order in the UI/parameter (differs from engine enum order on purpose: AUTO first).
namespace mannaui {
inline const juce::StringArray& modeNames() { static juce::StringArray a{"AUTO SYNC", "SIDECHAIN", "MIDI", "SYNC", "GATE", "COVENANT LISTEN", "COVENANT SEND", "COVENANT LIVE"}; return a; }
inline manna::Mode modeFromIndex(int i) {
    static const manna::Mode m[] = {manna::Mode::Auto, manna::Mode::Sidechain, manna::Mode::Midi, manna::Mode::Sync, manna::Mode::Gate,
                                    manna::Mode::LinkListen, manna::Mode::LinkSend, manna::Mode::LinkLive};
    return m[juce::jlimit(0, 7, i)];
}
inline int indexFromMode(manna::Mode m) {
    switch (m) { case manna::Mode::Auto: return 0; case manna::Mode::Sidechain: return 1; case manna::Mode::Midi: return 2;
                 case manna::Mode::Sync: return 3; case manna::Mode::Gate: return 4;
                 case manna::Mode::LinkListen: return 5; case manna::Mode::LinkSend: return 6; case manna::Mode::LinkLive: return 7; }
    return 0;
}
inline const juce::StringArray& divisionNames() { static juce::StringArray a{"1/4", "1/8", "1/16", "1/8D", "1/2", "1 BAR", "1/32", "1/4T", "1/8T", "1/16T", "2 BARS"}; return a; }
}

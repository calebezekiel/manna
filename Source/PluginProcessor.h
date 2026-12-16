#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include "OmegaDSP.h"
#include "link/OmegaLink.h"

// Values the audio thread publishes for the interface (lock-free, relaxed atomics).
struct OmegaMeters
{
    std::atomic<float> momentary { -70 }, shortTerm { -70 }, integrated { -70 }, inputLufs { -70 };
    std::atomic<float> autoGainDb { 0 }, grDb { 0 }, trimDb { 0 }, programLufs { -70 };
    std::atomic<bool>  atBudget { false };
    std::atomic<float> peakIn { 0 }, peakOut { 0 };   // max since the interface last read them
    std::atomic<int>   riderState { 0 };
    std::atomic<bool>  resetIntegrated { false };     // set by the interface, honoured by the audio thread
};

class OmegaAudioProcessor : public juce::AudioProcessor
{
public:
    OmegaAudioProcessor();
    ~OmegaAudioProcessor() override;
    void setNonRealtime (bool isNonRealtime) noexcept override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OMEGA"; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    std::atomic<int> currentProgram { 0 };    // factory preset in use, -1 = a user preset or edited state
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    juce::AudioProcessorValueTreeState apvts;
    OmegaMeters meters;

    // Output samples for the spectrum display (single producer / single consumer, lock-free).
    static constexpr int fifoSize = 16384;
    juce::AbstractFifo specFifo { fifoSize };
    std::array<float, (size_t) fifoSize> specBuf {}, preEqSpecBuf {};

    // Stereo pairs (every 4th sample) for the stereo-imaging scope.
    static constexpr int scopeSize = 4096;
    juce::AbstractFifo scopeFifo { scopeSize };
    std::array<float, (size_t) scopeSize * 2> scopeBuf {};
    int scopePhase = 0;

    const omega::Engine& getEngine() const { return engine; }

    // ALPHA - OMEGA link (message thread / link worker only; never touches the audio path). Saved with the session.
    omega::link::Client link;
    void setLinkEnabled (bool on) { link.enabled.store (on); }
    void setLinkGroup (int g)     { link.group.store (juce::jlimit (1, covenant::kMaxGroups, g)); }

private:
    void readParams();
    void publish (int numSamples);

    omega::Engine engine;
    juce::AudioParameterBool* bypassParam = nullptr;
    std::atomic<float>* pAuto = nullptr; std::atomic<float>* pTarget = nullptr; std::atomic<float>* pInput = nullptr;
    std::atomic<float>* pCeiling = nullptr; std::atomic<float>* pOutput = nullptr; std::atomic<float>* pBypass = nullptr;
    std::atomic<float>* pMode = nullptr; std::atomic<float>* pTone = nullptr; std::atomic<float>* pClarity = nullptr; std::atomic<float>* pGlory = nullptr;
    std::array<std::atomic<float>*, 4> pEq {};
    std::array<std::atomic<float>*, 5> pComp {};
    std::atomic<float>* pTrA = nullptr; std::atomic<float>* pTrS = nullptr;
    std::atomic<float>* pWidth = nullptr; std::atomic<float>* pPan = nullptr; std::atomic<float>* pSwap = nullptr;
    std::array<std::atomic<float>*, 6> pOn {};
    std::array<std::atomic<float>*, 4> pEqF {};
    std::array<std::atomic<float>*, 2> pEqQ {};   // eq, comp, transient, stereo, saturation, limiter
    std::atomic<float>* pSatDrive = nullptr; std::atomic<float>* pSatType = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmegaAudioProcessor)
};

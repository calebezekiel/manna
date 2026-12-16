#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

using APVTS = juce::AudioProcessorValueTreeState;

APVTS::ParameterLayout OmegaAudioProcessor::createLayout()
{
    using namespace juce;
    APVTS::ParameterLayout l;
    auto db = [] (int decimals, const char* unit)
    {
        return AudioParameterFloatAttributes().withStringFromValueFunction ([decimals, unit] (float v, int)
        {
            return (v > 0.0f ? "+" : "") + String (v, decimals) + " " + unit;
        }).withLabel (unit);
    };
    l.add (std::make_unique<AudioParameterBool>  (ParameterID { "autogain", 1 }, "Auto Gain", true));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "target", 1 }, "Target",
                                                  NormalisableRange<float> (-16.0f, -6.0f, 0.1f), omega::factoryPresets[0].target, db (1, "LUFS")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "input", 1 }, "Input",
                                                  NormalisableRange<float> (-12.0f, 24.0f, 0.1f), 0.0f, db (1, "dB")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "ceiling", 1 }, "Ceiling",
                                                  NormalisableRange<float> (-3.0f, -0.1f, 0.1f), omega::defaultCeilingDb, db (1, "dBTP")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                                                  NormalisableRange<float> (-12.0f, 0.0f, 0.1f), 0.0f, db (1, "dB")));
    l.add (std::make_unique<AudioParameterBool>  (ParameterID { "bypass", 1 }, "Bypass", false));

    // Suite modules (expanded deck and compact strip). IDs must never change once shipped.
    auto fl = [&l] (const char* id, const char* name, float lo, float hi, float step, float def, AudioParameterFloatAttributes a, float skewCentre = 0.0f)
    {
        def = omega::presetValue (omega::factoryPresets[0], id, def);   // defaults = the Universal preset
        NormalisableRange<float> r (lo, hi, step);
        if (skewCentre != 0.0f) r.setSkewForCentre (skewCentre);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, a));
    };
    auto unit = [] (int decimals, const char* u, bool sign)
    {
        return AudioParameterFloatAttributes().withStringFromValueFunction ([decimals, u, sign] (float v, int)
        {
            return (sign && v > 0.04f ? "+" : "") + String (v, decimals) + u;
        });
    };
    fl ("eqLow",  "EQ Low",  -12, 12, 0.1f, 0, db (1, "dB"));
    fl ("eqMid",  "EQ Mid",  -12, 12, 0.1f, 0, db (1, "dB"));
    fl ("eqHigh", "EQ High", -12, 12, 0.1f, 0, db (1, "dB"));
    fl ("eqAir",  "EQ Air",  -12, 12, 0.1f, 0, db (1, "dB"));
    auto hz = [] (float v, int) { return v >= 1000.0f ? String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz" : String (roundToInt (v)) + " Hz"; };
    fl ("eqLowF",  "EQ Low Freq",  30, 400, 1, 100, AudioParameterFloatAttributes().withStringFromValueFunction (hz), 100);
    fl ("eqMidF",  "EQ Mid Freq",  150, 6000, 1, 1000, AudioParameterFloatAttributes().withStringFromValueFunction (hz), 1000);
    fl ("eqHighF", "EQ High Freq", 1500, 12000, 1, 4500, AudioParameterFloatAttributes().withStringFromValueFunction (hz), 4500);
    fl ("eqAirF",  "EQ Air Freq",  6000, 20000, 1, 14000, AudioParameterFloatAttributes().withStringFromValueFunction (hz), 12000);
    fl ("eqMidQ",  "EQ Mid Q",  0.3f, 4.0f, 0.01f, 0.7f, unit (2, "", false), 1.0f);
    fl ("eqHighQ", "EQ High Q", 0.3f, 4.0f, 0.01f, 0.8f, unit (2, "", false), 1.0f);
    fl ("compThresh",  "Comp Threshold", -40, 0, 0.1f, -18, db (1, "dB"));
    fl ("compRatio",   "Comp Ratio", 1, 10, 0.1f, 2, unit (1, ":1", false), 3.0f);
    fl ("compAmount",  "Compression", 0, 100, 0.1f, 0, unit (0, " %", false));
    fl ("compAttack",  "Comp Attack", 0.1f, 100, 0.1f, 10, unit (1, " ms", false), 10.0f);
    fl ("compRelease", "Comp Release", 10, 1000, 1, 100, unit (0, " ms", false), 100.0f);
    fl ("trAttack",  "Transient Attack",  -100, 100, 0.1f, 0, unit (1, " %", true));
    fl ("trSustain", "Transient Sustain", -100, 100, 0.1f, 0, unit (1, " %", true));
    fl ("width", "Width", 0, 200, 1, 100, unit (0, " %", false));
    fl ("pan",   "Pan", -100, 100, 1, 0, AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
        { return std::abs (v) < 0.5f ? String ("C") : (v < 0 ? "L" : "R") + String (std::abs (v), 0); }));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "swap", 1 }, "Swap L/R", false));
    fl ("satDrive", "Saturation", 0, 100, 0.1f, 0, unit (1, " %", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "satType", 1 }, "Saturation Type", StringArray { "Tube", "Tape", "Transform" }, omega::factoryPresets[0].satType));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "limOn", 1 }, "Limiter On", true));
    for (auto* m : { "eqOn", "compOn", "trOn", "stereoOn", "satOn" })   // module power buttons
        l.add (std::make_unique<AudioParameterBool> (ParameterID { m, 1 },
            String (m).dropLastCharacters (2).replace ("eq", "EQ").replace ("comp", "Compressor").replace ("tr", "Transient").replace ("stereo", "Stereo").replace ("sat", "Saturation") + " On", true));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Master", "Limiter" }, 0));
    fl ("tone",    "Tone",    -100, 100, 1, 0, unit (0, "", true));
    fl ("clarity", "Clarity", 0, 100, 1, 0, unit (0, " %", false));
    // GLORY (Caleb, 2026-12-12): the center knob. One move makes the whole master bigger (see readParams).
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "glory", 1 }, "Glory", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, unit (0, " %", false)));
    return l;
}

OmegaAudioProcessor::OmegaAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "OMEGA", createLayout())
{
    pAuto    = apvts.getRawParameterValue ("autogain");
    pTarget  = apvts.getRawParameterValue ("target");
    pInput   = apvts.getRawParameterValue ("input");
    pCeiling = apvts.getRawParameterValue ("ceiling");
    pOutput  = apvts.getRawParameterValue ("output");
    pBypass  = apvts.getRawParameterValue ("bypass");
    pMode    = apvts.getRawParameterValue ("mode");
    pTone    = apvts.getRawParameterValue ("tone");
    pClarity = apvts.getRawParameterValue ("clarity");
    pGlory   = apvts.getRawParameterValue ("glory");
    pEq      = { apvts.getRawParameterValue ("eqLow"), apvts.getRawParameterValue ("eqMid"),
                 apvts.getRawParameterValue ("eqHigh"), apvts.getRawParameterValue ("eqAir") };
    pComp    = { apvts.getRawParameterValue ("compThresh"), apvts.getRawParameterValue ("compRatio"), apvts.getRawParameterValue ("compAmount"),
                 apvts.getRawParameterValue ("compAttack"), apvts.getRawParameterValue ("compRelease") };
    pTrA     = apvts.getRawParameterValue ("trAttack");
    pTrS     = apvts.getRawParameterValue ("trSustain");
    pWidth   = apvts.getRawParameterValue ("width");
    pPan     = apvts.getRawParameterValue ("pan");
    pSwap    = apvts.getRawParameterValue ("swap");
    pSatDrive = apvts.getRawParameterValue ("satDrive");
    pSatType  = apvts.getRawParameterValue ("satType");
    pEqF = { apvts.getRawParameterValue ("eqLowF"), apvts.getRawParameterValue ("eqMidF"), apvts.getRawParameterValue ("eqHighF"), apvts.getRawParameterValue ("eqAirF") };
    pEqQ = { apvts.getRawParameterValue ("eqMidQ"), apvts.getRawParameterValue ("eqHighQ") };
    pOn = { apvts.getRawParameterValue ("eqOn"), apvts.getRawParameterValue ("compOn"), apvts.getRawParameterValue ("trOn"),
            apvts.getRawParameterValue ("stereoOn"), apvts.getRawParameterValue ("satOn"), apvts.getRawParameterValue ("limOn") };
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter ("bypass"));
    engine.prepare (44100.0);
    setLatencySamples (engine.latency());
    omega::link::Hub::get().add (&link);   // joins link group 1 (ALPHA tracks find this OMEGA there)
}

OmegaAudioProcessor::~OmegaAudioProcessor()
{
    omega::link::Hub::get().remove (&link);
}

void OmegaAudioProcessor::setNonRealtime (bool isNonRealtime) noexcept
{
    link.nonRealtime.store (isNonRealtime);   // offline bounce: hold every suggestion, so the bounce = what was latched
    AudioProcessor::setNonRealtime (isNonRealtime);
}

bool OmegaAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void OmegaAudioProcessor::readParams()
{
    omega::EngineParams p;
    p.autoGain   = pAuto->load() > 0.5f;
    p.targetLufs = pTarget->load();
    p.inputDb    = pInput->load();
    p.ceilingDb  = pCeiling->load();
    p.outputDb   = pOutput->load();
    p.bypass     = pBypass->load() > 0.5f;
    p.suite      = pMode->load() < 0.5f;
    for (int k = 0; k < 4; ++k) p.eqDb[(size_t) k] = pEq[(size_t) k]->load();
    for (int k = 0; k < 4; ++k) p.eqFreq[(size_t) k] = pEqF[(size_t) k]->load();
    p.eqQ = { 0.0f, pEqQ[0]->load(), pEqQ[1]->load(), 0.0f };
    const float tone = pTone->load() / 100.0f;
    p.eqDb[4] = -3.0f * tone;                        // TONE: warmer to the left, brighter to the right
    p.eqDb[5] =  3.0f * tone;
    p.eqDb[6] =  4.0f * pClarity->load() / 100.0f;   // CLARITY: presence lift
    p.trAttack = pTrA->load(); p.trSustain = pTrS->load();
    p.widthPct = pWidth->load(); p.panPct = pPan->load(); p.swap = pSwap->load() > 0.5f;
    p.satDrive = pSatDrive->load(); p.satType = (int) std::lround (pSatType->load());
    p.comp = { pComp[0]->load(), pComp[1]->load(), pComp[2]->load(), pComp[3]->load(), pComp[4]->load() };
    // GLORY: one knob pushes the whole master at once, in balance: warmth and air (smile curve), presence, punch,
    // glue, harmonic warmth, width and loudness. Each push stays modest so the limiter and auto gain keep it clean.
    // It works in Master mode only (Limiter mode stays the frozen 0.1 engine) and through the modules that are on.
    if (const float gl = juce::jlimit (0.0f, 1.0f, pGlory->load() / 100.0f); gl > 0.0f && p.suite)
    {
        p.eqDb[4] += 0.8f * gl;                                   // warmth (low shelf)
        p.eqDb[5] += 2.0f * gl;                                   // brightness (high shelf)
        p.eqDb[3] += 2.5f * gl;                                   // air (the 14 kHz silk band; follows the EQ's power button)
        p.eqDb[6] += 1.0f * gl;                                   // presence
        p.trAttack  = juce::jlimit (-100.0f, 100.0f, p.trAttack + 15.0f * gl);   // punch
        p.comp.amount = juce::jlimit (0.0f, 100.0f, p.comp.amount + 20.0f * gl); // glue
        p.satDrive  = juce::jlimit (0.0f, 100.0f, p.satDrive + 12.0f * gl);      // harmonic warmth
        p.widthPct  = juce::jlimit (0.0f, 200.0f, p.widthPct + 30.0f * gl);      // width (the bass stays centred)
        if (p.autoGain) p.targetLufs = juce::jmin (-6.0f, p.targetLufs + 2.0f * gl);   // louder, as far as the limiting budget allows
        else            p.inputDb += 2.0f * gl;
    }
    // module power buttons: an off module glides to neutral (and then switches itself out)
    if (pOn[0]->load() < 0.5f) for (int k = 0; k < 4; ++k) p.eqDb[(size_t) k] = 0.0f;
    if (pOn[1]->load() < 0.5f) p.comp.amount = 0.0f;
    if (pOn[2]->load() < 0.5f) p.trAttack = p.trSustain = 0.0f;
    if (pOn[3]->load() < 0.5f) { p.widthPct = 100.0f; p.panPct = 0.0f; p.swap = false; }
    if (pOn[4]->load() < 0.5f) p.satDrive = 0.0f;
    p.limOn = pOn[5]->load() > 0.5f;
    engine.setParams (p);
}

void OmegaAudioProcessor::prepareToPlay (double sampleRate, int)
{
    readParams();
    engine.prepare (sampleRate);
    setLatencySamples (engine.latency());
    specFifo.reset();
}

void OmegaAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int ch = std::min (2, buffer.getNumChannels());
    for (int c = getTotalNumInputChannels(); c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);
    if (n == 0 || ch == 0) return;

    if (meters.resetIntegrated.exchange (false)) engine.outMeter.resetIntegrated();
    readParams();
    int s1, n1, s2, n2;
    specFifo.prepareToWrite (n, s1, n1, s2, n2);
    const omega::Engine::SpectrumTap spec { preEqSpecBuf.data(), specBuf.data(), s1, n1, s2, n2 };
    engine.process (buffer.getArrayOfWritePointers(), ch, n, n1 + n2 > 0 ? &spec : nullptr);
    specFifo.finishedWrite (n1 + n2);
    publish (n);

    const float* L = buffer.getReadPointer (0);
    const float* R = buffer.getReadPointer (ch > 1 ? 1 : 0);
    // stereo scope feed: every 4th sample pair
    const int pairs = (n + 3 - scopePhase) / 4;
    scopeFifo.prepareToWrite (pairs, s1, n1, s2, n2);
    int idx = scopePhase;
    for (int k = 0; k < n1 + n2; ++k, idx += 4)
    {
        const int at = k < n1 ? s1 + k : s2 + (k - n1);
        scopeBuf[(size_t) (2 * at)] = L[idx]; scopeBuf[(size_t) (2 * at + 1)] = R[idx];
    }
    scopeFifo.finishedWrite (n1 + n2);
    scopePhase = (scopePhase + 4 * pairs) - n;
}

void OmegaAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    // Host bypass: keep the latency-matched dry path so the timing does not jump.
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int ch = std::min (2, buffer.getNumChannels());
    if (n == 0 || ch == 0) return;
    readParams();
    auto p = engine.params; p.bypass = true;
    engine.setParams (p);
    engine.process (buffer.getArrayOfWritePointers(), ch, n);
    juce::ignoreUnused (midi);
}

void OmegaAudioProcessor::publish (int)
{
    auto raiseTo = [] (std::atomic<float>& a, float v)
    {
        float cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    };
    const auto& m = engine.outMeter;
    meters.momentary.store (m.momentary(), std::memory_order_relaxed);
    meters.shortTerm.store (m.shortTerm(), std::memory_order_relaxed);
    meters.integrated.store (m.hasIntegrated() ? m.integrated() : -70.0f, std::memory_order_relaxed);
    meters.inputLufs.store (engine.rider.inputLufs(), std::memory_order_relaxed);
    meters.autoGainDb.store (engine.rider.gainDb(), std::memory_order_relaxed);
    meters.grDb.store (-omega::gainToDb (engine.currentLimiterGain()), std::memory_order_relaxed);
    meters.riderState.store (engine.rider.getState(), std::memory_order_relaxed);
    meters.trimDb.store (engine.rider.trimDb(), std::memory_order_relaxed);
    meters.programLufs.store (engine.rider.programLufs(), std::memory_order_relaxed);
    meters.atBudget.store (engine.rider.atBudgetOrMax() && engine.params.autoGain, std::memory_order_relaxed);
    raiseTo (meters.peakIn, engine.peakIn);
    raiseTo (meters.peakOut, engine.peakOut);
    engine.peakIn = engine.peakOut = 0;
}

void OmegaAudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    for (auto param : state)
    {
        if (auto* raw = apvts.getRawParameterValue (param.getProperty ("id").toString()))
            param.setProperty ("value", static_cast<double> (raw->load (std::memory_order_relaxed)), nullptr);
    }
    // Link settings: written only when changed from the defaults, so an untouched OMEGA saves exactly what 0.5.0 saved.
    state.removeProperty ("linkOn", nullptr); state.removeProperty ("linkGroup", nullptr);
    if (! link.enabled.load()) state.setProperty ("linkOn", 0, nullptr);
    if (link.group.load() != 1) state.setProperty ("linkGroup", link.group.load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void OmegaAudioProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            const auto restored = juce::ValueTree::fromXml (*xml);
            apvts.replaceState (restored);
            setLinkEnabled ((int) restored.getProperty ("linkOn", 1) != 0);
            setLinkGroup ((int) restored.getProperty ("linkGroup", 1));
            // The normalized host parameter is restored above. Keep the serialized
            // DSP value when both values describe the same position on its grid.
            for (auto child : restored)
            {
                if (! child.hasProperty ("value")) continue;
                const auto id = child.getProperty ("id").toString();
                auto* raw = apvts.getRawParameterValue (id);
                auto* p = apvts.getParameter (id);
                if (raw == nullptr || p == nullptr) continue;
                const float saved = static_cast<float> (child.getProperty ("value"));
                auto current = raw->load (std::memory_order_relaxed);
                const auto range = p->getNormalisableRange();
                if (std::isfinite (saved) && saved >= range.start && saved <= range.end
                    && std::abs (saved - current) <= 8.0f * std::numeric_limits<float>::epsilon()
                                                     * std::max (1.0f, std::abs (current))
                    && p->convertTo0to1 (saved) == p->getValue())
                    raw->compare_exchange_strong (current, saved, std::memory_order_relaxed);
            }
        }
    const auto name = apvts.state.getProperty ("presetName").toString();
    currentProgram = -1;
    for (int i = 0; i < omega::numFactoryPresets; ++i) if (name == omega::factoryPresets[i].name) currentProgram = i;
    if (name.isEmpty()) currentProgram = 0;
}

juce::AudioProcessorEditor* OmegaAudioProcessor::createEditor() { return new OmegaEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OmegaAudioProcessor(); }

//==============================================================================
int OmegaAudioProcessor::getNumPrograms() { return omega::numFactoryPresets; }
int OmegaAudioProcessor::getCurrentProgram() { return currentProgram.load(); }
const juce::String OmegaAudioProcessor::getProgramName (int i)
{
    return juce::isPositiveAndBelow (i, omega::numFactoryPresets) ? juce::String (omega::factoryPresets[i].name) : juce::String();
}
void OmegaAudioProcessor::setCurrentProgram (int i)
{
    if (! juce::isPositiveAndBelow (i, omega::numFactoryPresets)) return;
    const auto& fp = omega::factoryPresets[i];
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
        {
            if (r->getParameterID() == "bypass" || r->getParameterID() == "glory") continue;   // a preset keeps your Glory
            const float def = r->convertFrom0to1 (r->getDefaultValue());
            const float v = omega::presetValue (fp, r->getParameterID().toRawUTF8(), def);
            r->setValueNotifyingHost (r->convertTo0to1 (v));
        }
    currentProgram = i;
    apvts.state.setProperty ("presetName", fp.name, nullptr);
}

#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

static AudioParameterFloatAttributes pct() {
    return AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return String(juce::roundToInt(v * 100.0f)) + " %"; })
                                          .withValueFromStringFunction([](const String& s) { return s.getFloatValue() / 100.0f; });
}

AudioProcessorValueTreeState::ParameterLayout MannaProcessor::createLayout() {
    AudioProcessorValueTreeState::ParameterLayout l;
    const auto& d = manna::factoryPreset(1); // defaults = Classic Big Room Pump
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"mode", 1}, "Mode", mannaui::modeNames(), mannaui::indexFromMode(d.mode)));
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"division", 1}, "Division", mannaui::divisionNames(), (int)d.division));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"depth", 1}, "Depth", NormalisableRange<float>(0.f, 1.f), d.depth, pct()));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"low", 1}, "Low Depth", NormalisableRange<float>(0.f, 1.f), d.lowDepth, pct()));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"high", 1}, "High Depth", NormalisableRange<float>(0.f, 1.f), d.highDepth, pct()));
    NormalisableRange<float> xr(40.f, 400.f); xr.setSkewForCentre(140.f);
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"crossover", 1}, "Crossover", xr, d.crossoverHz,
          AudioParameterFloatAttributes().withLabel("Hz").withStringFromValueFunction([](float v, int) { return String(juce::roundToInt(v)) + " Hz"; })));
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"sololow", 1}, "Solo Low", false));
    NormalisableRange<float> lr(0.f, 1000.f); lr.setSkewForCentre(200.f);
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"length", 1}, "Length", lr, d.lengthMs,
          AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return v < 1.f ? String("AUTO") : String(juce::roundToInt(v)) + " ms"; })));
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"preduck", 1}, "Auto Pre-Duck", true));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"offset", 1}, "Offset", NormalisableRange<float>(-20.f, 20.f, 0.1f), 0.f,
          AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return String(v, 1) + " ms"; })));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"threshold", 1}, "SC Threshold", NormalisableRange<float>(-60.f, 0.f, 0.5f), -40.f,
          AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return String(v, 1) + " dB"; })));
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"kickfocus", 1}, "Kick Focus", d.kickFocus));
    l.add(std::make_unique<AudioParameterInt>(ParameterID{"gatesteps", 1}, "Gate Steps", 1, 32, 16));
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"gatediv", 1}, "Gate Division", mannaui::divisionNames(), (int)manna::Division::Sixteenth));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"gateatk", 1}, "Gate Attack", NormalisableRange<float>(0.f, 50.f, 0.1f, 0.5f), 1.f,
          AudioParameterFloatAttributes().withLabel("ms").withStringFromValueFunction([](float v, int) { return String(v, v < 10.f ? 1 : 0) + " ms"; })));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"gaterel", 1}, "Gate Release", NormalisableRange<float>(0.f, 300.f, 0.1f, 0.5f), 10.f,
          AudioParameterFloatAttributes().withLabel("ms").withStringFromValueFunction([](float v, int) { return String(v, v < 10.f ? 1 : 0) + " ms"; })));
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"autogain", 1}, "Auto Gain", true));
    l.add(std::make_unique<AudioParameterBool>(ParameterID{"spectral", 1}, "Spectral Duck", false));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"swing", 1}, "Swing", NormalisableRange<float>(0.f, 1.f), 0.f, pct()));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"gatehuman", 1}, "Gate Humanize", NormalisableRange<float>(0.f, 1.f), 0.f, pct()));
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"cutevery", 1}, "Cut Every", StringArray{"OFF", "4 BARS", "8 BARS", "16 BARS"}, 0));
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"cutlen", 1}, "Cut Length", StringArray{"1/8", "1/4", "1/2", "1 BAR"}, 1));
    l.add(std::make_unique<AudioParameterChoice>(ParameterID{"cutstyle", 1}, "Cut Style", StringArray{"MUTE", "KILL LOWS"}, 0));
    l.add(std::make_unique<AudioParameterFloat>(ParameterID{"output", 1}, "Output", NormalisableRange<float>(-24.f, 12.f, 0.1f), 0.f,
          AudioParameterFloatAttributes().withLabel("dB").withStringFromValueFunction([](float v, int) { return (v > 0.04f ? "+" : "") + String(v, 1) + " dB"; })));
    return l;
}

MannaProcessor::MannaProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", AudioChannelSet::stereo(), true)
                         .withOutput("Output", AudioChannelSet::stereo(), true)
                         .withInput("Sidechain", AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "MANNA", createLayout()) {
    pMode = apvts.getRawParameterValue("mode"); pDivision = apvts.getRawParameterValue("division");
    pDepth = apvts.getRawParameterValue("depth"); pLow = apvts.getRawParameterValue("low"); pHigh = apvts.getRawParameterValue("high");
    pXover = apvts.getRawParameterValue("crossover"); pSolo = apvts.getRawParameterValue("sololow"); pLength = apvts.getRawParameterValue("length");
    pPreDuck = apvts.getRawParameterValue("preduck"); pOffset = apvts.getRawParameterValue("offset"); pThresh = apvts.getRawParameterValue("threshold");
    pKickFocus = apvts.getRawParameterValue("kickfocus"); pGateSteps = apvts.getRawParameterValue("gatesteps"); pGateDiv = apvts.getRawParameterValue("gatediv");
    pGateAtk = apvts.getRawParameterValue("gateatk"); pGateRel = apvts.getRawParameterValue("gaterel"); pAutoGain = apvts.getRawParameterValue("autogain"); pOutput = apvts.getRawParameterValue("output"); pSpectral = apvts.getRawParameterValue("spectral"); pSwing = apvts.getRawParameterValue("swing"); pGateHuman = apvts.getRawParameterValue("gatehuman"); pCutEvery = apvts.getRawParameterValue("cutevery"); pCutLen = apvts.getRawParameterValue("cutlen"); pCutStyle = apvts.getRawParameterValue("cutstyle");
    const auto& d = manna::factoryPreset(1);
    curve.assign(d.curve.points.begin(), d.curve.points.begin() + d.curve.count);
    curveTension = d.curve.tension;
    gatePattern = (int)d.gatePattern;
    pushCurveToEngine();
    syncGatePatternToEngine();
    apvts.addParameterListener("mode", this);
}

bool MannaProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    if (out != AudioChannelSet::mono() && out != AudioChannelSet::stereo()) return false;
    if (layouts.inputBuses.size() > 1) {
        const auto sc = layouts.getChannelSet(true, 1);
        if (!sc.isDisabled() && sc != AudioChannelSet::mono() && sc != AudioChannelSet::stereo()) return false;
    }
    return true;
}

MannaProcessor::~MannaProcessor() { apvts.removeParameterListener("mode", this); cancelPendingUpdate(); }

void MannaProcessor::updateLatency() {
    const bool listen = mannaui::modeFromIndex(juce::roundToInt(pMode->load())) == manna::Mode::LinkListen;
    const int want = listen ? eng.linkLatencySamples() : 0;
    if (getLatencySamples() != want) setLatencySamples(want);
}

void MannaProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    eng.prepare(sampleRate, samplesPerBlock, getMainBusNumOutputChannels());
    outSmoother.prepare(sampleRate, 20.0);
    outSmoother.reset(juce::Decibels::decibelsToGain(pOutput->load()));
    updateLatency();
}

void MannaProcessor::processBlock(AudioBuffer<float>& buffer, MidiBuffer& midi) {
    ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    auto mainIn = getBusBuffer(buffer, true, 0);
    const int nch = mainIn.getNumChannels();
    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c) buffer.clear(c, 0, n);

    // Parameters -> engine (relaxed atomics, lock-free)
    auto& p = eng.params();
    p.mode.store((int)mannaui::modeFromIndex((int)pMode->load()), std::memory_order_relaxed);
    p.division.store((int)pDivision->load(), std::memory_order_relaxed);
    p.depth.store(pDepth->load(), std::memory_order_relaxed);
    p.lowDepth.store(pLow->load(), std::memory_order_relaxed);
    p.highDepth.store(pHigh->load(), std::memory_order_relaxed);
    p.crossoverHz.store(pXover->load(), std::memory_order_relaxed);
    p.soloLow.store(pSolo->load() > 0.5f, std::memory_order_relaxed);
    p.lengthMs.store(pLength->load() < 1.0f ? 0.0f : pLength->load(), std::memory_order_relaxed);
    p.autoPreDuck.store(pPreDuck->load() > 0.5f, std::memory_order_relaxed);
    p.userOffsetMs.store(pOffset->load(), std::memory_order_relaxed);
    p.scThresholdDb.store(pThresh->load(), std::memory_order_relaxed);
    p.kickFocus.store(pKickFocus->load() > 0.5f, std::memory_order_relaxed);
    p.gateSteps.store((int)pGateSteps->load(), std::memory_order_relaxed);
    p.gateDivision.store((int)pGateDiv->load(), std::memory_order_relaxed);
    p.gateAttackMs.store(pGateAtk->load(), std::memory_order_relaxed);
    p.gateReleaseMs.store(pGateRel->load(), std::memory_order_relaxed);
    p.autoGain.store(pAutoGain->load() > 0.5f, std::memory_order_relaxed);
    p.spectral.store(pSpectral->load() > 0.5f, std::memory_order_relaxed);
    p.swing.store(pSwing->load(), std::memory_order_relaxed);
    p.gateHumanize.store(pGateHuman->load(), std::memory_order_relaxed);
    {
        p.cutBars.store(manna::cutBarsFromIndex((int)pCutEvery->load()), std::memory_order_relaxed);
        p.cutBeats.store(manna::cutBeatsFromIndex((int)pCutLen->load()), std::memory_order_relaxed);
        p.cutStyle.store((int)pCutStyle->load(), std::memory_order_relaxed);
    }

    // Host transport
    manna::TransportInfo tr;
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            if (auto bpm = pos->getBpm()) { tr.hasTempo = true; tr.bpm = *bpm; }
            if (auto ppq = pos->getPpqPosition()) { tr.playing = pos->getIsPlaying(); tr.ppqAtBlockStart = *ppq; }
        }
    }

    // MIDI note-ons -> trigger offsets (fixed array, no allocation)
    int numTrig = 0;
    for (const auto meta : midi) {
        if (numTrig >= (int)midiOffsets.size()) break;
        const auto msg = meta.getMessage();
        if (msg.isNoteOn()) midiOffsets[(size_t)numTrig++] = juce::jlimit(0, n - 1, meta.samplePosition);
    }

    // Sidechain bus (may be disabled or absent)
    const float* scPtrs[2] = {nullptr, nullptr};
    int nsc = 0;
    if (getBusCount(true) > 1 && getBus(true, 1)->isEnabled()) {
        auto sc = getBusBuffer(buffer, true, 1);
        nsc = juce::jmin(2, sc.getNumChannels());
        for (int c = 0; c < nsc; ++c) scPtrs[c] = sc.getReadPointer(c);
    }
    scConnected.store(nsc > 0, std::memory_order_relaxed);

    float* io[2] = {nullptr, nullptr};
    const int useCh = juce::jmin(2, nch);
    for (int c = 0; c < useCh; ++c) io[c] = mainIn.getWritePointer(c);
    eng.process(io, useCh, nsc > 0 ? scPtrs : nullptr, nsc, n, tr, midiOffsets.data(), numTrig);

    // Output level (smoothed per sample, so the result does not depend on block size).
    const float target = juce::Decibels::decibelsToGain(pOutput->load(std::memory_order_relaxed));
    if (std::abs(target - 1.0f) < 1.0e-7f && std::abs(outSmoother.current() - 1.0f) < 1.0e-7f) return; // 0 dB: bit-transparent, no work
    for (int i = 0; i < n; ++i) {
        float g = outSmoother.process(target);
        if (std::abs(g - target) < 1.0e-6f) { outSmoother.reset(target); g = target; }
        for (int c = 0; c < useCh; ++c) io[c][i] *= g;
    }
}

// ---------------- curve / gate / presets (message thread) ----------------
void MannaProcessor::pushCurveToEngine() {
    manna::CurveSpec spec;
    {
        const SpinLock::ScopedLockType sl(curveLock);
        spec.count = (int)std::min(curve.size(), (size_t)manna::kMaxCurvePoints);
        for (int i = 0; i < spec.count; ++i) spec.points[(size_t)i] = curve[(size_t)i];
        spec.tension = curveTension;
        eng.setCurve(spec); // single writer guarded by curveLock
    }
}

std::vector<manna::CurvePoint> MannaProcessor::getCurvePoints() const {
    const SpinLock::ScopedLockType sl(curveLock);
    return curve;
}

void MannaProcessor::setCurvePoints(const std::vector<manna::CurvePoint>& pts) {
    {
        const SpinLock::ScopedLockType sl(curveLock);
        curve = pts;
        if (curve.size() > (size_t)manna::kMaxCurvePoints) curve.resize((size_t)manna::kMaxCurvePoints);
    }
    pushCurveToEngine();
}

void MannaProcessor::applyShape(int index) {
    const auto& s = manna::shape(index);
    {
        const SpinLock::ScopedLockType sl(curveLock);
        curve.assign(s.curve.points.begin(), s.curve.points.begin() + s.curve.count);
        curveTension = s.curve.tension;
    }
    pushCurveToEngine();
}

void MannaProcessor::setGatePattern(uint32_t pattern) {
    gatePattern = (int)pattern;
    syncGatePatternToEngine();
}

float MannaProcessor::getGateLevel(int step) const {
    return eng.params().gateLevel[juce::jlimit(0, 31, step)].load(std::memory_order_relaxed);
}
void MannaProcessor::setGateLevel(int step, float level) {
    eng.params().gateLevel[juce::jlimit(0, 31, step)].store(juce::jlimit(0.0f, 1.0f, level), std::memory_order_relaxed);
}
void MannaProcessor::setParamPlain(const char* id, float plain) {
    if (auto* prm = apvts.getParameter(id)) { prm->beginChangeGesture(); prm->setValueNotifyingHost(prm->convertTo0to1(plain)); prm->endChangeGesture(); }
}
void MannaProcessor::applyGatePattern(int index) {
    const auto& g = manna::gatePattern(index);
    for (int s = 0; s < 32; ++s) setGateLevel(s, manna::gatePatternLevel(g, s));
    setParamPlain("gatesteps", (float)g.steps);
    setParamPlain("gatediv", (float)g.div);
    setGatePattern(g.mask);
}
void MannaProcessor::startGrooveLearn(bool cutOnHits) {
    grooveInverse = cutOnHits;
    eng.startGrooveLearn(2);
}
bool MannaProcessor::finishGrooveIfReady() {
    uint32_t h[16];
    if (!eng.pollGroove(h)) return false;
    uint32_t mx = 0; for (auto v : h) mx = std::max(mx, v);
    uint32_t m = 0;
    for (int s = 0; s < 16; ++s) {
        const bool hit = mx > 0 && h[s] * 2u >= mx; // a step the drums play at least half the time
        if (hit != grooveInverse) m |= 1u << s;
        setGateLevel(s, (hit && !grooveInverse && mx > 0) ? 0.6f + 0.4f * (float)h[s] / (float)mx : 1.0f);
    }
    if (m == 0) m = 0xAAAAu; // no drums heard: fall back to off-beats
    setParamPlain("gatesteps", 16.0f);
    setParamPlain("gatediv", (float)manna::Division::Sixteenth);
    setParamPlain("mode", (float)mannaui::indexFromMode(manna::Mode::Gate));
    setGatePattern(m);
    return true;
}

void MannaProcessor::randomizeGate() {
    float lv[32];
    const int steps = juce::roundToInt(pGateSteps->load());
    const uint32_t m = manna::randomGatePattern((uint32_t)juce::Random::getSystemRandom().nextInt(), steps, lv);
    for (int s = 0; s < 32; ++s) setGateLevel(s, lv[s]);
    setGatePattern(m);
}

void MannaProcessor::setCurrentProgram(int index) {
    index = juce::jlimit(0, manna::kNumPresets - 1, index);
    currentPreset = index;
    const auto& pr = manna::factoryPreset(index);
    auto set = [this](const char* id, float plain) {
        if (auto* prm = apvts.getParameter(id)) prm->setValueNotifyingHost(prm->convertTo0to1(plain));
    };
    set("mode", (float)mannaui::indexFromMode(pr.mode));
    set("division", (float)pr.division);
    set("depth", pr.depth); set("low", pr.lowDepth); set("high", pr.highDepth);
    set("crossover", pr.crossoverHz); set("length", pr.lengthMs);
    set("kickfocus", pr.kickFocus ? 1.f : 0.f);
    set("gatesteps", (float)pr.gateSteps); set("gatediv", (float)pr.gateDivision);
    set("gateatk", pr.gateAttackMs); set("gaterel", pr.gateReleaseMs);
    set("swing", pr.swing); set("gatehuman", pr.gateHumanize); set("spectral", pr.spectral ? 1.f : 0.f);
    set("cutevery", (float)pr.cutEvery); set("cutlen", (float)pr.cutLen); set("cutstyle", (float)pr.cutStyle);
    {
        const SpinLock::ScopedLockType sl(curveLock);
        curve.assign(pr.curve.points.begin(), pr.curve.points.begin() + pr.curve.count);
        curveTension = pr.curve.tension;
    }
    pushCurveToEngine();
    for (int s = 0; s < 32; ++s) setGateLevel(s, (pr.gateAccent == 0u || ((pr.gateAccent >> s) & 1u)) ? 1.0f : 0.6f);
    setGatePattern(pr.gatePattern);
}

const String MannaProcessor::getProgramName(int index) {
    return manna::factoryPreset(juce::jlimit(0, manna::kNumPresets - 1, index)).name;
}

bool MannaProcessor::pollAutoFitAndApply(manna::AutoFitResult& r) {
    if (!eng.pollAutoFit(r)) return false;
    if (auto* prm = apvts.getParameter("length")) prm->setValueNotifyingHost(prm->convertTo0to1(juce::jlimit(1.f, 1000.f, r.decayMs)));
    if (r.fundamentalHz > 0.f)
        if (auto* prm = apvts.getParameter("crossover")) prm->setValueNotifyingHost(prm->convertTo0to1(r.suggestedCrossoverHz));
    return true;
}

// ---------------- state ----------------
void MannaProcessor::getSoundState(MemoryBlock& dest) {
    const double s = uiScale; const bool e = uiExpanded;
    uiScale = 1.0; uiExpanded = false;          // message thread only: UI size is not part of undo
    getStateInformation(dest);
    uiScale = s; uiExpanded = e;
}
void MannaProcessor::setSoundState(const MemoryBlock& src) {
    const double s = uiScale; const bool e = uiExpanded;
    setStateInformation(src.getData(), (int)src.getSize());
    uiScale = s; uiExpanded = e;
}

void MannaProcessor::getStateInformation(MemoryBlock& dest) {
    auto state = apvts.copyState();
    String pts;
    {
        const SpinLock::ScopedLockType sl(curveLock);
        for (auto& c : curve) pts << String(c.x, 6) << "," << String(c.y, 6) << ";";
        state.setProperty("curveTension", curveTension, nullptr);
    }
    state.setProperty("curve", pts, nullptr);
    state.setProperty("gatePattern", gatePattern.load(), nullptr);
    String lv;
    for (int s = 0; s < 32; ++s) lv << String(getGateLevel(s), 4) << (s < 31 ? "," : "");
    state.setProperty("gateLevels", lv, nullptr);
    state.setProperty("preset", currentPreset.load(), nullptr);
    state.setProperty("uiScale", uiScale, nullptr);
    state.setProperty("uiExpanded", uiExpanded, nullptr);
    state.setProperty("stateVersion", 1, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, dest);
}

void MannaProcessor::setStateInformation(const void* data, int size) {
    auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName(apvts.state.getType())) return;
    auto state = ValueTree::fromXml(*xml);
    std::vector<manna::CurvePoint> pts;
    for (auto& tok : StringArray::fromTokens(state.getProperty("curve").toString(), ";", "")) {
        if (tok.isEmpty()) continue;
        auto xy = StringArray::fromTokens(tok, ",", "");
        if (xy.size() == 2) pts.push_back({xy[0].getFloatValue(), xy[1].getFloatValue()});
    }
    {
        const SpinLock::ScopedLockType sl(curveLock);
        if (pts.size() >= 2) curve = pts;
        curveTension = (float)state.getProperty("curveTension", curveTension);
    }
    gatePattern = (int)state.getProperty("gatePattern", gatePattern.load());
    {
        auto lv = StringArray::fromTokens(state.getProperty("gateLevels").toString(), ",", "");
        for (int s = 0; s < 32; ++s) setGateLevel(s, s < lv.size() ? lv[s].getFloatValue() : 1.0f);
    }
    currentPreset = (int)state.getProperty("preset", currentPreset.load());
    uiScale = juce::jlimit(0.6, 3.0, (double)state.getProperty("uiScale", uiScale));
    uiExpanded = (bool)state.getProperty("uiExpanded", uiExpanded);
    for (auto prop : {"curve", "curveTension", "gatePattern", "gateLevels", "preset", "uiScale", "uiExpanded", "stateVersion"})
        state.removeProperty(prop, nullptr);
    apvts.replaceState(state);
    // Re-apply every parameter explicitly: APVTS skips a parameter whose snapped value already
    // matches (e.g. a bool sitting at a raw 0.65), which leaves the old raw value in place.
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<RangedAudioParameter*>(prm)) {
            auto child = state.getChildWithProperty("id", r->paramID);
            if (child.isValid() && child.hasProperty("value"))
                r->setValueNotifyingHost(r->convertTo0to1((float)child.getProperty("value")));
        }
    pushCurveToEngine();
    syncGatePatternToEngine();
}

AudioProcessorEditor* MannaProcessor::createEditor() { return new MannaEditor(*this); }

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MannaProcessor(); }

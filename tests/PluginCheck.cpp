// MannaCheck: headless end-to-end check of the real plugin (processor + editor).
//   MannaCheck <output-dir>
// Writes report.txt and UI screenshots; exits non-zero if any check fails.
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <chrono>

using namespace juce;
static int fails = 0, passes = 0;
static String reportText;
static void check(bool ok, const String& name, const String& detail = {}) {
    auto line = String(ok ? "[PASS] " : "[FAIL] ") + name + (detail.isNotEmpty() ? "  -- " + detail : String());
    std::printf("%s\n", line.toRawUTF8()); reportText << line << "\n";
    ok ? ++passes : ++fails;
}

struct Signals { AudioBuffer<float> music, kick; };
static Signals makeSignals(double fs, double sec) {
    const int n = (int)(fs * sec);
    Signals s{AudioBuffer<float>(2, n), AudioBuffer<float>(2, n)};
    for (int i = 0; i < n; ++i) {
        const double t = i / fs;
        const float m = (float)(0.3 * std::sin(2 * MathConstants<double>::pi * 55 * t) + 0.15 * std::sin(2 * MathConstants<double>::pi * 440 * t)
                               + 0.08 * std::sin(2 * MathConstants<double>::pi * 3300 * t));
        const double kt = std::fmod(t, 0.5);
        const float k = (float)(0.9 * std::exp(-kt / 0.06) * std::sin(2 * MathConstants<double>::pi * 55 * kt));
        for (int c = 0; c < 2; ++c) { s.music.setSample(c, i, m); s.kick.setSample(c, i, k); }
    }
    return s;
}

static AudioBuffer<float> render(MannaProcessor& p, const Signals& s, int block, double* seconds = nullptr) {
    const int n = s.music.getNumSamples();
    AudioBuffer<float> out(2, n), io(4, block);
    MidiBuffer midi;
    auto t0 = std::chrono::steady_clock::now();
    for (int pos = 0; pos < n; pos += block) {
        const int len = jmin(block, n - pos);
        io.setSize(4, len, false, false, true);
        for (int c = 0; c < 2; ++c) { io.copyFrom(c, 0, s.music, c, pos, len); io.copyFrom(c + 2, 0, s.kick, c, pos, len); }
        p.processBlock(io, midi);
        for (int c = 0; c < 2; ++c) out.copyFrom(c, pos, io, c, 0, len);
    }
    if (seconds) *seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return out;
}


struct TestPlayHead : public AudioPlayHead {
    double ppq = 0, bpm = 120;
    Optional<PositionInfo> getPosition() const override {
        PositionInfo i; i.setBpm(bpm); i.setPpqPosition(ppq); i.setIsPlaying(true); return i;
    }
};

static std::unique_ptr<MannaProcessor> makeProc(double fs, int block) {
    auto p = std::make_unique<MannaProcessor>();
    AudioProcessor::BusesLayout l;
    l.inputBuses.add(AudioChannelSet::stereo()); l.inputBuses.add(AudioChannelSet::stereo());
    l.outputBuses.add(AudioChannelSet::stereo());
    p->setBusesLayout(l);
    p->setRateAndBufferSizeDetails(fs, block);
    p->prepareToPlay(fs, block);
    return p;
}

static void savePng(Component& c, const File& f, float scale) {
    auto img = c.createComponentSnapshot(c.getLocalBounds(), true, scale);
    f.deleteFile();
    FileOutputStream os(f);
    PNGImageFormat().writeImageToStream(img, os);
}

int main(int argc, char** argv) {
    ScopedJuceInitialiser_GUI gui;
    File outDir = File::getCurrentWorkingDirectory().getChildFile(argc > 1 ? argv[1] : "check-output");
    outDir.createDirectory();
    std::printf("MANNA plugin check\n");

    // 1. Every preset at 44.1/48/96 kHz: finite output, headroom vs dry, ducking happens
    for (double fs : {44100.0, 48000.0, 96000.0}) {
        auto sig = makeSignals(fs, 10.0);
        float dryPk = sig.music.getMagnitude(0, sig.music.getNumSamples());
        int ok = 0; String worst, bad;
        float worstDb = -100;
        for (int pr = 0; pr < manna::kNumPresets; ++pr) {
            auto p = makeProc(fs, 512);
            p->setCurrentProgram(pr);
            auto out = render(*p, sig, 512);
            bool finite = true;
            for (int c = 0; c < 2; ++c) for (int i = 0; i < out.getNumSamples(); ++i) if (!std::isfinite(out.getSample(c, i))) finite = false;
            const int from = (int)(fs * 4.0); // after auto gain settles
            const float pk = out.getMagnitude(from, out.getNumSamples() - from);
            const float pkDb = Decibels::gainToDecibels(pk / dryPk);
            const float rmsOut = out.getRMSLevel(0, from, out.getNumSamples() - from);
            const float rmsIn = sig.music.getRMSLevel(0, from, out.getNumSamples() - from);
            if (pkDb > worstDb) { worstDb = pkDb; worst = manna::factoryPreset(pr).name; }
            if (finite && pkDb <= 0.25f && rmsOut < rmsIn * 0.999f) ++ok; else bad << manna::factoryPreset(pr).name << " (" << String(pkDb, 2) << " dB) ";
        }
        check(ok == manna::kNumPresets, "All " + String(manna::kNumPresets) + " presets @" + String((int)fs) + " Hz: finite, duck, settled peak <= dry +0.25 dB",
              String(ok) + "/" + String(manna::kNumPresets) + " ok; highest peak " + String(worstDb, 2) + " dB (" + worst + ")" + (bad.isEmpty() ? String() : "; failing: " + bad));
    }

    // 2. Block-size invariance through the real processor (1..2048)
    {
        auto sig = makeSignals(48000, 6.0);
        auto ref = [&] { auto p = makeProc(48000, 2048); p->setCurrentProgram(0); return render(*p, sig, 2048); }();
        float worst = 0;
        for (int b : {1, 32, 333, 1024}) {
            auto p = makeProc(48000, b); p->setCurrentProgram(0);
            auto o = render(*p, sig, b);
            int first = -1;
            for (int i = 0; i < o.getNumSamples(); ++i) { const float d = std::abs(o.getSample(0, i) - ref.getSample(0, i)); if (d > 0 && first < 0) first = i; worst = jmax(worst, d); }
            if (first >= 0) std::printf("  block %d first differs at sample %d\n", b, first);
        }
        check(worst == 0.0f, "Plugin block-size invariance (1, 32, 333, 1024 vs 2048)", "max diff " + String(worst));

        // Output knob: -6 dB is -6 dB, and stays block-size invariant
        auto outRender = [&](int b) { auto p = makeProc(48000, b); p->setCurrentProgram(0);
            auto* o = p->apvts.getParameter("output"); o->setValueNotifyingHost(o->convertTo0to1(-6.0f)); return render(*p, sig, b); };
        auto o2048 = outRender(2048); float worstOut = 0;
        for (int b : {1, 333}) { auto o = outRender(b); for (int i = 0; i < o.getNumSamples(); ++i) worstOut = jmax(worstOut, std::abs(o.getSample(0, i) - o2048.getSample(0, i))); }
        const int from = 48000;
        const float ratioDb = Decibels::gainToDecibels(o2048.getRMSLevel(0, from, o2048.getNumSamples() - from) / ref.getRMSLevel(0, from, ref.getNumSamples() - from));
        check(worstOut == 0.0f && std::abs(ratioDb + 6.0f) < 0.05f, "Output -6 dB: level -6 dB and block-size invariant", String(ratioDb, 3) + " dB, max diff " + String(worstOut));
    }

    // 3. State save/load round trip (params, curve, gate pattern, preset, UI size + view)
    {
        auto a = makeProc(48000, 512);
        a->setCurrentProgram(9);
        Random rng(316);
        for (auto* prm : a->getParameters())
            if (auto* r = dynamic_cast<RangedAudioParameter*>(prm)) r->setValueNotifyingHost(rng.nextFloat());
        a->setCurvePoints({{0, 0}, {0.13f, 0.21f}, {0.5f, 0.77f}, {0.8f, 0.9f}, {1, 1}});
        a->setGatePattern(0x5A3Cu);
        a->uiScale = 1.37; a->uiExpanded = true;
        MemoryBlock m1; a->getStateInformation(m1);
        auto b = makeProc(48000, 512);
        b->setStateInformation(m1.getData(), (int)m1.getSize());
        bool same = true; String bad;
        for (int i = 0; i < a->getParameters().size(); ++i) {
            auto* pa = dynamic_cast<RangedAudioParameter*>(a->getParameters()[i]);
            auto* pb = dynamic_cast<RangedAudioParameter*>(b->getParameters()[i]);
            const bool isBool = dynamic_cast<AudioParameterBool*>(pa) != nullptr;
            if (isBool ? ((pa->getValue() >= 0.5f) != (pb->getValue() >= 0.5f)) : std::abs(pa->getValue() - pb->getValue()) > 1e-6f) { same = false; bad << pa->paramID << "(" << pa->getValue() << " vs " << pb->getValue() << ") "; }
        }
        auto ca = a->getCurvePoints(), cb = b->getCurvePoints();
        bool curveSame = ca.size() == cb.size();
        for (size_t i = 0; curveSame && i < ca.size(); ++i) curveSame = std::abs(ca[i].x - cb[i].x) < 1e-5f && std::abs(ca[i].y - cb[i].y) < 1e-5f;
        MemoryBlock m2; b->getStateInformation(m2);
        check(same, "State round trip: all " + String(a->getParameters().size()) + " parameters restored", bad);
        check(curveSame && b->getGatePattern() == 0x5A3Cu && b->getCurrentProgram() == 9, "State round trip: curve, gate pattern, preset restored");
        check(std::abs(b->uiScale - 1.37) < 1e-9 && b->uiExpanded, "State round trip: UI size and view restored");
        check(m1 == m2, "State round trip: save -> load -> save is byte-identical", String((int)m1.getSize()) + " bytes");
        // same audio after reload
        auto sig = makeSignals(48000, 3.0);
        auto oa = render(*a, sig, 512); auto ob = render(*b, sig, 512);
        (void)oa; (void)ob; // engines differ in history (a already ran) -> compare fresh copies instead
        auto c = makeProc(48000, 512); c->setStateInformation(m1.getData(), (int)m1.getSize());
        auto d = makeProc(48000, 512); d->setStateInformation(m2.getData(), (int)m2.getSize());
        auto oc = render(*c, sig, 512), od = render(*d, sig, 512);
        float diff = 0; for (int i = 0; i < oc.getNumSamples(); ++i) diff = jmax(diff, std::abs(oc.getSample(0, i) - od.getSample(0, i)));
        check(diff == 0.0f, "State round trip: restored plugin sounds identical", "max diff " + String(diff));
    }


    // 4b. COVENANT link through the real plugin: kick-track MANNA (Send) ducks bass-track MANNA (Listen), no routing
    {
        const double fs = 48000; const int B = 512;
        auto snd = makeProc(fs, B), lis = makeProc(fs, B);
        auto setMode = [](MannaProcessor& p, int idx) { auto* m = p.apvts.getParameter("mode"); m->setValueNotifyingHost(m->convertTo0to1((float)idx)); };
        setMode(*snd, 6); setMode(*lis, 5);
        snd->prepareToPlay(fs, B); lis->prepareToPlay(fs, B); // latency is (re)reported on prepare and on mode change
        const int L = lis->getLatencySamples();
        check(L == lis->engine().linkLatencySamples() && L > 0 && snd->getLatencySamples() == 0, "COVENANT Listen reports its latency to the host (Send reports 0)",
              String(L) + " samples (" + String(L * 1000.0 / fs, 1) + " ms)");
        TestPlayHead ph; snd->setPlayHead(&ph); lis->setPlayHead(&ph);
        auto sig = makeSignals(fs, 6.0);
        const int n = sig.music.getNumSamples();
        AudioBuffer<float> kOut(2, n), bOut(2, n), io(4, B); MidiBuffer midi;
        for (int pos = 0; pos < n; pos += B) {
            const int len = jmin(B, n - pos); ph.ppq = pos * ph.bpm / 60.0 / fs;
            io.setSize(4, len, false, false, true); io.clear();
            for (int c = 0; c < 2; ++c) io.copyFrom(c, 0, sig.kick, c, pos, len);
            snd->processBlock(io, midi); for (int c = 0; c < 2; ++c) kOut.copyFrom(c, pos, io, c, 0, len);
            io.clear(); for (int c = 0; c < 2; ++c) io.copyFrom(c, 0, sig.music, c, pos, len);
            lis->processBlock(io, midi); for (int c = 0; c < 2; ++c) bOut.copyFrom(c, pos, io, c, 0, len);
        }
        bool same = true; for (int i = 0; i < n; ++i) if (kOut.getSample(0, i) != sig.kick.getSample(0, i)) { same = false; break; }
        check(same, "COVENANT Send: kick track passes bit-transparent");
        double inDuck = 0, between = 0; int cnt = 0;
        for (double t = 1.0; t < 5.5; t += 0.5) {
            const int a = (int)((t + 0.005) * fs) + L, b = (int)((t + 0.30) * fs) + L;
            inDuck += bOut.getRMSLevel(0, a, (int)(0.02 * fs)); between += bOut.getRMSLevel(0, b, (int)(0.02 * fs)); ++cnt;
        }
        const float duckDb = Decibels::gainToDecibels((float)(inDuck / jmax(1e-9, between)));
        check(duckDb < -10.0f, "COVENANT: bass ducks on every kick with no sidechain routing", String(duckDb, 1) + " dB at the kicks vs between");
        setMode(*lis, 7); lis->prepareToPlay(fs, B);
        check(lis->getLatencySamples() == 0, "COVENANT Live: reports zero latency (for live looping)", String(lis->getLatencySamples()) + " samples");
        snd->setPlayHead(nullptr); lis->setPlayHead(nullptr);
    }

    // 4. Editor: compact + expanded, resizable with fixed aspect, size persisted; screenshots
    {
        auto p = makeProc(48000, 512);
        p->setCurrentProgram(1);
        auto sig = makeSignals(48000, 2.0);
        {
            std::unique_ptr<MannaEditor> ed(dynamic_cast<MannaEditor*>(p->createEditor()));
            check(ed != nullptr && ed->getWidth() == mannaui::kBaseW && ed->getHeight() == mannaui::kCompactH, "Editor opens in compact view at 1280 x 227",
                  String(ed->getWidth()) + " x " + String(ed->getHeight()));
            check(ed->isResizable(), "Editor is resizable");
            render(*p, sig, 512);                  // feed the waveform FIFO
            ed->pumpVisualsForTest();
            for (int i = 0; i < 60; ++i) ed->getContent().repaint(), ed->getContent().getChildComponent(0)->repaint();
            savePng(*ed, outDir.getChildFile("ui-compact-1x.png"), 1.0f);
            ed->setSize(1920, 341);
            check(std::abs(p->uiScale - 1.5) < 1e-6, "Resize to 150% stores scale 1.5", String(p->uiScale));
            savePng(*ed, outDir.getChildFile("ui-compact-1.5x.png"), 1.0f);
            ed->setExpanded(true);
            check(ed->getWidth() == 1920 && ed->getHeight() == 960, "Expanded view keeps the scale (1920 x 960)", String(ed->getWidth()) + " x " + String(ed->getHeight()));
            render(*p, sig, 512); ed->pumpVisualsForTest();
            savePng(*ed, outDir.getChildFile("ui-expanded-1.5x.png"), 1.0f);
            ed->setSize(1280, 640);
            savePng(*ed, outDir.getChildFile("ui-expanded-1x.png"), 1.0f);
            savePng(*ed, outDir.getChildFile("ui-expanded-retina-2x.png"), 2.0f);
            auto* cons = ed->getConstrainer();
            check(cons != nullptr && std::abs(cons->getFixedAspectRatio() - 1280.0 / 640.0) < 1e-9, "Expanded view locks its aspect ratio");
            p->setCurrentProgram(8); // gate preset, for the gate grid screenshot
            savePng(*ed, outDir.getChildFile("ui-expanded-gate-preset.png"), 1.0f);
            { auto* m = p->apvts.getParameter("mode"); m->setValueNotifyingHost(m->convertTo0to1(5.0f)); }
            ed->pumpVisualsForTest();
            savePng(*ed, outDir.getChildFile("ui-expanded-covenant.png"), 1.0f);
            ed->setExpanded(false);
            savePng(*ed, outDir.getChildFile("ui-compact-covenant-retina.png"), 2.0f);
            ed->setExpanded(true);
        }
        MemoryBlock m; p->getStateInformation(m);
        auto q = makeProc(48000, 512); q->setStateInformation(m.getData(), (int)m.getSize());
        std::unique_ptr<AudioProcessorEditor> ed2(q->createEditor());
        check(ed2->getWidth() == 1280 && ed2->getHeight() == 640, "Reopened editor restores expanded view and size", String(ed2->getWidth()) + " x " + String(ed2->getHeight()));
        ed2.reset();
        q->uiScale = 1.37; q->uiExpanded = false;
        MemoryBlock m3; q->getStateInformation(m3);
        auto r = makeProc(48000, 512); r->setStateInformation(m3.getData(), (int)m3.getSize());
        std::unique_ptr<AudioProcessorEditor> ed3(r->createEditor());
        check(ed3->getWidth() == roundToInt(1280 * 1.37) && ed3->getHeight() == roundToInt(227 * 1.37),
              "Reopened editor restores a non-default size (137% compact)", String(ed3->getWidth()) + " x " + String(ed3->getHeight()));
    }

    // 5. CPU of the full plugin (stereo + sidechain, 48 kHz, 256 blocks, 60 s)
    {
        auto sig = makeSignals(48000, 60.0);
        auto p = makeProc(48000, 256); p->setCurrentProgram(1);
        double sec = 0; render(*p, sig, 256, &sec);
        const double pct = 100.0 * sec / 60.0;
        check(pct < 1.0, "CPU: full plugin < 1% of one core", String(pct, 3) + " % of one core");
        AudioBuffer<float> z(4, 256); MidiBuffer midi;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 48000 * 60 / 256; ++i) { z.clear(); p->processBlock(z, midi); }
        const double idle = 100.0 * std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 60.0;
        check(idle < 0.1, "CPU: idle (silence in, silence sidechain)", String(idle, 3) + " % of one core");
    }

    reportText << "\n" << passes << " passed, " << fails << " failed\n";
    outDir.getChildFile("report.txt").replaceWithText(reportText);
    std::printf("%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}

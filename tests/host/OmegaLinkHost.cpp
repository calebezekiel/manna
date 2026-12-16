// OmegaLinkHost: a headless VST3 host for the ALPHA-OMEGA link gates. Loads the real plugin binaries.
//
//   render <OMEGA.vst3> <out.f32> [state-in]       every fixture config -> raw float output (+ per-config hashes)
//   bench  <OMEGA.vst3> <seconds>                  96 kHz / 512, Universal, wall time per audio time
//   linked <OMEGA.vst3> <ALPHA.vst3> <outdir>      OMEGA + 4 ALPHAs as separate binaries in one process
//   renderfile <OMEGA.vst3> <in.f32> <out.f32>     OMEGA over a recorded stereo input (48 kHz / 512)
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <chrono>
#include <cstdio>
#include <thread>

using namespace juce;

// FileOutputStream appends to an existing file: always start from an empty one.
static File fresh(const String& path) { File f(path); f.deleteFile(); return f; }

static VST3PluginFormat& fmt() { static VST3PluginFormat f; return f; }
static std::unique_ptr<AudioPluginInstance> load(const String& path, double sr, int bs) {
    OwnedArray<PluginDescription> d; fmt().findAllTypesForFile(d, path);
    if (d.isEmpty()) { std::fprintf(stderr, "no plugin in %s\n", path.toRawUTF8()); std::exit(2); }
    String err; auto p = fmt().createInstanceFromDescription(*d[0], sr, bs, err);
    if (p == nullptr) { std::fprintf(stderr, "load failed: %s\n", err.toRawUTF8()); std::exit(2); }
    p->setPlayConfigDetails(2, 2, sr, bs);
    p->prepareToPlay(sr, bs);
    return p;
}
static AudioProcessorParameter* param(AudioPluginInstance& p, const String& id) {
    for (auto* q : p.getParameters()) if (q->getName(100) == id) return q;   // VST3 hosting exposes numeric IDs: match the name
    return nullptr;
}
static void setP(AudioPluginInstance& p, const String& id, float norm) { if (auto* q = param(p, id)) q->setValue(norm); else { std::fprintf(stderr, "no param %s\n", id.toRawUTF8()); std::exit(2); } }

// deterministic stereo fixture: chords, bass, kick, hats, a vocal-ish line, a little noise, a loud section
static void fixture(AudioBuffer<float>& b, double sr, int64_t start) {
    uint32_t rng = 0x316u + (uint32_t) start;
    for (int i = 0; i < b.getNumSamples(); ++i) {
        const double t = double(start + i) / sr, bt = std::fmod(t, 0.5);
        rng = rng * 1664525u + 1013904223u; const double nz = (double(rng >> 9) / 8388608.0 - 0.5);
        const double kick = 0.7 * std::exp(-bt * 30) * std::sin(2 * MathConstants<double>::pi * (50 + 110 * std::exp(-bt * 40)) * bt);
        const double hat = 0.06 * std::exp(-std::fmod(t, 0.125) * 80) * nz;
        const double bass = 0.3 * std::sin(2 * MathConstants<double>::pi * 55 * t);
        const double ch = 0.08 * (std::sin(2 * MathConstants<double>::pi * 261.6 * t) + std::sin(2 * MathConstants<double>::pi * 329.6 * t) + std::sin(2 * MathConstants<double>::pi * 392 * t));
        const double voc = 0.15 * std::sin(2 * MathConstants<double>::pi * (440 + 30 * std::sin(2 * MathConstants<double>::pi * 5 * t)) * t);
        const double loud = t > 5.0 ? 2.5 : 1.0;   // a hot section: limiter and auto gain work
        b.setSample(0, i, float(loud * (kick + hat + bass + ch + voc + 0.01 * nz)));
        b.setSample(1, i, float(loud * (kick + 0.8 * hat + bass + 0.9 * ch + voc - 0.01 * nz)));
    }
}

static uint64_t fnv(const float* x, size_t n, uint64_t h = 1469598103934665603ull) {
    auto* c = reinterpret_cast<const unsigned char*>(x); for (size_t i = 0; i < n * sizeof(float); ++i) { h ^= c[i]; h *= 1099511628211ull; } return h;
}

struct Cfg { const char* name; double sr; int bs; int preset; std::function<void(AudioPluginInstance&)> set; std::function<void(AudioPluginInstance&, float)> autom; };

static std::vector<Cfg> configs() {
    std::vector<Cfg> c;
    for (double sr : { 44100.0, 48000.0, 96000.0 }) for (int bs : { 64, 333, 1024 })
        c.push_back({ "rate-block", sr, bs, 0, nullptr, nullptr });
    for (int p = 0; p < 12; ++p) c.push_back({ "preset", 48000, 512, p, nullptr, nullptr });
    c.push_back({ "glory-max", 48000, 512, 0, [](AudioPluginInstance& p) { setP(p, "Glory", 1.0f); }, nullptr });
    c.push_back({ "limiter-mode", 48000, 512, 0, [](AudioPluginInstance& p) { setP(p, "Mode", 1.0f); }, nullptr });
    c.push_back({ "all-max", 48000, 512, 0, [](AudioPluginInstance& p) { for (auto* q : p.getParameters()) { if (q->getName(100) != "Bypass") q->setValue(1.0f); } }, nullptr });
    c.push_back({ "all-min", 48000, 512, 0, [](AudioPluginInstance& p) { for (auto* q : p.getParameters()) q->setValue(0.0f); }, nullptr });
    c.push_back({ "automation-sweep", 48000, 256, 0, nullptr, [](AudioPluginInstance& p, float x) {
        setP(p, "Glory", x); setP(p, "Tone", x); setP(p, "Clarity", 1.0f - x); setP(p, "Target", x); setP(p, "Width", x); } });
    c.push_back({ "bypass-on", 48000, 512, 0, [](AudioPluginInstance& p) { setP(p, "Bypass", 1.0f); }, nullptr });
    return c;
}

static int render(const String& plug, const String& out, const String& stateIn) {
    FileOutputStream fo { fresh(out) };
    MemoryBlock st; if (stateIn.isNotEmpty()) File(stateIn).loadFileAsData(st);
    int idx = 0;
    for (auto& c : configs()) {
        auto p = load(plug, c.sr, c.bs);
        if (st.getSize() > 0) p->setStateInformation(st.getData(), (int) st.getSize());
        p->setCurrentProgram(c.preset);
        if (c.set) c.set(*p);
        if (stateIn.isEmpty() && idx == 0) { MemoryBlock s; p->getStateInformation(s); File(out + ".state").replaceWithData(s.getData(), s.getSize()); }
        const int64_t total = (int64_t) (8.0 * c.sr); AudioBuffer<float> b(2, c.bs); MidiBuffer m; uint64_t h = 1469598103934665603ull;
        for (int64_t pos = 0; pos < total; pos += c.bs) {
            fixture(b, c.sr, pos);
            if (c.autom) c.autom(*p, float(pos) / float(total));
            if (String(c.name) == "bypass-on") p->processBlockBypassed(b, m); else p->processBlock(b, m);
            for (int ch = 0; ch < 2; ++ch) { fo.write(b.getReadPointer(ch), sizeof(float) * (size_t) c.bs); h = fnv(b.getReadPointer(ch), (size_t) c.bs, h); }
        }
        std::printf("%2d %-17s %6.0f Hz %5d preset %2d  %016llx\n", idx++, c.name, c.sr, c.bs, c.preset, (unsigned long long) h);
        p->releaseResources();
    }
    return 0;
}

static int bench(const String& plug, double secs) {
    const double sr = 96000; const int bs = 512; auto p = load(plug, sr, bs);
    AudioBuffer<float> b(2, bs), src(2, bs * 64); MidiBuffer m; fixture(src, sr, 0);
    const int64_t blocks = (int64_t) (secs * sr / bs);
    for (int w = 0; w < 200; ++w) { b.copyFrom(0, 0, src, 0, 0, bs); b.copyFrom(1, 0, src, 1, 0, bs); p->processBlock(b, m); }
    double busy = 0;
    for (int64_t k = 0; k < blocks; ++k) {
        const int o = int(k % 64) * bs; b.copyFrom(0, 0, src, 0, o, bs); b.copyFrom(1, 0, src, 1, o, bs);
        const auto t0 = std::chrono::steady_clock::now(); p->processBlock(b, m);
        busy += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
    std::printf("bench %s: %.4f %% of real time (96 kHz, 512, %.0f s)\n", File(plug).getParentDirectory().getParentDirectory().getParentDirectory().getFileName().toRawUTF8(), 100.0 * busy / (blocks * bs / sr), secs);
    return 0;
}

// Hosted VST3 state is JUCE's VST3PluginState wrapper: unwrap it (base64 IComponent -> the plugin's own XML blob).
static String flatten(const MemoryBlock& s, int depth = 0) {
    String txt;
    if (auto x = AudioProcessor::getXmlFromBinary(s.getData(), (int) s.getSize())) txt = x->toString();
    else txt = String::createStringFromData(s.getData(), (int) s.getSize());
    if (depth < 2) if (auto x = parseXML(txt)) if (auto* ic = x->getChildByName("IComponent")) {
        MemoryBlock mb; if (mb.fromBase64Encoding(ic->getAllSubText().trim())) txt += flatten(mb, depth + 1);
    }
    return txt;
}
static String engineOf(AudioPluginInstance& a) { MemoryBlock s; a.getStateInformation(s); return flatten(s); }
static float engineVal(AudioPluginInstance& a, const char* key) {
    const auto e = engineOf(a); const int i = e.indexOf(String(key) + "=");
    if (i < 0) { if (std::getenv("HOST_DUMP")) std::printf("%s\n", e.substring(0, 600).toRawUTF8()); return -999.0f; }
    return e.substring(i + (int) strlen(key) + 1).getFloatValue();
}
static int failures = 0;
static void chk(bool ok, const char* what, const String& d = {}) { std::printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", what, d.isEmpty() ? "" : "  -- ", d.toRawUTF8()); if (!ok) ++failures; }

static int linked(const String& om, const String& al, const String& dir) {
    const double sr = 48000; const int bs = 512;
    auto omega = load(om, sr, bs);
    const float roles[4] = { 0.2f, 0.6f, 0.4f, 0.8f };   // Vocal, Bass, Drums, Instrument
    std::vector<std::unique_ptr<AudioPluginInstance>> al4;
    for (int i = 0; i < 4; ++i) { al4.push_back(load(al, sr, bs)); setP(*al4.back(), "Track Role", roles[i]); }
    setP(*al4[1], "Follow OMEGA", 1.0f);                       // Follow is opt-in: the bass ALPHA only
    // tracks: split the fixture so each ALPHA has a different part
    AudioBuffer<float> src(2, bs), trk[4] = { AudioBuffer<float>(2, bs), AudioBuffer<float>(2, bs), AudioBuffer<float>(2, bs), AudioBuffer<float>(2, bs) }, mix(2, bs);
    MidiBuffer m; FileOutputStream mixIn { fresh(dir + "/linked-mix-in.f32") }, omOut { fresh(dir + "/linked-omega-out.f32") };
    auto runBlock = [&](int64_t pos, bool write) {
        fixture(src, sr, pos);
        for (int i = 0; i < 4; ++i) {
            trk[i].makeCopyOf(src);
            const float g[4] = { 0.5f, 0.9f, 0.7f, 0.35f }; trk[i].applyGain(g[i]);
            al4[(size_t) i]->processBlock(trk[i], m);
        }
        mix.clear(); for (int i = 0; i < 4; ++i) for (int c = 0; c < 2; ++c) mix.addFrom(c, 0, trk[i], c, 0, bs, 0.4f);
        if (write) for (int c = 0; c < 2; ++c) mixIn.write(mix.getReadPointer(c), sizeof(float) * bs);
        omega->processBlock(mix, m);
        if (write) for (int c = 0; c < 2; ++c) omOut.write(mix.getReadPointer(c), sizeof(float) * bs);
    };
    // realtime: ~12 s paced like a host
    int64_t pos = 0; const auto t0 = std::chrono::steady_clock::now();
    for (; pos < (int64_t) (12 * sr); pos += bs) {
        runBlock(pos, true);
        std::this_thread::sleep_until(t0 + std::chrono::microseconds((int64_t) (1e6 * double(pos + bs) / sr)));
    }
    mixIn.flush(); omOut.flush();
    float lv[4]; String dl; for (int i = 0; i < 4; ++i) { lv[i] = engineVal(*al4[(size_t) i], "linkLevelDb"); dl << String(lv[i], 2) << " "; }
    const float b0 = engineVal(*al4[1], "linkBand0"), b3 = engineVal(*al4[1], "linkBand3");
    chk(lv[0] == 0.0f && lv[2] == 0.0f && lv[3] == 0.0f, "Separate binaries, Suggest ALPHAs (vocal, drums, keys): no link offset in their state", "linkLevelDb " + dl);
    chk(lv[1] != 0.0f || b0 != 0.0f || b3 != 0.0f, "Separate binaries, Follow ALPHA (bass): OMEGA.vst3's suggestion reached ALPHA.vst3 and was latched",
        "bass level " + String(lv[1], 2) + " dB, 80 Hz " + String(b0, 2) + " dB");
    // save the session
    MemoryBlock so; omega->getStateInformation(so); std::vector<MemoryBlock> sa(4); for (int i = 0; i < 4; ++i) al4[(size_t) i]->getStateInformation(sa[(size_t) i]);
    const float latched = lv[1];
    omega.reset(); al4.clear();                              // close the session; the bounces reload it from the saved states
    // offline bounce: hold; the Follow ALPHA must not change during it, and two bounces of the reloaded session match
    auto bounce = [&](const char* name) {
        auto o2 = load(om, sr, bs); o2->setStateInformation(so.getData(), (int) so.getSize()); o2->setNonRealtime(true);
        std::vector<std::unique_ptr<AudioPluginInstance>> a2;
        for (int i = 0; i < 4; ++i) { a2.push_back(load(al, sr, bs)); a2.back()->setStateInformation(sa[(size_t) i].getData(), (int) sa[(size_t) i].getSize()); a2.back()->setNonRealtime(true); }
        FileOutputStream f { fresh(dir + "/" + name) }; uint64_t h = 1469598103934665603ull;
        for (int64_t p = 0; p < (int64_t) (12 * sr); p += bs) {
            fixture(src, sr, p);
            for (int i = 0; i < 4; ++i) { trk[i].makeCopyOf(src); const float g[4] = { 0.5f, 0.9f, 0.7f, 0.35f }; trk[i].applyGain(g[i]); a2[(size_t) i]->processBlock(trk[i], m); }
            mix.clear(); for (int i = 0; i < 4; ++i) for (int c = 0; c < 2; ++c) mix.addFrom(c, 0, trk[i], c, 0, bs, 0.4f);
            o2->processBlock(mix, m);
            for (int c = 0; c < 2; ++c) { f.write(mix.getReadPointer(c), sizeof(float) * bs); h = fnv(mix.getReadPointer(c), bs, h); }
        }
        const float after = engineVal(*a2[1], "linkLevelDb");
        return std::make_pair(h, after);
    };
    const auto r1 = bounce("bounce-1.f32"), r2 = bounce("bounce-2.f32");

    chk(r1.second == latched && r2.second == latched, "Session recall + offline bounce: the reloaded Follow ALPHA keeps its latched value through the bounce",
        "saved " + String(latched, 2) + " dB, after bounces " + String(r1.second, 2) + " / " + String(r2.second, 2));
    chk(r1.first == r2.first, "Offline render consistency: two bounces of the reloaded linked session are bit-identical", String::toHexString((int64) r1.first));
    // OMEGA's own saved state: untouched link settings add nothing to it
    auto x = AudioProcessor::getXmlFromBinary(so.getData(), (int) so.getSize());
    chk(x && ! x->hasAttribute("linkOn") && ! x->hasAttribute("linkGroup"), "OMEGA state with default link settings has no new fields (0.5.0 sessions round-trip unchanged)");
    std::printf("\n%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}

static int renderFile(const String& plug, const String& in, const String& out) {
    const double sr = 48000; const int bs = 512; auto p = load(plug, sr, bs);
    MemoryBlock d; File(in).loadFileAsData(d); const auto* f = static_cast<const float*>(d.getData()); const size_t blocks = d.getSize() / (sizeof(float) * 2 * bs);
    FileOutputStream fo { fresh(out) }; AudioBuffer<float> b(2, bs); MidiBuffer m;
    for (size_t k = 0; k < blocks; ++k) {
        for (int c = 0; c < 2; ++c) b.copyFrom(c, 0, f + (k * 2 + (size_t) c) * bs, bs);
        p->processBlock(b, m);
        for (int c = 0; c < 2; ++c) fo.write(b.getReadPointer(c), sizeof(float) * bs);
    }
    return 0;
}

int main(int argc, char** argv) {
    ScopedJuceInitialiser_GUI juce;
    if (argc < 3) { std::fprintf(stderr, "usage: see header\n"); return 2; }
    const String mode = argv[1];
    if (mode == "render") return render(argv[2], argv[3], argc > 4 ? argv[4] : "");
    if (mode == "bench") return bench(argv[2], argc > 3 ? atof(argv[3]) : 60.0);
    if (mode == "linked") return linked(argv[2], argv[3], argv[4]);
    if (mode == "renderfile") return renderFile(argv[2], argv[3], argv[4]);
    return 2;
}

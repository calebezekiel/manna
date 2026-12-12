// MANNA DSP core - CPU benchmark. Stereo, 48 kHz, 256-sample blocks, 60 s of audio per case.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../src/MannaEngine.h"
#include "../src/Presets.h"
using namespace manna;

static double bench(const char* name, Mode mode, bool silentIn, bool withSc, bool spectral = false) {
    const double fs = 48000; const int B = 256; const size_t N = (size_t)(fs * 60);
    MannaEngine e; e.prepare(fs, B, 2); applyPreset(e, 1); e.params().mode = (int)mode; e.params().spectral = spectral; e.reset();
    std::vector<float> l(N), r(N), sc(N);
    for (size_t i = 0; i < N; ++i) {
        float v = silentIn ? 0.f : 0.4f * std::sin(6.2831853f * 55.f * i / 48000.f) + 0.1f * std::sin(6.2831853f * 3000.f * i / 48000.f);
        l[i] = r[i] = v;
        double t = std::fmod(i / fs, 0.46875); sc[i] = withSc ? (float)(0.9 * std::exp(-t / 0.06) * std::sin(6.2831853 * 55 * t)) : 0.f;
    }
    auto t0 = std::chrono::steady_clock::now();
    for (size_t pos = 0; pos + B <= N; pos += B) {
        float* io[2] = {l.data() + pos, r.data() + pos}; const float* s[2] = {sc.data() + pos, sc.data() + pos};
        TransportInfo tr; tr.hasTempo = true; tr.playing = true; tr.bpm = 128; tr.ppqAtBlockStart = pos / fs * 128 / 60;
        e.process(io, 2, s, 2, B, tr);
    }
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    double pct = 100.0 * sec / 60.0;
    std::printf("%-44s %8.3f %% of one core  (%6.1f ns/sample-frame, ~%.0f instances per core)\n", name, pct, sec / N * 1e9, 100.0 / pct);
    return pct;
}
int main() {
    std::printf("MANNA CPU benchmark (stereo, 48 kHz, 256 blocks, 60 s audio)\n");
    bench("Active: AUTO + sidechain kicks", Mode::Auto, false, true);
    bench("Active: AUTO + sidechain + SPECTRAL", Mode::Auto, false, true, true);
    bench("Active: Sync (no sidechain)", Mode::Sync, false, false);
    bench("Active: Gate", Mode::Gate, false, false);
    bench("Input silent, sidechain kicks (analysis only)", Mode::Auto, true, true);
    bench("Idle: input + sidechain silent (fast path)", Mode::Auto, true, false);
}

# MANNA 0.10 (316) - free sidechain shaper + gate, VST3 + AU

Free 316 sidechain volume shaper + trance gate. This folder is the framework-free
C++17 audio engine (src/), the thin JUCE 8 plugin layer + UI (plugin/), tests, and CI (.github/).
Plugin build: cmake -S . -B build-plugin -DMANNA_PLUGIN=ON && cmake --build build-plugin; then run MannaCheck.

## Build and verify
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j
    ./build/manna_tests     # 64 checks, exits non-zero on any failure
    ./build/manna_bench     # CPU per instance
    # sanitizers: -DMANNA_SANITIZE=address,undefined   or   -DMANNA_SANITIZE=thread

## Where things live
| File | What |
|---|---|
| src/EnvelopeLUT.* | 2048-point spline LUT: rasterize (message thread), linear read (audio thread), lock-free triple buffer hand-off |
| src/Smoother.h | 2.0 ms one-pole gain smoother (anti-click) + gate attack/release smoother |
| src/Crossover.h | Zero-latency LR4 crossover (TPT state-variable filters) |
| src/TriggerDetector.* | Sidechain kick detection, Auto-Fit Kick (-30 dB decay + kick pitch -> crossover suggestion) |
| src/MannaEngine.* | Engine: tempo sync, pre-duck, AUTO switching, MIDI triggers, gate, band gains, silence fast path, GUI FIFO |
| src/SpscFifo.h | Lock-free waveform/envelope FIFO for the GUI |
| src/NoDenormals.h | CPU flush-to-zero guard + state flushing |
| src/Presets.* | 12 factory presets (first drafts, tune by ear) |
| tests/test_main.cpp | Test suite |
| bench/bench.cpp | CPU benchmark |

## Plugin integration (next phase)
The JUCE 8 / shared-316-core adapter maps AudioPlayHead -> TransportInfo,
MIDI note-ons -> trigger offsets, APVTS params -> EngineParams atomics, and
Auto-Fit results -> the saved Length/Crossover parameters. Threading contract
is documented at the top of src/MannaEngine.h.

## UI on Caleb's painted art (0.10)
- Source art (not in git): project files `art/manna/MANNA-UI-final-expanded.png` / `-compact.png` -> copy to `art/src-expanded.png` / `art/src-compact.png`.
- `python3 tools/clean_art.py` removes the painted values (knob pointers/arcs, value text, scope traces, gate steps, meters, LEDs)
  and writes `plugin/art/bg_*.jpg` + `plugin/ArtLayout.h` (the exact control geometry the editor uses).
- The editor draws every live value on top; background is resampled once per window size, so it is sharp at 65-150% and cheap to repaint.
- Fonts (OFL): Cinzel SemiBold, Montserrat SemiBold in `plugin/fonts/`.

## 0.10 features
- **SPECTRAL** (switch above the scope): 4-band phase-compensated split (80/200/2500 Hz). Each band ducks by how much of
  it the kick uses, learned from the sidechain at every hit; without a sidechain a kick-shaped default is used.
  Sub ducks >= 11 dB while mids move <= 3 dB (tests). ~0.5% of a core.
- **COVENANT link (no sidechain routing)**: MODE = Covenant Send on the kick track (audio untouched, publishes kicks with
  their timeline position), Covenant Listen on the bass. Listen reports one block + 10 ms latency so every kick is
  published before its audio is due, whatever track order or thread the host uses; host delay compensation keeps the mix
  aligned. Needs transport playing; all instances must be in one host process (normal for Ableton, Logic, FL, Cubase).

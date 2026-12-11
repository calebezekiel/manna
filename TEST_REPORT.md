# MANNA DSP core: test report (2026-12-11)

**Result: 64 / 64 checks pass** on GCC 13 (Release, -Wall -Wextra -Wconversion -Werror),
Clang 18, ASan + UBSan (0 reports) and ThreadSanitizer (0 reports). Full log: test-log.txt.

## Gates
| Gate | Result |
|---|---|
| No NaN/Inf | 40 random fuzz configs (22k-192k, 1-2048 sample blocks, tempo 0-5000/negative, NaN ppq, crossover 0 Hz-1 GHz, +60 dB input): all finite. Host NaN/Inf: state recovers next block. |
| Denormals | CPU flush-to-zero disabled on purpose, impulse + 20 s decay: 0 subnormal samples or state. |
| Block-size invariance | Blocks 1/7/64/333/512/1024 vs 4096 in Sync, AUTO and Gate: **bit-identical** (max diff 0). |
| Sample-rate invariance | 44.1/48/88.2/96/192k gain curves vs 48k: mean diff <= 0.0002, max <= 0.013 (detector timing quantization). |
| Clicks | Instant-duck curve at 1/16, 174 BPM: gain never moves faster than the 2 ms smoother allows at 44.1/48/96k. Random mode/preset/solo/depth changes every block, AUTO switches and gate edges: same bound holds. |
| Real-time safety | 0 heap allocations across all modes, triggers, Auto-Fit and FIFO (counted with an instrumented operator new). No locks, I/O or allocation in src (grep). All shared atomics static_assert lock-free. UI thread swapping presets during playback: valid output, TSan clean. |
| Headroom | Gains are always <= 1. 0 depth (or equal low/high depth) is bit-transparent. All 12 presets: finite, gains in [0,1], output peak <= input peak. |

## Features verified
- Pre-duck: 3 ms auto offset at full low depth; gain is 0.23 when the beat lands (0.99 without).
- Divisions 1/4, 1/8, 1/16, 1/8D: correct duck counts at 120 BPM.
- Sidechain: 12/12 kicks duck, worst onset-to-half-duck 1.73 ms. MIDI: 12/12, sample accurate.
- AUTO: follows the grid, locks to off-grid sidechain kicks, returns to the grid 2 s after they stop; 20 ms crossfades.
- Auto-Fit Kick: -30 dB decay within 10% for 30/60/100 ms kicks; 55 Hz kick estimated at 55 Hz -> 138 Hz crossover suggestion.
- LR4 crossover: sums flat (0.0000 dB, 30 Hz-8 kHz); low band ducks -46 dB while highs stay at 0 dB; Solo Low removes highs (-104 dB).
- Gate: 1/8 off-beat pattern verified step by step.

## CPU (Xeon 2.3 GHz cloud VM, stereo 48 kHz, 256 blocks)
| Case | % of one core | Instances per core |
|---|---|---|
| Active, AUTO + sidechain | 0.19 % | ~520 |
| Active, Sync / Gate | 0.17 % | ~570 |
| Idle (silent in + sidechain) | 0.03 % | ~3,700 |

## Open items for Caleb / next phase
1. **Split-band peak (sound decision):** when low and high depths differ, the LR4 crossover's phase rotation can raise peaks about +2 dB on a kick+bass+square test mix (RMS unchanged). Options: keep LR4 (spec) and let OMEGA catch peaks, or a subtractive split (high = input - low), which is perfectly transparent but separates bands less cleanly. Recommend A/B by ear in the plugin build.
2. Pre-duck applies to the tempo-synced envelope only. Sidechain/MIDI triggers can't look ahead at zero latency.
3. Transport stopped: the internal clock keeps running so live input still pumps (assumption, easy to change).
4. Spec deviation: own SPSC FIFO, smoother and LR4 in place of juce::AbstractFifo / SmoothedValue / LinkwitzRileyFilter, same math, so the core has no JUCE dependency and can sit in the shared 316 core.
5. Not yet done (plugin phase): JUCE 8 VST3/AU wrapper, APVTS state save/load round-trip test, resizable UI, pluginval/auval, on-device CPU, preset tuning by ear.

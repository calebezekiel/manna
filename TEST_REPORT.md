# MANNA 0.9 test report (2026-12-11)

**Verdict: passes every gate on Mac, Windows and Linux.** Installers are unsigned test builds (not for customers yet).

| Gate | Linux (cloud) | Windows (GitHub) | Mac (Caleb's MacBook) |
|---|---|---|---|
| Engine tests (68 checks) | 68/68 + ASan/UBSan + TSan clean | 68/68 | 68/68 |
| Plugin check, MannaCheck (18 checks) | 18/18 | 18/18 | 18/18 |
| pluginval strictness 10, VST3 | SUCCESS | SUCCESS | SUCCESS |
| pluginval strictness 10, AU | - | - | SUCCESS |
| auval (aumf Mna1 Ts16) | - | - | AU VALIDATION SUCCEEDED |
| Architectures | x86_64 | x86_64 | universal: x86_64 + arm64 |
| CPU, full plugin active / idle | 0.24% / 0.02% | 0.26% / 0.01% | 0.30% / 0.02% of one core |

Proof logs: proof/MANNA-Linux-Proof.zip, proof/MANNA-Windows-Proof.zip, proof/MANNA-Mac-Proof.zip.

## Engine (68 checks)
NaN/Inf fuzz (40 configs, NaN ppq, extreme tempo/params), denormals with CPU flush-to-zero off, bit-identical output at every block size (1-4096),
sample-rate invariance (44.1-192 kHz), click-free gain (2 ms slew bound, incl. random mode/preset/solo switching), 0 heap allocations on the
audio thread, lock-free GUI FIFO, LR4 crossover sums flat, sidechain onset <= 1.7 ms, MIDI sample-accurate, AUTO grid <-> sidechain switching,
Auto-Fit Kick within 10%, gate patterns, all 12 presets.

## Plugin (18 checks, MannaCheck)
All 12 presets at 44.1/48/96 kHz: finite, ducking, settled output peak <= dry peak (+0.00 dB worst). Block-size invariance through the real
processor. State save/load: all 17 parameters, curve, gate pattern, preset, UI size + view; save-load-save byte-identical; restored plugin
sounds identical. Editor: compact 880x250 / expanded 880x640, resizable 70-250% with locked aspect, size + view restored on reopen. CPU.

## Headroom (316 rule)
Auto Gain (default on): slow level match to the dry signal, capped so the settled output peak never exceeds the dry peak (-3..+6 dB range).
This also absorbs the crossover's phase-rotation peak bump when low and high depths differ (+3.1 dB on a square-wave torture mix without
auto gain, +0.1 dB with it). Equal band depths use a full-band path that is bit-transparent.

## Fixed during verification
- pluginval (Windows) caught a state-restore edge case on on/off switches; every parameter is now restored exactly.
- Editor now reads the saved window size before setting resize limits (non-default size restore is tested).

## Not done yet (before selling/giving away)
- Code signing + notarization (Apple $99/yr; Windows signing) - installers are unsigned test builds.
- A listening test in a real DAW (Ableton sidechain routing, MIDI trigger) and preset tuning by ear.
- Logo A (falling manna) is the default; swap if Caleb picks another.

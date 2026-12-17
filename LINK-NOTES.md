# OMEGA 0.5.0 + ALPHA link (OMEGA side) — build notes and gates

Branch: `claude/project-thread-ja4bnr` (orphan). Commit 1 = the verified ZIP, byte for byte (manifest SHA-256
`9eff1339…a619d`, 16/16 files OK). Commit 2 = the link. Review the link as `git diff <commit 1> HEAD`.
Not merged anywhere; nothing built here was installed, packaged or sent to the Mac.

## What ALPHA 0.17 actually does (the contract matched)
- Protocol: `covenant::Bus` v1 (`kMagic` "316C", `kVersion` 1), 128 seqlock slots, 10 octave bands. OMEGA carries
  `Source/covenant/CovenantBus.h` **byte-identical** to ALPHA's (sha256 `54fbb1a4…c9c5`).
- Track identity: slot index + the ALPHA's random 64-bit owner token; a slot whose heartbeat is >5 s old is reclaimed
  by the next ALPHA (new token). OMEGA resets its view of a track whenever the token changes.
- Telemetry: role, ~3 s level, peak, crest, own GR, 10 bands, frame counter, ~30 Hz from ALPHA's worker thread.
- OMEGA -> ALPHA: `Suggestion{serial, bandGainDb[10] ±3, compAmountDelta ±0.25, levelDb −6..+3}`. ALPHA takes a new
  suggestion only when `serial` changes, maps the 10 bands to its 5 Auto EQ bands, shows it (Suggest, default) or with
  Follow OMEGA latches it into its saved state and smooths it on its audio thread.
- Reconnect: ALPHA treats `omegaOwner != 0` as "connected"; Follow values stay latched when OMEGA goes away.

**Gap found:** ALPHA 0.17's bus is a static inside ALPHA's own binary. A separate OMEGA.vst3 cannot see it, even in
the same host process, so the 0.17 link can never connect to a real OMEGA. Fix, without a second protocol:
`Source/covenant/CovenantShm.h` maps the same v1 `Bus` from a named shared-memory block, plus fields appended after
the bus: OMEGA's heartbeat (a crashed OMEGA reads as gone after 3 s) and open/close bookkeeping. Every v1 offset is
unchanged. ALPHA needs the matching ~50-line change:
`companion/alpha-0.18-shared-bus.patch` (not applied to the ALPHA thread's code; that merge is separate).

## macOS segment size (Caleb's Darwin patch)
Darwin's `fstat` on a POSIX shm object reports the length rounded up to whole host pages, so the exact-size check would
mark every Mac block Incompatible. `open()` now also accepts exactly the page-rounded size on `__APPLE__` (not any larger
size); magic + version still guard the contents. Linux/Windows behaviour unchanged.

## Audit fixes (2026-12-16)
- Reopened session: the first suggestion to each track now goes straight to the plan. Before, a new OMEGA ramped up
  from 0 at 1 dB per second, so a Follow ALPHA reloaded at -2.5 dB was pulled to -1.0 dB and back over ~3 s (test:
  worst detour 1.5 dB before, 0.0 dB after). Later changes are still limited to 1 dB per decision.
- macOS: an shm object can be sized only once. If ALPHA and OMEGA create the block at the same moment, the second
  `ftruncate` fails; `open()` now re-reads the size and continues instead of turning the link off. (Linux allows
  re-sizing, so this path is reviewed but only exercisable on a Mac.)

## Session scope (no cross-linking between host sessions)
The block is **one per host process**: `/316cov1.p<pid>.g<group>` (Windows `Local\316cov1.p<pid>.g<group>`).
A DAW session is one process, so ALPHA and OMEGA in it always meet; two DAWs, two DAW instances, or a DAW plus a
separate bounce/render process can never see each other's tracks or leader, whatever their link group. Link groups
1–8 split further inside one process. The block is refcounted; the last ALPHA/OMEGA to close removes its name, so a
normal quit leaves nothing in shared memory (a crashed host may leave one ~50 KB block until reboot; a later process
that reuses the same id ignores its stale slots by heartbeat). ALPHA passes its real process id to `claimSlot`.
Limit: hosts that run ALPHA and OMEGA in *different* sandbox processes (e.g. Bitwig "individually", Reaper
"separate process" bridging) do not link; the link stays off and both plugins work normally. Not covered: two
projects playing at once inside one host process (e.g. Reaper project tabs) — use different link groups; transport
(ppq) matching would close this and needs ALPHA to publish ppq (it sends 0 today).

## What changed in OMEGA
- `Source/link/OmegaLink.h` (new): one link worker thread per OMEGA binary (~30 Hz). Leads the group (a second OMEGA
  waits on standby; a dead leader is taken over after 3 s), reads live ALPHA slots, decides once a second:
  level toward a per-role place in the mix (half the error, 1 dB deadband, −6..+3), trims tonal lumps (>4 dB above
  neighbours, never a bass/kick foundation), unmasking (keys/guitar/pad/bus −1.5 dB at 2–4 kHz while a vocal plays;
  bass −1 dB at 63 Hz under a kick). Quantised to 0.5 dB, max 1 dB move per decision, resent only on change,
  compAmountDelta always 0. 3 s warm-up per track. Stale (1.5 s), silent, empty-window, garbage and unknown-role data
  never produce a suggestion; last one is held. Offline render (`setNonRealtime(true)`) = nothing new is sent.
- `PluginProcessor.*`: register/unregister the link client, `setNonRealtime` override, `linkOn`/`linkGroup` saved
  only when changed from defaults (on, group 1). **`processBlock` is untouched**: the audio thread never calls the link.
- `CMakeLists.txt`: `Source` on the include path. Plugin IDs, bundle ID, codes and every parameter ID unchanged.
- Not in this slice: OMEGA UI for the link (belongs on the Onyx UI branch), ppq session matching (ALPHA sends 0),
  macOS app-group shm name for sandboxed hosts.

## Build (Linux x86_64 here; Mac commands in README.md are unchanged)
JUCE 8.0.6 at `51a8a6d7` (verified). ALPHA plugin uses its own pin, JUCE 8.0.12 (`29396c2`). Ubuntu 24.04, GCC 13.3.
`cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DOMEGA_CHECK=OFF -DJUCE_DIR=<JUCE 8.0.6> && cmake --build build --target OMEGA_VST3`
All gates: `tests/run-link-gates.sh <JUCE 8.0.6> <JUCE 8.0.12> <ALPHA 0.17 src> <workdir>` (each command in it was
run by hand for these results; the script as a whole was syntax-checked, not run end to end).

## Results (proof/link-0.5.0-linux/)
| Gate | Result |
|---|---|
| Unlinked output = pinned baseline: 27 configs (44.1/48/96 kHz × blocks 64/333/1024, all 12 presets, Glory max, Limiter mode, every knob max, every knob min, automation sweep, host bypass) | **bit-identical**, 91,420,840 bytes, 0 non-finite |
| 0.5.0 saved state loaded into both builds | **bit-identical** |
| OMEGA output while linked to 4 ALPHAs vs baseline OMEGA on the same input | **bit-identical** |
| OMEGA.vst3 + 4 ALPHA.vst3 as separate binaries, one process | suggestion arrives; Follow (bass) latched −1.0 dB / 80 Hz −0.5 dB; Suggest ALPHAs 0.0 |
| Session recall + offline bounce, twice | latched value kept; two bounces bit-identical |
| Default link settings add nothing to OMEGA's state | PASS |
| Link tests (synthetic, separate sessions + kill −9, block lifetime, 4 real ALPHA engines) | **37/37**; TSan 37/37 clean; ASan+UBSan 37/37 clean |
| Separate sessions: this process + a second "DAW" (ALPHA+OMEGA) + a render process (ALPHA only), all group 1 | each OMEGA leads and sees only its own 2 ALPHAs; render-process ALPHA never sees an OMEGA; no blocks left after exit |
| Two OmegaLinkHost processes each running OMEGA.vst3 + 4 ALPHA.vst3 at the same time | both pass, same values as a solo run (bass −1.0 dB); 0 blocks left |
| ALPHA 0.17 engine tests with the companion patch | 95/95 (same count as 0.17 proof) |
| CPU, 96 kHz/512, 60 s, one pinned core, 7 interleaved runs | base median **2.06 %** [1.95–2.19], link median **2.05 %** [2.03–2.19] (5 interleaved runs, after the Darwin patch): no change (noise) |
| Link worker thread (not audio) | 1.6 µs/pass with 4 ALPHAs (0.005 % of a core), 38 µs with 128 (0.11 %) |
| pluginval strictness 10, seed 316 | same 3 failures on **both** base and link (bool params not restored by setStateInformation): pre-existing in 0.5.0, not caused by the link |

## Pending (not verified here)
Intel Mac build + AU, Ableton same-session link, macOS shm under sandboxed hosts (app-group name), Windows build of
CovenantShm.h (written, not compiled), real-mix listening of the suggestions, ALPHA UI showing OMEGA's suggestion,
OMEGA link UI (Onyx branch), pluginval bool-restore finding (baseline), merge of the ALPHA patch.

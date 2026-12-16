#!/usr/bin/env bash
# Reproduce every OMEGA link gate on Linux (x86_64). Usage:
#   tests/run-link-gates.sh <JUCE-8.0.6 checkout> <JUCE-8.0.12 checkout> <ALPHA 0.17 source dir> <work dir>
# The ALPHA source gets companion/alpha-0.18-shared-bus.patch applied in a copy; the original is never modified.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd); J6=$1; J12=$2; ALPHA=$3; W=$4
mkdir -p "$W/out/linked"
sha256sum -c "$REPO/SOURCE_SHA256SUMS.txt" | grep -v ': OK$' || true   # CMakeLists.txt and the two PluginProcessor files differ on purpose (link changes)
cmp "$REPO/Source/covenant/CovenantBus.h" "$ALPHA/src/covenant/CovenantBus.h" && echo "CovenantBus.h byte-identical to ALPHA's"


# baseline = the verified ZIP commit; link = this tree
git -C "$REPO" worktree add -f "$W/base-src" "$(git -C "$REPO" rev-list --max-parents=0 HEAD)" >/dev/null 2>&1 || true
for b in base link; do src=$REPO; [ $b = base ] && src=$W/base-src
  cmake -S "$src" -B "$W/build-$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOMEGA_CHECK=OFF -DJUCE_DIR="$J6" >/dev/null
  cmake --build "$W/build-$b" --target OMEGA_VST3 >/dev/null; done
rm -rf "$W/alpha" && cp -a "$ALPHA" "$W/alpha" && (cd "$W/alpha" && patch -p1 < "$REPO/companion/alpha-0.18-shared-bus.patch")
cmp "$REPO/Source/covenant/CovenantShm.h" "$W/alpha/src/covenant/CovenantShm.h" && echo "CovenantShm.h byte-identical on both sides"
cmake -S "$W/alpha" -B "$W/build-alpha-core" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build "$W/build-alpha-core" >/dev/null
cmake -S "$W/alpha" -B "$W/build-alpha-plugin" -G Ninja -DCMAKE_BUILD_TYPE=Release -DALPHA_PLUGIN=ON -DFETCHCONTENT_SOURCE_DIR_JUCE="$J12" >/dev/null
cmake --build "$W/build-alpha-plugin" --target Alpha_VST3 >/dev/null
cmake -S "$REPO/tests/host" -B "$W/build-host" -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR="$J6" >/dev/null && cmake --build "$W/build-host" >/dev/null

echo "== ALPHA's own engine tests with the patch"; (cd "$W" && "$W/build-alpha-core/alpha_tests" | tail -1)
echo "== link tests"; g++ -std=c++17 -O2 -I"$W/alpha/src" -I"$REPO/Source" "$REPO/tests/LinkTests.cpp" "$W/build-alpha-core/libalpha_core.a" -lpthread -o "$W/linktests"
(cd "$W" && ./linktests | tee "$W/out/linktests.txt" | tail -3)
for san in thread address,undefined; do
  g++ -std=c++17 -O1 -g -fsanitize=$san -I"$W/alpha/src" -I"$REPO/Source" "$REPO/tests/LinkTests.cpp" "$W/alpha/src/AlphaEngine.cpp" "$W/alpha/src/Presets.cpp" -lpthread -o "$W/linktests-$san"
  (cd "$W" && ./linktests-$san > "$W/out/linktests-$san.txt" 2>&1; echo "$san: $(tail -1 "$W/out/linktests-$san.txt")"); done

H=$W/build-host/OmegaLinkHost_artefacts/Release/OmegaLinkHost; B=$W/build-base/OMEGA_artefacts/Release/VST3/OMEGA.vst3
L=$W/build-link/OMEGA_artefacts/Release/VST3/OMEGA.vst3; A=$W/build-alpha-plugin/Alpha_artefacts/Release/VST3/ALPHA.vst3; O=$W/out
echo "== baseline bit-match (27 configs)"; xvfb-run -a "$H" render "$B" "$O/base.f32" > "$O/base.txt"; xvfb-run -a "$H" render "$L" "$O/link.f32" > "$O/link.txt"
cmp "$O/base.f32" "$O/link.f32" && echo "bit-identical"
echo "== 0.5.0 state into both"; xvfb-run -a "$H" render "$B" "$O/base-st.f32" "$O/base.f32.state" >/dev/null; xvfb-run -a "$H" render "$L" "$O/link-st.f32" "$O/base.f32.state" >/dev/null
cmp "$O/base-st.f32" "$O/link-st.f32" && echo "bit-identical"
echo "== OMEGA.vst3 + 4 ALPHA.vst3 in one process"; xvfb-run -a "$H" linked "$L" "$A" "$O/linked"
xvfb-run -a "$H" renderfile "$B" "$O/linked/linked-mix-in.f32" "$O/linked/base-on-mix.f32"
cmp "$O/linked/base-on-mix.f32" "$O/linked/linked-omega-out.f32" && echo "linked OMEGA output bit-identical to baseline"
echo "== CPU (96 kHz / 512, 60 s, one pinned core, interleaved x7)"
for i in 1 2 3 4 5 6 7; do xvfb-run -a taskset -c 2 "$H" bench "$B" 60 | sed 's/^/base /'; xvfb-run -a taskset -c 2 "$H" bench "$L" 60 | sed 's/^/link /'; done | tee "$O/bench.txt"

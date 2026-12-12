#!/bin/bash
# Builds "00 INSTALL MANNA (latest).pkg" from a finished plugin build.
#   tools/make-mac-installer.sh <build-plugin dir> <output dir>
# The installer removes any older MANNA (VST3 + AU, /Library and ~/Library) before installing.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${1:-build-plugin}"; OUT="${2:-.}"
VERSION=$(grep -E '^project\(Manna VERSION' "$ROOT/CMakeLists.txt" | sed -E 's/.*VERSION ([0-9.]+).*/\1/')
VST3="$BUILD/Manna_artefacts/Release/VST3/MANNA.vst3"
AU="$BUILD/Manna_artefacts/Release/AU/MANNA.component"
test -d "$VST3" && test -d "$AU"
TMP=$(mktemp -d)
mkdir -p "$TMP/vst3" "$TMP/au" "$OUT/releases"
cp -R "$VST3" "$TMP/vst3/" && cp -R "$AU" "$TMP/au/"
pkgbuild --root "$TMP/vst3" --identifier com.threesixteen.manna.vst3 --version "$VERSION" \
  --scripts "$ROOT/tools/mac-scripts" --install-location "/Library/Audio/Plug-Ins/VST3" "$TMP/vst3.pkg"
pkgbuild --root "$TMP/au" --identifier com.threesixteen.manna.au --version "$VERSION" \
  --install-location "/Library/Audio/Plug-Ins/Components" "$TMP/au.pkg"
productbuild --package "$TMP/vst3.pkg" --package "$TMP/au.pkg" "$OUT/releases/MANNA-$VERSION-Mac-Installer.pkg"
cp "$OUT/releases/MANNA-$VERSION-Mac-Installer.pkg" "$OUT/00 INSTALL MANNA (latest).pkg"
rm -rf "$TMP"
echo "Built $OUT/00 INSTALL MANNA (latest).pkg (version $VERSION); archived in $OUT/releases/"

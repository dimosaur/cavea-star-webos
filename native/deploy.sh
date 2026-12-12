#!/bin/sh
# Packages native/pkg (build.sh first), installs it on the TV ("tv" device) and launches it.
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/cavea-native-ipk"
rm -rf "$OUT" && mkdir -p "$OUT"
node scripts/ares.mjs ares-package native/pkg -o "$OUT"
node scripts/ares.mjs ares-install -d tv "$OUT"/io.github.dimosaur.caveastar_*_arm.ipk
node scripts/ares.mjs ares-launch -d tv io.github.dimosaur.caveastar

#!/bin/sh
# Cross-compiles Cavea Star (native) for webOS in Docker (image isa-webos-build from docker/Dockerfile, toolchain
# volume isa-tc) and assembles the app in pkg/: appinfo and icons, the app, the assets, and the patched
# inputstream.adaptive (built by isa/build.sh when missing).
set -e
cd "$(dirname "$0")"
[ -f isa/out/inputstream.adaptive.so ] || isa/build.sh
# the version is package.json's (the release's): appinfo.json's own is only a placeholder
v=$(sed -n 's/^  "version": *"\([^"]*\)".*/\1/p' ../package.json)
[ -n "$v" ] || { echo "no version in package.json"; exit 1; }
rm -rf pkg && mkdir -p pkg/isa
docker run --rm -e V="$v" --tmpfs /b:size=3g,exec -v isa-tc:/opt/tc:ro -v "$PWD":/src:ro -v "$PWD/pkg":/out \
  isa-webos-build sh -c '
  set -e
  cd /b
  cmake -DCMAKE_TOOLCHAIN_FILE=/src/webos.cmake -DPLATFORM=webos -DAPP_VERSION="$V" -DCMAKE_BUILD_TYPE=Release /src >configure.log 2>&1 ||
    { tail -30 configure.log; exit 1; }
  make -j8 cavea-native >make.log 2>&1 || { grep -E "error|undefined" make.log | head -40; tail -15 make.log; exit 1; }
  echo "$(grep -c "warning:" make.log) warnings"
  T=/opt/tc/arm-webos-linux-gnueabi_sdk-buildroot/bin/arm-webos-linux-gnueabi
  cp cavea-native /out/ && $T-strip /out/cavea-native'
cp webos/* pkg/
sed "s/\"version\": *\"[^\"]*\"/\"version\": \"$v\"/" webos/appinfo.json > pkg/appinfo.json
cp -R assets pkg/assets
cp isa/out/inputstream.adaptive.so pkg/isa/
cp -R licenses pkg/licenses
cp ../LICENSE pkg/licenses/GPL-3.0.txt
cp -R isa/src/inputstream.adaptive/LICENSES pkg/licenses/inputstream.adaptive
(cd third_party && for f in cjson/LICENSE freetype/LICENSE.TXT harfbuzz/COPYING fribidi/COPYING; do
  cp $f ../pkg/licenses/"$(echo $f | tr / -)"; done; cp webp/COPYING ../pkg/licenses/libwebp-COPYING)
ls -l pkg/cavea-native pkg/isa/inputstream.adaptive.so

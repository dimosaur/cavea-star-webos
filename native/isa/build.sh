#!/bin/sh
# Builds Kodi's inputstream.adaptive (tag 22.3.24-Piers) with isa-webos26.patch for webOS 26, in Docker:
# image isa-webos-build (docker/Dockerfile), toolchain volume isa-tc.
# Output: isa/out/inputstream.adaptive.so, which build.sh puts in the app's isa/ folder.
set -e
cd "$(dirname "$0")"
ISA_TAG=22.3.24-Piers
ISA_COMMIT=4bbfbc67f97b5c06760c7b40bfc51b787e4bd542 # (a tag can be moved)
KODI_COMMIT=1e1682c995a4a36d78f9cfff803de127a688e33a # the Kodi build files of the same nightly
mkdir -p src out
# each source is set up in a scratch folder and moved in place once complete: a failed run leaves nothing half-done
if [ ! -d src/inputstream.adaptive ]; then
  rm -rf src/.isa
  git clone -q --depth 1 --branch "$ISA_TAG" https://github.com/xbmc/inputstream.adaptive src/.isa
  [ "$(git -C src/.isa rev-parse HEAD)" = "$ISA_COMMIT" ] || { echo "inputstream.adaptive $ISA_TAG is not $ISA_COMMIT"; exit 1; }
  git -C src/.isa apply "$PWD/isa-webos26.patch"
  mv src/.isa src/inputstream.adaptive
fi
if [ ! -d src/xbmc ]; then
  rm -rf src/.xbmc
  git init -q src/.xbmc
  git -C src/.xbmc remote add origin https://github.com/xbmc/xbmc
  git -C src/.xbmc sparse-checkout set --no-cone /cmake/ /xbmc/addons/ /xbmc/interfaces/json-rpc/schema/version.txt /version.txt
  git -C src/.xbmc fetch -q --depth 1 --filter=blob:none origin "$KODI_COMMIT"
  git -C src/.xbmc checkout -q FETCH_HEAD
  mv src/.xbmc src/xbmc
fi
# sources read-only and the build in a tmpfs: a missing Kodi file once made Kodi's cmake copy the whole filesystem
docker run --rm --tmpfs /b:size=4g,exec -v isa-tc:/opt/tc:ro -v "$PWD/src":/src:ro -v "$PWD/defs":/defs:ro \
  -v "$PWD/webos.cmake":/webos.cmake:ro -v "$PWD/out":/out isa-webos-build sh -c '
  set -e
  cd /b
  cmake -DADDONS_TO_BUILD=inputstream.adaptive -DADDONS_DEFINITION_DIR=/defs -DADDON_SRC_PREFIX=/src \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/b/install -DCMAKE_TOOLCHAIN_FILE=/webos.cmake \
    -DCORE_SYSTEM_NAME=linux -DCORE_PLATFORM_NAME=webos -DBUILD_TESTING=OFF /src/xbmc/cmake/addons >configure.log 2>&1 ||
    { tail -30 configure.log; exit 1; }
  make -j8 >make.log 2>&1 || { tail -30 make.log; exit 1; }
  cp "$(find /b -path "*inputstream.adaptive-build/inputstream.adaptive.so.*" -type f | head -1)" /out/inputstream.adaptive.so &&
  /opt/tc/arm-webos-linux-gnueabi_sdk-buildroot/bin/arm-webos-linux-gnueabi-strip /out/inputstream.adaptive.so'
ls -l out/inputstream.adaptive.so

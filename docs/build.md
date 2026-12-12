# Building Cavea Star

Needs Docker, Node.js 22 and the [webOS toolchain](https://github.com/openlgtv/buildroot-nc4) `2026.11-webos`.

Once, with the toolchain's `arm-webos-linux-gnueabi_sdk-buildroot-<host arch>.tar.gz` in the current folder:

```sh
npm ci
docker build -t isa-webos-build native/docker
docker volume create isa-tc
docker run --rm -v isa-tc:/opt/tc -v "$PWD":/dl:ro isa-webos-build sh -c \
  'tar -xzf /dl/arm-webos-linux-gnueabi_sdk-buildroot-*.tar.gz -C /opt/tc && /opt/tc/arm-webos-linux-gnueabi_sdk-buildroot/relocate-sdk.sh'
npm run ares -- ares-setup-device   # name the TV "tv"
```

Then:

```sh
native/build.sh    # builds into native/pkg
native/deploy.sh   # installs on the TV and starts it
```

The first build takes longer: it also downloads and compiles Kodi's inputstream.adaptive, which plays the video.

On a Mac, the interface runs without video (Homebrew `sdl2-compat`, `cmake`, `pkg-config`):

```sh
cmake -S native -B build-mac && cmake --build build-mac -j8 && CAVEA_SHOW=1 build-mac/cavea-native
```

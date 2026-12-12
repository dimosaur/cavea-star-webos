# The build image (isa-webos-build): the webOS toolchain itself is mounted from the isa-tc volume.
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake make git patch ca-certificates curl xz-utils file python3 \
 && rm -rf /var/lib/apt/lists/*

#!/bin/sh
# Builds out/localbox-ssl-trust.nsp with devkitPro in docker. Atmosphère-libs (GPLv2) is fetched
# at the commit network_mitm was made for; nothing is installed on this computer.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
AMS_LIBS_COMMIT=d3083af1827cd6ca2a96feb9316eb85cd01bae1f
if [ ! -d "$HERE/Atmosphere-libs/.git" ]; then
    git clone --filter=blob:none https://github.com/Atmosphere-NX/Atmosphere-libs.git "$HERE/Atmosphere-libs"
fi
git -C "$HERE/Atmosphere-libs" cat-file -e "$AMS_LIBS_COMMIT" 2>/dev/null || git -C "$HERE/Atmosphere-libs" fetch --depth 1 origin "$AMS_LIBS_COMMIT"
git -C "$HERE/Atmosphere-libs" checkout -q "$AMS_LIBS_COMMIT"
IMAGE="devkitpro/devkita64@sha256:${DEVKITA64_DIGEST:-}"
[ -n "${DEVKITA64_DIGEST:-}" ] || IMAGE="devkitpro/devkita64:latest"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$HERE:/work" -v "$HERE/../shared:/shared:ro" -w /work "$IMAGE" make -j"$(nproc)"
ls -la "$HERE/out/localbox-ssl-trust.nsp"

#!/bin/sh
# Build the GPLv2 LocalBox Tesla overlay with pinned libtesla.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
COMMIT=f766e9b607a05e9756843cbd62b3bfb98be1646c
DEPS="$HERE/build/deps"
mkdir -p "$DEPS"
if [ ! -d "$DEPS/libtesla/.git" ]; then
    git clone https://github.com/WerWolv/libtesla.git "$DEPS/libtesla"
fi
git -C "$DEPS/libtesla" cat-file -e "$COMMIT" 2>/dev/null || git -C "$DEPS/libtesla" fetch --depth 1 origin "$COMMIT"
mkdir -p "$DEPS/libtesla-themed/include"
git -C "$DEPS/libtesla" show "$COMMIT:include/tesla.hpp" > "$DEPS/libtesla-themed/include/tesla.hpp"
git -C "$DEPS/libtesla" show "$COMMIT:include/stb_truetype.h" > "$DEPS/libtesla-themed/include/stb_truetype.h"
# Upstream has a fixed palette. Make only the palette mutable to follow the console theme.
sed -i 's/constexpr Color Color/inline Color Color/g' "$DEPS/libtesla-themed/include/tesla.hpp"
IMAGE="devkitpro/devkita64:latest"
[ -z "${DEVKITA64_DIGEST:-}" ] || IMAGE="devkitpro/devkita64@sha256:$DEVKITA64_DIGEST"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$HERE:/work" -w /work/overlay "$IMAGE" make -j"$(nproc)"

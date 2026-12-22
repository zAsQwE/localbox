#!/bin/sh
# Builds LocalBox for Switch with devkitPro in docker (nothing is installed on this computer):
#   sysmodule/localbox-server.nsp  — the background server
#   app/localbox.nro               — the launcher; carries the modules in its romfs and installs them
#   build/sd/                      — the SD card layout (copy its contents to the root of the SD card)
# The image can be pinned by digest (DEVKITA64_DIGEST); files are built as the current user.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
IMAGE="devkitpro/devkita64@sha256:${DEVKITA64_DIGEST:-}"
[ -n "${DEVKITA64_DIGEST:-}" ] || IMAGE="devkitpro/devkita64:latest"
run() { docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$HERE:/work" -w "/work/$1" "$IMAGE" make -j"$(nproc)"; }
run sysmodule
"$HERE/overlay/build.sh"
mkdir -p "$HERE/app/romfs/modules"
cp "$HERE/overlay/localbox.ovl" "$HERE/app/romfs/modules/localbox.ovl"
cp "$HERE/sysmodule/localbox-server.nsp" "$HERE/app/romfs/modules/localbox-server.nsp"
rm -f "$HERE/app/romfs/modules/localbox-ssl-trust.nsp"
# The launcher carries the modules in romfs; make does not notice romfs changes, so always relink it.
rm -f "$HERE/app/localbox.nro"
run app
rm -rf "$HERE/build/sd"
mkdir -p "$HERE/build/sd/switch/localbox"
mkdir -p "$HERE/build/sd/switch/.overlays"
cp "$HERE/overlay/localbox.ovl" "$HERE/build/sd/switch/.overlays/localbox.ovl"
cp "$HERE/app/localbox.nro" "$HERE/build/sd/switch/localbox/localbox.nro"
ls -la "$HERE/app/localbox.nro" "$HERE/sysmodule/localbox-server.nsp"

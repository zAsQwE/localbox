#!/bin/sh
# Packs the LocalBox launcher as an installable NSP (an icon on the HOME menu), with the same
# program and modules as localbox.nro.
#
# Needs two things this repository cannot ship:
#   KEYS=/path/prod.keys      your own console's keys (dumped with Lockpick_RCM)
#   HACBREWPACK=/path/hacbrewpack   the hacBrewPack tool
# Installing an NSP built this way needs a console set up for homebrew NSPs.
#
#   KEYS=~/.switch/prod.keys HACBREWPACK=~/bin/hacbrewpack nsp/build-nsp.sh
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
TITLE_ID=0500000004c42000
: "${KEYS:?set KEYS to your prod.keys}"
: "${HACBREWPACK:?set HACBREWPACK to the hacbrewpack program}"
[ -f "$KEYS" ] || { echo "no keys file: $KEYS" >&2; exit 1; }
[ -x "$HACBREWPACK" ] || { echo "not a program: $HACBREWPACK" >&2; exit 1; }
"$HERE/build-switch.sh"

OUT="$HERE/build/nsp"
rm -rf "$OUT"
mkdir -p "$OUT/exefs" "$OUT/control" "$OUT/romfs"
IMAGE="devkitpro/devkita64@sha256:${DEVKITA64_DIGEST:-}"
[ -n "${DEVKITA64_DIGEST:-}" ] || IMAGE="devkitpro/devkita64:latest"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$HERE:/work" -w /work "$IMAGE" sh -c '
    set -e
    elf2nso app/localbox.elf build/nsp/exefs/main
    npdmtool nsp/localbox-app.json build/nsp/exefs/main.npdm
    nacptool --create "LocalBox" "LocalBox" "$(sed -n "s/^APP_VERSION[^=]*=[[:space:]]*//p" app/Makefile)" build/nsp/control/control.nacp --titleid='"$TITLE_ID"'
'
cp "$HERE/app/icon.jpg" "$OUT/control/icon_AmericanEnglish.dat"
cp -r "$HERE/app/romfs/." "$OUT/romfs/"
cd "$OUT"
"$HACBREWPACK" -k "$KEYS" --titleid "$TITLE_ID" --titlename LocalBox --titlepublisher LocalBox \
    --exefsdir exefs --romfsdir romfs --controldir control --nologo --nspdir nsp
ls -la "$OUT/nsp/"

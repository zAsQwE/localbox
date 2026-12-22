#!/bin/sh
# mbedtls 2.28.10 (the version devkitPro ships for the Switch) for the Linux test build.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/deps && cd build/deps
[ -d mbedtls-2.28.10 ] && exit 0
curl -sfL -o mbedtls-2.28.10.tar.bz2 https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-2.28.10/mbedtls-2.28.10.tar.bz2
# SHA-256 published in the release notes and mbedtls-2.28.10-sha256sum.txt
echo "19e5b81fdac0fe22009b9e2bdcd52d7dcafbf62bc67fc59cf0a76b5b5540d149  mbedtls-2.28.10.tar.bz2" | sha256sum -c -
tar -xjf mbedtls-2.28.10.tar.bz2

#!/usr/bin/env python3
"""Build LocalBox Android APK with the embedded Go engine (no Termux).
Requires Go, JDK 17+, Android SDK/NDK and Gradle 8.13 (or ./gradlew).
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parent


def verify_lan_apk(apk):
    """Reject accidentally bundled legacy networking/patching classes before exporting."""
    forbidden = ('ApkPatch', 'ApkInstall', 'ApkInspection', 'ApkSelection', 'ApkResult',
                 'BinaryManifest', 'EcastDex', 'NetworkDex', 'GameEndpoints', 'LocalVpnService', 'TcpProxy')
    with zipfile.ZipFile(apk) as archive:
        for name in archive.namelist():
            if name.endswith('.dex'):
                data = archive.read(name)
                for classname in forbidden:
                    if ('Ltv/localbox/vpn/' + classname).encode() in data:
                        raise RuntimeError(f'Legacy class in LAN APK: {classname}')
        manifest = archive.read('AndroidManifest.xml')
        for value in ('BIND_VPN_SERVICE', 'REQUEST_INSTALL_PACKAGES', 'android.net.VpnService'):
            if any(value.encode(encoding) in manifest for encoding in ('utf-8', 'utf-16le')):
                raise RuntimeError(f'Legacy permission/service in LAN APK: {value}')


def build(options):
    sdk = Path(options.sdk or os.environ.get('ANDROID_HOME') or Path.home()/'Android/Sdk').resolve()
    available = list((sdk/'ndk').glob('*/toolchains/llvm/prebuilt/linux-x86_64'))
    if not available:
        raise RuntimeError('Android NDK for Linux x86_64 not found. Pass --sdk or ANDROID_HOME.')
    ndk = max(available, key=lambda p: tuple(int(n) for n in p.parents[3].name.split('.')))
    bins = ndk/'bin'
    env = dict(os.environ, ANDROID_HOME=str(sdk), ANDROID_SDK_ROOT=str(sdk),
               GOCACHE=str(ROOT/'.cache/go-build'))
    targets = [('arm64-v8a', 'arm64', 'aarch64'), ('x86_64', 'amd64', 'x86_64')]
    for abi, arch, triple in targets:
        target = ROOT/'vpn/app/src/main/jniLibs'/abi
        target.mkdir(parents=True, exist_ok=True)
        print('Go engine:', abi, flush=True)
        native_env = dict(env, GOOS='android', GOARCH=arch, CGO_ENABLED='1',
                          CC=str(bins/(triple+'-linux-android24-clang')),
                          CGO_LDFLAGS='-Wl,-z,max-page-size=16384')
        subprocess.run([options.go, 'build', '-buildmode=c-shared', '-trimpath', '-ldflags=-s -w',
                        '-o', str(target/'liblocalbox_server.so'), '.'], cwd=ROOT/'server', env=native_env, check=True)
        (target/'liblocalbox_server.h').unlink(missing_ok=True)
    assets = ROOT/'vpn/app/src/main/assets'
    assets.mkdir(parents=True, exist_ok=True)
    shutil.copy2(REPO/'server/games.json', assets/'games.json')
    subprocess.run([options.gradle, '--no-daemon', *(['-PlocalboxLan=true'] if options.lan else []), *(['-PlocalboxDev=true'] if options.dev else []),
                    'testDebugUnitTest', 'assembleDebug'], cwd=ROOT/'vpn', env=env, check=True)
    output = ROOT/'dist'
    output.mkdir(exist_ok=True)
    built_apk = ROOT/'vpn/app/build/outputs/apk/debug/app-debug.apk'
    if options.lan:
        verify_lan_apk(built_apk)
    destination = output/('LocalBox-android-lan.apk' if options.lan else
                          'LocalBoxDev-android.apk' if options.dev else 'LocalBox-android-dev.apk')
    shutil.copy2(built_apk, destination)
    digest = hashlib.sha256(destination.read_bytes()).hexdigest()
    (output/'SHA256SUMS').write_text(f'{digest}  {destination.name}\n', encoding='utf-8')
    print('APK:', destination, flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk')
    parser.add_argument('--go', default='go')
    parser.add_argument('--gradle', default='./gradlew')
    parser.add_argument('--lan', action='store_true', help='Build the LAN edition without VPN or APK patching code')
    parser.add_argument('--dev', action='store_true', help='Build with its own identity (LocalBox Dev, tv.localbox.vpn.dev) so it installs next to the regular LocalBox')
    build(parser.parse_args())

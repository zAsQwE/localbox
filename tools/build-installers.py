#!/usr/bin/env python3
"""Сборка setup.exe, setup-linux.run и общего архива обновления LocalBox."""

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "installer"))
from install import payload_files
from update import ASSET_NAME, MANIFEST, TRUST_HELPER, validate_archive, version_tuple

# The 1.1.2 updater is the oldest supported reader of the shared update ZIP.
LEGACY_UPDATE_ROOT_FILES = {"LICENSE", "README.md", "start-server.sh", "start-server.bat", "setup.sh", "install.bat", "version.json"}
LEGACY_UPDATE_SUFFIXES = {".py", ".js", ".json", ".md", ".txt", ".ps1", ".sh", ".nsi"}
# Keep the already-installed helper and its manifest together during an update.
INSTALLER_ONLY_FILES = {
    TRUST_HELPER,
    "launcher/setup/pki/windows-root.c",
    "launcher/setup/pki/windows-root.json",
    "launcher/setup/start-game-with-ca.cmd",
}


def linux_bundle(stage, output, bundled=False):
    header = '''#!/bin/sh
# LocalBox: самораспаковывающийся установщик Linux.
set -eu
archive_line=$(awk '/^__LOCALBOX_PAYLOAD__$/ {print NR+1; exit}' "$0")
if [ "${1:-}" = "--extract-to" ]; then
    [ "$#" -eq 2 ] || { echo 'Использование: setup-linux.run --extract-to ПАПКА' >&2; exit 2; }
    mkdir -p "$2"
    tail -n +"$archive_line" "$0" | tar -xz -C "$2"
    exit 0
fi
localbox_extract=$(mktemp -d "${TMPDIR:-/tmp}/localbox-setup.XXXXXX")
trap 'rm -rf "$localbox_extract"' EXIT HUP INT TERM
tail -n +"$archive_line" "$0" | tar -xz -C "$localbox_extract"
export LOCALBOX_BUNDLE_SOURCE="$localbox_extract"
bash "$localbox_extract/setup.sh" "$@"
exit $?
__LOCALBOX_PAYLOAD__
'''
    if bundled:
        header = header.replace('export LOCALBOX_BUNDLE_SOURCE="$localbox_extract"',
                                'export LOCALBOX_BUNDLE_SOURCE="$localbox_extract"\nexport LOCALBOX_RELEASE_READY=1')
    with output.open("wb") as file:
        file.write(header.encode("utf-8"))
        with tarfile.open(fileobj=file, mode="w:gz") as archive:
            for path in sorted(stage.rglob("*")):
                if path.is_file():
                    info = archive.gettarinfo(str(path), arcname=path.relative_to(stage).as_posix())
                    info.mode = 0o755 if path.suffix == ".sh" else 0o644
                    info.uid = info.gid = 0
                    info.uname = info.gname = ""
                    with path.open("rb") as source:
                        archive.addfile(info, source)
    output.chmod(0o755)


def file_sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as file:
        while chunk := file.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def build_update_archive(stage, manifest, archive_path, version):
    update_manifest = {name: digest for name, digest in manifest.items() if name not in INSTALLER_ONLY_FILES}
    with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name in update_manifest:
            archive.write(stage / name, name)
        archive.writestr(MANIFEST, json.dumps(update_manifest, indent=2))

    validated = validate_archive(archive_path, version)
    for name in validated:
        path = PurePosixPath(name)
        if name not in LEGACY_UPDATE_ROOT_FILES and (len(path.parts) < 2 or path.suffix not in LEGACY_UPDATE_SUFFIXES):
            raise ValueError(f"Обновлятор LocalBox 1.1.2 отклонит файл в {ASSET_NAME}: {name}")


def build(output_dir=None, windows=True, linux=True, makensis=None, version=None, bundled=False):
    output_dir = Path(output_dir or ROOT / "dist").resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    compiler = makensis or os.environ.get("MAKENSIS") or shutil.which("makensis")
    if windows and not compiler:
        raise RuntimeError("Для setup.exe нужен NSIS (makensis). Установите NSIS или передайте --makensis /путь/makensis.")
    names = [name for enabled, name in ((windows, "setup.exe"), (linux, "setup-linux.run")) if enabled]
    names.append(ASSET_NAME)
    with tempfile.TemporaryDirectory(prefix=".localbox-build-", dir=output_dir) as temp:
        work = Path(temp)
        stage = work / "payload"
        stage.mkdir()
        for relative in payload_files(ROOT):
            target = stage / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / relative, target)
        if version:
            version_tuple(version)
            (stage / "version.json").write_text(json.dumps({"version": version.lstrip("v")}, indent=2) + "\n", encoding="utf-8")
        manifest = {path.relative_to(stage).as_posix(): file_sha256(path)
                    for path in sorted(stage.rglob("*")) if path.is_file()}
        build_update_archive(stage, manifest, work / ASSET_NAME, version)
        (stage / MANIFEST).write_text(json.dumps(manifest, indent=2), encoding="utf-8")
        if windows:
            subprocess.run([str(compiler), "-V2", "-INPUTCHARSET", "UTF8", *(["-DBUNDLED_SETUP"] if bundled else []), f"-DPAYLOAD_DIR={stage}",
                            f"-DOUTPUT_FILE={work / 'setup.exe'}", str(ROOT / "installer" / "localbox.nsi")], check=True)
        if linux:
            linux_bundle(stage, work / "setup-linux.run", bundled=bundled)
        sums = "".join(f"{file_sha256(work / name)}  {name}\n" for name in names)
        (work / "SHA256SUMS").write_text(sums, encoding="utf-8")
        for name in (*names, "SHA256SUMS"):
            (work / name).replace(output_dir / name)

    artifacts = [output_dir / name for name in names]
    for path in artifacts:
        print(f"Готово: {path} ({path.stat().st_size:,} байт)")
    return artifacts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir")
    parser.add_argument("--makensis")
    parser.add_argument("--version", help="Версия будущего Release, например v1.2.0; по умолчанию version.json")
    parser.add_argument("--bundled", action="store_true", help="Использовать вложенный код установщика без загрузки другого Release")
    parser.add_argument("--linux-only", action="store_true")
    parser.add_argument("--windows-only", action="store_true")
    args = parser.parse_args()
    if args.linux_only and args.windows_only:
        parser.error("Выберите один фильтр платформы.")
    try:
        build(args.output_dir, not args.linux_only, not args.windows_only, args.makensis, args.version, args.bundled)
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)

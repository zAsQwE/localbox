#!/usr/bin/env python3
"""Сборка setup.exe, setup-linux.run и общего архива обновления LocalBox."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "installer"))
from install import payload_files


def linux_bundle(stage, output):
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


def build(output_dir=None, windows=True, linux=True, makensis=None, version=None, client_ru_archive=None):
    if client_ru_archive:
        client_ru_archive = Path(client_ru_archive).expanduser().resolve()
        if not client_ru_archive.is_file():
            raise ValueError("Не найден архив русского клиента: " + str(client_ru_archive))
        from client_ru import client_entries
        client_entries(client_ru_archive)
    output_dir = Path(output_dir or ROOT / "dist").resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    compiler = makensis or os.environ.get("MAKENSIS") or shutil.which("makensis")
    if windows and not compiler:
        raise RuntimeError("Для setup.exe нужен NSIS (makensis). Установите NSIS или передайте --makensis /путь/makensis.")
    with tempfile.TemporaryDirectory(prefix="localbox-build-") as temp:
        stage = Path(temp) / "payload"
        stage.mkdir()
        for relative in payload_files(ROOT):
            target = stage / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / relative, target)
        if version:
            sys.path.insert(0, str(ROOT / "installer"))
            from update import version_tuple
            version_tuple(version)
            (stage / "version.json").write_text(json.dumps({"version": version.lstrip("v")}, indent=2) + "\n", encoding="utf-8")
        manifest = {path.relative_to(stage).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                    for path in sorted(stage.rglob("*")) if path.is_file()}
        (stage / "installer" / "payload-sha256.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
        if windows:
            subprocess.run([str(compiler), "-V2", "-INPUTCHARSET", "UTF8", f"-DPAYLOAD_DIR={stage}",
                            f"-DOUTPUT_FILE={output_dir / 'setup.exe'}", str(ROOT / "installer" / "localbox.nsi")], check=True)
        if linux:
            linux_bundle(stage, output_dir / "setup-linux.run")
        with zipfile.ZipFile(output_dir / "localbox-update.zip", "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for path in sorted(stage.rglob("*")):
                if path.is_file():
                    archive.write(path, path.relative_to(stage).as_posix())
    artifacts = [output_dir / name for enabled, name in ((windows, "setup.exe"), (linux, "setup-linux.run")) if enabled]
    artifacts.append(output_dir / "localbox-update.zip")
    if client_ru_archive:
        destination = output_dir / "client-ru.zip"
        if client_ru_archive != destination.resolve():
            shutil.copy2(client_ru_archive, destination)
        artifacts.append(destination)
    (output_dir / "SHA256SUMS").write_text("".join(file_sha256(path) + "  " + path.name + "\n" for path in artifacts), encoding="utf-8")
    for path in artifacts:
        print(f"Готово: {path} ({path.stat().st_size:,} байт)")
    return artifacts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir")
    parser.add_argument("--makensis")
    parser.add_argument("--version", help="Версия будущего Release, например v1.2.0; по умолчанию version.json")
    parser.add_argument("--client-ru-archive", help="Готовый ZIP русского клиента: скопировать в dist/client-ru.zip и добавить SHA-256")
    parser.add_argument("--linux-only", action="store_true")
    parser.add_argument("--windows-only", action="store_true")
    args = parser.parse_args()
    if args.linux_only and args.windows_only:
        parser.error("Выберите один фильтр платформы.")
    try:
        build(args.output_dir, not args.linux_only, not args.windows_only, args.makensis, args.version, args.client_ru_archive)
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)

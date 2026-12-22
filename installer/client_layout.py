"""Merge translations into the single client without replacing English resources."""
import hashlib
import json
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tempfile

CONTROLLER_FILES = ("index.html", "app.js", "style.css", "play.html", "play.js")
SHARED = ("mods", "the_box")
MANIFEST = ".localbox-ru.json"


def safe_path(name):
    parts = PurePosixPath(name).parts if isinstance(name, str) else ()
    return bool(parts) and str(PurePosixPath(name)) == name and not any(
        part.startswith(".") for part in parts
    ) and not name.startswith("/") and not any(c in name for c in "\\\0:?#")


def read_manifest(client):
    file = Path(client) / MANIFEST
    if not file.exists():
        return {"version": 1, "files": {}, "owned": [], "scripts": []}
    if file.is_symlink():
        raise ValueError("Translation manifest must not be a symbolic link.")
    value = json.loads(file.read_text(encoding="utf-8"))
    if not isinstance(value, dict) or value.get("version") != 1 or not isinstance(value.get("files"), dict):
        raise ValueError("Invalid translation manifest.")
    if not all(safe_path(a) and safe_path(b) for a, b in value["files"].items()):
        raise ValueError("Invalid translation resource path.")
    for key in ("owned", "scripts"):
        if not isinstance(value.get(key), list) or not all(safe_path(p) for p in value[key]):
            raise ValueError("Invalid translation file list.")
    return value


def resource_path(root, relative):
    if not safe_path(relative):
        raise ValueError("Invalid resource path.")
    current = Path(root)
    for segment in PurePosixPath(relative).parts:
        current = current / segment
        if current.is_symlink():
            raise ValueError(f"Translation resource must not be a symbolic link: {relative}")
    return current


def fingerprint(file):
    digest = hashlib.sha256()
    with file.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.digest()


def same_file(a, b):
    return a.is_file() and b.is_file() and a.stat().st_size == b.stat().st_size and fingerprint(a) == fingerprint(b)


def write_manifest(client, manifest):
    file = Path(client) / MANIFEST
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=client, delete=False) as output:
        temporary = Path(output.name)
        json.dump(manifest, output, ensure_ascii=False, indent=2)
        output.write("\n")
    try:
        temporary.replace(file)
    finally:
        temporary.unlink(missing_ok=True)


def merge_translation(client, source, *, entries=None, scripts=None, release=None):
    client, source = Path(client), Path(source)
    if client.is_symlink() or source.is_symlink():
        raise ValueError("Client resource directories must not be symbolic links.")
    client.mkdir(parents=True, exist_ok=True)
    manifest = read_manifest(client)
    owned = set(manifest["owned"])
    if entries is None:
        entries = {}
        for file in sorted(source.rglob("*")):
            relative = file.relative_to(source).as_posix()
            if any(part.startswith(".") for part in PurePosixPath(relative).parts):
                continue
            if file.is_symlink():
                raise ValueError(f"Translation resource must not be a symbolic link: {relative}")
            if file.is_file():
                entries[relative] = relative
    if scripts is None:
        scripts = [name for name in entries if "/" not in name and Path(name).suffix in (".js", ".mjs")]
    for original, relative in entries.items():
        incoming = resource_path(source, relative)
        destination_name = manifest["files"].get(original, original)
        destination = resource_path(client, destination_name)
        # Only a translation's own files may be replaced. Other collisions get
        # sibling filenames; request URLs stay unchanged through the manifest.
        if destination_name in CONTROLLER_FILES or (
            destination.exists() and destination_name not in owned and not same_file(incoming, destination)
        ):
            name = PurePosixPath(original)
            number = 0
            while True:
                suffix = "" if not number else str(number)
                destination_name = str(name.with_name(name.stem + ".localbox-ru" + suffix + name.suffix))
                destination = resource_path(client, destination_name)
                if not destination.exists() or destination_name in owned or same_file(incoming, destination):
                    break
                number += 1
        if not destination.exists() or not same_file(incoming, destination):
            destination.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=destination.parent, delete=False) as output:
                temporary = Path(output.name)
            try:
                shutil.copy2(incoming, temporary)
                temporary.replace(destination)
            finally:
                temporary.unlink(missing_ok=True)
            owned.add(destination_name)
        manifest["files"][original] = destination_name
    manifest["owned"] = sorted(owned)
    manifest["scripts"] = list(scripts)
    if scripts:
        manifest.pop("catalog", None)
        manifest.pop("mode", None)
    if release:
        manifest.update({key: release[key] for key in ("tag", "asset_id", "sha256") if key in release})
    write_manifest(client, manifest)
    return client


def migrate(target):
    target = Path(target)
    client = target / "client"
    if client.is_symlink():
        raise ValueError("Client directory must not be a symbolic link.")
    for old in (target / "client-ru", client / "ru"):
        if old.is_symlink():
            raise ValueError("Translation directory must not be a symbolic link.")
        if not old.exists():
            continue
        release_file = old / ".localbox-release.json"
        release = json.loads(release_file.read_text()) if release_file.is_file() else None
        merge_translation(client, old, release=release)
        # Verify each source resource before removing the obsolete directory.
        manifest = read_manifest(client)
        for original, relative in manifest["files"].items():
            source = old / original
            if source.is_file() and not same_file(source, resource_path(client, relative)):
                raise OSError(f"Translation resource was not preserved: {original}")
        shutil.rmtree(old)
    return client


def preserve_interface(client, stage):
    client, stage = Path(client), Path(stage)
    index = client / "index.html"
    own_interface = index.is_file() and 'id="join-view"' in index.read_text(encoding="utf-8")
    for name in (*CONTROLLER_FILES, *SHARED):
        if name in CONTROLLER_FILES and not own_interface:
            continue
        source, destination = client / name, stage / name
        if not source.exists():
            continue
        if source.is_symlink():
            raise ValueError(f"Client entry {name} must not be a symbolic link.")
        if source.is_dir():
            if destination.exists():
                shutil.rmtree(destination)
            shutil.copytree(source, destination, symlinks=True)
        else:
            shutil.copy2(source, destination)
    if (client / MANIFEST).is_file():
        manifest = read_manifest(client)
        merge_translation(stage, client, entries=manifest["files"], scripts=manifest["scripts"], release=manifest)
        if "catalog" in manifest:
            preserved = read_manifest(stage)
            preserved.update(catalog=manifest["catalog"], mode=manifest.get("mode", "mods-only"))
            write_manifest(stage, preserved)


def prune_mods(client, target=None):
    """Keep community mods and their dependencies, excluding the legacy portal."""
    if not (Path(client) / MANIFEST).is_file():
        return
    target = Path(target or Path(client).parent)
    node = None
    try:
        settings = json.loads((target / "launcher/install-paths.json").read_text())
        if settings.get("node") and Path(settings["node"]).is_file():
            node = settings["node"]
    except (OSError, ValueError, TypeError):
        pass
    node = node or shutil.which("node")
    if not node:
        raise RuntimeError("Node.js is required to prepare the mod resources.")
    script = Path(__file__).resolve().parents[1] / "tools/prune-client.js"
    result = subprocess.run([node, str(script), "--client", str(Path(client).resolve())],
                            capture_output=True, text=True, encoding="utf-8", errors="replace",
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or "Could not prepare mod resources.")

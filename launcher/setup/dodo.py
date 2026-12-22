"""Import Dodo Re Mi assets without changing the source game files."""

from .i18n import tr

from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from http.client import HTTPException
import json
from pathlib import Path
import re
import shutil
import tempfile
from urllib.parse import quote
from urllib.error import HTTPError
from urllib.request import urlopen

CDN = "https://cdn.jackboxgames.com/nopus-opus/instruments"


def songs_directory(game):
    game = Path(game).expanduser().resolve()
    candidates = (game / "games" / "NopusOpus" / "songs", game / "NopusOpus" / "songs",
                  game / "songs", game)
    for path in candidates:
        if path.is_dir() and any(path.glob("*/backing*.ogg")):
            return path
    raise ValueError(tr('В выбранной папке не найдены games/NopusOpus/songs/<песня>/backing*.ogg. Выберите папку Jackbox Party Pack 10 или непосредственно songs.'))


def _instrument_folders(root):
    if not root.is_dir():
        return []
    folders = [root] if (root / "config.json").is_file() or any(root.glob("*.ogg")) else sorted(root.iterdir())
    return [p for p in folders if p.is_dir() and not p.is_symlink() and
            ((p / "config.json").is_file() or any(p.glob("*.ogg")))]


def instruments_directory(game):
    game = Path(game).expanduser().resolve()
    candidates = (game / "games" / "NopusOpus" / "instruments",
                  game / "NopusOpus" / "instruments", game / "instruments",
                  game.parent / "instruments" if game.name == "songs" else game)
    for path in candidates:
        if _instrument_folders(path):
            return path
    raise ValueError(tr('В выбранной папке не найдены конфиги или OGG инструментов. Выберите папку Jackbox Party Pack 10, instruments или папку отдельного инструмента.'))


def _sample_names(value):
    if isinstance(value, str):
        if not value or value in (".", "..") or any(c in value for c in '\\/:\0'):
            raise ValueError(tr('Некорректное имя сэмпла в конфиге инструмента.'))
        yield value
    elif isinstance(value, dict):
        for item in value.values():
            yield from _sample_names(item)
    elif isinstance(value, list):
        for item in value:
            yield from _sample_names(item)


def _ogg(path):
    if not path.is_file() or path.is_symlink():
        return False
    with path.open("rb") as source:
        return source.read(4) == b"OggS"


def _copy(source, destination):
    if source.is_symlink() or destination.is_symlink() or destination.parent.is_symlink():
        raise ValueError(tr('Файлы инструментов не должны быть символическими ссылками.'))
    destination.parent.mkdir(parents=True, exist_ok=True)
    if source.resolve() != destination.resolve():
        shutil.copy2(source, destination)


def _download_sample(slug, name, destination):
    if _ogg(destination):
        return
    if destination.is_symlink() or destination.parent.is_symlink():
        raise ValueError(tr('Файлы инструментов не должны быть символическими ссылками.'))
    destination.parent.mkdir(parents=True, exist_ok=True)
    url = CDN + "/" + quote(slug, safe="") + "/" + quote(name, safe="") + ".ogg"
    temporary = None
    try:
        with urlopen(url, timeout=30) as response, tempfile.NamedTemporaryFile(
                prefix=".localbox-", suffix=".part", dir=destination.parent, delete=False) as output:
            temporary = Path(output.name)
            if response.status != 200:
                raise OSError(tr('Сервер сэмплов вернул HTTP {0}.', response.status))
            head = response.read(4)
            if head != b"OggS":
                raise ValueError(tr('Сервер вернул не OGG: {0}/{1}.', slug, name))
            output.write(head)
            shutil.copyfileobj(response, output)
            expected_size = response.headers.get("Content-Length")
        actual_size = temporary.stat().st_size
        if actual_size <= 4 or (expected_size is not None and actual_size != int(expected_size)):
            raise OSError(tr('Сэмпл скачан не полностью: {0}/{1}.', slug, name))
        temporary.replace(destination)
    except HTTPException as error:
        raise OSError(str(error)) from error
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def import_instruments(game, target, log=print, download_missing=True):
    instruments = instruments_directory(game)
    output = Path(target) / "server" / "render" / "nopus-opus" / "instruments"
    if output.is_symlink():
        raise ValueError(tr('Папка инструментов не должна быть символической ссылкой.'))
    plans = []
    for folder in _instrument_folders(instruments):
        config_path = folder / "config.json"
        samples = set()
        slug = folder.name
        if config_path.is_file():
            if config_path.is_symlink():
                raise ValueError(tr('Файлы инструментов не должны быть символическими ссылками.'))
            try:
                config = json.loads(config_path.read_text(encoding="utf-8-sig"))
                slug = config["slug"]
                for chain in config.get("chains", []):
                    for node in chain.get("nodes", []):
                        samples.update(_sample_names(node.get("options", {}).get("urls", {})))
            except (ValueError, KeyError, TypeError, AttributeError) as error:
                raise ValueError(tr('Не удалось прочитать конфиг инструмента {0}: {1}', config_path, error)) from error
        if not isinstance(slug, str) or not re.fullmatch(r"[A-Za-z0-9_-]+", slug):
            raise ValueError(tr('Некорректный slug инструмента: {0}', slug))
        plans.append((folder, slug, samples))

    ready, missing = set(), {}
    for folder, slug, samples in plans:
        for source in sorted(folder.glob("*.json")) + sorted(folder.glob("*.ogg")):
            if source.is_file():
                destination = output / slug / source.name
                _copy(source, destination)
                if source.suffix == ".ogg":
                    ready.add(destination)
        for name in samples:
            destination = output / slug / (name + ".ogg")
            if _ogg(destination):
                ready.add(destination)
            elif download_missing:
                missing[destination] = (slug, name)
    if missing:
        log(tr('Додо Ре Ми: недостающих сэмплов — {0}. Загружаю с CDN Jackbox…', len(missing)))
        failures = []
        with ThreadPoolExecutor(max_workers=6) as pool:
            remaining = iter(missing.items())
            jobs, stopped, index = {}, False, 0
            while True:
                # Only six jobs are queued. A disconnected server must not wait
                # through thousands of individual network timeouts.
                while not stopped and len(jobs) < 6:
                    item = next(remaining, None)
                    if item is None:
                        break
                    destination, (slug, name) = item
                    jobs[pool.submit(_download_sample, slug, name, destination)] = destination
                if not jobs:
                    break
                finished, _ = wait(jobs, return_when=FIRST_COMPLETED)
                for job in finished:
                    destination = jobs.pop(job)
                    index += 1
                    try:
                        job.result()
                        ready.add(destination)
                    except (OSError, ValueError) as error:
                        failures.append(destination)
                        log(tr('Не удалось загрузить сэмпл {0}: {1}', destination.name, error))
                        if isinstance(error, OSError) and (not isinstance(error, HTTPError) or error.code in (408, 429) or error.code >= 500):
                            stopped = True
                    if index % 50 == 0 or index == len(missing):
                        log(tr('Додо Ре Ми: обработано сэмплов {0}/{1}.', index, len(missing)))
        if failures:
            unresolved = sum(not _ogg(destination) for destination in missing)
            raise OSError(tr('Не удалось загрузить сэмплы: {0}. Сохранённые файлы оставлены; повторите импорт с интернетом.', unresolved))
    log(tr('Додо Ре Ми: готово сэмплов инструментов — {0}. Файлы игры сохранены.', len(ready)))
    return len(ready)


def import_dodo(game, target, log=print):
    songs = songs_directory(game)
    output = Path(target) / "server" / "render" / "nopus-opus"
    count = 0
    for path in sorted(songs.glob("*/backing*.ogg")):
        if path.is_file() and not path.is_symlink():
            relative = path.relative_to(songs)
            destination = output / "songs" / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            if path.resolve() != destination.resolve():
                shutil.copy2(path, destination)
            count += 1
    instruments = songs.parent / "instruments"
    if _instrument_folders(instruments):
        # Importing music stays offline. The separate instruments action can
        # prefetch the full sample library from the copied configurations.
        import_instruments(instruments, target, log, download_missing=False)
    log(tr('Додо Ре Ми: скопировано файлов музыки — {0}. Файлы игры сохранены.', count))
    return count

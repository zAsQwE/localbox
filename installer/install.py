#!/usr/bin/env python3
"""Общие операции установки для Windows и Linux. GUI находится в wizard.py."""

import argparse
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path
from client_download import install_client as install_web_client

SOURCE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SOURCE / "launcher"))
from setup.i18n import tr
from setup.dodo import songs_directory, import_dodo
from setup.npm import invocation as npm_invocation
from setup.runtime import python_ca_env
PIPER_VOICES = ("ru_RU-denis-medium", "ru_RU-dmitri-medium", "ru_RU-irina-medium", "ru_RU-ruslan-medium")
ROOT_FILES = ("LICENSE", "README.md", "start-server.sh", "start-server.bat", "setup.sh", "install.bat", "version.json")


def payload_files(source=SOURCE):
    for name in ROOT_FILES:
        if (source / name).is_file():
            yield Path(name)
    for folder in ("launcher", "server", "installer", "tools", "docs"):
        for path in sorted((source / folder).rglob("*")):
            relative = path.relative_to(source)
            if any(part in (".git", "__pycache__", "node_modules", "storage", "cache", "render", "build", "dist") for part in relative.parts):
                continue
            if relative.parts[:3] == ("server", "tts", "piper"):
                continue
            if any(part in ("test", "tests") for part in relative.parts) or path.name.startswith("test_") or path.name in ("testing.md", "testing.en.md"):
                continue
            if path.name in ("config.json", "localbox-settings.json", "install-paths.json", "setup-options.ini"):
                continue
            if relative.as_posix() in ("installer/client_layout.py", "tools/fetch-fun.js"):
                continue
            trusted_helper = relative.as_posix() == "launcher/setup/pki/windows-root-x64.exe"
            if path.is_file() and not path.is_symlink() and (trusted_helper or path.suffix in (".py", ".js", ".json", ".md", ".txt", ".ps1", ".sh", ".nsi", ".c", ".html", ".css", ".cmd")):
                yield relative


def read_json(path):
    if not path.exists():
        return {}
    value = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(value, dict):
        raise ValueError(tr('Ожидался объект JSON: {0}', path))
    return value


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_suffix(path.suffix + ".tmp")
    temp.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding="utf-8")
    temp.replace(path)


def deploy(source, target, log=print):
    source, target = Path(source).resolve(), Path(target).expanduser().resolve()
    if target != source and target.exists() and any(target.iterdir()) and not (target / "server" / "server.js").is_file():
        raise ValueError(tr('Выберите пустую папку или существующую установку LocalBox.'))
    target.mkdir(parents=True, exist_ok=True)
    for relative in (() if target == source else payload_files(source)):
        destination = target / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / relative, destination)
    for obsolete in ("installer/client_ru.py", "tools/fetch-jackbox-ru.py", "tools/fetch-mods.py",
                     "launcher/setup/porthole.py", "launcher/test_porthole.py", "docs/porthole.md",
                     "launcher/setup/game_launch.py", "launcher/setup/start-game.ps1", "launcher/setup/start-game.sh",
                     "tools/export-game-connection.py", "launcher/requirements.txt",
                     "launcher/setup/pack12.py", "tools/connect-pack12.py", "tools/connect-pack12.ps1",
                     "tools/patch-pack12-tls.py", "tools/patch-pack12-tls.ps1",
                     "docs/party-pack-12.md", "docs/party-pack-12.en.md"):
        (target / obsolete).unlink(missing_ok=True)
    for name in ("start-server.sh", "setup.sh", "installer/linux-deps.sh", "installer/askpass.sh"):
        if (target / name).exists():
            (target / name).chmod(0o755)
    log(tr('Файлы LocalBox: {0}', target))



def run(command, log=print, cwd=None, env=None, input_text=None):
    log("→ " + " ".join(str(part) for part in command))
    # npm.cmd требует cmd.exe; остальные программы запускаются без оболочки.
    shell = os.name == "nt" and str(command[0]).lower().endswith((".cmd", ".bat"))
    if input_text is not None:
        result = subprocess.run([str(c) for c in command], cwd=cwd, env=env, shell=shell,
                                input=input_text, capture_output=True, text=True, encoding="utf-8", errors="replace")
        log(result.stdout)
        if result.stderr:
            log(result.stderr)
        if result.returncode:
            raise RuntimeError(tr('Команда завершилась с ошибкой {0}: {1}', result.returncode, command[0]))
        return
    process = subprocess.Popen([str(c) for c in command], cwd=cwd, env=env, shell=shell,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                               encoding="utf-8", errors="replace")
    for line in process.stdout:
        log(line.rstrip())
    if process.wait() != 0:
        raise RuntimeError(tr('Команда завершилась с ошибкой {0}: {1}', process.returncode, command[0]))


def download(url, target, log=print, cafile=None):
    target = Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    log(tr('Загрузка: ') + url)
    partial = target.with_suffix(target.suffix + ".part")
    try:
        context = ssl.create_default_context(cafile=cafile) if cafile else None
        if context:
            context.load_default_certs()  # certifi on top of the system roots
        with urllib.request.urlopen(url, timeout=60, context=context) as response, partial.open("wb") as output:
            shutil.copyfileobj(response, output)
        if not partial.stat().st_size:
            raise RuntimeError(tr('Скачан пустой файл: ') + url)
        partial.replace(target)
    finally:
        partial.unlink(missing_ok=True)


def tts_install(target, runtime_dir, tts, voices, python=sys.executable, log=print):
    if tts in ("none", "espeak"):
        return {"tts_engine": "silent" if tts == "none" else "espeak", "tts_voice": "" if tts == "none" else "ru"}
    invalid = set(voices) - set(PIPER_VOICES)
    if invalid or (tts in ("piper", "both") and not voices):
        raise ValueError(tr('Выберите хотя бы один поддерживаемый голос Piper.'))
    venv = runtime_dir / "tts"
    py = venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    env = {**os.environ, "PYTHONUTF8": "1", "PYTHONIOENCODING": "utf-8"}
    if not py.is_file():
        run([python, "-m", "venv", str(venv)], log, env=env)
    run([str(py), "-m", "pip", "install", "--upgrade", "pip"], log, env=env)
    folder = target / "server" / "tts"
    if tts in ("silero", "both"):
        run([str(py), "-m", "pip", "install", "torch", "--index-url", "https://download.pytorch.org/whl/cpu"], log, env=env)
        run([str(py), "-m", "pip", "install", "numpy", "certifi"], log, env=env)
        env = python_ca_env(py, env)
        model = folder / "v4_ru.pt"
        if not model.is_file():
            download("https://models.silero.ai/models/tts/ru/v4_ru.pt", model, log, cafile=env.get("SSL_CERT_FILE"))
    if tts in ("piper", "both"):
        # certifi: a fresh Windows lacks the root of Hugging Face, where the voices live.
        run([str(py), "-m", "pip", "install", "piper-tts>=1.3,<2", "certifi"], log, env=env)
        env = python_ca_env(py, env)
        for voice in voices:
            run([str(py), "-m", "piper.download_voices", voice, "--data-dir", str(folder / "piper")], log, env=env)
    # Проверяем настоящим синтезом до записи настроек. Модель и библиотеки должны работать офлайн.
    with tempfile.TemporaryDirectory(prefix="localbox-tts-check-") as temp:
        sample = Path(temp) / "sample.wav"
        if tts in ("silero", "both"):
            run([str(py), str(folder / "silero_worker.py"), "--sample", "eugene", str(sample)], log, env=env)
            if not sample.exists() or sample.stat().st_size < 100:
                raise RuntimeError(tr('Silero не создал тестовый звук.'))
        if tts in ("piper", "both"):
            for voice in voices:
                sample.unlink(missing_ok=True)
                run([str(py), "-m", "piper", "-m", voice, "--data-dir", str(folder / "piper"), "-f", str(sample)],
                    log, env=env, input_text="Привет, это LocalBox.\n")
                if not sample.exists() or sample.stat().st_size < 100:
                    raise RuntimeError(tr('Piper {0} не создал тестовый звук.', voice))
    return {"tts_engine": "piper" if tts in ("piper", "both") else "silero",
            "tts_voice": voices[0] if tts in ("piper", "both") else "eugene", "tts_python": str(py)}


def steam_line(options, log=print, *, root=None):
    """Hand over the Steam launch options, as the launcher's main screen shows them.

    Games that were not given the certificate in setup (and the others just as well) take it
    from this line, so an installation ends with it.
    """
    from setup import game_tls, settings
    try:
        address = settings.server_host(options)
        if not address:
            log(tr('Локальная сеть не найдена. Подключитесь к Wi-Fi, Ethernet или точке доступа.'))
            return
        log(tr('В игре Steam: параметры запуска  ') + game_tls.steam_launch_options(
            address, system_trust=options.get("game_trust", False), root=root))
    except ValueError:
        pass  # No usable address yet: the launcher shows the line once the network is up.


def install(target, runtime_dir=None, tts="piper", voices=None, game=None, dodo=False,
            russian=False, source=SOURCE, system_deps=True, log=print, cheat_content=None, tmp3_game=None, language=None,
            trust=False, server_url=None):
    from setup import i18n
    if server_url is not None and server_url.strip().lower() != "auto":
        from setup.game_tls import server_address
        server_url = server_address(server_url)
    selected_language = i18n.set_language(language or i18n.language())
    target = Path(target).expanduser().resolve()
    runtime_dir = Path(runtime_dir).expanduser().resolve() if runtime_dir else target / "runtime"
    voices = list(voices if voices is not None else [PIPER_VOICES[0]])
    if tts not in ("none", "piper", "silero", "both", "espeak"):
        raise ValueError(tr('Неизвестный движок TTS.'))
    if tts in ("piper", "both") and (not voices or set(voices) - set(PIPER_VOICES)):
        raise ValueError(tr('Выберите хотя бы один поддерживаемый голос Piper.'))
    if game:
        songs_directory(game)  # Проверяем путь до загрузки зависимостей.
        dodo = True
    if cheat_content:
        cheat_content = str(Path(cheat_content).expanduser().resolve())
        if not Path(cheat_content).is_dir():
            raise ValueError(tr('Папка с играми для читов не найдена.'))
    if tmp3_game:
        from setup.tmp3 import game_root, game_running, inspect
        tmp3_game = str(game_root(tmp3_game))
        if game_running():
            raise ValueError(tr('Закройте Trivia Murder Party 3 перед установкой патча.'))
        if not inspect(tmp3_game)["supported"]:
            raise ValueError(tr('Эта сборка Trivia Murder Party 3 пока не поддерживается патчем.'))
    deploy(source, target, log)
    runtime_dir.mkdir(parents=True, exist_ok=True)
    manifest = read_json(target / "launcher" / "install-paths.json")
    manifest.update(runtime=str(runtime_dir))
    write_json(target / "launcher" / "install-paths.json", manifest)
    if system_deps:
        if os.name == "nt":
            raise RuntimeError(tr('Windows-зависимости устанавливает windows-bootstrap.ps1 до запуска Python.'))
        run(["bash", str(target / "installer" / "linux-deps.sh"), "--full", tts], log,
            env={**os.environ, "LOCALBOX_SOURCE": str(target), "LOCALBOX_RUNTIME": str(runtime_dir)})
        manifest = read_json(target / "launcher" / "install-paths.json")
    extra = [runtime_dir, runtime_dir / "bin", runtime_dir / "node", runtime_dir / "git" / "cmd",
             runtime_dir / "git" / "ucrt64" / "bin", runtime_dir / "git" / "mingw64" / "bin",
             runtime_dir / "ffmpeg" / "bin"]
    selected = [Path(manifest[name]).parent for name in ("node", "npm", "git", "ffmpeg", "openssl", "mkcert")
                if manifest.get(name) and Path(manifest[name]).is_file()]
    extra = selected + extra
    env = {**os.environ, "PATH": os.pathsep.join(str(p) for p in extra) + os.pathsep + os.environ.get("PATH", ""),
           "PYTHONUTF8": "1", "PYTHONIOENCODING": "utf-8"}
    npm = shutil.which("npm.cmd" if os.name == "nt" else "npm", path=env["PATH"])
    git = shutil.which("git", path=env["PATH"])
    if (not npm and not manifest.get('npm_cli')) or not git:
        raise RuntimeError(tr('Не найдены npm или git после установки зависимостей.'))
    for name in ("node", "npm", "git", "ffmpeg", "openssl", "mkcert"):
        found = shutil.which("npm.cmd" if name == "npm" and os.name == "nt" else name, path=env["PATH"])
        if found:
            manifest[name] = found
    manifest.setdefault("python", sys.executable)
    write_json(target / "launcher" / "install-paths.json", manifest)
    command = "ci" if (target / "server" / "package-lock.json").is_file() else "install"
    npm_command = npm_invocation(manifest.get('node'), npm, manifest.get('npm_cli'))
    run([*npm_command, command, "--omit=dev"], log, cwd=str(target / "server"), env=env)
    install_web_client(target, runtime_dir, source=source, log=log)
    if game:
        import_dodo(game, target, log)
    options = read_json(target / "launcher" / "localbox-settings.json")
    options["language"] = selected_language
    options.update(tts_install(target, runtime_dir, tts, voices, log=log))
    options.update(dodo_render=bool(dodo))
    # Save both choices: opting out revokes any earlier auto-import consent.
    options["game_trust"] = bool(trust and (os.name == "nt" or sys.platform.startswith("linux")))
    if cheat_content is not None:
        options["cheat_content_dir"] = cheat_content
    if game:
        options["jackbox10_path"] = str(Path(game).expanduser().resolve())
    if server_url is not None:
        automatic = server_url.strip().lower() == "auto"
        options["server_url_auto"] = automatic
        if not automatic:
            options["server_url"] = server_url
        log(tr('Адрес сервера: {0}', tr('определяется автоматически при каждом запуске') if automatic else server_url))
    write_json(target / "launcher" / "localbox-settings.json", options)
    certificate_args = [sys.executable, str(target / "tools" / "trust-games.py")]
    if options["game_trust"]:
        log(tr('Делаю сертификат LocalBox доверенным для игр Jackbox…'))
    else:
        certificate_args.append("--file-only")
        log(tr('Сертификат будет передаваться только игре. Системное хранилище не изменяется.'))
    certificate_address = "auto" if options.get("server_url_auto", True) else options.get("server_url") or "auto"
    certificate_args += ["--server-url", certificate_address]
    run(certificate_args, log, cwd=str(target), env=env)
    if tmp3_game:
        log(tr('Устанавливаю патч Trivia Murder Party 3…'))
        run([sys.executable, str(target / "tools" / "patch-tmp3.py"), "--game", tmp3_game],
            log, cwd=str(target), env=env)
    if os.name != "nt":
        applications = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local" / "share")) / "applications"
        applications.mkdir(parents=True, exist_ok=True)
        # Desktop Exec имеет свою грамматику: экранируем кавычки, обратную косую черту и %.
        executable = str(target / "start-server.sh").replace("\\", "\\\\").replace('"', '\\"').replace("`", "\\`").replace("$", "\\$").replace("%", "%%")
        (applications / "localbox.desktop").write_text(
            f'[Desktop Entry]\nType=Application\nName=LocalBox\nExec="{executable}"\nTerminal=true\nCategories=Game;\n', encoding="utf-8")
    steam_line(options, log, root=target)
    log(tr('Готово. Запуск: {0}', target / ('start-server.bat' if os.name == 'nt' else 'start-server.sh')))
    return target


def main():
    parser = argparse.ArgumentParser(description=tr('Установщик LocalBox'))
    parser.add_argument("--target", required=True)
    parser.add_argument("--language", choices=("ru", "en"))
    parser.add_argument("--runtime")
    parser.add_argument("--tts", choices=("none", "piper", "silero", "both", "espeak"), default="piper")
    parser.add_argument("--voices", default=PIPER_VOICES[0])
    parser.add_argument("--game")
    parser.add_argument("--tmp3-game", help=tr('Папка TMP3; патч применяется только при указании этого параметра'))
    parser.add_argument("--cheat-content", help=tr('Папка со всеми играми Jackbox; пустое значение — поиск в Steam'))
    parser.add_argument("--dodo", action="store_true")
    trust_group = parser.add_mutually_exclusive_group()
    trust_group.add_argument("--trust", dest="trust", action="store_true", help=tr('Добавить CA в системное хранилище'))
    trust_group.add_argument("--no-trust", dest="trust", action="store_false")
    parser.set_defaults(trust=False)
    parser.add_argument("--ru", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--server-url", help=tr('IP или имя сервера; auto — определять IP компьютера при каждом запуске'))
    parser.add_argument("--skip-system-deps", action="store_true")
    args = parser.parse_args()
    try:
        install(args.target, args.runtime, args.tts, [v for v in args.voices.split(",") if v], args.game,
                args.dodo, args.ru, system_deps=not args.skip_system_deps, cheat_content=args.cheat_content, tmp3_game=args.tmp3_game, language=args.language,
                trust=args.trust, server_url=args.server_url)
    except (OSError, ValueError, RuntimeError) as error:
        print(tr('Установка не завершена: {0}', error), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

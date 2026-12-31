#
#   LocalBox — предпрослушивание голосов TTS в настройках.
#
"""Генерирует короткий образец выбранным движком/голосом и проигрывает его.

Silero — через server/tts/silero_worker.py (--sample); espeak — напрямую; громкость поднимается
через ffmpeg (как в игре). Работает офлайн (Silero после разовой загрузки модели)."""

from __future__ import annotations

from .i18n import tr

import os
import shutil
import subprocess
import sys
import tempfile

from . import platform as plat
from . import settings

SAMPLE_TEXT = 'Привет! Это мой голос для игр Джекбокс.'


def piper_sample_text(voice: str) -> str:
    return "Hello! This is my voice for Jackbox games." if voice.startswith("en_") else SAMPLE_TEXT


def _py():
    """Python для TTS: заданный в настройках (venv) или тот, которым запущен лаунчер."""
    p = (settings.load().get("tts_python") or "").strip()
    return p or sys.executable or "python3"


def _py_env(extra: dict | None = None) -> dict:
    """Окружение для python-сабпроцессов TTS. На Windows Python по умолчанию открывает
    stdin/stdout в кодировке консоли/локали, НЕ в UTF-8 (Linux обычно и так UTF-8) — при передаче
    кириллического текста это ломает синтез (Piper падает с "wave.Error: # channels not specified",
    т.к. распознаёт мусор/пустоту вместо текста и не выдаёт ни одного аудио-чанка)."""
    env = dict(os.environ)
    env["PYTHONIOENCODING"] = "utf-8"
    env["PYTHONUTF8"] = "1"
    if extra:
        env.update(extra)
    from .runtime import python_ca_env
    return python_ca_env(_py(), env)  # Windows: voices and the Silero model download over HTTPS


def _espeak_voice(voice: str) -> str:
    v = (voice or "").lower()
    if any(x in v for x in ("baya", "kseniya", "xenia", "fem", "жен")):
        return "ru+f3"
    if any(x in v for x in ("aidar", "eugene", "max", "male", "муж")):
        return "ru+m3"
    return "ru"


def _player():
    for p in ("paplay", "ffplay", "aplay", "mpv", "cvlc", "play"):
        if shutil.which(p):
            return p
    return None


def _make_sample(engine: str, voice: str, log) -> str | None:
    fd, out = tempfile.mkstemp(prefix="localbox_voice_", suffix=".wav")
    os.close(fd)
    if os.path.exists(out):
        try:
            os.remove(out)
        except OSError:
            pass
    engine = (engine or "auto").lower()
    voice = voice or "eugene"
    py = _py()
    worker = plat.repo_root() / "server" / "tts" / "silero_worker.py"
    piper_dir = plat.repo_root() / "server" / "tts" / "piper"
    order = ["silero", "piper", "espeak"] if engine == "auto" else [engine]

    def sized():
        return os.path.exists(out) and os.path.getsize(out) > 100

    for eng in order:
        if eng == "silero" and worker.exists():
            try:
                log(tr('Генерирую образец (Silero — первый раз качается модель ~60МБ, подождите)…'))
                env = _py_env({"LOCALBOX_TTS_VOICE": voice})
                r = subprocess.run([py, str(worker), "--sample", voice, out],
                                   capture_output=True, text=True, encoding="utf-8", errors="replace", env=env, timeout=600)
                if r.returncode == 0 and sized():
                    return _boost(out, log)
                if engine == "silero":
                    log(tr('Silero недоступен: ') + ((r.stderr or r.stdout or "").strip()[:200] or tr('нужен pip install torch numpy')))
            except Exception as e:  # noqa: BLE001
                log(f"Silero: {e}")
        elif eng == "piper":
            try:
                v = voice if voice in settings.PIPER_VOICES else settings.PIPER_VOICES[0]
                piper_dir.mkdir(parents=True, exist_ok=True)
                # Голос — ДВА файла (.onnx + .onnx.json); если скачивание прервалось и остался
                # только .onnx без конфига, Piper падает при синтезе с непонятной ошибкой (напр.
                # "wave.Error: # channels not specified") — поэтому проверяем оба файла, не один.
                if not ((piper_dir / (v + ".onnx")).exists() and (piper_dir / (v + ".onnx.json")).exists()):
                    log(tr('Скачиваю голос Piper {0} (один раз, нужен интернет)…', v))
                    subprocess.run([py, "-m", "piper.download_voices", v, "--data-dir", str(piper_dir)],
                                   capture_output=True, text=True, encoding="utf-8", errors="replace", env=_py_env(), timeout=600)
                log(tr('Генерирую образец (Piper, {0})…', v))
                r = subprocess.run([py, "-m", "piper", "-m", v, "--data-dir", str(piper_dir), "-f", out],
                                   input=piper_sample_text(v), capture_output=True, text=True, encoding="utf-8", errors="replace",
                                   env=_py_env(), timeout=600)
                if r.returncode == 0 and sized():
                    return _boost(out, log)
                if engine == "piper":
                    err = (r.stderr or "").strip()
                    log("Piper: " + (err.splitlines()[-1][:200] if err else tr('нужен pip install piper-tts')))
            except Exception as e:  # noqa: BLE001
                log(f"Piper: {e}")
        elif eng == "espeak":
            esp = shutil.which("espeak-ng") or shutil.which("espeak")
            if esp:
                log(tr('Генерирую образец (espeak)…'))
                r = subprocess.run([esp, "-v", _espeak_voice(voice), "-w", out, SAMPLE_TEXT], capture_output=True)
                if r.returncode == 0 and sized():
                    return _boost(out, log)
    if os.path.exists(out):
        os.remove(out)
    return None


def _boost(wav: str, log) -> str:
    ff = shutil.which("ffmpeg")
    if not ff:
        return wav
    loud = os.path.splitext(wav)[0] + "_loud.wav"
    result = subprocess.run([ff, "-y", "-i", wav, "-af", "loudnorm=I=-11:TP=-1.5:LRA=11,volume=1.5", loud], capture_output=True)
    if result.returncode == 0 and os.path.exists(loud) and os.path.getsize(loud) > 100:
        os.remove(wav)
        return loud
    if os.path.exists(loud):
        os.remove(loud)
    return wav


def preview(engine: str, voice: str, log=print) -> None:
    """Создаёт и проигрывает образец. Блокирующе — вызывать в отдельном потоке."""
    path = _make_sample(engine, voice, log)
    if not path:
        log(tr('Не удалось создать образец. Для Silero: pip install torch numpy. Для espeak: поставьте espeak-ng.'))
        return
    log(tr('▶ Играет образец голоса «{0}»…', voice))
    try:
        if plat.is_windows():
            import winsound
            winsound.PlaySound(path, winsound.SND_FILENAME)
            return
        pl = "afplay" if plat.is_macos() and shutil.which("afplay") else _player()
        if not pl:
            log(tr('Нет аудиоплеера. Поставьте pulseaudio-utils / alsa-utils / ffmpeg / mpv.'))
            return
        args = {
            "ffplay": [pl, "-nodisp", "-autoexit", "-loglevel", "quiet", path],
            "mpv": [pl, "--no-video", "--really-quiet", path],
            "cvlc": [pl, "--play-and-exit", "--intf", "dummy", path],
        }.get(pl, [pl, path])
        subprocess.run(args, timeout=30)
    except Exception as e:  # noqa: BLE001
        log(tr('Плеер: {0}', e))
    finally:
        try:
            os.remove(path)
        except OSError:
            pass

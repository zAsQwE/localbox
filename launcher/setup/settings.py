#
#   LocalBox — пользовательские настройки лаунчера (сохраняются в файл).
#
"""Простое хранилище настроек в launcher/localbox-settings.json.

download_game_images: качать ли изображения игр и emoji с CDN Jackbox в локальный кэш.
    Для полностью локального режима загрузка изображений должна быть выключена.
"""

from __future__ import annotations

import json
from pathlib import Path

from . import platform as plat
from .i18n import language

DEFAULTS = {
    "language": "",          # ru | en; empty = system language
    "server_url": "",  # адрес, который игра получает через -jbg.config serverUrl=...
    "server_url_auto": True,  # определять IP этого компьютера заново при каждом запуске сервера
    "game_profile": "classic", # classic | tmp3 (Unreal)
    "tmp3_path": "",        # установленная Trivia Murder Party 3; резервная копия хранится в игре
    "qr_overlay": True,
    "qr_position": "bottom-right",  # угол экрана для QR: bottom-right/bottom-left/top-right/top-left       # QR активной комнаты поверх игры в правом нижнем углу
    "allow_public": False,  # пускать подключения не из локальной сети (проброс портов); VPS — всегда
    "porthole_enabled": True, # строка Porthole на главном экране и дополнительный веб-порт
    "porthole_port": 80,      # веб-порт для Porthole; не 80 = дополнительный HTTP-порт (напр. 9999)
    "auto_start_full": False, # нажать VIP-действие start, когда комната заполнена
    "localbox_controller": True,  # собственный экран входа, переводы и моды
    "game_trust": False,    # пользователь согласился: лаунчер поддерживает доверие CA для всех игр Jackbox
    "download_game_images": True,
    "tts_engine": "auto",   # auto | silero | piper | espeak | silent
    "tts_voice": "eugene",  # голос Silero: eugene | baya | kseniya | xenia | aidar | random
    "tts_python": "",       # путь к python с TTS-библиотеками (напр. venv на 3.11); пусто = python лаунчера
    "jackbox10_path": "",   # папка установленного Jackbox 10 или songs для импорта музыки
    "dodo_render": False,   # поддержка Додо Ре Ми (nopus-opus): локальный рендер выступления (нужен ffmpeg)
    "render_instr": 4.0,    # громкость инструмента в рендере Додо Ре Ми (LOCALBOX_RENDER_INSTR)
    "render_backing": 0.45, # громкость бэкинга (0..1) в рендере (LOCALBOX_RENDER_BACKING)
    "admin_nicks": "",      # ники (через запятую), которым доступны читы (оверлей в игре)
    "admin_key": "",        # ключ доступа к читам; пусто = сгенерировать при первом запуске
    "cheat_content_dir": "", # папка игры/Jackbox или steamapps/common; пусто = поиск в библиотеках Steam
    "cheat_answer": True,   # показывать «правильный ответ» списком в панели читов
    "cheat_highlight": True,  # подсвечивать найденные правильные варианты на кнопках
    "cheat_price": True,    # показывать цену картины (Дуракцион) пульсирующим ценником у картины
    "room_code": "",        # фиксированный код комнаты (пусто = случайный); можно свой/русский
    "update_check": True,   # при запуске лаунчера искать новый Release и показывать, что в нём нового
    "update_skipped": "",   # тег Release, о котором пользователь попросил не напоминать
}

TTS_ENGINES = ["auto", "silero", "piper", "espeak", "silent"]
# голоса Silero:
TTS_VOICES = ["eugene", "baya", "kseniya", "xenia", "aidar", "random"]
# Каталог также используют сервер и установщики Windows и Linux.
_PIPER_CATALOG = Path(__file__).resolve().parents[2] / "server" / "lib" / "piper-voices.txt"
PIPER_LABELS = {
    voice: (ru, en)
    for voice, ru, en in (line.split("\t") for line in _PIPER_CATALOG.read_text(encoding="utf-8").splitlines())
}
PIPER_VOICES = list(PIPER_LABELS)


def piper_label(voice: str) -> str:
    return PIPER_LABELS[voice][int(language() == "en")]


def voices_for(engine: str):
    """Список голосов для выбранного движка (для выпадающего списка в настройках)."""
    return PIPER_VOICES if engine == "piper" else TTS_VOICES


def _path() -> Path:
    return plat.repo_root() / "launcher" / "localbox-settings.json"


def _looks_auto(saved: str) -> bool:
    """Старые настройки без server_url_auto: адрес домашней сети считаем определённым автоматически,
    а домен, публичный IP или адрес VPN (Radmin, Hamachi, Tailscale) — введённым вручную."""
    saved = (saved or "").strip()
    return not saved or saved in ("localhost", "127.0.0.1") or plat._lan_rank(saved) < 2


def load() -> dict:
    data = dict(DEFAULTS)
    try:
        p = _path()
        if p.exists():
            saved = json.loads(p.read_text(encoding="utf-8"))
            data.update(saved)
            if "server_url_auto" not in saved:
                data["server_url_auto"] = _looks_auto(saved.get("server_url", ""))
    except Exception:  # noqa: BLE001
        pass
    data.pop("download_missing", None)
    data.pop("vip_minigames", None)
    data.pop("scenario_game_path", None)
    return data


def server_host(cfg: dict | None = None) -> str:
    """Адрес сервера: текущий IP компьютера в автоматическом режиме, иначе сохранённый вручную."""
    cfg = cfg if cfg is not None else load()
    if cfg.get("server_url_auto", True):
        return plat.lan_ip()
    return (cfg.get("server_url") or "").strip() or plat.lan_ip()


def remember_host(host: str, log=print) -> None:
    """Запоминает адрес последнего запуска и предупреждает, если IP компьютера сменился."""
    cfg = load()
    previous = (cfg.get("server_url") or "").strip()
    if previous == host:
        return
    cfg["server_url"] = host
    save(cfg)
    if previous and cfg.get("server_url_auto", True):
        from .i18n import tr
        log(tr('IP компьютера изменился: {0} → {1}. Адрес для игроков и QR-код обновлены; в Steam скопируйте новую строку параметров запуска.', previous, host))


def save(data: dict) -> bool:
    try:
        _path().write_text(json.dumps(data, indent="\t", ensure_ascii=False), encoding="utf-8")
        return True
    except Exception:  # noqa: BLE001
        return False

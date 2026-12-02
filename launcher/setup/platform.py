#
#   LocalBox - local private server for Jackbox games
#   Copyright (C) 2026 LocalBox contributors
#   Licensed under the GNU Affero General Public License v3 or later.
#
"""Определение ОС, каталогов Steam и корня LocalBox."""

import os
import sys
from pathlib import Path

# Дополнительные SAN сертификата для совместимости с игровыми клиентами.
# Этот список не используется для изменения hosts, DNS или сетевых маршрутов.
JACKBOX_TLS_NAMES = [
    "ecast.jackboxgames.com",
    "ecast-prod-use2.jackboxgames.com",
    "api.jackbox.tv",
    "jackbox.tv",
    "www.jackbox.tv",
    "bundles.jackbox.tv",
    "cdn.jackboxgames.com",
    "jackbox.fun",
    "www.jackbox.fun",
    "jb-ecast.klucva.ru",
    "server.rujackbox.loamfy.com",
]


def is_windows():
    return os.name == "nt" or sys.platform.startswith("win")


def is_macos():
    return sys.platform == "darwin"


def is_linux():
    return sys.platform.startswith("linux")


def os_name():
    if is_windows():
        return "Windows"
    if is_macos():
        return "macOS"
    if is_linux():
        return "Linux"
    return sys.platform


def _looks_like_repo(p: Path) -> bool:
    """Каталог похож на корень LocalBox, если в нём есть папка server/."""
    return (p / "server" / "server.js").is_file()


def repo_root() -> Path:
    """Корень проекта LocalBox (где лежит папка server/).

    Ищем НАДЁЖНО: поднимаемся вверх от исполняемого файла/скрипта, пока не найдём каталог
    с папкой server/. Работает и из исходников, и из собранного exe, где бы он ни лежал
    (launcher/, launcher/dist/, корень проекта и т.п.).
    """
    starts = []
    if getattr(sys, "frozen", False):
        starts.append(Path(sys.executable).resolve().parent)
    starts.append(Path(__file__).resolve().parent)
    for start in starts:
        for cand in (start, *start.parents):
            if _looks_like_repo(cand):
                return cand
    # запасной вариант — прежняя логика по фиксированной глубине
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent.parent
    return Path(__file__).resolve().parents[2]


def certs_dir() -> Path:
    return repo_root() / "certs"


def steam_library_candidates():
    """Вероятные каталоги Steam (steamapps/common) для текущей ОС."""
    paths = []
    if is_windows():
        for base in [
            os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
            os.environ.get("ProgramFiles", r"C:\Program Files"),
        ]:
            paths.append(Path(base) / "Steam" / "steamapps" / "common")
    elif is_macos():
        home = Path.home()
        paths.append(home / "Library" / "Application Support" / "Steam" / "steamapps" / "common")
    else:  # Linux
        home = Path.home()
        paths += [
            home / ".steam" / "steam" / "steamapps" / "common",
            home / ".local" / "share" / "Steam" / "steamapps" / "common",
            home / ".var" / "app" / "com.valvesoftware.Steam" / "data" / "Steam" / "steamapps" / "common",
        ]
    return [p for p in paths if p.exists()]


def _lan_rank(ip: str) -> int:
    """Чем меньше, тем вероятнее это адрес домашней сети, а не VPN или служебный."""
    import ipaddress

    try:
        a = ipaddress.ip_address(ip)
    except ValueError:
        return 99
    if a.version != 4 or a.is_loopback or a.is_link_local or a.is_unspecified:
        return 99
    if a in ipaddress.ip_network("192.168.0.0/16"):
        return 0
    if a in ipaddress.ip_network("10.0.0.0/8") or a in ipaddress.ip_network("172.16.0.0/12"):
        return 1
    # Radmin VPN (26/8), Hamachi (25/8), Tailscale/CGNAT (100.64/10) и публичные адреса.
    return 2


def local_ips() -> list:
    """Все IPv4-адреса машины, сначала адреса домашней сети."""
    import socket

    found = []
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            found.append(info[4][0])
    except OSError:
        pass
    found = [ip for ip in dict.fromkeys(found) if _lan_rank(ip) < 99]
    return sorted(found, key=_lan_rank)


def local_ip() -> str:
    """Определяет основной локальный IP машины (для подключения телефонов в той же сети).

    Не отправляет реальных пакетов — лишь выбирает исходящий сетевой интерфейс. Без интернета
    (нет маршрута по умолчанию) берётся адрес сетевого интерфейса домашней сети.
    """
    import socket

    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        if _lan_rank(ip) < 2:
            return ip
    except OSError:
        ip = None
    finally:
        s.close()
    candidates = local_ips()
    if candidates and (ip is None or _lan_rank(candidates[0]) < _lan_rank(ip)):
        return candidates[0]
    return ip or "127.0.0.1"


def has_admin() -> bool:
    """Есть ли права администратора для настройки доступа к низким портам."""
    if is_windows():
        try:
            import ctypes

            return ctypes.windll.shell32.IsUserAnAdmin() != 0
        except Exception:
            return False
    try:
        return os.geteuid() == 0
    except AttributeError:
        return False

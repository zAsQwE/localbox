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
    if (a.version != 4 or a.is_loopback or a.is_link_local or a.is_unspecified
            or a.is_multicast or a.is_reserved):
        return 99
    if a in ipaddress.ip_network("192.168.0.0/16"):
        return 0
    if a in ipaddress.ip_network("10.0.0.0/8") or a in ipaddress.ip_network("172.16.0.0/12"):
        return 1
    # Radmin VPN (26/8), Hamachi (25/8), Tailscale/CGNAT (100.64/10) и публичные адреса.
    return 2


# Only active interfaces that can serve devices on the same link are eligible
# for automatic LAN selection. A VPN address can still be entered manually.
_VIRTUAL_ADAPTERS = ("virtualbox", "vmware", "hyper-v", "vethernet", "docker", "wsl",
                     "tailscale", "wireguard", "zerotier", "hamachi", "radmin", "vpn",
                     "tap-windows", "wintun", "loopback", "host-only", "virtual adapter",
                     "vbox", "vmnet", "podman", "lxcbr", "incusbr", "parallels")


def _virtual_adapter(name, description=""):
    value = (name + " " + description).casefold()
    return (any(word in value for word in _VIRTUAL_ADAPTERS) or
            name.casefold().startswith(("tun", "tap", "wg", "veth", "virbr", "br-", "utun", "zt")))


def _windows_interfaces():
    """IPv4 unicast addresses on operational Windows network adapters."""
    import ctypes as c
    import socket

    class SocketAddress(c.Structure):
        _fields_ = [("pointer", c.c_void_p), ("length", c.c_int32)]

    class Unicast(c.Structure):
        pass

    Unicast._fields_ = [("alignment", c.c_uint64), ("next", c.POINTER(Unicast)),
                        ("address", SocketAddress), ("prefix_origin", c.c_int32),
                        ("suffix_origin", c.c_int32), ("dad_state", c.c_int32)]

    class Adapter(c.Structure):
        pass

    # These are the initial fields of IP_ADAPTER_ADDRESSES_LH. The Windows
    # structure has further fields which are not needed for this scan.
    Adapter._fields_ = [("alignment", c.c_uint64), ("next", c.POINTER(Adapter)),
                        ("adapter_name", c.c_char_p), ("unicast", c.POINTER(Unicast)),
                        ("anycast", c.c_void_p), ("multicast", c.c_void_p), ("dns", c.c_void_p),
                        ("dns_suffix", c.c_wchar_p), ("description", c.c_wchar_p),
                        ("name", c.c_wchar_p), ("mac", c.c_ubyte * 8),
                        ("mac_length", c.c_uint32), ("flags", c.c_uint32),
                        ("mtu", c.c_uint32), ("if_type", c.c_uint32), ("oper_status", c.c_int32)]
    get_adapters = c.windll.iphlpapi.GetAdaptersAddresses
    get_adapters.argtypes = [c.c_uint32, c.c_uint32, c.c_void_p, c.POINTER(Adapter), c.POINTER(c.c_uint32)]
    get_adapters.restype = c.c_uint32
    size = c.c_uint32(15000)
    for _ in range(3):
        buffer = c.create_string_buffer(size.value)
        first = c.cast(buffer, c.POINTER(Adapter))
        result = get_adapters(socket.AF_INET, 0x000E, None, first, c.byref(size))
        if result == 0:
            break
        if result != 111 or size.value > 4 * 1024 * 1024:  # ERROR_BUFFER_OVERFLOW
            return [] if result == 232 else None  # ERROR_NO_DATA
    else:
        return None

    candidates = []
    current = first
    while current:
        adapter = current.contents
        current = adapter.next
        if adapter.oper_status != 1 or adapter.if_type not in (6, 71):  # Up, Ethernet or Wi-Fi
            continue
        name, description = adapter.name or "", adapter.description or ""
        hotspot = "wi-fi direct" in description.casefold()
        if not hotspot and _virtual_adapter(name, description):
            continue
        entry = adapter.unicast
        while entry:
            address = entry.contents
            entry = address.next
            if address.dad_state != 4 or address.address.length < 16 or not address.address.pointer:
                continue  # Preferred, complete IPv4 sockaddr
            raw = c.string_at(address.address.pointer, 16)
            if int.from_bytes(raw[:2], "little") == socket.AF_INET:
                candidates.append((socket.inet_ntoa(raw[4:8]), hotspot))
    return candidates


def _unix_interfaces():
    """Use getifaddrs on Linux and macOS, including networks without a gateway."""
    import ctypes as c
    import socket

    class Interface(c.Structure):
        pass

    Interface._fields_ = [("next", c.POINTER(Interface)), ("name", c.c_char_p),
                          ("flags", c.c_uint), ("address", c.c_void_p),
                          ("netmask", c.c_void_p), ("broadcast", c.c_void_p), ("data", c.c_void_p)]
    libc = c.CDLL(None, use_errno=True)
    libc.getifaddrs.argtypes = [c.POINTER(c.POINTER(Interface))]
    libc.getifaddrs.restype = c.c_int
    libc.freeifaddrs.argtypes = [c.POINTER(Interface)]
    libc.freeifaddrs.restype = None
    first = c.POINTER(Interface)()
    if libc.getifaddrs(c.byref(first)) != 0:
        return None

    mac = is_macos()
    addresses = []
    try:
        current = first
        while current:
            adapter = current.contents
            current = adapter.next
            if not adapter.address or not adapter.name:
                continue
            # IFF_UP / IFF_RUNNING, excluding loopback and point-to-point links.
            if not adapter.flags & 1 or adapter.flags & (8 | 16):
                continue
            family = (c.c_uint8.from_address(adapter.address + 1).value if mac
                      else c.c_uint16.from_address(adapter.address).value)
            if family != socket.AF_INET:
                continue
            name = os.fsdecode(adapter.name)
            if _virtual_adapter(name):
                continue
            if mac:
                if not (name.startswith("en") and name[2:].isdigit()):
                    continue
            else:
                try:
                    if (Path("/sys/class/net") / name / "type").read_text().strip() != "1":
                        continue  # ARPHRD_ETHER: Ethernet and Wi-Fi
                except OSError:
                    continue
            addresses.append((name, socket.inet_ntoa(c.string_at(adapter.address + 4, 4)),
                              bool(adapter.flags & 64)))
    finally:
        libc.freeifaddrs(first)

    hotspots = set() if mac else _linux_hotspots(addresses)
    return [(ip, name in hotspots) for name, ip, running in addresses if running or name in hotspots]


def _linux_hotspots(addresses):
    import re
    import shutil
    import subprocess

    wireless = any((Path("/sys/class/net") / name / "wireless").is_dir() for name, _, _ in addresses)
    if not wireless or not shutil.which("iw"):
        return set()
    try:
        result = subprocess.run(["iw", "dev"], capture_output=True, text=True, timeout=1, check=True)
    except (OSError, subprocess.SubprocessError):
        return set()
    hotspots = set()
    interface = None
    for line in result.stdout.splitlines():
        match = re.match(r"\s*Interface\s+(\S+)", line)
        if match:
            interface = match[1]
        elif interface and line.strip() == "type AP":
            hotspots.add(interface)
    return hotspots


def _route_ip():
    """Ask the kernel which source address it would use; no packet is sent."""
    import socket
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.connect(("8.8.8.8", 80))
            return sock.getsockname()[0]
    except OSError:
        return None


def local_ips() -> list[str]:
    """Active LAN addresses, with the most suitable one first."""
    import socket
    import subprocess

    candidates = None
    try:
        if is_windows():
            candidates = _windows_interfaces()
        elif is_linux() or is_macos():
            candidates = _unix_interfaces()
    except (OSError, ValueError, AttributeError, subprocess.SubprocessError):
        pass

    route = _route_ip()
    if candidates is None:
        # Portable fallback if the OS-specific query is unavailable. The route
        # address is still validated, and loopback is never a LAN candidate.
        candidates = [(route, False)] if route else []
        try:
            candidates.extend((info[4][0], False) for info in
                              socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET))
        except OSError:
            pass

    suitable = [(ip, hotspot) for ip, hotspot in candidates if _lan_rank(ip) < 99]
    suitable.sort(key=lambda item: (not item[1], _lan_rank(item[0]) >= 2, item[0] != route, _lan_rank(item[0])))
    return list(dict.fromkeys(ip for ip, _ in suitable))


def local_ip() -> str:
    """Pick a LAN address. Retain loopback for local-only certificate callers."""
    candidates = local_ips()
    return candidates[0] if candidates else "127.0.0.1"


def lan_ip() -> str:
    """Automatic player address, empty if there is no usable LAN interface."""
    ip = local_ip()
    return ip if _lan_rank(ip) < 99 else ""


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

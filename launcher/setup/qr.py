"""Local QR requests and positioning within one physical monitor."""

from .i18n import tr

import base64
from dataclasses import dataclass
from http.client import HTTPException
import json
import re
import subprocess
import sys
import time
import urllib.parse
import urllib.request


class QRClient:
    def __init__(self, base_url=None, fallback_urls=()):
        endpoints = ([base_url] if base_url else ["http://127.0.0.1:80", "http://127.0.0.1:38202",
                                                "http://[::1]:80", "http://[::1]:38202"])
        self.endpoints = tuple(dict.fromkeys(url.rstrip("/") for url in [*endpoints, *fallback_urls]))
        self.base_url = self.endpoints[0]
        # The local server must remain reachable when the desktop uses an HTTP proxy.
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        self.key = None
        self.image = None

    def _read(self, path, parse, timeout):
        failures = []
        # Try the last working listener first. Both HTTP ports are provided by
        # LocalBox; this internal request never depends on system CA installation.
        for base in dict.fromkeys((self.base_url, *self.endpoints)):
            try:
                with self.opener.open(base + path, timeout=timeout) as response:
                    data = response.read(1024 * 1024 + 1)
                if len(data) > 1024 * 1024:
                    raise ValueError(tr('Слишком большой ответ локального сервера.'))
                value = parse(data)
                self.base_url = base
                return value
            except (OSError, ValueError, HTTPException) as error:
                failures.append(base + ": " + str(error))
        raise OSError(tr('Локальный HTTP-сервер не ответил: {0}', "; ".join(failures)))

    def status(self):
        def parse(data):
            payload = json.loads(data.decode("utf-8"))
            if not isinstance(payload, dict) or payload.get("ok") is not True or "room" not in payload:
                raise ValueError(tr('Порт вернул ответ другого приложения вместо LocalBox.'))
            return payload["room"]
        return self._read("/localbox/status", parse, timeout=3)

    def fetch(self, image_size=None):
        room = self.status()
        if not room or room.get("qrVisible") is False:
            self.key = self.image = None
            return None, None
        key = (room["code"], room["joinUrl"], image_size)
        if key != self.key:
            def parse(data):
                if not data.startswith(b"\x89PNG\r\n\x1a\n"):
                    raise ValueError(tr('Сервер вернул некорректное изображение QR-кода.'))
                return base64.b64encode(data).decode("ascii")
            path = "/localbox/qr.png?code=" + urllib.parse.quote(room["code"], safe="")
            if image_size is not None:
                path += "&size=" + str(image_size)
            self.image = self._read(path, parse, timeout=5)
            self.key = key
        return room, self.image


@dataclass(frozen=True)
class Monitor:
    x: int
    y: int
    width: int
    height: int
    primary: bool = False


def parse_xrandr(output):
    monitors = []
    for line in output.splitlines():
        fields = line.split()
        if len(fields) < 3 or not fields[0].rstrip(":").isdigit():
            continue
        match = re.fullmatch(r"(\d+)(?:/\d+)?x(\d+)(?:/\d+)?([+-]\d+)([+-]\d+)", fields[2])
        if match:
            width, height, x, y = map(int, match.groups())
            if width > 0 and height > 0:
                monitors.append(Monitor(x, y, width, height, "*" in fields[1]))
    return monitors


def _windows_monitors():
    import ctypes
    from ctypes import wintypes

    class MonitorInfo(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("monitor", wintypes.RECT),
                    ("work", wintypes.RECT), ("flags", wintypes.DWORD)]

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HANDLE, wintypes.HDC,
                                      ctypes.POINTER(wintypes.RECT), wintypes.LPARAM)
    user32.GetMonitorInfoW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MonitorInfo)]
    user32.GetMonitorInfoW.restype = wintypes.BOOL
    user32.EnumDisplayMonitors.argtypes = [wintypes.HDC, ctypes.POINTER(wintypes.RECT), callback_type, wintypes.LPARAM]
    user32.EnumDisplayMonitors.restype = wintypes.BOOL
    monitors = []
    def append(handle, _dc, _rect, _data):
        info = MonitorInfo()
        info.size = ctypes.sizeof(info)
        if user32.GetMonitorInfoW(handle, ctypes.byref(info)):
            rect = info.work
            monitors.append(Monitor(rect.left, rect.top, rect.right - rect.left,
                                    rect.bottom - rect.top, bool(info.flags & 1)))
        return True
    user32.EnumDisplayMonitors(None, None, callback_type(append), 0)
    return monitors


_layout_cache = (0, [])


def monitor_layout():
    global _layout_cache
    now = time.monotonic()
    if now - _layout_cache[0] < 5:
        return _layout_cache[1]
    monitors = []
    try:
        if sys.platform == "win32":
            monitors = _windows_monitors()
        elif sys.platform.startswith("linux"):
            result = subprocess.run(["xrandr", "--listmonitors"], capture_output=True,
                                    text=True, timeout=1, check=False)
            if result.returncode == 0:
                monitors = parse_xrandr(result.stdout)
    except (OSError, subprocess.SubprocessError):
        pass
    _layout_cache = (now, monitors)
    return monitors


CORNERS = ("bottom-right", "bottom-left", "top-right", "top-left")


def overlay_monitor(monitors, anchor, fallback):
    """Select the monitor containing the launcher."""
    ax, ay = anchor
    monitor = next((m for m in monitors if m.x <= ax < m.x + m.width and m.y <= ay < m.y + m.height), None)
    if monitor is None:
        monitor = next((m for m in monitors if m.primary), monitors[0] if monitors else fallback)
    return monitor


def overlay_image_size(monitor):
    """Keep the QR compact on smaller displays and cap it on large ones."""
    return max(64, min(224, min(monitor.width, monitor.height) // 5))


def overlay_position(width, height, monitors, anchor, fallback, corner="bottom-right"):
    """Place the overlay in a corner of the launcher's monitor."""
    monitor = overlay_monitor(monitors, anchor, fallback)
    if corner not in CORNERS:
        corner = "bottom-right"
    vertical, horizontal = corner.split("-")
    x = monitor.x + 24 if horizontal == "left" else monitor.x + monitor.width - width - 24
    y = monitor.y + 24 if vertical == "top" else monitor.y + monitor.height - height - 48
    return (max(monitor.x, x), max(monitor.y, y))

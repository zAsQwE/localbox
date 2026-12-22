"""Validated connection options copied by the launcher."""

import re
from pathlib import Path

from .i18n import tr

def server_address(value):
    value = str(value).strip()
    if not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?(?::[0-9]{1,5})?", value):
        raise ValueError(tr('Укажи IP или имя сервера без https:// и пробелов.'))
    host, separator, port = value.partition(":")
    if len(host) > 253 or (separator and not 1 <= int(port) <= 65535):
        raise ValueError(tr('Неверный адрес или порт сервера.'))
    return value


RESERVED_PORTS = {443, 38202, 38203}


def porthole_port(value):
    """Web port to share in Porthole: 80 (the normal one) or an extra HTTP port 1024–65535."""
    try:
        port = int(str(value).strip())
    except ValueError:
        return None
    if port == 80 or (1024 <= port <= 65535 and port not in RESERVED_PORTS):
        return port
    return None


def launch_options(host):
    """The bare server option: all a Windows build needs once Windows trusts the LocalBox CA."""
    return "-jbg.config serverUrl=" + server_address(host)


def steam_launch_options(host, *, system_trust=None, root=None):
    """The one Steam line the launcher shows.

    Windows: system trust or a direct game-local CA option. Linux: one line (see linux_launch_options), shown
    from the first launcher start: the game CA file path never changes, so a line copied before
    the server first runs keeps working once the server writes that file.
    """
    from . import platform as plat
    if plat.is_windows():
        from . import settings
        host = server_address(host)
        options = settings.load()
        if system_trust is None:
            system_trust = options.get("game_trust", False)
        if system_trust:
            return launch_options(host)
        location = Path(root) if root is not None else plat.repo_root()
        # Automatic mode hosts the game and server on this PC. Phones still use
        # the advertised LAN address; a manually chosen server remains respected.
        game_host = "127.0.0.1" if options.get("server_url_auto", True) else host
        return windows_launch_options(game_host, location / "certs/localbox-ca-bundle.pem")
    cafile = Path(root) / "certs/localbox-ca-bundle.pem" if root is not None and plat.is_linux() else game_cafile()
    if not cafile:
        return launch_options(host)
    try:
        return linux_launch_options(host, cafile)
    except ValueError:
        return launch_options(host)


def _quoted(value):
    return '"' + value + '"' if " " in value else value


def windows_launch_options(host, cafile):
    """Pack 10's verified order: runtime CA option before the game config group."""
    host = server_address(host)
    cafile = str(cafile)
    if not cafile or any(c in cafile for c in '\"\n\r\0') or "%command%" in cafile.lower():
        raise ValueError(tr('Недопустимый путь к файлу сертификатов игры.'))
    return f'-cafile "{cafile}" -jbg.config serverUrl={host}'


def linux_launch_options(host, cafile):
    """Supply the public CA to native Linux and Proton builds without disabling TLS.

    -cafile and SSL_CERT_FILE are library/build dependent; system-store-only TLS
    implementations still require separately configured trust. Z: is the Linux
    root as seen by Proton. No Steam files or global environment are changed.
    """
    path = str(cafile)
    if any(c in path for c in '"\\\n\r$`'):
        raise ValueError(tr('Недопустимый путь к файлу сертификатов игры.'))
    return ("SSL_CERT_FILE=" + _quoted("Z:" + path) + " %command% -jbg.config serverUrl="
            + server_address(host) + " -cafile " + _quoted(path))


def game_cafile():
    """The public CA bundle path for the Linux Steam line, or None on other systems.

    The path is returned even before the file exists (prepare_game_cafile and every server start
    write it), so the launcher never shows a shorter line that the user would copy into Steam.
    """
    from . import certs, platform as plat
    if not plat.is_linux():
        return None
    return certs.game_bundle_path()


def prepare_game_cafile():
    """Write the game CA bundle at launcher start when the LocalBox CA exists."""
    from . import certs, platform as plat
    if (not plat.is_linux() and not plat.is_windows()) or not certs.localbox_ca_files(plat.certs_dir())[0].is_file():
        return None
    return certs.prepare_game_ca_bundle(log=lambda *_: None)

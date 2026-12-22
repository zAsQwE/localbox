"""Certificate trust for Jackbox, as chosen in setup.

  * Windows: optionally the Windows ROOT store, after consent in setup or the
    certificate button. File mode instead supplies a process-local CA bundle.
  * Linux: the user's choice in setup. With "make the certificate trusted" the
    LocalBox CA goes into the system store (one administrator password); without
    it nothing is installed. The Steam launch line supplies -cafile + SSL_CERT_FILE
    for builds that support them. Steam's files never change.
  * Trivia Murder Party 3: its own certificate file, via the TMP3 patch.
"""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess

from . import platform as plat
from .i18n import tr

# Left by an earlier development build that configured Steam's container instead.
LEGACY_ENV_NAME = "PRESSURE_VESSEL_IMPORT_CA_CERTS"


def legacy_env_file() -> Path:
    base = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    return base / "environment.d" / "90-localbox-steam.conf"


def remove_legacy_env(log=print) -> bool:
    """Drop the Steam container variable written by an earlier build. No elevation."""
    try:
        legacy_env_file().unlink()
    except FileNotFoundError:
        return False
    # The D-Bus activation environment re-syncs into systemd, so clear it there too.
    for command in (["dbus-update-activation-environment", "--systemd", LEGACY_ENV_NAME + "="],
                    ["systemctl", "--user", "unset-environment", LEGACY_ENV_NAME]):
        if shutil.which(command[0]):
            try:
                subprocess.run(command, capture_output=True, timeout=10, stdin=subprocess.DEVNULL)
            except (OSError, subprocess.SubprocessError):
                pass
    log(tr('Старая настройка Steam Linux Runtime от LocalBox удалена: теперь сертификат передаётся в строке запуска.'))
    return True


def system_needs_update(public_ca) -> bool:
    """Does the system store lack the CA? (Windows ROOT, the Linux certificate bundle.)"""
    from . import cert_trust
    if plat.is_windows():
        from . import windows_roots
        return not windows_roots.command(public_ca, "verify")
    if plat.is_linux():
        return not cert_trust.linux_contains(public_ca)
    return False  # macOS: confirmed button only


def heal(*, log=print, confirmed=None) -> bool:
    """Re-apply the trust the user agreed to (Windows ROOT and the Linux system store). Never raises."""
    from . import cert_trust, certs
    from . import settings
    if confirmed is None:
        confirmed = settings.load().get("game_trust", False)
    if not confirmed:
        return True
    if plat.is_linux():
        remove_legacy_env(log)
    if not plat.is_windows() and not plat.is_linux():
        return True
    try:
        public_ca = certs.localbox_ca_files(plat.certs_dir())[0].read_text(encoding="ascii")
        if system_needs_update(public_ca):
            cert_trust.install_local_ca(confirmed=True, log=log, public_ca=public_ca)
        return True
    except Exception as error:  # noqa: BLE001
        log(tr('Доверие на этом компьютере не обновлено: {0}', error))
        return False

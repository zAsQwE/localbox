"""Verified ROOT import/readback, for native Windows and a selected Proton prefix."""
import hashlib
import json
import os
from pathlib import Path
import ssl
import subprocess
import tempfile

from .i18n import tr

HELPER = Path(__file__).with_name("pki") / "windows-root-x64.exe"


def helper_binary():
    manifest = json.loads(HELPER.with_name("windows-root.json").read_text())
    if hashlib.sha256(HELPER.read_bytes()).hexdigest() != manifest["sha256"]:
        raise ValueError(tr('Повреждён помощник Windows ROOT. Переустанови LocalBox.'))
    return HELPER.resolve()


def _install_native(der):
    import ctypes
    from ctypes import wintypes

    crypt32 = ctypes.WinDLL("crypt32", use_last_error=True)
    open_store = crypt32.CertOpenStore
    open_store.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_size_t, wintypes.DWORD, wintypes.LPCWSTR]
    open_store.restype = wintypes.HANDLE
    add_cert = crypt32.CertAddEncodedCertificateToStore
    add_cert.argtypes = [wintypes.HANDLE, wintypes.DWORD, ctypes.c_char_p, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p]
    add_cert.restype = wintypes.BOOL
    close_store = crypt32.CertCloseStore
    close_store.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    close_store.restype = wintypes.BOOL

    system_registry = 13  # CERT_STORE_PROV_SYSTEM_REGISTRY_W
    current_user = 0x10000  # CERT_SYSTEM_STORE_CURRENT_USER
    root = open_store(system_registry, 0, 0, current_user, "ROOT")
    if not root:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        x509_asn_encoding = 1
        replace_existing = 3  # CERT_STORE_ADD_REPLACE_EXISTING
        if not add_cert(root, x509_asn_encoding, der, len(der), replace_existing, None):
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        close_store(root, 0)


def command(public_ca, mode, *, wine=None, env=None):
    der = ssl.PEM_cert_to_DER_cert(public_ca)
    # Older installs can upgrade to the current release without the bundled helper.
    if not wine and os.name == "nt" and not HELPER.exists():
        if mode == "install":
            _install_native(der)
        return any(encoding == "x509_asn" and certificate == der
                   for certificate, encoding, _ in ssl.enum_certificates("ROOT"))

    binary = helper_binary()
    fingerprint = hashlib.sha256(der).hexdigest().upper()
    with tempfile.TemporaryDirectory(prefix="localbox-root-public-") as folder:
        source = Path(folder) / "root.der"
        source.write_bytes(der)
        if wine:
            # Standard Proton prefixes expose the host filesystem through Z:.
            prefix = Path(env["WINEPREFIX"])
            z_drive = prefix / "dosdevices/z:"
            if not z_drive.is_symlink() or z_drive.resolve() != Path("/"):
                raise ValueError(tr('В Proton отсутствует стандартный диск Z:. Доверие не установлено.'))
            arguments = [str(wine), str(binary), mode, "Z:" + str(source).replace("/", "\\"), fingerprint]
        else:
            arguments = [str(binary), mode, str(source), fingerprint]
        options = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {}
        result = subprocess.run(arguments, env=env, capture_output=True, text=True, encoding="utf-8",
                                errors="replace", stdin=subprocess.DEVNULL, timeout=90, **options)
    if mode == "verify" and result.returncode == 17:
        return False
    if result.returncode or "LOCALBOX_ROOT_OK" not in result.stdout:
        raise ValueError(tr('Windows ROOT не подтвердил сертификат (код {0}): {1}',
                            result.returncode, (result.stderr or result.stdout).strip()[-1500:]))
    return True


def install(public_ca, *, wine=None, env=None):
    command(public_ca, "install", wine=wine, env=env)
    if not command(public_ca, "verify", wine=wine, env=env):
        raise ValueError(tr('После импорта Windows ROOT не видит CA LocalBox.'))

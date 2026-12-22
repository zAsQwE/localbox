[Русский](install.md) · [English](install.en.md) · [Home](README.en.md)

# LocalBox installer

The installers are in **Assets** on the [Releases](https://github.com/zAsQwE/localbox/releases) page.
They download the latest stable LocalBox Release and whatever is missing: Python, Node.js, ffmpeg,
the web client and the chosen voices. Suitable programs that are already installed are reused.
Internet is needed only during installation.

## Windows

1. Run `setup.exe`. It does not ask for administrator rights.
2. Choose the language, the LocalBox folder (no spaces or non-Latin letters in the path) and voices.
3. The client is cloned automatically from `zAsQwE/localbox-controller`. Optional: Jackbox 10 folder for Dodo Re Mi, games folder for cheats, TMP3 patch.
4. Choose **Game only (CA file)**, the default, or **Add CA to the system trust store**, then click **Download**.
   System installation requires Windows confirmation. Both modes prepare the public `certs/localbox-ca-bundle.pem`.
5. Click **Open LocalBox**. Later use the LocalBox shortcut or `start-server.bat`.

The installation log is `install.log` in the LocalBox folder.

## Linux

```sh
chmod +x setup-linux.run
./setup-linux.run
```

A window with the same settings opens. Without a display the questions are asked in the terminal. For missing
system packages setup asks for your password once; don't run setup itself through `sudo`.
The default folder is `~/.local/share/localbox`; LocalBox appears in the application menu.

Both setup UIs offer **Game only (CA file)** and **Add CA to the system trust store**.
Console installation asks separately, defaulting to No. `--no-trust` stores `game_trust=false`,
even after a previous opt-in, so future launcher starts do not import a CA. It does not remove a CA already installed.

Copy the complete Steam launch line from the launcher. Linux uses `SSL_CERT_FILE=Z:/.../localbox-ca-bundle.pem %command%`
with `-jbg.config serverUrl=IP` and `-cafile`. Windows uses the bundled `start-game-with-ca.cmd`,
setting `SSL_CERT_FILE` only for the game process. Support depends on the game's TLS library;
system-store-only builds still need system trust. TLS verification stays enabled.

Unattended installation (game-only CA is the default):

```sh
./setup-linux.run --console --target "$HOME/LocalBox" --tts piper --voices ru_RU-denis-medium --no-trust
```

Use `--trust` to install a system CA, or `--no-trust` for game-only files.
Build an installer using the current embedded code with `python3 tools/build-installers.py --bundled`;
standard builds continue to download the latest Release.

## Updates

In the launcher: **Check for updates → Update to …**. The archive is verified before files are replaced;
on failure the installation is rolled back. Settings, certificates, the client, voices and music are kept.
You can also run setup again and choose the same folder.

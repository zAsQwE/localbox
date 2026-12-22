[Русский](manual.md) · [English](manual.en.md) · [Home](README.en.md)

# Manual setup of LocalBox

The installer from [Releases](https://github.com/zAsQwE/localbox/releases) is usually enough: it installs
everything itself. This page is for installing from source and for when something does not work.

From source the easiest way is `./setup.sh` (Linux) or `install.bat` (Windows) in the project folder:
they install the dependencies themselves. Below is the same done fully by hand.

## 1. What you need

| Program | Why |
| --- | --- |
| Node.js 18+ (with npm) | the server |
| Python 3.10+ with Tk | the launcher |
| git | to get the project and the English client |
| ffmpeg | Dodo Re Mi and speech compression (optional) |

**Windows:** install [Node.js LTS](https://nodejs.org) and [Python](https://python.org). In the Python installer
tick **Add python.exe to PATH**. git — from [git-scm.com](https://git-scm.com).

**Linux:**

```sh
sudo apt install nodejs npm python3 python3-tk git ffmpeg     # Debian / Ubuntu
sudo pacman -S nodejs npm python tk git ffmpeg                # Arch / CachyOS
sudo dnf install nodejs npm python3 python3-tkinter git ffmpeg # Fedora
```

If your Debian/Ubuntu ships Node.js older than 18, install a current one from [nodejs.org](https://nodejs.org/en/download).

## 2. Get LocalBox

```sh
git clone https://github.com/zAsQwE/localbox
cd localbox
```

Or download the ZIP from the project page and unpack it. The folder path must have **no spaces**
(on Windows also no non-Latin letters), e.g. `C:\LocalBox` or `~/LocalBox`.

## 3. Web client for phones

The installer clones `zAsQwE/localbox-controller` through Git automatically. A complete existing `client` folder can be copied between installations and reused offline.
For manual installation into an empty `client` directory:

```sh
git clone --depth 1 --single-branch https://github.com/zAsQwE/localbox-controller.git client
```

**Check for updates** checks both LocalBox and its client. When the client changes, Git downloads
new objects and fast-forwards the existing checkout without cloning it again. Local edits are
preserved. When migrating an old client, its folder is saved in `.localbox-client-backup-*/client`.

The Server settings tab has an **Update to a dev build (pre-release)** button below the game image and emoji download option. It separately checks GitHub prereleases, shows the release notes, and offers to install the selected build. Normal and automatic checks use stable releases. Dev tags may look like `v1.2.3-dev.1`; `version.json` must match the tag without the leading `v`.

## 4. Start

- Windows: `start-server.bat`.
- Linux: `./start-server.sh`.

The menu asks whether to open the window or the console, whether to enable Dodo Re Mi and which voice to use.
Then in the launcher:

1. Check the computer's IP in **Settings**: it must be from your network, e.g. `192.168.1.108`.
2. Click **Start server**.

On first start the launcher installs the server dependencies, creates a certificate in `certs/`, and on Linux
asks for your password once so the server may use ports 80 and 443. On Windows allow Node.js network
access in the firewall window on first start.

## 5. Connect the game

Click **Copy serverUrl** and paste the line into Steam: **game → Properties → Launch Options**.

- **Windows:** system trust uses `-jbg.config serverUrl=IP`. In **Game only** mode, copy the complete
  `-cafile "C:\...\localbox-ca-bundle.pem" -jbg.config serverUrl=IP` line. The CA option precedes `-jbg.config`. Automatic mode uses the current LAN address. The system trust store is unchanged. This direct option order was verified with Pack 10 on Windows.
- **Linux:** paste the whole line; it is long, that is expected. Add your own options
  (e.g. `--renderer=OpenGL`) at the end **after a space**.
- **Trivia Murder Party 3:** click **Patch Trivia Murder Party 3** and choose the local server in the game.
- **Game on another computer:** use the server's IP and establish trust in that server's public CA
  on the gaming computer. A separate LocalBox installation has a different CA.

## 6. Connect players

Players scan the QR code on screen: the site opens with the room code filled in. Or they open
`http://COMPUTER_IP`. Phones must be on the same network; they need no certificate.

In **Settings** you can turn the QR off, pick its screen corner and enable auto-start when the room is full.

## Friends through Porthole

[Porthole](https://store.steampowered.com/app/4963920/) shares a port with a Steam friend without router setup.

1. Start LocalBox and the game as usual.
2. In Porthole create a lobby and share **TCP port 80**.
3. Your friend opens `http://127.0.0.1`. **Link for a friend** copies the address with the room code.

If port 80 is taken on your friend's computer, enter e.g. `9999` in the **Port** field next to Porthole in the
launcher and restart the server. Share that port; your friend opens `http://127.0.0.1:9999`. Port 80 keeps
working for Wi-Fi players. If you don't need Porthole, untick **Porthole support** in Settings.

## If something does not work

| What you see | What to do |
| --- | --- |
| Server log shows `[tls] … не доверяет сертификату` (the game does not trust the certificate) | Windows: **Renew certificate**. Linux: copy the launch line again, whole. The game log (`TJPP2-log.txt` etc. in the game folder) should show `Using specified CA Bundle`. |
| Linux: the game crashes with `vkDeviceWaitIdle: Invalid device` | Add ` --renderer=OpenGL` at the end of the launch options (with a space before it). |
| The game keeps "connecting" and the server log is empty | The IP in Settings is not this computer's IP, or the server is not running. Check the IP and the launch line. |
| A phone cannot open the site | The phone is on another network (guest Wi-Fi, mobile data) or the Windows firewall blocked Node.js. |
| The site has no controller and offers **Update client** | Click it: the shared client repository is updated through Git. |
| `EADDRINUSE :80` or `:443` | Another program holds the port (nginx, Apache, IIS, Skype). Find it: `sudo ss -ltnp \| grep -E ':(80\|443)\b'` on Linux, `netstat -ano \| findstr :80` on Windows. |
| `EADDRINUSE :38203` | A previous server is still running: `pkill -f server/server.js` (Linux) or end `node.exe` in Task Manager. |
| Linux: `EACCES` on port 80/443 | `sudo setcap cap_net_bind_service=+ep "$(readlink -f "$(command -v node)")"` |
| `HTTP 422 game_disabled` | Jackbox 12 games are disabled by `LOCALBOX_ENABLE_PACK12=0`; remove it. |

---

## Reference

### Launcher options

| Command (from the `launcher` folder) | What it does |
| --- | --- |
| `python3 localbox_launcher.py` | the launcher window (console server without a display) |
| `python3 localbox_launcher.py -ip=192.168.1.108` | console server on this IP |
| `python3 localbox_launcher.py -ip=192.168.1.108 -no-web` | game server only, no site for phones |
| `python3 localbox_launcher.py --offline` | console server, download nothing from the internet |
| `python3 localbox_launcher.py --check` | check node, the server and the client |

### Ports

The server listens on **80** (site and players), **443** (HTTPS for games), **38202** and **38203** (old Blobcast
games). A custom Porthole port is added to these when set.

### Certificates

LocalBox creates its own certificate (CA) in `certs/` offline and never replaces it by itself.
Phones and browsers don't need it: they use `http://`. Only games need it:

- **Windows** reads the CA from the Windows store — the setup checkbox or **Renew certificate**.
  To remove: `certmgr.msc` → Trusted Root Certification Authorities → LocalBox.
- **Linux:** your choice in setup. With the certificate trusted, the CA is added to the system store
  (the administrator password once); without it nothing in the system changes. Either way the game
  takes the certificate from the Steam launch line: Linux builds of the packs read it from `-cafile`,
  Windows builds under Proton from `SSL_CERT_FILE`. `certs/localbox-ca-bundle.pem` is refreshed on
  every server start. LocalBox never touches Steam's files.
- **Trivia Murder Party 3** has its own certificate file in the game folder; the patch installs it.

LocalBox does not change `hosts`, DNS or game files (except the TMP3 patch).

### Language and web client

Choose the language in **Settings → Server**; open phones update immediately.
The web client in `client/` provides Russian and English. Russian game resources
share `client/`, with mods in `client/mods` and `client/the_box`.
The `.localbox-ru.json` table maps mods to shared assets; identical files are stored only once.
For offline play disable downloads in Settings or start with `--offline`.

Update the client from a terminal: `python3 installer/client_download.py --update`.

### New games

The server registers a new game by its `appTag` automatically. Player limits can be set in `server/games.json`
(`maxPlayers`, `minPlayers`); the `appTag` appears in the server log on the `POST /api/v2/rooms` line.
Restart the server after editing.

### More

[Speech](tts.en.md) · [Dodo Re Mi](dodo-re-mi.en.md) · [Admin cheats](cheats.en.md) · [Installer](install.en.md)

---

LocalBox is not affiliated with Jackbox Games. Rights to the original games, the Jackbox name and brand
belong to Jackbox Games. Translations are by the community (jackbox.ru / What If?).

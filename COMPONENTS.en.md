[English](COMPONENTS.en.md) · [Русский](COMPONENTS.md)

# Components and Sources

Internet is only needed during installation — after that everything works offline.

## Web clients (the player phone site)

| Component | What it is | License | Source |
| --- | --- | --- | --- |
| `client/` — controller and English resources | LocalBox interface and jackbox.tv game modules | LocalBox source: Unlicense; game assets: Jackbox Games rights | [zAsQwE/localbox-controller](https://github.com/zAsQwE/localbox-controller) |
| `client/mods`, `client/the_box` | Community mods and The Box | Jackbox Games rights; translation by the community (jackbox.ru / What If?) | [zAsQwE/localbox-controller](https://github.com/zAsQwE/localbox-controller) |
| Images and reactions | Fetched from the official CDN and cached | Jackbox Games rights | `cdn.jackboxgames.com` |

## Server

| Component | What it is | License | Source |
| --- | --- | --- | --- |
| Node.js 18+ | The server runtime (installed via nvm) | MIT | [nodejs.org](https://nodejs.org/en/download) |
| express, ws, qrcode, yjs | HTTP, WebSocket, QR codes, game sync | MIT | npm |
| ffmpeg | Dodo Re Mi song rendering | LGPL/GPL | [ffmpeg.org](https://ffmpeg.org), Windows build — [GyanD/codexffmpeg](https://github.com/GyanD/codexffmpeg/releases/latest) |
| Python 3 | Launcher, installer, speech | PSF | [python.org](https://www.python.org) |

## Text-to-speech (TTS)

| Component | What it is | License | Source |
| --- | --- | --- | --- |
| Silero | Neural voices, the v4_ru model (~60 MB) | CC BY-NC-SA 4.0 (non-commercial) | `models.silero.ai`, [torch](https://download.pytorch.org/whl/cpu) — BSD-3 |
| Piper | Lightweight Russian and English speech | GPL-3.0, voice licenses in the model cards | pip `piper-tts`, [voice catalog](https://huggingface.co/rhasspy/piper-voices) |
| espeak-ng | Robotic voice | GPL-3.0 | [espeak-ng](https://github.com/espeak-ng/espeak-ng/releases) |

## Certificates and Windows dependencies

| Component | What it is | License | Source |
| --- | --- | --- | --- |
| mkcert | A local certificate when openssl is missing | BSD-3-Clause | [FiloSottile/mkcert](https://github.com/FiloSottile/mkcert/releases) |
| OpenSSL | Certificate issuance | Apache-2.0 | system |
| VC++ Redistributable | Required by Node.js and speech on Windows | Proprietary (Microsoft) | [aka.ms](https://aka.ms/vs/17/release/vc_redist.x64.exe) |

## Android

| Component | What it is | License | Source |
| --- | --- | --- | --- |
| go-yjs | Game sync (CRDT) | MIT | [antst/go-yjs](https://github.com/antst/go-yjs) |
| Speech voices | The phone's system offline TTS | as in the Android system | nothing is downloaded |

[Русский](COMPONENTS.md) · [English](COMPONENTS.en.md)

# Используемые компоненты и источники

## Веб-клиенты (сайт для телефонов игроков)

| Компонент | Что это | Лицензия | Источник |
| --- | --- | --- | --- |
| `client/` — английский | Снапшот сайта jackbox.tv | Права Jackbox Games | [DdejjCAT/jackbox.tv](https://github.com/DdejjCAT/jackbox.tv) |
| `client-ru/` — русский | Перевод jackbox.ru | Права Jackbox Games; перевод — сообщество (jackbox.ru / What If?) | [jackbox.ru](https://jackbox.ru), архив `client-ru.zip` — в [Release](https://github.com/zAsQwE/localbox/releases) |
| Картинки и реакции | Докачиваются с официального CDN и кэшируются | Права Jackbox Games | `cdn.jackboxgames.com`, `jackbox.ru` |

## Сервер

| Компонент | Что это | Лицензия | Источник |
| --- | --- | --- | --- |
| Node.js 18+ | Среда исполнения сервера (ставится через nvm) | MIT | [nodejs.org](https://nodejs.org/en/download) |
| express, ws, qrcode, yjs | HTTP, WebSocket, QR-коды, синхронизация игр | MIT | npm |
| ffmpeg | Рендер песни Додо Ре Ми | LGPL/GPL | [ffmpeg.org](https://ffmpeg.org), Windows-сборка — [GyanD/codexffmpeg](https://github.com/GyanD/codexffmpeg/releases/latest) |
| Python 3 | Лаунчер, установщик, озвучка | PSF | [python.org](https://www.python.org) |

## Озвучка (TTS)

| Компонент | Что это | Лицензия | Источник |
| --- | --- | --- | --- |
| Silero | Нейро-голоса, модель v4_ru (~60 МБ) | CC BY-NC-SA 4.0 (некоммерческая) | `models.silero.ai`, [torch](https://download.pytorch.org/whl/cpu) — BSD-3 |
| Piper | Лёгкие русские голоса (denis, dmitri, irina, ruslan) | MIT | pip `piper-tts`, голоса — Hugging Face |
| espeak-ng | Робо-голос | GPL-3.0 | [espeak-ng](https://github.com/espeak-ng/espeak-ng/releases) |

## Сертификаты и зависимости Windows

| Компонент | Что это | Лицензия | Источник |
| --- | --- | --- | --- |
| mkcert | Локальный сертификат, если нет openssl | BSD-3-Clause | [FiloSottile/mkcert](https://github.com/FiloSottile/mkcert/releases) |
| OpenSSL | Выпуск сертификатов | Apache-2.0 | системный |
| VC++ Redistributable | Нужен Node.js и озвучке на Windows | Проприетарная (Microsoft) | [aka.ms](https://aka.ms/vs/17/release/vc_redist.x64.exe) |

## Android

| Компонент | Что это | Лицензия | Источник |
| --- | --- | --- | --- |
| go-yjs | Синхронизация игр (CRDT) | MIT | [antst/go-yjs](https://github.com/antst/go-yjs) |
| Голоса озвучки | Системный офлайн TTS телефона | как в системе Android | ничего не скачивается |

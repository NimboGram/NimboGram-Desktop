# NimboGram for Windows and Linux

[Русский](#русский) | [English](#english) | [Скачать / Download](https://github.com/NimboGram/NimboGram-Desktop/releases/latest) | [Telegram: @nimbogram](https://t.me/nimbogram)

## Русский

NimboGram: неофициальный клиент Telegram на основе открытого кода. К компании Telegram он не относится. Это тестовая версия, возможны ошибки.

**Скачать: [GitHub Releases](https://github.com/NimboGram/NimboGram-Desktop/releases/latest) или канал со сборками и новостями [@nimbogram](https://t.me/nimbogram)**

### Функции

* **Нимб над аватаркой:** светится, когда человек в сети, по нему бежит свет, пока тебе печатают, и он вспыхивает на новом сообщении.
* **Небо над чатами:** рассвет, день, закат и ночь по времени суток. В тёмной теме небо всегда звёздное.
* **Свои цвета** нимба и неба, темы NimboGram. Обычный вид Telegram возвращается одной кнопкой.
* **Режим призрака:** не отправляет прочтение сообщений и историй, «в сети» и «печатает». По умолчанию выключен.
* **Удалённые сообщения и история правок** хранятся только на твоём устройстве.
* **Вложения и даты прочтения** тоже можно сохранять, а базу выгрузить в файл и загрузить обратно.
* **Фильтры сообщений** по словам и регулярным выражениям.
* **Подробности о сообщении и профиле:** ID, даты, размер файла, дата-центр.
* **Выбор нескольких чатов** сразу.
* **Меньше лишнего:** можно скрыть предложения Premium и подарков, похожие каналы, истории и часть строк в настройках.
* Тёмная иконка приложения.

Всё включается в разделе «Настройки → NimboGram».

### NimboGram Plus

Подписка Plus пока не работает, она появится скоро.

### Как установить

**Windows:** скачай последний архив для Windows из [Releases](https://github.com/NimboGram/NimboGram-Desktop/releases/latest) или из канала, распакуй его в отдельную папку и запусти `NimboGram.exe`.

**Linux:** скачай архив для Linux, распакуй и запусти `run-nimbogram.sh`. Wine уже внутри. Эту версию на Linux ещё почти не проверяли.

### Как работает автообновление

1. NimboGram сам проверяет канал при запуске и дальше раз в три часа.
2. Когда выходит новая версия, внизу списка чатов появляется кнопка «Обновить NimboGram».
3. Нажми её, дождись загрузки и нажми «Перезапустить и обновить».

Программа ставит обновление, только если на нём стоит подпись автора NimboGram. В самой первой сборке автообновления внутри программы не было: с неё нужно один раз скачать архив вручную и распаковать поверх старой папки.

Вход в аккаунт и настройки сохраняются. Подписываться на канал для обновлений не обязательно, но новости выходят там: [@nimbogram](https://t.me/nimbogram).

### Поддержать проект

Донат добровольный, все функции работают и без него. USDT в сети **TRC20** (Tron):

```
TJygA9YY5XzWfy514FAmqQRtMUbPWFxjbS
```

Отправляй только в сети TRC20: перевод через другую сеть может потеряться.

## English

NimboGram is an unofficial Telegram client based on open source code. It is not affiliated with Telegram. This is a test version, so expect bugs.

**Download: [GitHub Releases](https://github.com/NimboGram/NimboGram-Desktop/releases/latest) or the channel with builds and news [@nimbogram](https://t.me/nimbogram)**

### Features

* **Halo over photos:** glows when a person is online, a light runs along it while they type, and it flashes on a new message.
* **Sky over the chats:** dawn, day, sunset and night follow the time of day. In dark themes the sky is always starry.
* **Your own colours** for the halo and the sky, and NimboGram themes. One button brings back the usual Telegram look.
* **Ghost mode:** does not send read marks for messages and stories, “online” and “typing”. Off by default.
* **Deleted messages and edit history** are kept only on your device.
* **Attachments and read dates** can be kept too, and the database can be exported to a file and imported back.
* **Message filters** by words and regular expressions.
* **Message and profile details:** IDs, dates, file size, data center.
* **Selecting several chats** at once.
* **Fewer extras:** hide Premium and gift offers, similar channels, stories and some settings rows.
* Dark app icon.

Everything is in Settings → NimboGram.

### NimboGram Plus

The Plus subscription does not work yet, it is coming soon.

### How to install

**Windows:** download the latest Windows archive from [Releases](https://github.com/NimboGram/NimboGram-Desktop/releases/latest) or from the channel, unpack it into its own folder and run `NimboGram.exe`.

**Linux:** download the Linux archive, unpack it and run `run-nimbogram.sh`. Wine is included. This version has hardly been tested on Linux yet.

### How automatic updates work

1. NimboGram checks the channel at launch and then every three hours.
2. When a new version is out, an “Update NimboGram” button appears at the bottom of the chat list.
3. Click it, wait for the download and choose to restart and update.

An update is installed only if it is signed by the NimboGram author. The very first build had no in-app updates: from it, download the archive once by hand and unpack it over the old folder.

Your login and settings stay in place. You do not have to join the channel to get updates, but news is posted there: [@nimbogram](https://t.me/nimbogram).

### Support the project

Donations are voluntary, every feature works without them. USDT on the **TRC20** network (Tron):

```
TJygA9YY5XzWfy514FAmqQRtMUbPWFxjbS
```

Send over TRC20 only: a transfer through another network may be lost.

## License

Based on [the original source](https://github.com/telegramdesktop/tdesktop). GNU GPL v3 with OpenSSL exception, see [LICENSE](LICENSE).

## For developers

NimboGram code is in [Telegram/SourceFiles/nimbo](Telegram/SourceFiles/nimbo). On Linux the Windows build runs through Wine.

## Third-party

* Qt 6 ([LGPL](http://doc.qt.io/qt-6/lgpl.html)) slightly patched
* OpenSSL 3.2.1 ([Apache License 2.0](https://openssl-library.org/source/license/apache-license-2.0.txt))
* WebRTC ([New BSD License](https://github.com/desktop-app/tg_owt/blob/master/LICENSE))
* zlib ([zlib License](http://www.zlib.net/zlib_license.html))
* LZMA SDK 9.20 ([public domain](http://www.7-zip.org/sdk.html))
* liblzma ([public domain](http://tukaani.org/xz/))
* Google Breakpad ([License](https://chromium.googlesource.com/breakpad/breakpad/+/master/LICENSE))
* Google Crashpad ([Apache License 2.0](https://chromium.googlesource.com/crashpad/crashpad/+/master/LICENSE))
* GYP ([BSD License](https://github.com/bnoordhuis/gyp/blob/master/LICENSE))
* Ninja ([Apache License 2.0](https://github.com/ninja-build/ninja/blob/master/COPYING))
* OpenAL Soft ([LGPL](https://github.com/kcat/openal-soft/blob/master/COPYING))
* Opus codec ([BSD License](http://www.opus-codec.org/license/))
* FFmpeg ([LGPL](https://www.ffmpeg.org/legal.html))
* Guideline Support Library ([MIT License](https://github.com/Microsoft/GSL/blob/master/LICENSE))
* Range-v3 ([Boost License](https://github.com/ericniebler/range-v3/blob/master/LICENSE.txt))
* Open Sans font ([Apache License 2.0](http://www.apache.org/licenses/LICENSE-2.0.html))
* Vazirmatn font ([SIL Open Font License 1.1](https://github.com/rastikerdar/vazirmatn/blob/master/OFL.txt))
* Emoji alpha codes ([MIT License](https://github.com/joypixels/emoji-toolkit/blob/master/extras/alpha-codes/LICENSE.md))
* xxHash ([BSD License](https://github.com/Cyan4973/xxHash/blob/dev/LICENSE))
* QR Code generator ([MIT License](https://github.com/nayuki/QR-Code-generator#license))
* CMake ([New BSD License](https://github.com/Kitware/CMake/blob/master/Copyright.txt))
* Hunspell ([LGPL](https://github.com/hunspell/hunspell/blob/master/COPYING.LESSER))
* zxcvbn-c ([MIT License](https://github.com/tsyrogit/zxcvbn-c/blob/master/LICENSE.txt))
* twidget ([BSD 3-Clause License](https://github.com/TelegramMessenger/twidget/blob/main/LICENSE))
* litehtml ([BSD 3-Clause License](https://github.com/litehtml/litehtml/blob/master/LICENSE))
* Gumbo ([Apache License 2.0](https://github.com/google/gumbo-parser/blob/master/COPYING))
* Nova ([Mozilla Public License 2.0](https://github.com/trynova/nova/blob/main/LICENSE.md))
* FrequencyWords by Hermit Dave ([Creative Commons Attribution-ShareAlike 4.0](https://creativecommons.org/licenses/by-sa/4.0/))

## Build instructions

NimboGram has only been built on Windows. You need [your own api_id](https://core.telegram.org/api/obtaining_api_id).

* [Windows][win]
* [macOS][mac]
* [GNU/Linux using Docker][linux]

[//]: # (LINKS)
[license]: LICENSE
[win]: docs/building-win.md
[mac]: docs/building-mac.md
[linux]: docs/building-linux.md

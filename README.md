# GoodNewsScreenSaverAmiga

A screen saver for the **Amiga** (AmigaOS 3.2) that shows **current positive news**: headline, short teaser, source and
a QR code that leads to the full article. It is the little sister of the Windows screen saver
[GoodNewsScreenSaver](https://github.com/fixsomebits/CCGoodNewsScreenSaver).

![Theme "Sunrise" on a graphics card](docs/screenshots/rtg_sunrise.png)

*All screenshots show sample texts. In the screen saver, the news come from the feeds you selected.*

| | |
|---|---|
| ![Theme "Night"](docs/screenshots/rtg_night.png) | ![Theme "Paper"](docs/screenshots/rtg_paper.png) |
| *Graphics card (RTG), theme "Night"* | *Theme "Paper"* |
| ![AGA, 640 x 256](docs/screenshots/aga_ocean.png) | |
| *AGA chips, 640 x 256, 256 colours, theme "Ocean"* | |

> Developed for an Amiga 1200 with PiStorm. Tested with AmigaOS 3.2 in an emulated Amiga 1200, with AGA and with a
> graphics card. Reports from real hardware are welcome.

## Features

- Current positive news from RSS/Atom feeds over http and **https** (TLS via AmiSSL, certificates are checked)
- **QR code** with the link to the article: scan it with your phone and read on
- Runs in the background as a **commodity**: starts after some minutes without input, by hot key or by a second double
  click on its icon; can be controlled with Exchange
- Uses the resolution of your Workbench: true colour on a graphics card (Picasso96/CyberGraphX, e.g. **PiStorm**), up to
  256 colours with a palette calculated for every picture on the AGA chips
- Smooth fonts rendered from the outline fonts of AmigaOS
- Colour themes: Sunrise, Ocean, Forest, Lavender, Night, Paper and Random
- Texts in 7 languages: English, German, French, Spanish, Italian, Dutch, Portuguese (follows the Locale preferences)
- Own feeds; general news and technology portals are already in the list, but switched off
- Loads the news in the background and keeps them for offline use
- The news card moves from item to item (no burn-in); optionally a black screen after some time

## Requirements

- AmigaOS 3.2, 68020 or better, about 8 MB of fast RAM (Full HD: 20 MB)
- A TCP/IP stack with `bsdsocket.library`, e.g. Roadshow
- [AmiSSL 6](https://github.com/jens-maus/amissl/releases) for https addresses (Aminet: `util/libs/AmiSSL-v6-OS3.lha`)
- Clock and time zone set correctly (Prefs: *Time* and *Locale*). If the clock is not set, the program works
  nevertheless, but the age of the news and the validity period of the certificates are not checked.

## Installation

1. Unpack the `.lha` archive.
2. Double click the icon **Install**. It copies the program to `SYS:WBStartup` and the feed list to `ENVARC:GoodNews`.
3. Switch off other screen savers (e.g. "Blanker").

To remove it, delete `SYS:WBStartup/GoodNews` with its icon and the drawer `ENVARC:GoodNews`.

## Use

| | |
|---|---|
| Start by hand | `Ctrl + Alt + G`, a second double click on the icon, or "Show Interface" in Exchange |
| End the picture | Any key, mouse button or mouse movement |
| End the program | "Remove" in Exchange |

## Settings

The settings are the tooltypes of the icon `SYS:WBStartup/GoodNews` (click it once, menu *Icons / Information*). Brackets
around an entry switch it off. Restart the program after changes. In a Shell the same settings can be used as arguments,
e.g. `GoodNews NOW=YES THEME=night`.

| Tooltype | Default | Description |
|---|---|---|
| `TIMEOUT` | 5 | Minutes without input until the saver starts, 0 = never |
| `SECONDS` | 20 | Display time per news item |
| `THEME` | random | `sunrise`, `ocean`, `forest`, `lavender`, `night`, `paper` |
| `SIZE` | 5 | Text size 1 to 10 |
| `LANGUAGE` | auto | `en`, `de`, `fr`, `es`, `it`, `nl`, `pt` |
| `NEWSLANG` | | Languages of the news, e.g. `de,en`; otherwise the language of the program |
| `MAXAGE` | 7 | Maximum age of the news in days, 0 = no limit |
| `REFRESH` | 120 | Minutes until the feeds are loaded again |
| `BLACKAFTER` | 0 | Black screen after this many minutes, 0 = never |
| `QRCODE`, `TEASER`, `STATUSBAR`, `CIRCLES`, `FADE` | YES | Switch parts of the picture on or off |
| `CX_POPKEY` | ctrl alt g | Hot key |
| `SCREENMODE` | | Screen mode ID, e.g. `0x00029004`; otherwise the mode of the Workbench |
| `FONT` | CGTriumvirate | Outline font from `FONTS:` |
| `FEEDS` | | Another feed list |
| `PROXY` | | HTTP proxy, `host:port` |
| `VERIFY` | YES | Check the certificates |
| `LOG` | | Log file for troubleshooting, e.g. `RAM:GoodNews.log` |

## News sources

Edit `ENVARC:GoodNews/feeds.txt` with a text editor. One feed per line: `Name | Address | Language`. Lines starting with
`;` are switched off.

The news are loaded directly from the publishers. Only headline, teaser and link are shown; all rights remain with the
publishers, and this project is not affiliated with any of them. Showing the news on screens that other people can see
(e.g. in a waiting room) is a legal grey area - please check this yourself.

## Source code

The program is written in C and commented in detail; start with [`src/main.c`](src/main.c), it contains an overview.

| File | Content |
|---|---|
| `src/main.c` | Commodity, settings, main loop |
| `src/view.c` | Composes the picture, palette, output |
| `src/font.c` | Smooth characters from outline fonts |
| `src/news.c` | News store, cache, download process |
| `src/net.c` | http and https |
| `src/parse.c` | RSS and Atom parser, character sets |
| `src/util.c`, `src/lang.h` | Helpers, languages |
| `pkg/` | Files for the archive: manuals, installer, feed list |
| `tools/` | Icons and LhA packer (Python) |

### Building

The program is cross compiled, e.g. on Linux:

1. Install [vbcc](http://www.compilers.de/vbcc.html) with the target `m68k-amigaos`, the NDK 3.2 (Aminet: `dev/misc/NDK3.2.lha`)
   and the AmiSSL 6 SDK (Aminet: `util/libs/AmiSSL-v6-SDK.lha`).
2. `VBCC=/path/vbcc NDK=/path/ndk AMISSL_SDK=/path/AmiSSL/Developer ./build.sh` creates `bin/GoodNews`.
3. `python3 package.py 1.3.5` creates the archive in `build/` (needs the Python package Pillow).

## License

[GNU GPL v3](LICENSE) or later with an additional attribution term, see [NOTICE](NOTICE).
Copyright (c) 2026 Markus Debus - [www.fixsomebits.net](https://www.fixsomebits.net) - info@fixsomebits.net

QR codes: [QR Code generator library](https://www.nayuki.io/page/qr-code-generator-library), Copyright (c) Project Nayuki
(MIT license).

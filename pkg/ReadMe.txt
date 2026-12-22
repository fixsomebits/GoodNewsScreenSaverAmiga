GoodNews 1.3.5 - screen saver with positive news for the Amiga
==============================================================
(c) 2026 Markus Debus          www.fixsomebits.net / info@fixsomebits.net
https://github.com/fixsomebits/GoodNewsScreenSaverAmiga

After some minutes without input it shows current positive news from RSS feeds:
headline, teaser and a QR code that leads to the article. It is the little
sister of the Windows screen saver GoodNewsScreenSaver.

REQUIREMENTS
  - AmigaOS 3.2, 68020 or better, about 8 MB of fast RAM (Full HD: 20 MB)
  - AGA, ECS or a graphics card (Picasso96/CyberGraphX), e.g. PiStorm
  - TCP/IP stack (e.g. Roadshow) with bsdsocket.library
  - AmiSSL 6 for https addresses (Aminet: util/libs/AmiSSL-v6-OS3.lha)
  - Clock and time zone set correctly (Prefs: Time and Locale).
    If the clock is not set, the program works nevertheless, but the age of
    the news and the validity period of certificates are not checked.

INSTALLATION
  Double click the icon "Install". It copies
    SYS:WBStartup/GoodNews          the program with its settings
    ENVARC:GoodNews/feeds.txt       the list of news sources
  To remove it, delete both and the file ENVARC:GoodNews/cache.

USE
  Start by hand     Ctrl + Alt + G, or double click the icon a second time,
                    or "Show Interface" in Exchange
  End the picture   any key, mouse button or mouse movement
  End the program   "Remove" in Exchange
  Please switch off other screen savers (e.g. "Blanker").

SETTINGS
  Click the icon SYS:WBStartup/GoodNews once, menu Icons/Information. Brackets
  around an entry switch it off. Then restart the program.

  TIMEOUT=5            minutes without input until the start, 0 = never
  SECONDS=20           display time per news item
  THEME=random         sunrise, ocean, forest, lavender, night, paper
  SIZE=5               text size 1 to 10
  LANGUAGE=auto        de, en, fr, es, it, nl, pt; auto = like the system
  NEWSLANG=de,en       languages of the news, otherwise like LANGUAGE
  MAXAGE=7             maximum age of the news in days, 0 = no limit
  REFRESH=120          minutes until the feeds are loaded again
  BLACKAFTER=0         black screen after this many minutes, 0 = never
  QRCODE, TEASER, STATUSBAR, CIRCLES, FADE = YES or NO
  CX_POPKEY=ctrl alt g key to start immediately
  SCREENMODE=0x...     screen mode, otherwise the one of the Workbench
  FONT=CGTriumvirate   outline font from FONTS:
  FEEDS=file           another list of news sources
  PROXY=host:port      http proxy
  VERIFY=YES           check certificates
  LOG=RAM:GoodNews.log log file for troubleshooting

  The same works in a Shell: GoodNews NOW=YES THEME=night LANGUAGE=en

NEWS SOURCES
  Edit ENVARC:GoodNews/feeds.txt with a text editor. General news and
  technology portals are already in the list, but switched off.

NOTE
  The news are loaded directly from the publishers; only headline, teaser and
  link are shown. All rights remain with the publishers. Showing them on public
  screens (e.g. waiting rooms) is a legal grey area.

LICENSE
  GNU GPL version 3 or later with an attribution requirement, see LICENSE and
  NOTICE. The commented source code is in the drawer "src".
  QR codes: QR Code generator library, (c) Project Nayuki (MIT license)

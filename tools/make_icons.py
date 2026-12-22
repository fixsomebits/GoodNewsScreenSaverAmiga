#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Draws the icons of GoodNews and writes them as Amiga .info files
# (classic 4 colour image plus colour icon for AmigaOS 3.5 and newer).
import struct, sys, os
from PIL import Image, ImageDraw

DRAWER, TOOL, PROJECT = 2, 3, 4
NOPOS = 0x80000000
WB = [(170, 170, 170), (0, 0, 0), (255, 255, 255), (102, 136, 187)]

def info(path, kind, img, tooltypes=None, default_tool=None, stack=0, window=(60, 40, 480, 200)):
    w, h = img.size
    p = lambda s: struct.pack('>I', len(s) + 1) + s + b'\0'
    planes = []
    px = img.convert('RGBA').load()
    row = ((w + 15) // 16) * 2
    bits = [bytearray(row * h), bytearray(row * h)]
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            i = 0 if a < 128 else min(range(4), key=lambda k: sum((u - v) ** 2 for u, v in zip(WB[k], (r, g, b))))
            for k in (0, 1):
                if i >> k & 1: bits[k][y * row + x // 8] |= 0x80 >> (x & 7)
    out = struct.pack('>HH I hhHH HHH III I I H I', 0xE310, 1, 0, 0, 0, w, h + 1, 4, 3, 1, 1, 0, 0, 0, 0, 0, 1)
    out += struct.pack('>BB II II I I I', kind, 0, 1 if default_tool else 0, 1 if tooltypes else 0, NOPOS, NOPOS,
                       1 if kind == DRAWER else 0, 0, stack)
    assert len(out) == 78, len(out)
    if kind == DRAWER:   # struct DrawerData: NewWindow (48 bytes), CurrentX, CurrentY
        out += struct.pack('>hhhh BB II III II hhHH H', *window, 255, 255, 0, 0x0240027F, 0, 0, 0, 0, 0, 94, 65, 0xFFFF, 0xFFFF, 1) + struct.pack('>ii', 0, 0)
    out += struct.pack('>hhHHH I BB I', 0, 0, w, h, 2, 1, 3, 0, 0) + bytes(bits[0]) + bytes(bits[1])
    if default_tool: out += p(default_tool.encode('latin-1'))
    if tooltypes:
        out += struct.pack('>I', (len(tooltypes) + 1) * 4) + b''.join(p(t.encode('latin-1')) for t in tooltypes)
    if kind == DRAWER: out += struct.pack('>IH', 0, 0)    # flags and view modes: like the parent
    # colour icon: IFF FORM ICON
    q = img.convert('RGB').quantize(31, method=Image.MEDIANCUT, dither=Image.NONE)
    pal = q.getpalette()[:31 * 3]; pal += [0] * (93 - len(pal))
    qp = q.load()
    data = bytes(0 if px[x, y][3] < 128 else qp[x, y] + 1 for y in range(h) for x in range(w))
    palette = bytes([170, 170, 170] + pal)
    face = struct.pack('>BBBBH', w - 1, h - 1, 0, 0x11, len(palette) - 1)
    imag = struct.pack('>BBBBBBHH', 0, 31, 3, 0, 0, 5, len(data) - 1, len(palette) - 1) + data + palette
    chunk = lambda n, d: n + struct.pack('>I', len(d)) + d + (b'\0' if len(d) & 1 else b'')
    body = b'ICON' + chunk(b'FACE', face) + chunk(b'IMAG', imag)
    open(path, 'wb').write(out + b'FORM' + struct.pack('>I', len(body)) + body)

S = 8
def canvas(w, h):
    im = Image.new('RGBA', (w * S, h * S), (0, 0, 0, 0)); return im, ImageDraw.Draw(im)
def done(im):
    im = im.resize((im.width // S, im.height // S), Image.LANCZOS)
    a = im.getchannel('A').point(lambda v: 255 if v > 110 else 0); im.putalpha(a); return im
def sc(*v): return [x * S for x in v]

def sun(d, cx, cy, r, c):
    import math
    for i in range(12):
        a = i * math.pi / 6
        d.line(sc(cx + math.cos(a) * r * 1.3, cy + math.sin(a) * r * 1.3, cx + math.cos(a) * r * 1.75, cy + math.sin(a) * r * 1.75), fill=c, width=int(1.6 * S))
    d.ellipse(sc(cx - r, cy - r, cx + r, cy + r), fill=c)

def app():
    im, d = canvas(48, 44)
    d.rounded_rectangle(sc(1, 2, 47, 36), radius=4 * S, fill=(40, 44, 60, 255))
    for y in range(4 * S, 34 * S):
        t = (y / S - 4) / 30
        d.line([4 * S, y, 44 * S, y], fill=(int(28 + 172 * t), int(26 + 72 * t), int(74 + 16 * t), 255))
    sun(d, 14, 14, 4.6, (255, 200, 87, 255))
    d.rounded_rectangle(sc(12, 17, 42, 32), radius=2 * S, fill=(250, 250, 252, 255))
    d.rectangle(sc(15, 20, 36, 22.4), fill=(30, 30, 40, 255))
    for y in (25, 28): d.rectangle(sc(15, y, 39 if y == 25 else 32, y + 1.2), fill=(130, 135, 150, 255))
    d.rectangle(sc(20, 36, 28, 40), fill=(90, 95, 110, 255)); d.rounded_rectangle(sc(13, 39, 35, 43), radius=2 * S, fill=(60, 64, 80, 255))
    return done(im)

def doc():
    im, d = canvas(34, 40)
    d.polygon(sc(3, 2, 24, 2, 31, 9, 31, 38, 3, 38), fill=(250, 250, 252, 255), outline=(60, 64, 80, 255), width=S)
    d.polygon(sc(24, 2, 31, 9, 24, 9), fill=(200, 205, 215, 255), outline=(60, 64, 80, 255), width=S)
    d.rectangle(sc(7, 13, 22, 15.4), fill=(200, 98, 90, 255))
    for i, y in enumerate((19, 23, 27, 31)): d.rectangle(sc(7, y, 27 if i < 3 else 18, y + 1.4), fill=(120, 126, 140, 255))
    return done(im)

def install():
    im, d = canvas(40, 40)
    d.rounded_rectangle(sc(3, 22, 37, 37), radius=3 * S, fill=(60, 64, 80, 255))
    d.rectangle(sc(9, 28, 31, 30.5), fill=(150, 156, 170, 255))
    d.polygon(sc(16, 3, 24, 3, 24, 14, 31, 14, 20, 26, 9, 14, 16, 14), fill=(255, 200, 87, 255), outline=(90, 60, 20, 255), width=S)
    return done(im)

def drawer():
    im, d = canvas(52, 40)
    d.rounded_rectangle(sc(2, 10, 50, 38), radius=3 * S, fill=(70, 100, 150, 255), outline=(30, 40, 60, 255), width=S)
    a = app().resize((30, 28), Image.LANCZOS).resize((30 * S, 28 * S), Image.NEAREST)
    im.alpha_composite(a, (11 * S, 1 * S))
    d.rounded_rectangle(sc(2, 21, 50, 38), radius=3 * S, fill=(102, 136, 187, 255), outline=(30, 40, 60, 255), width=S)
    d.rounded_rectangle(sc(20, 27, 32, 31), radius=S, fill=(230, 235, 245, 255), outline=(30, 40, 60, 255), width=S // 2)
    return done(im)

TOOLTYPES = """DONOTWAIT
CX_PRIORITY=0
CX_POPKEY=ctrl alt g
TIMEOUT=5
SECONDS=20
THEME=random
SIZE=5
LANGUAGE=auto
MAXAGE=7
REFRESH=120
BLACKAFTER=0
QRCODE=YES
TEASER=YES
STATUSBAR=YES
CIRCLES=YES
FADE=YES
(NEWSLANG=de,en)
(FEEDS=ENVARC:GoodNews/feeds.txt)
(FONT=CGTriumvirate)
(SCREENMODE=0x00008000)
(PROXY=192.168.0.1:8080)
(VERIFY=YES)
(LOG=RAM:GoodNews.log)""".split('\n')

if __name__ == '__main__':
    o = sys.argv[1]; os.makedirs(o, exist_ok=True)
    info(o + '/GoodNews.info', TOOL, app(), TOOLTYPES, stack=16384)
    info(o + '/doc.info', PROJECT, doc(), default_tool='SYS:Utilities/MultiView')
    info(o + '/install.info', PROJECT, install(), ['WINDOW=CON:40/40/560/180/GoodNews/AUTO/CLOSE/WAIT'], 'C:IconX', 8192)
    info(o + '/drawer.info', DRAWER, drawer())
    for n, f in (('app', app), ('doc', doc), ('install', install), ('drawer', drawer)): f().save(o + '/' + n + '.png')

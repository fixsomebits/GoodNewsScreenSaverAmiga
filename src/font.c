/* GoodNews ScreenSaver for AmigaOS - smooth fonts
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * WHY NOT SIMPLY Text()?
 *
 * The Amiga draws characters with hard edges: a pixel is set or not. For smooth edges we need to know how much of each
 * pixel is covered by the character. The trick: every character is rendered four times larger in both directions.
 * Then 4 x 4 small pixels belong to one pixel of the screen, and the number of set ones (0..16) is its coverage.
 * view.c uses this value as opacity.
 *
 * The large characters come from the engine of an outline font (AmigaOS 3.2: CGTriumvirate, engine bullet.library).
 * An engine is controlled with tags: SetInfoA() sets font, size and character, ObtainInfoA() delivers the bitmap. If
 * there is no outline font, a normal bitmap font is enlarged instead - it looks coarse, but it always works.
 *
 * Every character is rendered only once per size and then kept in struct Font.
 */
#include <stdlib.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <diskfont/diskfont.h>
#include <diskfont/diskfonttag.h>
#include <diskfont/glyph.h>
#include <diskfont/oterrors.h>
#include <proto/graphics.h>
#include <proto/diskfont.h>
#include <proto/bullet.h>
#include "common.h"
#include "font.h"

#define OS 4                   /* oversampling */
extern const UWORD cp1252[32]; /* parse.c: Unicode values of the characters 0x80..0x9F */

struct Library *BulletBase, *DiskfontBase;
static struct GlyphEngine *engine;
static struct TagItem *otag;
static struct TextFont *bitmapFont;
static
    /* sets a single attribute of the font engine */
    static BOOL
    set1(ULONG tag, ULONG data)
{
    struct TagItem t[2];
    t[0].ti_Tag = tag;
    t[0].ti_Data = data;
    t[1].ti_Tag = TAG_DONE;
    t[1].ti_Data = 0;
    return (BOOL)(SetInfoA(engine, t) == OTERR_Success);
}

/* Opens an outline font, e.g. "CGTriumvirate".
 * The file FONTS:<name>.otag is a list of tags that has been written to disk. Tags marked with OT_Indirect contain an
 * offset instead of an address, so the address of our copy in memory has to be added. One of the tags names the engine
 * the font needs. Finally the engine wants to know the path of the .font file and the corrected tag list. */
static BOOL open_outline(const char *name)
{
    char path[128], lib[64];
    BPTR fh;
    LONG size;
    struct TagItem *t;
    const char *eng = NULL;

    scopy(path, "FONTS:", sizeof path);
    sadd(path, name, sizeof path);
    sadd(path, ".otag", sizeof path);
    if (!(fh = Open(path, MODE_OLDFILE))) return FALSE;
    Seek(fh, 0, OFFSET_END);
    size = Seek(fh, 0, OFFSET_BEGINNING);
    if (size > 16 && (otag = AllocVec(size, MEMF_ANY)) && Read(fh, otag, size) == size &&
        otag->ti_Tag == OT_FileIdent && otag->ti_Data == size) {
        for (t = otag; t->ti_Tag != TAG_DONE; t++) {
            if (t->ti_Tag & OT_Indirect) t->ti_Data += (ULONG)otag;
            if (t->ti_Tag == OT_Engine) eng = (const char *)t->ti_Data;
        }
    }
    Close(fh);
    if (!eng) return FALSE;
    fmt(lib, "%s.library", eng);
    if (!(BulletBase = OpenLibrary(lib, 0)) || !(engine = OpenEngine())) return FALSE;
    path[strlen(path) - 4] = 0;
    sadd(path, "font", sizeof path);
    if (!set1(OT_OTagPath, (ULONG)path) || !set1(OT_OTagList, (ULONG)otag)) return FALSE;
    return TRUE;
}

static void close_outline(void)
{
    if (engine) CloseEngine(engine);
    if (BulletBase) CloseLibrary(BulletBase);
    if (otag) FreeVec(otag);
    engine = NULL;
    BulletBase = NULL;
    otag = NULL;
}

/* font of the user -> CGTriumvirate -> bitmap font helvetica -> topaz from the ROM */
BOOL fonts_open(void)
{
    struct TextAttr ta;
    if (cfg.font[0] && open_outline(cfg.font)) return TRUE;
    close_outline();
    if (open_outline("CGTriumvirate")) return TRUE;
    close_outline();
    logmsg("no outline font, using a bitmap font");
    ta.ta_Name = "helvetica.font";
    ta.ta_YSize = 24;
    ta.ta_Style = 0;
    ta.ta_Flags = 0;
    if ((DiskfontBase = OpenLibrary("diskfont.library", 36))) bitmapFont = OpenDiskFont(&ta);
    if (!bitmapFont) {
        ta.ta_Name = "topaz.font";
        ta.ta_YSize = 8;
        bitmapFont = OpenFont(&ta);
    }
    return (BOOL)(bitmapFont != NULL);
}

void fonts_close(void)
{
    close_outline();
    if (bitmapFont) CloseFont(bitmapFont);
    if (DiskfontBase) CloseLibrary(DiskfontBase);
    bitmapFont = NULL;
    DiskfontBase = NULL;
}

/* Prepares a font of "px" pixels height; the characters themselves are rendered on demand. "ay" is the number of square
 * pixels per screen line (see view.c). Ascent and line height in percent are measured values for CGTriumvirate. */
struct Font *font_new(LONG px, LONG ay, BOOL bold)
{
    struct Font *f = AllocVec(sizeof *f, MEMF_ANY | MEMF_CLEAR);
    if (!f) return NULL;
    f->px = px;
    f->ay = ay;
    f->bold = bold;
    f->ascent = px * 76 / 100;
    f->line = px * 122 / 100;
    return f;
}

void font_free(struct Font *f)
{
    int i;
    if (!f) return;
    for (i = 0; i < 256; i++)
        if (f->g[i]) FreeVec(f->g[i]);
    FreeVec(f);
}

/* Division that always rounds down. In C, -1 / 4 is 0, but we need -1 (parts of characters lie left of the pen). */
static LONG floordiv(LONG a, LONG b)
{
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

static struct Glyph *new_glyph(LONG w, LONG h)
{
    struct Glyph *g = AllocVec(sizeof *g + w * h, MEMF_ANY | MEMF_CLEAR);
    if (g) {
        g->w = w;
        g->h = h;
    }
    return g;
}

/* Renders a character of the outline font and reduces it to the coverage per screen pixel.
 *
 * The engine calculates in points and dots per inch. At 72 dpi a point is exactly a pixel, so 72 * OS dpi gives the
 * character enlarged OS times. A lower vertical resolution compensates for screens with high pixels.
 *
 * In the GlyphMap, "Black..." describes the part of the bitmap that is not empty, (X0, Y0) is the position of the pen on
 * the base line. */
static struct Glyph *outline_glyph(struct Font *f, UBYTE c)
{
    struct TagItem t[7];
    struct GlyphMap *gm = NULL;
    struct Glyph *g;
    ULONG uni = c >= 0x80 && c < 0xA0 ? cp1252[c - 0x80] : c;
    LONG l, top, x0, y0, w, h, x, y;

    t[0].ti_Tag = OT_DeviceDPI;
    t[0].ti_Data = ((72 * OS) << 16) | (72 * OS / f->ay);
    t[1].ti_Tag = OT_PointHeight;
    t[1].ti_Data = f->px << 16;
    t[2].ti_Tag = OT_EmboldenX;
    t[2].ti_Data = f->bold ? 0x0600 : 0;
    t[3].ti_Tag = OT_EmboldenY;
    t[3].ti_Data = f->bold ? 0x0300 : 0;
    t[4].ti_Tag = OT_GlyphCode;
    t[4].ti_Data = uni;
    t[5].ti_Tag = TAG_DONE;
    if (SetInfoA(engine, t) != OTERR_Success) { /* engine without emboldening */
        t[2].ti_Tag = t[3].ti_Tag = TAG_IGNORE;
        if (SetInfoA(engine, t) != OTERR_Success) return NULL;
    }
    t[0].ti_Tag = OT_GlyphMap;
    t[0].ti_Data = (ULONG)&gm;
    t[1].ti_Tag = TAG_DONE;
    if (ObtainInfoA(engine, t) != OTERR_Success || !gm) return NULL;

    l = gm->glm_BlackLeft - gm->glm_X0; /* in oversampled pixels, relative to the pen */
    top = gm->glm_BlackTop - gm->glm_Y0;
    /* first screen pixel, number of screen pixels touched by the character */
    x0 = floordiv(l, OS);
    y0 = floordiv(top, OS);
    w = gm->glm_BlackWidth ? floordiv(l + gm->glm_BlackWidth - 1, OS) - x0 + 1 : 0;
    h = gm->glm_BlackHeight ? floordiv(top + gm->glm_BlackHeight - 1, OS) - y0 + 1 : 0;
    if (c == ' ' || c == 0xA0) w = h = 0;
    if ((g = new_glyph(w, h))) {
        g->x = x0;
        g->y = y0;
        g->adv = ((gm->glm_Width >> 4) * f->px) >> 6; /* 16.16 em -> 26.6 pixels */
        if (f->bold) g->adv += f->px * 64 / 60;       /* bold characters need a little more room */
        for (y = 0; w && y < gm->glm_BlackHeight; y++) {
            /* each set small pixel increases the coverage of "its" screen pixel by one */
            UBYTE *row = gm->glm_BitMap + (LONG)gm->glm_BMModulo * (gm->glm_BlackTop + y);
            UBYTE *out = g->cov + ((top + y) - y0 * OS) / OS * w;
            LONG bit = gm->glm_BlackLeft, px = l - x0 * OS;
            for (x = 0; x < gm->glm_BlackWidth; x++, bit++, px++)
                if (row[bit >> 3] & (0x80 >> (bit & 7))) out[px / OS]++;
        }
    }
    t[0].ti_Tag = OT_GlyphMap;
    t[0].ti_Data = (ULONG)gm;
    ReleaseInfoA(engine, t);
    return g;
}

/* Substitute without outline fonts: draws the character with Text() into a small bitmap, reads it back bit by bit and
 * enlarges it by whole numbers. Typographic characters, which these fonts do not have, are replaced. */
static struct Glyph *bitmap_glyph(struct Font *f, UBYTE c)
{
    struct RastPort rp;
    struct BitMap *bm;
    struct Glyph *g = NULL;
    LONG ys = bitmapFont->tf_YSize, w, x, y, s, sy;
    char ch = c;
    if (c >= 0x80 && c < 0xA0)
        ch = c == 0x85                             ? '.'
             : c == 0x96 || c == 0x97              ? '-'
             : c == 0x91 || c == 0x92 || c == 0x82 ? '\''
             : c == 0x95                           ? 0xB7
                                                   : '"';
    s = (f->px + ys / 2) / ys;
    if (s < 1) s = 1;
    sy = s / f->ay;
    if (sy < 1) sy = 1;
    InitRastPort(&rp);
    SetFont(&rp, bitmapFont);
    if (f->bold) SetSoftStyle(&rp, FSF_BOLD, FSF_BOLD);
    w = TextLength(&rp, &ch, 1);
    if (!(bm = AllocBitMap(w + 32, ys, 1, BMF_CLEAR, NULL))) return NULL;
    rp.BitMap = bm;
    SetAPen(&rp, 1);
    Move(&rp, 4, rp.TxBaseline);
    Text(&rp, &ch, 1);
    WaitBlit();
    if ((g = new_glyph((w + 8) * s, ys * sy))) {
        g->x = -4 * s;
        g->y = -(LONG)bitmapFont->tf_Baseline * sy;
        g->adv = w * s * 64;
        for (y = 0; y < g->h; y++) {
            UBYTE *row = bm->Planes[0] + (y / sy) * bm->BytesPerRow, *o = g->cov + y * g->w;
            for (x = 0; x < g->w; x++)
                if (row[(x / s) >> 3] & (0x80 >> ((x / s) & 7))) o[x] = 16;
        }
    }
    FreeBitMap(bm);
    return g;
}

/* Returns a character from the cache or renders it. If the font does not contain it, a similar one is used
 * (sub[] = plain characters for 0x80..0x9F); in the worst case a gap remains - the function never returns garbage. */
struct Glyph *font_glyph(struct Font *f, UBYTE c)
{
    static const char sub[33] = "E ,f\"...^%S<O Z  ''\"\".--~Ts>o zY";
    struct Glyph *g;
    if (f->g[c]) return f->g[c];
    g = engine ? outline_glyph(f, c) : bitmap_glyph(f, c);
    if (!g && c >= 0x80) g = engine ? outline_glyph(f, c < 0xA0 ? sub[c - 0x80] : '?') : NULL;
    if (!g && (g = new_glyph(0, 0))) g->adv = f->px * 20;
    return f->g[c] = g;
}

/* width of n characters in pixels */
LONG font_width(struct Font *f, const char *s, LONG n)
{
    LONG w = 0;
    struct Glyph *g;
    while (n-- > 0)
        if ((g = font_glyph(f, *s++))) w += g->adv;
    return (w + 32) >> 6;
}

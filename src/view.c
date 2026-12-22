/* GoodNews ScreenSaver for AmigaOS - picture
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * HOW THE PICTURE IS MADE
 *
 *   view_news()  composes the whole picture in "frame", an ordinary memory buffer with one ULONG (0x00RRGGBB) per
 *                pixel: background, translucent circles, card, texts, QR code, status bar.
 *   present()    brings the finished frame to the screen with a fade.
 *   put()        copies a rectangle of the frame to the screen. There are two ways:
 *
 *      - Graphics card (RTG, e.g. PiStorm via HDMI) with more than 8 bits per pixel: the pixels are handed over
 *        unchanged with WritePixelArray() of cybergraphics.library (Picasso96 provides this library as well).
 *      - Amiga chips (AGA/ECS) or an 8 bit RTG mode: the screen shows at most 256 colours at once. make_palette()
 *        chooses the best ones for exactly this picture, and put() replaces every pixel by the closest pen. Small
 *        regular offsets ("ordered dithering") hide the steps between the colours.
 *
 * COORDINATES
 *
 *   A non-interlaced hires screen (640 x 256) has pixels that are twice as high as wide. All layout is therefore done
 *   in SQUARE pixels: x runs from 0 to W, y from 0 to VH ("virtual height"). "aspect" is the number of square pixels
 *   per real screen line, i.e. 2 in this example and 1 on a graphics card. Screen line = y / aspect.
 *
 * OPACITY
 *
 *   All drawing functions take the opacity k: 0 = invisible ... 256 = solid. (256 instead of 255, because then the
 *   division is a simple shift by 8 bits.)
 */
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/displayinfo.h>
#include <graphics/gfx.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include "common.h"
#include "font.h"
#include "qrcodegen.h"

struct Theme {
    const char *name;
    ULONG top, bottom, head, text, accent, glow1, glow2;
    WORD card;
    BOOL light;
};
/* clang-format off */
static const struct Theme themes[] = {                  /* the themes of the Windows version, card = opacity 0..256 */
    { "sunrise",  0x1C1A4A, 0xC8625A, 0xFFFFFF, 0xFFEBDF, 0xFFC857, 0xFFB36B, 0xFF7EB3, 102, FALSE },
    { "ocean",    0x03213A, 0x0B6E8C, 0xFFFFFF, 0xD8F3FF, 0x6FE3D6, 0x4FC3F7, 0x80FFDB,  97, FALSE },
    { "forest",   0x0A2618, 0x2D6A3E, 0xFFFFFF, 0xE4F5DF, 0xC6F07A, 0x9BE15D, 0xF5E663,  97, FALSE },
    { "lavender", 0x261838, 0x6A4A98, 0xFFFFFF, 0xF0E5FF, 0xFFB7E3, 0xC3A6FF, 0xFF9ECF,  97, FALSE },
    { "night",    0x04060D, 0x111829, 0xF2F4F8, 0xAEB7C8, 0x7AA2FF, 0x3D5AFE, 0x00BFA5,  82, FALSE },
    { "paper",    0xFBF7EF, 0xEADFCB, 0x1E1E1E, 0x4A4A4A, 0xC8661E, 0xF4C27A, 0x9CCFD8, 141, TRUE  },
};
/* clang-format on */
#define NTHEMES ((LONG)(sizeof themes / sizeof themes[0]))

/* cybergraphics.library is not part of the NDK, so the only function that is needed is declared here. For vbcc this is
 * an inline function: the parameters go into the given registers, then the library jump at offset -126 is called.
 * RECTFMT_ARGB means four bytes per pixel in the order A, R, G, B - on a 68k that is exactly a ULONG 0xAARRGGBB. */
struct Library *CyberGfxBase;
#define RECTFMT_ARGB 2
ULONG __WPA(__reg("a6") struct Library *, __reg("a0") APTR, __reg("d0") UWORD, __reg("d1") UWORD, __reg("d2") UWORD,
            __reg("a1") struct RastPort *, __reg("d3") UWORD, __reg("d4") UWORD, __reg("d5") UWORD, __reg("d6") UWORD,
            __reg("d7") UBYTE) = "\tjsr\t-126(a6)";

volatile BOOL stopView;
static struct Screen *scr;
static struct Window *win;  /* borderless window that covers the screen; needed for the pointer and the RastPort */
static UWORD *blankPointer; /* empty sprite, hides the mouse pointer (has to be in chip memory) */

static ULONG *frame;     /* the picture being composed, W * H pixels, 0x00RRGGBB */
static ULONG *prevFrame; /* the picture before, for the cross fade (true colour only, optional) */
static UBYTE *chunky;    /* work buffer for STRIP lines on their way to the screen */

static LONG W, H;        /* size of the screen in real pixels */
static LONG VH, aspect;  /* height in square pixels, square pixels per line (see above) */
static BOOL truecolor;   /* TRUE: WritePixelArray(), FALSE: palette */
static BOOL dark = TRUE; /* palette mode: the palette is faded out at the moment */

static const struct Theme *curTheme;
static struct Font *fHead, *fText, *fSmall; /* headline, teaser, everything else */

/* only used in palette mode */
static LONG numPens;            /* number of colours of the screen */
static ULONG palette[256];      /* 0x00RRGGBB for each pen */
static UBYTE *penLut;           /* 15 bit colour -> pen; 0 = not calculated yet */
static UBYTE (*ditherTab)[256]; /* [position in the 4x4 pattern][8 bit value] -> 5 bit value */

/* progress bar at the lower edge of the card */
static LONG barX, barY, barW, barH; /* square pixels; barW = 0: no bar */
static LONG barDone;                /* pixels already filled */
static ULONG barBack;               /* colour of the card behind the bar */

/* The screen is written in strips of this many lines: small buffers, and a key press is noticed quickly. */
#define STRIP 32

/* ---- drawing ---- */
/* Mixes two colours: k = 0 gives a, k = 256 gives b.
 * Trick: red and blue are 16 bits apart (0x00RR00BB), so one multiplication handles both without them disturbing each
 * other. Green is done separately. This saves a third of the work for every single pixel. */
static ULONG mix(ULONG a, ULONG b, LONG k)
{
    LONG i = 256 - k;
    return ((((a & 0xFF00FF) * i + (b & 0xFF00FF) * k) >> 8) & 0xFF00FF) |
           ((((a & 0x00FF00) >> 8) * i + ((b & 0x00FF00) >> 8) * k) & 0x00FF00);
}

/* Draws a horizontal line from x to x2 (exclusive) on the REAL screen line "line" with the opacity k.
 * Every shape ends up here, so this is also the place where everything is clipped to the screen.
 * The formula is the one of mix(); the part that depends only on the colour is calculated once. */
static void span(LONG x, LONG x2, LONG line, ULONG c, LONG k)
{
    ULONG *p, rb, g;
    LONG i = 256 - k;
    if (line < 0 || line >= H) return;
    if (x < 0) x = 0;
    if (x2 > W) x2 = W;
    if (x >= x2) return;
    p = frame + line * W + x;
    x2 -= x;
    if (k >= 256) {
        while (x2--)
            *p++ = c;
        return;
    }
    rb = (c & 0xFF00FF) * k;
    g = ((c & 0x00FF00) >> 8) * k;
    while (x2--) {
        ULONG a = *p;
        *p++ = ((((a & 0xFF00FF) * i + rb) >> 8) & 0xFF00FF) | ((((a & 0x00FF00) >> 8) * i + g) & 0x00FF00);
    }
}

/* filled rectangle in square pixels; at least one screen line high, so that thin lines never disappear */
static void rect(LONG x, LONG y, LONG w, LONG h, ULONG c, LONG k)
{
    LONG l, e = (y + h) / aspect;
    l = y / aspect;
    if (e == l) e++;
    for (; l < e; l++)
        span(x, x + w, l, c, k);
}

/* Integer square root (bit by bit, like a long division). A 68k without FPU has no fast sqrt(). */
static ULONG isqrt(ULONG n)
{
    ULONG r = 0, b = 1UL << 30;
    while (b > n)
        b >>= 2;
    while (b) {
        if (n >= r + b) {
            n -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

/* Half the width of a circle with radius r at the vertical distance dy2 from its centre (Pythagoras).
 * dy2 is given in HALF pixels, because the middle of a screen line lies between two pixels. The result is in 1/16
 * pixels: the fraction is used to draw smooth edges. */
static LONG half_width(LONG r, LONG dy2)
{
    LONG q = 4 * r * r - dy2 * dy2;
    return q > 0 ? isqrt(q * 64) : 0;
}

/* Horizontal line with smooth ends (anti-aliasing). a and b are in 1/16 pixels: the pixels at both ends are covered
 * only partly and get a correspondingly lower opacity. */
static void aaspan(LONG a, LONG b, LONG line, ULONG c, LONG k)
{
    LONG xa = (a + 15) >> 4, xb = b >> 4;
    if (b <= a) return;
    span(xa, xb, line, c, k);
    if (a & 15) span(xa - 1, xa, line, c, k * (16 - (a & 15)) >> 4);
    if (b & 15) span(xb, xb + 1, line, c, k * (b & 15) >> 4);
}

/* filled circle, drawn line by line */
static void circle(LONG cx, LONG cy, LONG r, ULONG c, LONG k)
{
    LONG l;
    for (l = (cy - r) / aspect - 1; l <= (cy + r) / aspect + 1; l++) {
        LONG hw = half_width(r, 2 * (l * aspect - cy) + aspect);
        if (hw && l >= 0) aaspan(cx * 16 - hw, cx * 16 + hw, l, c, k);
    }
}

/* Rounded corners: how far is the edge of a box of height h moved inwards at the height y?
 * y in half pixels, result in 1/16 pixels; 0 in the straight part between the corners. */
static LONG corner(LONG r, LONG y, LONG h)
{
    LONG d = 0;
    if (y < 2 * r)
        d = 2 * r - y;
    else if (y > 2 * (h - r))
        d = y - 2 * (h - r);
    return d ? r * 16 - half_width(r, d) : 0;
}

/* filled rectangle with rounded corners of radius r */
static void round_rect(LONG x, LONG y, LONG w, LONG h, LONG r, ULONG c, LONG k)
{
    LONG l;
    for (l = 0; l * aspect < h; l++) {
        LONG in = corner(r, 2 * l * aspect + aspect, h);
        aaspan(x * 16 + in, (x + w) * 16 - in, y / aspect + l, c, k);
    }
}

/* Outline of such a rectangle. In each line this is the area between the outer edge and the edge of a box that is one
 * pixel smaller on each side; the first and the last line are drawn completely. */
static void round_frame(LONG x, LONG y, LONG w, LONG h, LONG r, ULONG c, LONG k)
{
    LONG l, n = h / aspect;
    const LONG t = 1; /* line width in pixels */
    for (l = 0; l < n; l++) {
        LONG out = corner(r, 2 * l * aspect + aspect, h), in, yy = 2 * l * aspect + aspect - 2 * t;
        if (l == 0 || l == n - 1) {
            aaspan(x * 16 + out, (x + w) * 16 - out, y / aspect + l, c, k);
            continue;
        }
        in = 16 * t + corner(r - t, yy, h - 2 * t);
        if (in < out + 16) in = out + 16;
        aaspan(x * 16 + out, x * 16 + in, y / aspect + l, c, k);
        aaspan((x + w) * 16 - in, (x + w) * 16 - out, y / aspect + l, c, k);
    }
}

/* Draws n characters with the upper left corner of the text line at (x, y).
 * The pen position is counted in 1/64 pixels, otherwise the rounding errors of the character widths would add up.
 * "cov" is the coverage of each pixel (0..16) that font.c has calculated: it becomes the opacity, which makes the
 * edges of the characters smooth. */
static void text(struct Font *f, LONG x, LONG y, const char *s, LONG n, ULONG c, LONG k)
{
    LONG pen = x * 64, base = (y + f->ascent) / aspect;
    while (n-- > 0) {
        struct Glyph *g = font_glyph(f, (UBYTE)*s++);
        LONG px, l, i;
        if (!g) continue;
        px = ((pen + 32) >> 6) + g->x;
        for (l = 0; l < g->h; l++) {
            LONG line = base + g->y + l;
            UBYTE *v = g->cov + l * g->w;
            ULONG *p = frame + line * W + px;
            if (line < 0 || line >= H) continue;
            for (i = 0; i < g->w; i++, p++, v++)
                if (*v && px + i >= 0 && px + i < W) *p = mix(*p, c, *v * k >> 4);
        }
        pen += g->adv;
    }
}

/* ---- output ---- */
/* Finds the pen that comes closest to a 15 bit colour (5 bits each for red, green, blue).
 * The eye is most sensitive to green and least to blue, hence the weights 3 : 6 : 1. The result is remembered in
 * penLut, so each colour is searched only once per palette. Pen 0 is always black for the screen border and is never
 * returned, therefore 0 can mean "unknown" in the table. */
static UBYTE pen_for(ULONG idx)
{
    LONG r = (idx >> 10) << 3 | 4, g = ((idx >> 5) & 31) << 3 | 4, b = (idx & 31) << 3 | 4, i, best = 1,
         bd = 0x7FFFFFFF;
    for (i = 1; i < numPens; i++) {
        LONG dr = r - (LONG)(palette[i] >> 16), dg = g - (LONG)((palette[i] >> 8) & 255),
             db = b - (LONG)(palette[i] & 255);
        LONG d = 3 * dr * dr + 6 * dg * dg + db * db;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return penLut[idx] = best;
}

/* Copies a rectangle of the frame to the screen. x, y, w, h are REAL pixels and lines. */
static void put(LONG x, LONG y, LONG w, LONG h)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    if (truecolor) {
        __WPA(CyberGfxBase, frame, x, y, W * 4, win->RPort, x, y, w, h, RECTFMT_ARGB);
        return;
    }
    while (h > 0 && !stopView) {
        LONG n = h > STRIP ? STRIP : h, l, i;
        for (l = 0; l < n; l++) {
            ULONG *p = frame + (y + l) * W + x;
            UBYTE *o = chunky + l * W;
            for (i = 0; i < w; i++) {
                /* The table adds the offset of this position in the 4x4 pattern and reduces 8 to 5 bits. */
                UBYTE *d = ditherTab[((y + l) & 3) << 2 | ((x + i) & 3)];
                ULONG c = *p++, idx = (ULONG)d[c >> 16] << 10 | (ULONG)d[(c >> 8) & 255] << 5 | d[c & 255];
                UBYTE pen = penLut[idx];
                *o++ = pen ? pen : pen_for(idx);
            }
        }
        WriteChunkyPixels(win->RPort, x, y, x + w - 1, y + n - 1, chunky, W);
        y += n;
        h -= n;
    }
}

/* ---- palette ("median cut") ----
 * Imagine all colours of the picture as points in a cube with the axes red, green and blue. We start with one box
 * around all of them and keep cutting: always the box with many pixels and a large extent, in its longest direction, so
 * that both halves contain about the same number of pixels. When there are as many boxes as pens, the average colour
 * of each box becomes a colour of the palette. */
struct Box {
    /* lowest and highest value for red, green, blue (0..31), number of pixels inside */
    UBYTE lo[3], hi[3];
    ULONG n;
};
/* makes a box as small as possible around the colours it contains and counts them */
static void shrink(const ULONG *hist, struct Box *b)
{
    LONG r, g, c;
    struct Box o = *b;
    b->n = 0;
    b->lo[0] = b->lo[1] = b->lo[2] = 31;
    b->hi[0] = b->hi[1] = b->hi[2] = 0;
    for (r = o.lo[0]; r <= o.hi[0]; r++)
        for (g = o.lo[1]; g <= o.hi[1]; g++)
            for (c = o.lo[2]; c <= o.hi[2]; c++) {
                ULONG v = hist[r << 10 | g << 5 | c];
                if (!v) continue;
                b->n += v;
                if (r < b->lo[0]) b->lo[0] = r;
                if (r > b->hi[0]) b->hi[0] = r;
                if (g < b->lo[1]) b->lo[1] = g;
                if (g > b->hi[1]) b->hi[1] = g;
                if (c < b->lo[2]) b->lo[2] = c;
                if (c > b->hi[2]) b->hi[2] = c;
            }
}

/* calculates the palette for the current frame; hist[c] is the number of pixels with the 15 bit colour c */
static void make_palette(void)
{
    ULONG *hist = AllocVec(32768 * 4, MEMF_ANY | MEMF_CLEAR), *p, i, n;
    struct Box *box = AllocVec(256 * sizeof *box, MEMF_ANY);
    LONG nb = 1, want = numPens - 4, k;
    palette[0] = 0; /* border of the screen */
    /* fixed pens, so that text and progress bar always have exactly their colour */
    palette[1] = curTheme->head;
    palette[2] = curTheme->accent;
    palette[3] = mix(barBack, curTheme->text, 50);
    if (hist && box) {
        /* every third pixel is enough for the statistics */
        for (p = frame, n = (ULONG)W * H / 3, i = 0; i < n; i++, p += 3)
            hist[(*p >> 9 & 0x7C00) | (*p >> 6 & 0x3E0) | (*p >> 3 & 31)]++;
        memset(box, 0, sizeof *box);
        box->hi[0] = box->hi[1] = box->hi[2] = 31;
        shrink(hist, box);
        while (nb < want && !stopView) {
            /* Which box is cut next, and in which direction? Large extent first; the square root of the number of
             * pixels gives small but important areas a chance; green counts more. */
            LONG best = -1, ax = 0, j;
            ULONG bs = 0, sum = 0;
            for (i = 0; i < nb; i++)
                for (j = 0; j < 3; j++) {
                    LONG e = box[i].hi[j] - box[i].lo[j];
                    ULONG s = e * (isqrt(box[i].n) + 1) * (j == 1 ? 3 : 2);
                    if (e && s > bs) {
                        bs = s;
                        best = i;
                        ax = j;
                    }
                }
            if (best < 0) break; /* fewer colours in the picture than pens */
            {                    /* split at the median */
                struct Box *b = &box[best], *b2 = &box[nb];
                LONG cut, v, q, r;
                static const BYTE sh[3] = {10, 5, 0}; /* position of red, green, blue in the 15 bit value */
                LONG a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
                for (cut = b->lo[ax]; cut < b->hi[ax] - 1; cut++) {
                    for (q = b->lo[a1]; q <= b->hi[a1]; q++)
                        for (r = b->lo[a2]; r <= b->hi[a2]; r++)
                            sum += hist[cut << sh[ax] | q << sh[a1] | r << sh[a2]];
                    if (sum * 2 >= b->n) break;
                }
                v = cut;
                *b2 = *b;
                b->hi[ax] = v;
                b2->lo[ax] = v + 1;
                shrink(hist, b);
                shrink(hist, b2);
                nb++;
            }
        }
        /* average colour of each box; the first 4 pens are the fixed ones */
        for (k = 0; k < want; k++) {
            ULONG r = 0, g = 0, b = 0, s = 0, c[3];
            if (k < nb)
                for (c[0] = box[k].lo[0]; c[0] <= box[k].hi[0]; c[0]++)
                    for (c[1] = box[k].lo[1]; c[1] <= box[k].hi[1]; c[1]++)
                        for (c[2] = box[k].lo[2]; c[2] <= box[k].hi[2]; c[2]++) {
                            ULONG v = hist[c[0] << 10 | c[1] << 5 | c[2]];
                            r += v * c[0];
                            g += v * c[1];
                            b += v * c[2];
                            s += v;
                        }
            if (s)
                palette[k + 4] = ((r * 8 / s + 4) << 16) | ((g * 8 / s + 4) << 8) | (b * 8 / s + 4);
            else
                palette[k + 4] = 0;
        }
    }
    if (hist) FreeVec(hist);
    if (box) FreeVec(box);
    memset(penLut, 0, 32768); /* the table belongs to the old palette */
}

/* Loads the palette with the brightness k (0 = black .. 256 = normal).
 * LoadRGB32() wants: number of colours << 16 | first pen, then 32 bits per component, then 0. Multiplying an 8 bit
 * value by 0x01010101 spreads it over the full 32 bits. */
static void load_palette(LONG k)
{
    static ULONG t[256 * 3 + 2];
    LONG i;
    t[0] = numPens << 16;
    for (i = 0; i < numPens; i++) {
        t[i * 3 + 1] = ((palette[i] >> 16) * k >> 8) * 0x01010101UL;
        t[i * 3 + 2] = (((palette[i] >> 8) & 255) * k >> 8) * 0x01010101UL;
        t[i * 3 + 3] = ((palette[i] & 255) * k >> 8) * 0x01010101UL;
    }
    t[numPens * 3 + 1] = 0;
    LoadRGB32(&scr->ViewPort, t);
}

/* time of day in 1/50 seconds */
static ULONG ticks(void)
{
    struct DateStamp d;
    DateStamp(&d);
    return d.ds_Minute * 3000 + d.ds_Tick;
}

/* fades the whole screen in or out by changing nothing but the palette - one step per frame, almost free of charge */
static void palette_fade(BOOL in)
{
    LONG i;
    if (!cfg.fade) {
        load_palette(in ? 256 : 0);
        return;
    }
    for (i = 0; i <= 16 && !stopView; i++) {
        WaitTOF();
        load_palette((in ? i : 16 - i) * 16);
    }
}

/* Shows the finished frame.
 * Palette mode: old and new picture need different palettes, so we fade to black, exchange both and fade in again.
 * True colour: cross fade between the old and the new picture. The mixing ratio follows the clock and not a fixed
 * number of steps: a fast machine shows many steps, a slow one a few, and it always takes 0.8 seconds. */
static void present(void)
{
    if (stopView) return;
    if (!truecolor) {
        if (!dark) palette_fade(FALSE);
        dark = TRUE;
        make_palette();
        load_palette(0);
        put(0, 0, W, H);
        if (!stopView) {
            palette_fade(TRUE);
            dark = FALSE;
        }
        return;
    }
    if (prevFrame && cfg.fade) { /* cross fade, as many steps as the machine manages in 0.8 s */
        ULONG start = ticks(), t;
        ULONG *strip = (ULONG *)chunky;
        while ((t = ticks() - start) < 40 && !stopView) {
            LONG k = 256 * t / 40, y, l, i;
            for (y = 0; y < H && !stopView; y += STRIP) {
                LONG n = H - y > STRIP ? STRIP : H - y;
                ULONG *a = prevFrame + y * W, *b = frame + y * W, *o = strip;
                for (l = n * W; l; l--, a++, b++)
                    *o++ = *a == *b ? *a : mix(*a, *b, k);
                __WPA(CyberGfxBase, strip, 0, 0, W * 4, win->RPort, 0, y, W, n, RECTFMT_ARGB);
            }
        }
    }
    put(0, 0, W, H);
    if (prevFrame) CopyMemQuick(frame, prevFrame, W * H * 4);
}

/* ---- composing ---- */
/* vertical gradient and nine random circles in the two "glow" colours of the theme */
static void background(void)
{
    LONG l, i;
    for (l = 0; l < H; l++) {
        ULONG *p = frame + l * W, a = mix(curTheme->top, curTheme->bottom, l * 256 / H),
              b = mix(curTheme->top, curTheme->bottom, (l + 1) * 256 / H > 256 ? 256 : (l + 1) * 256 / H);
        for (i = 0; i < W; i++)
            *p++ = a;
    }
    if (cfg.circles)
        for (i = 0; i < 9 && !stopView; i++) {
            LONG r = VH / 10 + rnd(VH / 4);
            circle(rnd(W), rnd(VH), r, i & 1 ? curTheme->glow2 : curTheme->glow1,
                   curTheme->light ? 60 : 30 + rnd(26));
        }
}

/* Breaks a text into lines of at most "width" pixels and returns their number. ls[] and ll[] receive the beginning and
 * the length of each line; nothing is copied. Breaks are possible at spaces and after hyphens; a word that is longer
 * than a line is cut. If the text needs more than "max" lines, the last one gets an ellipsis - this writes into s! */
static LONG wrap(struct Font *f, char *s, LONG width, char **ls, WORD *ll, LONG max)
{
    LONG n = 0;
    while (*s && n < max) {
        LONG l = 0, sp = 0, w = 0; /* length, last possible break, width in 1/64 pixels */
        while (s[l]) {
            struct Glyph *g = font_glyph(f, (UBYTE)s[l]);
            w += g ? g->adv : 0;
            if (w > width * 64) break;
            if (s[l] == ' ')
                sp = l;
            else if (s[l] == '-' && l)
                sp = l + 1;
            l++;
        }
        if (s[l] && s[l] != ' ' && sp) l = sp;
        if (!l) l = 1;
        ls[n] = s;
        ll[n] = l;
        s += l;
        while (*s == ' ')
            s++;
        if (*s && n == max - 1) { /* no room for the rest */
            LONG dots = font_width(f, "\x85", 1);
            while (l > 1 && font_width(f, ls[n], l) + dots > width)
                l--;
            while (l > 1 && (ls[n][l - 1] == ' ' || ls[n][l - 1] == ',' || ls[n][l - 1] == '.'))
                l--;
            ls[n][l] = (char)0x85;
            ll[n] = l + 1;
        }
        n++;
    }
    return n;
}

/* "today", "yesterday", "3 days ago"; empty if the date is unknown or the clock of the Amiga is not set */
static void date_text(char *o, LONG date)
{
    LONG d;
    o[0] = 0;
    if (!date || !clock_is_set()) return;
    d = now_minutes() / 1440 - (date + gmt_offset()) / 1440;
    if (d <= 0)
        scopy(o, T(T_TODAY), 40);
    else if (d == 1)
        scopy(o, T(T_YESTERDAY), 40);
    else
        fmt(o, T(T_DAYSAGO), d);
}

/* upper case including accented letters (in Latin-1 they are 32 apart, just like A-Z) */
static void upper(char *s)
{
    for (; *s; s++) {
        UBYTE c = *s;
        if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) *s = c - 32;
    }
}

/* Work buffers of the QR code generator. Version 10 is the largest code that is used (up to 271 characters). */
static UBYTE qrBuf[qrcodegen_BUFFER_LEN_FOR_VERSION(10)], qrTmp[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];

/* height of the status bar in square pixels */
static LONG statusH(void)
{
    return cfg.status ? fSmall->line * 17 / 10 : 0;
}

/* Draws the status bar into the frame: number of news and state of the download on the left, date and time on the right.
 * If there is not enough room, the left text is shortened. "\xB7" is the dot in the middle of the line. */
static void draw_status(void)
{
    char b[160], t[80], d[60];
    LONG h = statusH(), y = VH - h, ty = y + (h - fSmall->line) / 2, x = fSmall->px;
    if (!h) return;
    rect(0, y, W, h, curTheme->light ? 0xFFFFFF : 0x000000, 80);
    b[0] = 0;
    ObtainSemaphoreShared(&newsLock);
    if (news && news->count) fmt(b, T(T_STATUS), news->count, news->sources);
    ReleaseSemaphore(&newsLock);
    if (fetchRunning) {
        if (b[0]) sadd(b, "  \xB7  ", sizeof b);
        sadd(b, T(T_UPDATING), sizeof b);
    } else if (newsError == ERR_NOTCP || newsError == ERR_NOSSL || newsError == ERR_NOFEEDS) {
        if (b[0]) sadd(b, "  \xB7  ", sizeof b);
        sadd(b, T(newsError == ERR_NOTCP ? T_E_NOTCP : newsError == ERR_NOSSL ? T_E_NOSSL : T_E_NOFEEDS), sizeof b);
    } else {
        if (newsUpdated && clock_is_set()) {
            LONG m = newsUpdated % 1440;
            fmt(d, "%02ld:%02ld", m / 60, m % 60);
            fmt(t, T(T_UPDATED), d);
            if (b[0]) sadd(b, "  \xB7  ", sizeof b);
            sadd(b, t, sizeof b);
        }
        if (newsFailed) {
            fmt(t, T(T_E_FEED), newsFailed);
            if (b[0]) sadd(b, "  \xB7  ", sizeof b);
            sadd(b, t, sizeof b);
        }
    }
    if (clock_is_set()) {
        format_date(d, sizeof d, FALSE);
        scopy(t, d, sizeof t);
        sadd(t, "   ", sizeof t);
        format_date(d, sizeof d, TRUE);
        sadd(t, d, sizeof t);
    } else
        scopy(t, T(T_CLOCK), sizeof t);
    {
        LONG w = font_width(fSmall, t, strlen(t)), n = strlen(b);
        while (n > 0 && x + font_width(fSmall, b, n) > W - w - 3 * fSmall->px)
            n--;
        text(fSmall, x, ty, b, n, curTheme->text, 190);
        text(fSmall, W - fSmall->px - w, ty, t, strlen(t), curTheme->text, 256);
    }
}

/* The item on the screen. A copy, because wrap() changes the texts. */
static struct Shown cur;
static BOOL curMessage;

/* Composes and shows one news item. "message" = TRUE: not a news item but a note to the user (loading, error).
 *
 *   +-----------------------------------------------+
 *   | SOURCE . today                                |      base   reference for all sizes, so that the layout looks
 *   | Headline, up to 5 lines            +--------+ |             the same in every resolution
 *   |                                    |   QR   | |      cw/ch  width and height of the card
 *   | Teaser, up to 8 lines              |  code  | |      pad    inner margin
 *   |                                    +--------+ |      tw     width available for texts
 *   | > host.name                      Scan to read |      q      size of the QR code including its white border
 *   | =====progress bar===------------------------- |
 *   +-----------------------------------------------+
 */
void view_news(const struct Shown *n, BOOL message)
{
    char *hl[5], *tl[10], b[140], host[80];
    WORD hn[5], tn[10];
    LONG base = VH < W * 3 / 4 ? VH : W * 3 / 4, pad = base * 47 / 1000, cw, ch, x, y, cx, nh, nt = 0, i, tw, qs = 0,
         qm = 0, q = 0, freeH, maxH;
    ULONG head = curTheme->head, dim;

    cur = *n;
    curMessage = message;
    /* host name of the link without "https://" and "www." */
    host[0] = 0;
    if (cur.link[0]) {
        const char *p = strstr(cur.link, "://");
        p = p ? p + 3 : cur.link;
        if (!strncmp(p, "www.", 4)) p += 4;
        for (i = 0; i < 70 && p[i] && p[i] != '/' && p[i] != '?'; i++)
            host[i] = p[i];
        host[i] = 0;
    }
    /* QR code: qs modules plus 2 on each side as a border, each module qm pixels large. qm has to be a multiple of
     * the aspect, otherwise the squares would not be square on the screen. */
    if (cfg.qr && cur.link[0] &&
        qrcodegen_encodeText(cur.link, qrTmp, qrBuf, qrcodegen_Ecc_LOW, 1, 10, qrcodegen_Mask_AUTO, true)) {
        qs = qrcodegen_getSize(qrBuf);
        qm = (base * 22 / 100 + qs / 2) / (qs + 4); /* size of a module */
        if (qm < 2) qm = 2;
        qm = (qm + aspect - 1) / aspect * aspect;
        q = qm * (qs + 4);
    }
    /* measure first: how high will the card be? */
    cw = VH * 137 / 100;
    if (cw > W * 92 / 100) cw = W * 92 / 100;
    tw = cw - 2 * pad - (q ? q + pad : 0);
    freeH = VH - statusH();
    maxH = freeH - pad;

    nh = wrap(fHead, cur.title, tw, hl, hn, 5);
    y = 2 * pad + fSmall->line * 3 / 2 + nh * fHead->line + (host[0] ? fSmall->line * 17 / 10 : 0) + fText->line / 2;
    i = (maxH - y) / fText->line; /* room for the teaser */
    if (i > 8) i = 8;
    if ((cfg.teaser || message) && i > 0) nt = wrap(fText, cur.text, tw, tl, tn, i);
    ch = y + nt * fText->line;
    if (q && ch < q + 2 * pad + fSmall->line * 2) ch = q + 2 * pad + fSmall->line * 2;
    ch = (ch + aspect - 1) / aspect * aspect;

    /* then draw */
    background();
    if (stopView) return;
    x = (W - cw) / 2;
    y = (freeH - ch) / 2;
    if (W - cw > 8) x = (W - cw) / 8 + rnd((W - cw) * 3 / 4); /* another place each time */
    if (freeH - ch > 8) y = (freeH - ch) / 8 + rnd((freeH - ch) * 3 / 4);
    y = y / aspect * aspect;
    round_rect(x, y, cw, ch, pad / 2, curTheme->light ? 0xFFFFFF : 0x000000, curTheme->card);
    round_frame(x, y, cw, ch, pad / 2, curTheme->accent, 80);
    dim = curTheme->text;

    cx = x + pad;
    i = y + pad * 9 / 10;
    if (message)
        scopy(b, "GoodNews " GN_VERSION, sizeof b);
    else {
        char d[60];
        scopy(b, cur.source, sizeof b);
        upper(b);
        date_text(d, cur.date);
        if (d[0]) {
            sadd(b, "  \xB7  ", sizeof b);
            sadd(b, d, sizeof b);
        }
    }
    text(fSmall, cx, i, b, strlen(b), curTheme->accent, 256);
    i += fSmall->line * 3 / 2;
    for (nh = nh, tw = 0; tw < nh; tw++, i += fHead->line)
        text(fHead, cx, i, hl[tw], hn[tw], head, 256);
    i += fText->line / 3;
    for (tw = 0; tw < nt; tw++, i += fText->line)
        text(fText, cx, i, tl[tw], tn[tw], curTheme->text, 230);
    if (host[0]) {
        fmt(b, "\x9B  %s", host);
        text(fSmall, cx, i + fSmall->line / 2, b, strlen(b), dim, 140);
    }
    if (q) {
        LONG qx = x + cw - pad - q, qy = (y + (ch - q - fSmall->line) / 2) / aspect * aspect, u, v;
        const char *s = T(T_SCAN);
        round_rect(qx, qy, q, q, qm > 2 ? qm : 2, 0xFFFFFF, 256);
        for (v = 0; v < qs; v++)
            for (u = 0; u < qs; u++)
                if (qrcodegen_getModule(qrBuf, u, v))
                    rect(qx + (u + 2) * qm, qy + (v + 2) * qm, qm, qm, 0x101018, 256);
        u = font_width(fSmall, s, strlen(s));
        if (u <= q + pad) text(fSmall, qx + (q - u) / 2, qy + q + fSmall->line / 5, s, strlen(s), dim, 150);
    }
    barW = 0;
    if (!message) {
        barX = x + pad / 2;
        barW = cw - pad;
        barH = base / 240 < aspect ? aspect : base / 240 / aspect * aspect;
        barY = (y + ch - pad / 4 - barH) / aspect * aspect;
        barDone = 0;
        barBack = frame[barY / aspect * W + barX];
        rect(barX, barY, barW, barH, curTheme->text, 40);
    }
    draw_status();
    present();
}

/* Called once per second: extends the progress bar. Only the new piece is drawn and copied. In palette mode a plain
 * RectFill() with the fixed pen 2 is enough. */
void view_progress(LONG done, LONG total)
{
    LONG w = barW * done / total;
    if (!barW || w <= barDone || stopView) return;
    if (w > barW) w = barW;
    rect(barX + barDone, barY, w - barDone, barH, curTheme->accent, 256);
    if (truecolor || numPens < 16)
        put(barX + barDone, barY / aspect, w - barDone, barH / aspect);
    else { /* pen 2 is always the accent colour */
        SetAPen(win->RPort, 2);
        RectFill(win->RPort, barX + barDone, barY / aspect, barX + w - 1, (barY + barH) / aspect - 1);
    }
    barDone = w;
}

/* Redraws only the status bar (the minute has changed or a download has finished). */
void view_status(void)
{
    LONG h = statusH(), l, y;
    if (!h || dark && !truecolor || stopView) return;
    y = (VH - h) / aspect;
    for (l = y; l < H; l++)
        span(0, W, l, mix(curTheme->top, curTheme->bottom, l * 256 / H), 256);
    draw_status();
    put(0, y, W, H - y);
    if (truecolor && prevFrame) CopyMem(frame + y * W, prevFrame + y * W, (H - y) * W * 4);
}

/* black screen to protect the display (tooltype BLACKAFTER) */
void view_black(void)
{
    LONG l;
    for (l = 0; l < H; l++)
        span(0, W, l, 0, 256);
    barW = 0;
    if (truecolor)
        present();
    else {
        palette_fade(FALSE);
        dark = TRUE;
        SetRast(win->RPort, 0);
    }
}

/* ---- screen ---- */
/* Determines the screen mode: normally the one of the Workbench, because that is certainly the picture the user sees
 * (with a PiStorm the native output and the graphics card may be connected to different monitors). Also calculates
 * the aspect and the largest useful colour depth. */
static ULONG choose_mode(LONG *depth)
{
    struct Screen *wb = LockPubScreen(NULL);
    struct DisplayInfo di;
    struct DimensionInfo dim;
    ULONG id = cfg.modeID;
    LONG wbd = 8;
    BOOL foreign = FALSE;
    if (wb) {
        if (id == INVALID_ID) id = GetVPModeID(&wb->ViewPort);
        wbd = GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH);
        UnlockPubScreen(NULL, wb);
    }
    if (id == INVALID_ID) id = HIRES_KEY;
    aspect = 1;
    if (GetDisplayInfoData(NULL, (UBYTE *)&di, sizeof di, DTAG_DISP, id)) {
        foreign = (di.PropertyFlags & DIPF_IS_FOREIGN) || (id & 0xFFF00000); /* Picasso96 does not set the flag */
        if (!foreign && di.Resolution.x) aspect = (di.Resolution.y + di.Resolution.x / 2) / di.Resolution.x;
        if (aspect < 1) aspect = 1;
        if (aspect > 4) aspect = 4;
        if (aspect == 3) aspect = 2; /* only powers of two make sense */
    }
    *depth = 8;
    if (GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof dim, DTAG_DIMS, id)) *depth = dim.MaxDepth;
    if (foreign && wbd > *depth) *depth = wbd;
    if (!foreign && *depth > 8) *depth = 8;
    return id;
}

/* Opens screen and window, allocates all buffers and picks theme and fonts. Everything is released by view_close(), which
 * also copes with a half finished view_open(). */
BOOL view_open(void)
{
    /* order in which the pixels of a 4x4 block become brighter: evenly distributed, so no pattern catches the eye */
    static const UBYTE bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    static UWORD blackspec[] = {(UWORD)~0};
    LONG depth, base, k, i, j;
    ULONG id = choose_mode(&depth);
    static ULONG black[3 * 256 + 2];

    stopView = FALSE;
    dark = TRUE;
    barW = 0;
    if (!CyberGfxBase) CyberGfxBase = OpenLibrary("cybergraphics.library", 40);
    memset(black, 0, sizeof black);
    black[0] = 256UL << 16;
    /* The screen starts with a black palette. If there is not enough (chip) memory, try again with fewer colours. */
    for (; depth > 0; depth--) {
        scr = OpenScreenTags(NULL, SA_DisplayID, id, SA_Depth, depth, SA_Overscan, OSCAN_STANDARD, SA_Quiet, TRUE,
                             SA_ShowTitle, FALSE, SA_Type, CUSTOMSCREEN, SA_Pens, (ULONG)blackspec, SA_Colors32,
                             depth <= 8 ? (ULONG)black : 0, SA_Title, (ULONG)GN_NAME, TAG_DONE);
        if (scr) break;
    }
    if (!scr) {
        logmsg("cannot open a screen with mode 0x%lx", id);
        return FALSE;
    }
    W = scr->Width;
    H = scr->Height;
    VH = H * aspect;
    depth = GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
    truecolor = depth > 8 && CyberGfxBase;
    numPens = depth >= 8 ? 256 : 1L << depth;
    logmsg("screen: mode 0x%lx, %ld x %ld, depth %ld, aspect %ld, %s", id, W, H, depth, aspect,
           (ULONG)(truecolor ? "true colour" : "palette"));

    if ((blankPointer = AllocVec(32, MEMF_CHIP | MEMF_CLEAR)))
        win = OpenWindowTags(NULL, WA_CustomScreen, (ULONG)scr, WA_Left, 0, WA_Top, 0, WA_Width, W, WA_Height, H,
                             WA_Borderless, TRUE, WA_Backdrop, TRUE, WA_Activate, TRUE, WA_RMBTrap, TRUE,
                             WA_NoCareRefresh, TRUE, WA_SimpleRefresh, TRUE, WA_BackFill, (ULONG)LAYERS_NOBACKFILL,
                             TAG_DONE);
    frame = AllocVec(W * H * 4, MEMF_ANY | MEMF_CLEAR);
    chunky = AllocVec(W * STRIP * (truecolor ? 4 : 1), MEMF_ANY);
    /* If there is no memory for the second frame, there is simply no cross fade. */
    if (truecolor && cfg.fade) prevFrame = AllocVec(W * H * 4, MEMF_ANY | MEMF_CLEAR); /* optional */
    if (!truecolor) {
        penLut = AllocVec(32768, MEMF_ANY | MEMF_CLEAR);
        ditherTab = AllocVec(16 * 256, MEMF_ANY);
        if (ditherTab)
            for (i = 0; i < 16; i++)
                for (j = 0; j < 256; j++) {
                    /* the fewer colours, the stronger the dithering */
                    LONG amp = numPens >= 128 ? 8 : numPens >= 32 ? 20 : 40;
                    k = j + (bayer[i] * 2 - 15) * amp / 32;
                    ditherTab[i][j] = k < 0 ? 0 : k > 255 ? 31 : k >> 3;
                }
    }
    if (!win || !frame || !chunky || (!truecolor && (!penLut || !ditherTab)) || !fonts_open()) {
        logmsg("not enough memory for the picture");
        view_close();
        return FALSE;
    }
    SetPointer(win, blankPointer, 1, 16, 0, 0);
    SetRast(win->RPort, 0);

    curTheme = &themes[cfg.theme >= 0 && cfg.theme < NTHEMES ? cfg.theme : rnd(NTHEMES)];
    base = VH < W * 3 / 4 ? VH : W * 3 / 4;
    /* font sizes in thousandths of the reference size, but never smaller than readable */
    k = 65 + 7 * cfg.size; /* size 5 = 100 % */
#define FSIZE(m, min) ((j = base * (m) / 1000 * k / 100) < (min) ? (min) : j)
    i = FSIZE(58, 18);
    fHead = font_new(i, aspect, TRUE);
    i = FSIZE(31, 14);
    fText = font_new(i, aspect, FALSE);
    i = FSIZE(23, 12);
    fSmall = font_new(i, aspect, FALSE);
    if (!fHead || !fText || !fSmall) {
        view_close();
        return FALSE;
    }
    ScreenToFront(scr);
    return TRUE;
}

/* Closes the screen and frees all memory. CloseScreen() fails as long as another program has a window on the screen;
 * in this case we wait. */
void view_close(void)
{
    font_free(fHead);
    font_free(fText);
    font_free(fSmall);
    fHead = fText = fSmall = NULL;
    fonts_close();
    if (win) {
        ClearPointer(win);
        CloseWindow(win);
    }
    if (scr)
        while (!CloseScreen(scr))
            Delay(25);
    win = NULL;
    scr = NULL;
    if (blankPointer) FreeVec(blankPointer);
    if (frame) FreeVec(frame);
    if (prevFrame) FreeVec(prevFrame);
    if (chunky) FreeVec(chunky);
    if (penLut) FreeVec(penLut);
    if (ditherTab) FreeVec(ditherTab);
    blankPointer = NULL;
    frame = prevFrame = NULL;
    chunky = penLut = NULL;
    ditherTab = NULL;
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    CyberGfxBase = NULL;
}

/* index of a theme or -1 ("random" or unknown) */
LONG theme_by_name(const char *n)
{
    LONG i;
    for (i = 0; i < NTHEMES; i++)
        if (ieq(n, themes[i].name)) return i;
    return -1;
}

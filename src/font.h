#ifndef GN_FONT_H
#define GN_FONT_H
#include <exec/types.h>
struct Glyph {
    WORD  w, h;          /* size of the coverage map in screen pixels */
    WORD  x, y;          /* position relative to the pen / base line */
    LONG  adv;           /* advance in 1/64 pixels */
    UBYTE cov[1];        /* 0..16 per pixel */
};
struct Font {
    LONG  px, ay;        /* size in (square) pixels, vertical aspect */
    LONG  bold;
    LONG  ascent, line;  /* in square pixels */
    struct Glyph *g[256];
};
BOOL fonts_open(void);
void fonts_close(void);
struct Font *font_new(LONG px, LONG ay, BOOL bold);
void font_free(struct Font *f);
struct Glyph *font_glyph(struct Font *f, UBYTE c);
LONG font_width(struct Font *f, const char *s, LONG n);     /* pixels */
#endif

/* GoodNews ScreenSaver for AmigaOS - small helpers, language, date and time
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "common.h"
#include <libraries/locale.h>
#include <utility/hooks.h>
#include <proto/locale.h>

struct LocaleBase *LocaleBase;
static struct Locale *loc;
char langCode[4] = "en";
static int lang;

/* ---- strings ----
 * RawDoFmt() of exec.library is the printf() of the operating system. It calls a small routine for every character,
 * which has to store it. In C this routine cannot be written portably (parameters in registers), therefore the two
 * machine instructions stand here directly: "move.b d0,(a3)+" and "rts".
 * Using RawDoFmt() instead of printf() has two advantages: the program is smaller, and the function may be used by the
 * download process at the same time. ATTENTION: numbers must always be written as %ld / %lx. */
static const UWORD putch[] = {0x16C0, 0x4E75};

void fmt(char *out, const char *f, ...)
{
    RawDoFmt((STRPTR)f, (APTR)(&f + 1), (void (*)())putch, out);
}

/* like strcpy(), but never writes more than size bytes including the final 0 */
void scopy(char *d, const char *s, LONG size)
{
    while (--size > 0 && *s)
        *d++ = *s++;
    *d = 0;
}

/* appends s to d; size is the total size of d */
void sadd(char *d, const char *s, LONG size)
{
    LONG l = strlen(d);
    if (l < size) scopy(d + l, s, size - l);
}

/* lower case including accented letters (Latin-1) */
static int lower(int c)
{
    c &= 255;
    return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c;
}

int ieq(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
        a++, b++;
    return lower(*a) == lower(*b);
}

/* The whole program calculates times in minutes since 1.1.1978, the beginning of time for AmigaDOS. */
LONG now_minutes(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return ds.ds_Days * 1440 + ds.ds_Minute;
}

/* Many Amigas have no battery backed clock and start with an old date. Nobody can use this program before the day it was
 * compiled, so an earlier date means: the clock is wrong. */
BOOL clock_is_set(void)
{
    return (BOOL)(now_minutes() / 1440 >= GN_BUILD_DAY - 1);
}

/* random number 0 .. n-1 (linear congruential generator, seeded with the time) */
ULONG rnd(ULONG n)
{
    static ULONG seed;
    if (!seed) {
        struct DateStamp ds;
        DateStamp(&ds);
        seed = ds.ds_Days * 7919 + ds.ds_Minute * 3001 + ds.ds_Tick + (ULONG)FindTask(NULL);
    }
    seed = seed * 1103515245UL + 12345;
    return n ? (seed >> 12) % n : 0;
}

/* Writes a line to the log file (tooltype LOG). Two processes write to it, so every line opens and closes the file. */
void logmsg(const char *f, ...)
{
    char line[600];
    BPTR fh;
    if (!cfg.log[0]) return;
    RawDoFmt((STRPTR)f, (APTR)(&f + 1), (void (*)())putch, line);
    if ((fh = Open(cfg.log, MODE_READWRITE))) {
        Seek(fh, 0, OFFSET_END);
        Write(fh, line, strlen(line));
        Write(fh, "\n", 1);
        Close(fh);
    }
}

/* ---- language: taken over from the Windows version, plus the Amiga specific messages ---- */
/* clang-format off */
static const struct { const char *code, *name; const char *t[T_COUNT]; } langs[] = {
#include "lang.h"
};
/* clang-format on */
#define NLANG ((int)(sizeof langs / sizeof langs[0]))

const char *T(int id)
{
    return langs[lang].t[id];
}

/* selects a language by its code ("de") or its Amiga name ("deutsch", also "deutsch.language") */
static BOOL set_lang(const char *n)
{
    int i;
    char b[24], *p;
    scopy(b, n, sizeof b);
    if ((p = strchr(b, '.'))) *p = 0; /* "deutsch.language" */
    for (i = 0; i < NLANG; i++)
        if (ieq(b, langs[i].code) || ieq(b, langs[i].name)) {
            lang = i;
            scopy(langCode, langs[i].code, sizeof langCode);
            return TRUE;
        }
    return FALSE;
}

/* Language of the texts: tooltype LANGUAGE, otherwise the first language in the Locale preferences that we know. The
 * locale is also used for the format of date and time. */
void lang_init(void)
{
    int i;
    if ((LocaleBase = (struct LocaleBase *)OpenLibrary("locale.library", 38))) loc = OpenLocale(NULL);
    if (cfg.language[0] && set_lang(cfg.language)) return;
    if (loc)
        for (i = 0; i < 10 && loc->loc_PrefLanguages[i]; i++)
            if (set_lang(loc->loc_PrefLanguages[i])) return;
}

void lang_exit(void)
{
    if (loc) CloseLocale(loc);
    if (LocaleBase) CloseLibrary((struct Library *)LocaleBase);
    loc = NULL;
    LocaleBase = NULL;
}

/* Locale stores the time zone as "minutes west of Greenwich", we need it the other way round. */
LONG gmt_offset(void)
{
    return loc ? -loc->loc_GMTOffset : 0;
}

/* FormatDate() delivers its result character by character to a hook, a callback of the operating system with fixed
 * registers: a0 = hook, a2 = locale, a1 = character. The hook appends the character to the buffer. */
struct FmtOut {
    char *p, *end;
};
static void fmt_date_hook(__reg("a0") struct Hook *h, __reg("a2") struct Locale *l, __reg("a1") ULONG c)
{
    struct FmtOut *o = h->h_Data;
    if (o->p < o->end) {
        *o->p++ = c;
        *o->p = 0;
    }
}

/* Copies a time format of Locale without the seconds: "%H:%M:%S" becomes "%H:%M". Germany and some other countries show
 * seconds even in the short format, but our clock is only redrawn once per minute. The separator in front of the
 * seconds is removed as well. %T is the abbreviation for %H:%M:%S. */
static void without_seconds(char *out, LONG size, const char *format)
{
    LONG n = 0;
    while (*format && n < size - 6) {
        if (format[0] == '%' && format[1] == 'S') {
            if (n && (out[n - 1] == ':' || out[n - 1] == '.' || out[n - 1] == ' ')) n--;
            format += 2;
        } else if (format[0] == '%' && format[1] == 'T') {
            memcpy(out + n, "%H:%M", 5);
            n += 5;
            format += 2;
        } else {
            out[n++] = *format;
            if (*format++ == '%' && *format) out[n++] = *format++; /* keep "%" and its letter together */
        }
    }
    out[n] = 0;
}

/* current date or time in the format the user has chosen in the Locale preferences */
void format_date(char *out, LONG size, BOOL time)
{
    struct DateStamp ds;
    DateStamp(&ds);
    out[0] = 0;
    if (loc) {
        struct Hook h;
        struct FmtOut o;
        char shortTime[60];
        without_seconds(shortTime, sizeof shortTime, loc->loc_ShortTimeFormat);
        memset(&h, 0, sizeof h);
        o.p = out;
        o.end = out + size - 1;
        h.h_Entry = (ULONG (*)())fmt_date_hook;
        h.h_Data = &o;
        FormatDate(loc, time ? (STRPTR)shortTime : loc->loc_DateFormat, &ds, &h);
    } else if (time)
        fmt(out, "%02ld:%02ld", ds.ds_Minute / 60, ds.ds_Minute % 60);
}

/* GoodNews ScreenSaver for AmigaOS
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Additional attribution term (GPL section 7b): see the file NOTICE.
 */
#ifndef GN_COMMON_H
#define GN_COMMON_H

#include <string.h>
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>

#define GN_NAME    "GoodNews"
#define GN_VERSION "1.3.5"
#define GN_DATE    "22.12.2026"
#define GN_BUILD_DAY 17887          /* days from 1.1.1978 to 22.12.2026 */
#define GN_URL     "www.fixsomebits.net"
#define GN_DIR     "ENVARC:GoodNews"

/* ---- settings (tooltypes / shell arguments) ---- */
struct Settings {
    LONG  timeout;        /* minutes without input until the saver starts, 0 = never */
    LONG  seconds;        /* display time per news item */
    LONG  refresh;        /* minutes between downloads */
    LONG  maxAge;         /* days, 0 = no limit */
    LONG  size;           /* text size 1-10 */
    LONG  theme;          /* -1 = random */
    LONG  blackAfter;     /* minutes until the picture goes black, 0 = never */
    ULONG modeID;         /* INVALID_ID = like the Workbench */
    BOOL  qr, teaser, status, circles, fade, verify;
    char  language[24];   /* "" = automatic */
    char  newsLang[48];   /* "de,en"; "" = language of the program */
    char  feedFile[128];
    char  font[64];
    char  proxy[80];      /* host:port */
    char  log[80];
};
extern struct Settings cfg;

/* ---- news (news.c, parse.c) ---- */
struct NewsItem {
    struct NewsItem *next;
    char *title, *text, *link, *source;   /* internal character set: Windows-1252 */
    LONG  date;                           /* minutes since 1.1.1978 UTC, 0 = unknown */
    UBYTE shown;
};
struct NewsStore {
    APTR  pool;
    struct NewsItem *first;
    LONG  count, sources;
};
struct Shown {                            /* private copy of the item on the screen */
    char title[260], text[640], link[320], source[80];
    LONG date;
};
/* reasons why a download can fail; also written to the log file as numbers 0, 1, 2, ... */
enum { ERR_NONE, ERR_NOFEEDS, ERR_NOTCP, ERR_NOSSL, ERR_CONNECT, ERR_CERT, ERR_HTTP, ERR_NOFEED, ERR_MEMORY };

extern struct SignalSemaphore newsLock;
extern struct NewsStore *news;            /* protected by newsLock */
extern volatile LONG newsUpdated;         /* minutes (local) of the last successful update */
extern volatile LONG newsError;           /* ERR_... of the last update */
extern volatile LONG newsFailed;          /* number of failed sources */
extern volatile BOOL fetchRunning, fetchAbort;

BOOL news_init(void);                     /* loads the cache */
void news_exit(void);
BOOL news_start_fetch(struct Task *notify, ULONG sigmask);   /* starts the download process */
BOOL news_pick(struct Shown *out);        /* next item, FALSE if there is none */
void news_fetch_all(void);                /* runs in the download process */
struct NewsStore *store_new(void);
void store_free(struct NewsStore *s);
BOOL store_add(struct NewsStore *s, const char *title, const char *text, const char *link, const char *source, LONG date);
LONG parse_feed(struct NewsStore *s, char *data, LONG len, const char *source);

/* ---- network (net.c) ---- */
LONG net_open(void);                      /* returns ERR_... */
void net_close(void);
LONG net_get(const char *url, char **data, LONG *len);   /* returns ERR_...; free with FreeVec */
extern LONG netHttpStatus;

/* ---- language (util.c, texts in lang.h) ---- */
enum { T_TODAY, T_YESTERDAY, T_DAYSAGO, T_SCAN, T_STATUS, T_UPDATING, T_UPDATED, T_WAIT_TITLE, T_LOADING, T_NONEWS,
       T_E_NOFEEDS, T_E_NOTCP, T_E_NOSSL, T_E_CONNECT, T_E_CERT, T_E_FEED, T_CLOCK, T_COUNT };
void lang_init(void);
void lang_exit(void);
const char *T(int id);
extern char langCode[4];
void format_date(char *out, LONG size, BOOL time);
LONG gmt_offset(void);                    /* minutes to add to UTC to get local time */

/* ---- picture (view.c) ---- */
BOOL view_open(void);
void view_close(void);
void view_news(const struct Shown *n, BOOL message);
void view_progress(LONG done, LONG total);
void view_status(void);
void view_black(void);
extern volatile BOOL stopView;            /* set by the input handler: leave as soon as possible */

/* ---- helpers (util.c) ---- */
void fmt(char *out, const char *f, ...);  /* %s, %ld, %lx only */
void scopy(char *d, const char *s, LONG size);
void sadd(char *d, const char *s, LONG size);
int  ieq(const char *a, const char *b);   /* compare without case */
LONG now_minutes(void);                   /* local time in minutes since 1.1.1978 */
ULONG rnd(ULONG n);
void logmsg(const char *f, ...);
BOOL clock_is_set(void);
#endif

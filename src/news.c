/* GoodNews ScreenSaver for AmigaOS - news store, cache, download process
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * TWO PROCESSES
 *
 * Downloading can take a long time (slow server, no answer). So that the picture never stands still, a second process
 * does this work:
 *
 *      main program                               download process
 *      ------------                               ----------------
 *      news_start_fetch()  ---- starts ------->   news_fetch_all(): loads all feeds into a NEW store
 *      keeps showing news                         exchanges the stores: news = new one, frees the old one
 *      receives the signal <--- Signal() ------   ends
 *
 * Both use the variable "news". The semaphore "newsLock" makes sure that nobody reads the list while it is exchanged.
 *
 * MEMORY
 *
 * A store has its own memory pool. All texts of a store are allocated from it and freed together with one DeletePool(),
 * so no single string can be forgotten.
 */
#include <stdlib.h>
#include <dos/dostags.h>
#include "common.h"
#include "feeds.h"

#define CACHE GN_DIR "/cache"

struct SignalSemaphore newsLock;
struct NewsStore *news;
volatile LONG newsUpdated, newsError, newsFailed;
volatile BOOL fetchRunning, fetchAbort;
static struct Task *notifyTask; /* who wants to know that the download has finished ... */
static ULONG notifySig;         /* ... and with which signal */
static struct Process *fetchProc;

/* ---- store ---- */
struct NewsStore *store_new(void)
{
    APTR pool = CreatePool(MEMF_ANY, 16384, 8192);
    struct NewsStore *s;
    if (!pool) return NULL;
    if (!(s = AllocPooled(pool, sizeof *s))) {
        DeletePool(pool);
        return NULL;
    }
    s->pool = pool;
    s->first = NULL;
    s->count = s->sources = 0;
    return s;
}

void store_free(struct NewsStore *s)
{
    if (s) DeletePool(s->pool);
}

/* copies a string into the pool of the store */
static char *pdup(struct NewsStore *s, const char *t)
{
    LONG n = strlen(t) + 1;
    char *p = AllocPooled(s->pool, n);
    if (p) CopyMem((APTR)t, p, n);
    return p;
}

/* Adds a news item at the beginning of the list. FALSE if it already exists (same headline) or memory is short. */
BOOL store_add(struct NewsStore *s, const char *title, const char *text, const char *link, const char *source,
               LONG date)
{
    struct NewsItem *n;
    for (n = s->first; n; n = n->next)
        if (!strcmp(n->title, title)) return FALSE; /* same story twice */
    if (!(n = AllocPooled(s->pool, sizeof *n))) return FALSE;
    n->title = pdup(s, title);
    n->text = pdup(s, text);
    n->link = pdup(s, link);
    n->source = pdup(s, source);
    if (!n->title || !n->text || !n->link || !n->source) return FALSE;
    n->date = date;
    n->shown = 0;
    n->next = s->first;
    s->first = n;
    s->count++;
    return TRUE;
}

/* ---- cache ----
 * The news are kept in ENVARC:GoodNews/cache, so that something can be shown at once and without an Internet connection.
 * It is a text file: a header line, then five lines per item (date, source, headline, teaser, link).
 * The file is first written under another name and then renamed. If the Amiga is switched off in between, the old file
 * is still complete. */
static void cache_save(struct NewsStore *s)
{
    BPTR fh = Open(CACHE ".new", MODE_NEWFILE);
    struct NewsItem *n;
    char b[80];
    BOOL ok;
    if (!fh) return;
    fmt(b, "GOODNEWS1 %ld %ld\n", newsUpdated, s->sources);
    ok = FPuts(fh, b) != -1;
    for (n = s->first; n && ok; n = n->next) {
        fmt(b, "%ld\n", n->date);
        FPuts(fh, b);
        FPuts(fh, n->source);
        FPutC(fh, '\n');
        FPuts(fh, n->title);
        FPutC(fh, '\n');
        FPuts(fh, n->text);
        FPutC(fh, '\n');
        FPuts(fh, n->link);
        ok = FPutC(fh, '\n') != -1;
    }
    if (Close(fh) && ok) {
        DeleteFile(CACHE);
        Rename(CACHE ".new", CACHE);
    } else
        DeleteFile(CACHE ".new");
}

/* reads a line without its line feed; FALSE at the end of the file */
static BOOL line(BPTR fh, char *b, LONG size)
{
    LONG n;
    if (!FGets(fh, b, size - 1)) return FALSE;
    n = strlen(b);
    if (n && b[n - 1] == '\n') b[n - 1] = 0;
    return TRUE;
}

/* The five lines are read into different parts of one buffer; the sizes match the limits in parse_feed(). */
static void cache_load(void)
{
    BPTR fh = Open(CACHE, MODE_OLDFILE);
    char *b;
    struct NewsStore *s;
    if (!fh) return;
    if ((b = AllocVec(3000, MEMF_ANY))) {
        if ((s = store_new())) {
            if (line(fh, b, 200) && !strncmp(b, "GOODNEWS1 ", 10)) {
                char *p;
                newsUpdated = strtol(b + 10, &p, 10);
                s->sources = strtol(p, NULL, 10);
                while (line(fh, b, 100) && line(fh, b + 100, 200) && line(fh, b + 300, 500) &&
                       line(fh, b + 800, 1200) && line(fh, b + 2000, 600)) {
                    LONG d = atol(b);
                    if (cfg.maxAge && d && clock_is_set() && now_minutes() - gmt_offset() - d > cfg.maxAge * 1440)
                        continue;
                    store_add(s, b + 300, b + 800, b + 2000, b + 100, d);
                }
            }
            news = s;
        }
        FreeVec(b);
    }
    Close(fh);
}

/* ---- choosing the next item ---- */
/* Chooses the next item at random - like drawing from a box: every item is shown once before the box is filled again. If
 * possible, the same source does not come twice in a row. The item is COPIED, because the store may be exchanged by the
 * download process at any time after the semaphore has been released. */
BOOL news_pick(struct Shown *out)
{
    static char lastSource[80];
    struct NewsItem *n;
    LONG c = 0, other = 0, k;
    BOOL ok = FALSE;
    ObtainSemaphore(&newsLock);
    if (news && news->count) {
        for (n = news->first; n; n = n->next)
            if (!n->shown) {
                c++;
                if (strcmp(n->source, lastSource)) other++;
            }
        if (!c) { /* everything was shown once: start over */
            for (n = news->first; n; n = n->next) {
                n->shown = 0;
                c++;
                if (strcmp(n->source, lastSource)) other++;
            }
        }
        /* k-th item among the candidates */
        k = rnd(other ? other : c);
        for (n = news->first; n; n = n->next) {
            if (n->shown || (other && !strcmp(n->source, lastSource))) continue;
            if (!k--) break;
        }
        if (n) {
            n->shown = 1;
            scopy(out->title, n->title, sizeof out->title);
            scopy(out->text, n->text, sizeof out->text);
            scopy(out->link, n->link, sizeof out->link);
            scopy(out->source, n->source, sizeof out->source);
            scopy(lastSource, n->source, sizeof lastSource);
            out->date = n->date;
            ok = TRUE;
        }
    }
    ReleaseSemaphore(&newsLock);
    return ok;
}

/* ---- download ---- */
/* Is a feed with this language used? NEWSLANG=de,en or otherwise the language of the program. */
static BOOL wanted(const char *lang)
{
    const char *l = cfg.newsLang[0] ? cfg.newsLang : langCode, *p;
    if (!lang[0]) return TRUE;
    for (p = l; *p; p++)
        if ((p[0] | 32) == (lang[0] | 32) && (p[1] | 32) == (lang[1] | 32) &&
            (p == l || p[-1] == ',' || p[-1] == ' '))
            return TRUE;
    return FALSE;
}

/* Downloads one feed and adds its news to the store. If this fails, the news of this source are taken over from the old
 * store. "worst" collects the error that is most useful for the user. */
static void one_feed(struct NewsStore *s, const char *name, const char *url, LONG *worst)
{
    char *data = NULL;
    LONG len = 0, n = 0, err;
    err = net_get(url, &data, &len);
    if (err == ERR_NONE) {
        n = parse_feed(s, data, len, name);
        if (n < 0) err = ERR_NOFEED;
        FreeVec(data);
    }
    logmsg("%s: error %ld, HTTP %ld, %ld bytes, %ld news", name, err, netHttpStatus, len, n);
    if (err == ERR_NONE) {
        if (n > 0) s->sources++;
    } else {
        struct NewsItem *o;
        BOOL kept = FALSE;
        newsFailed++;
        if (!*worst || err == ERR_NOSSL) *worst = err;
        ObtainSemaphoreShared(&newsLock); /* keep the old news of this source */
        if (news)
            for (o = news->first; o; o = o->next)
                if (!strcmp(o->source, name) && store_add(s, o->title, o->text, o->link, o->source, o->date))
                    kept = TRUE;
        ReleaseSemaphore(&newsLock);
        if (kept) s->sources++;
    }
}

/* removes spaces, tabs and line ends on both sides (in place) */
static char *trim(char *p)
{
    char *e;
    while (*p == ' ' || *p == '\t')
        p++;
    for (e = p + strlen(p); e > p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'); e--)
        ;
    *e = 0;
    return p;
}

/* The complete update; runs in the download process. Feed list: file from the tooltype FEEDS, else the built-in one. */
void news_fetch_all(void)
{
    struct NewsStore *s, *old;
    LONG err, used = 0, worst = ERR_NONE, i;
    BPTR fh;

    newsFailed = 0;
    err = net_open();
    if (err == ERR_NONE && !(s = store_new())) err = ERR_MEMORY;
    if (err != ERR_NONE) {
        net_close();
        newsError = err;
        logmsg("update: error %ld", err);
        return;
    }

    if ((fh = Open(cfg.feedFile, MODE_OLDFILE))) {
        char *b = AllocVec(800, MEMF_ANY), *name, *url, *lang;
        while (b && !fetchAbort && FGets(fh, b, 799)) { /* Name | Address | Language */
            name = trim(b);
            if (!*name || *name == ';' || *name == '#') continue;
            if (!(url = strchr(name, '|'))) {
                url = name;
                lang = "";
            } else {
                *url++ = 0;
                if ((lang = strchr(url, '|'))) {
                    *lang++ = 0;
                    lang = trim(lang);
                } else
                    lang = "";
                url = trim(url);
                name = trim(name);
            }
            if (strlen(name) > 78) name[78] = 0;
            if (wanted(lang)) {
                used++;
                one_feed(s, name, url, &worst);
            }
        }
        if (b) FreeVec(b);
        Close(fh);
    } else
        for (i = 0; i < (LONG)(sizeof builtin / sizeof builtin[0]) && !fetchAbort; i++)
            if (wanted(builtin[i].lang)) {
                used++;
                one_feed(s, builtin[i].name, builtin[i].url, &worst);
            }
    net_close();

    if (fetchAbort) {
        store_free(s);
        return;
    }
    if (!used) worst = ERR_NOFEEDS;
    newsError = worst;
    logmsg("update: %ld news from %ld sources, %ld failed", s->count, s->sources, newsFailed);
    if (newsFailed < used) newsUpdated = now_minutes();
    /* Only replace the old news if there is something new. */
    if (s->count || !newsFailed) {
        struct NewsItem *a, *b;
        ObtainSemaphore(&newsLock);
        old = news;
        if (old)
            for (a = s->first; a; a = a->next) /* remember what was already shown */
                for (b = old->first; b; b = b->next)
                    if (b->shown && !strcmp(a->title, b->title)) {
                        a->shown = 1;
                        break;
                    }
        news = s;
        ReleaseSemaphore(&newsLock);
        store_free(old);
        ObtainSemaphoreShared(&newsLock);
        cache_save(news);
        ReleaseSemaphore(&newsLock);
    } else
        store_free(s);
}

/* First function of the download process. The Forbid() at the end is important: the main program may quit as soon as
 * fetchRunning is FALSE, and then its memory - including THIS code - is freed. Forbid() stops all other tasks until this
 * process has really ended (the system then lifts it automatically). */
static void fetch_entry(void)
{
    news_fetch_all();
    Forbid(); /* until the process has ended */
    fetchRunning = FALSE;
    fetchProc = NULL;
    Signal(notifyTask, notifySig);
}

/* Starts the download process. It needs a large stack, because AmiSSL uses a lot of it for the encryption.
 * NP_WindowPtr = -1: no requesters like "Please insert volume AmiSSL:" - they would be invisible behind the saver. */
BOOL news_start_fetch(struct Task *notify, ULONG sigmask)
{
    if (fetchRunning) return TRUE;
    notifyTask = notify;
    notifySig = sigmask;
    fetchAbort = FALSE;
    fetchRunning = TRUE;
    Forbid();
    fetchProc = CreateNewProcTags(NP_Entry, (ULONG)fetch_entry, NP_Name, (ULONG) "GoodNews download", NP_StackSize,
                                  262144, NP_Priority, -1, NP_WindowPtr, -1L, TAG_DONE);
    Permit();
    if (!fetchProc) {
        fetchRunning = FALSE;
        newsError = ERR_MEMORY;
    }
    return fetchRunning;
}

BOOL news_init(void)
{
    BPTR l;
    InitSemaphore(&newsLock);
    if (!(l = Lock(GN_DIR, SHARED_LOCK))) l = CreateDir(GN_DIR);
    if (l) UnLock(l);
    cache_load();
    return TRUE;
}

/* Ends a running download and waits for it: the process uses our code and our variables. CTRL-C interrupts recv(). */
void news_exit(void)
{
    if (fetchRunning) {
        fetchAbort = TRUE;
        Forbid();
        if (fetchProc) Signal((struct Task *)fetchProc, SIGBREAKF_CTRL_C);
        Permit();
        while (fetchRunning)
            Delay(5);
    }
    store_free(news);
    news = NULL;
}

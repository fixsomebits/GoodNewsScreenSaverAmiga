/* GoodNews ScreenSaver for AmigaOS - commodity, settings, main loop
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * OVERVIEW
 *
 *   main.c   this file: runs in the background as a commodity, starts and ends the picture
 *   view.c   composes the picture and brings it to the screen
 *   font.c   smooth characters from outline fonts
 *   news.c   list of the news, cache file, download process
 *   net.c    http and https
 *   parse.c  reads RSS and Atom feeds
 *   util.c   strings, languages, date and time
 *
 * HOW A SCREEN SAVER WORKS ON THE AMIGA
 *
 * There is no ready-made mechanism as in Windows. The program is a "commodity": it runs all the time and hooks itself
 * into the stream of all input events (mouse and keyboard) through commodities.library. Exchange, the control program
 * of AmigaOS, lists it and can switch it off or end it.
 *
 *   input.device --> watch_input(): sets idleSeconds to 0 with every key press or mouse movement
 *   timer.device --> once per second: idleSeconds + 1; if TIMEOUT is reached --> saver_start()
 *
 * While the picture is on the screen, the next key press or mouse movement sets "stopView" and ends it.
 *
 * The program waits for everything in ONE place, the Wait() in main(). A task that waits uses no computing time.
 */
#include <stdlib.h>
#include <devices/inputevent.h>
#include <devices/timer.h>
#include <graphics/gfxbase.h>
#include <graphics/displayinfo.h>
#include <intuition/intuitionbase.h>
#include <libraries/commodities.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>
#include <proto/commodities.h>
#include <proto/graphics.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <clib/alib_protos.h>
#include "common.h"

size_t __stack = 65536; /* vbcc: the startup code provides a stack of this size (the default of 4 KB is not enough) */
/* The Shell command "Version" searches for this text. */
const char version[] = "$VER: " GN_NAME " " GN_VERSION " (" GN_DATE ")";

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *CxBase, *IconBase;
struct Settings cfg;
LONG theme_by_name(const char *n);

#define EVT_HOTKEY 1 /* our number for the event "the hot key was pressed" */

/* ---- input ----
 * ATTENTION: watch_input() is not called by our program, but by input.device, for every single input event of the whole
 * system. It has to be extremely short and must not call DOS functions or wait - otherwise mouse and keyboard of the
 * entire Amiga would stand still. So it only sets variables and sends a signal; the main program does the rest.
 * "volatile" tells the compiler that these variables can change at any time from outside. */
static struct Task *mainTask;
static ULONG inputSig;            /* signal: the user is back */
static volatile LONG idleSeconds; /* seconds since the last input */
static volatile LONG moved;       /* pixels the mouse has moved since the saver started */
static volatile BOOL active;      /* the saver is on the screen */

static void watch_input(CxMsg *msg, CxObj *obj)
{
    struct InputEvent *ie = CxMsgData(msg);
    BOOL wake = FALSE;
    if (CxMsgType(msg) != CXM_IEVENT || !ie) return;
    switch (ie->ie_Class) {
    case IECLASS_RAWKEY:
        idleSeconds = 0;
        /* A key that is still held down (e.g. the one that started the saver) repeats: that is no new key press. */
        wake = !(ie->ie_Code & IECODE_UP_PREFIX) && !(ie->ie_Qualifier & IEQUALIFIER_REPEAT);
        break;
    case IECLASS_RAWMOUSE:
        if (ie->ie_Code == IECODE_NOBUTTON) {
            LONG dx = ie->ie_X, dy = ie->ie_Y;
            if (!dx && !dy) return;
            /* A bump against the table should not end the saver, therefore a minimum distance. */
            if (active) {
                moved += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
                wake = moved > 12;
            }
        } else
            wake = !(ie->ie_Code & IECODE_UP_PREFIX);
        idleSeconds = 0;
        break;
    case IECLASS_POINTERPOS:
        idleSeconds = 0;
        wake = TRUE;
        break;
    default: return;
    }
    if (active && wake && !stopView) {
        stopView = TRUE;
        Signal(mainTask, inputSig);
    }
}

/* ---- settings ----
 * ArgArrayInit() and its relatives (amiga.lib) read the settings from the tooltypes of the icon if the program was started
 * from the Workbench, and from the command line if it was started in a Shell. Both use the form KEY=VALUE. */
static STRPTR *tt;
static BOOL yes(const char *key, BOOL def)
{
    STRPTR v = ArgString((CONST_STRPTR *)tt, (STRPTR)key, def ? "YES" : "NO");
    return (BOOL)(ieq(v, "YES") || ieq(v, "ON") || ieq(v, "1") || ieq(v, "JA") || ieq(v, "TRUE"));
}
static LONG number(const char *key, LONG def, LONG lo, LONG hi)
{
    LONG v = ArgInt((CONST_STRPTR *)tt, (STRPTR)key, def);
    return v < lo ? lo : v > hi ? hi : v;
}
static void string(const char *key, char *out, LONG size, const char *def)
{
    scopy(out, ArgString((CONST_STRPTR *)tt, (STRPTR)key, (STRPTR)def), size);
}

static char popKey[80];
static LONG cxPri;
static BOOL now;  /* NOW=YES: show the picture immediately after the start */
static BOOL once; /* ONCE=YES: show it once and quit (for testing) */

/* reads all settings; out of range numbers are corrected */
static void read_settings(int argc, char **argv)
{
    char b[40];
    tt = (STRPTR *)ArgArrayInit(argc, (CONST_STRPTR *)argv);
    cfg.timeout = number("TIMEOUT", 5, 0, 1440);
    cfg.seconds = number("SECONDS", 20, 5, 600);
    cfg.refresh = number("REFRESH", 120, 15, 1440);
    cfg.maxAge = number("MAXAGE", 7, 0, 365);
    cfg.size = number("SIZE", 5, 1, 10);
    cfg.blackAfter = number("BLACKAFTER", 0, 0, 1440);
    cfg.qr = yes("QRCODE", TRUE);
    cfg.teaser = yes("TEASER", TRUE);
    cfg.status = yes("STATUSBAR", TRUE);
    cfg.circles = yes("CIRCLES", TRUE);
    cfg.fade = yes("FADE", TRUE);
    cfg.verify = yes("VERIFY", TRUE);
    now = yes("NOW", FALSE);
    once = yes("ONCE", FALSE);
    cxPri = number("CX_PRIORITY", 0, -127, 127);
    string("CX_POPKEY", popKey, sizeof popKey, "ctrl alt g");
    string("LANGUAGE", cfg.language, sizeof cfg.language, "");
    if (ieq(cfg.language, "auto")) cfg.language[0] = 0;
    string("NEWSLANG", cfg.newsLang, sizeof cfg.newsLang, "");
    string("FEEDS", cfg.feedFile, sizeof cfg.feedFile, GN_DIR "/feeds.txt");
    string("FONT", cfg.font, sizeof cfg.font, "CGTriumvirate");
    string("PROXY", cfg.proxy, sizeof cfg.proxy, "");
    string("LOG", cfg.log, sizeof cfg.log, "");
    string("THEME", b, sizeof b, "random");
    cfg.theme = theme_by_name(b);
    string("SCREENMODE", b, sizeof b, "");
    cfg.modeID = b[0] ? strtoul(b, NULL, 0) : INVALID_ID;
    ArgArrayDone();
}

/* ---- the saver on the screen ---- */
static struct Shown item;
static LONG shownFor;      /* seconds the current item has been visible */
static LONG secondsActive; /* seconds the saver has been running */
static LONG lastMinute;    /* to notice that the clock has to be redrawn */
static BOOL showsMessage;  /* a note is shown instead of news */
static BOOL isBlack;       /* BLACKAFTER has expired */
static ULONG fetchSig;     /* signal: the download has finished */
static LONG lastTry;       /* time of the last download attempt in minutes */

/* Shows the next item. Without news a note explains the reason: still loading, no TCP/IP stack, AmiSSL missing, ... */
static void next_item(void)
{
    shownFor = 0;
    if (news_pick(&item)) {
        showsMessage = FALSE;
        view_news(&item, FALSE);
    } else {
        LONG e = fetchRunning ? ERR_NONE : newsError;
        memset(&item, 0, sizeof item);
        scopy(item.title, T(T_WAIT_TITLE), sizeof item.title);
        scopy(item.text,
              T(fetchRunning       ? T_LOADING
                : e == ERR_NOTCP   ? T_E_NOTCP
                : e == ERR_NOSSL   ? T_E_NOSSL
                : e == ERR_NOFEEDS ? T_E_NOFEEDS
                : e == ERR_CONNECT ? T_E_CONNECT
                : e == ERR_CERT    ? T_E_CERT
                                   : T_NONEWS),
              sizeof item.text);
        if (!clock_is_set() && e == ERR_CERT) {
            sadd(item.text, " ", sizeof item.text);
            sadd(item.text, T(T_CLOCK), sizeof item.text);
        }
        showsMessage = TRUE;
        view_news(&item, TRUE);
    }
    lastMinute = now_minutes();
}

/* Starts a download if the news are older than REFRESH minutes. After errors it is tried again every 5 minutes. News are only
 * loaded while the saver is visible: nobody is served by traffic for news that are not read. */
static void maybe_fetch(void)
{
    LONG t = now_minutes();
    if (fetchRunning) return;
    if (newsUpdated && t >= newsUpdated && t - newsUpdated < cfg.refresh && !newsError) return;
    if (lastTry && t >= lastTry && t - lastTry < (newsError ? 5 : cfg.refresh))
        return; /* after errors every 5 minutes */
    lastTry = t;
    news_start_fetch(mainTask, fetchSig);
}

/* the picture appears */
static void saver_start(void)
{
    if (active) return;
    moved = 0;
    stopView = FALSE;
    if (!view_open()) {
        idleSeconds = 0;
        return;
    }
    secondsActive = 0;
    isBlack = FALSE;
    active = TRUE;
    maybe_fetch();
    next_item();
}

/* the picture disappears; the program keeps running and waits for the next idle period */
static void saver_stop(void)
{
    if (!active) return;
    active = FALSE;
    view_close();
    idleSeconds = 0;
    stopView = FALSE;
}

/* called once per second while the picture is visible */
static void saver_second(void)
{
    secondsActive++;
    if (isBlack) return;
    if (cfg.blackAfter && secondsActive >= cfg.blackAfter * 60) {
        isBlack = TRUE;
        view_black();
        return;
    }
    maybe_fetch();
    shownFor++;
    if (shownFor >= cfg.seconds)
        next_item();
    else {
        if (!showsMessage) view_progress(shownFor, cfg.seconds);
        if (now_minutes() != lastMinute) {
            lastMinute = now_minutes();
            view_status();
        }
    }
}

/* Opens everything, waits for events, closes everything. If something fails, "goto out" jumps to the end, where only
 * what has actually been opened is closed again. argc is 0 when the program is started from the Workbench. */
int main(int argc, char **argv)
{
    struct MsgPort *cxPort = NULL, *tPort = NULL;
    struct timerequest *tr = NULL;
    struct NewBroker nb;
    CxObj *broker = NULL, *f, *watch;
    BYTE fs = -1, is = -1;
    LONG err = 0, rc = RETURN_FAIL;
    BOOL run = TRUE, enabled = TRUE, timerOn = FALSE;
    APTR oldWin = ((struct Process *)FindTask(NULL))->pr_WindowPtr;

    mainTask = FindTask(NULL);
    ((struct Process *)mainTask)->pr_WindowPtr = (APTR)-1; /* no "please insert volume" */
    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 40);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 40);
    CxBase = OpenLibrary("commodities.library", 37);
    IconBase = OpenLibrary("icon.library", 37);
    if (!IntuitionBase || !GfxBase || !CxBase || !IconBase) goto out;

    read_settings(argc, argv);
    if (!(cxPort = CreateMsgPort()) || !(tPort = CreateMsgPort())) goto out;
    if ((fs = AllocSignal(-1)) < 0 || (is = AllocSignal(-1)) < 0) goto out;
    fetchSig = 1UL << fs;
    inputSig = 1UL << is;

    /* Register as a commodity. NBU_UNIQUE: only one copy may run. NBU_NOTIFY: if the user starts the program a second time,
     * the first copy receives CXCMD_UNIQUE and shows the picture. */
    memset(&nb, 0, sizeof nb);
    nb.nb_Version = NB_VERSION;
    nb.nb_Name = GN_NAME;
    nb.nb_Title = "GoodNews " GN_VERSION " \xA9 2026 Markus Debus";
    nb.nb_Descr = "Screen saver with positive news";
    nb.nb_Unique = NBU_UNIQUE | NBU_NOTIFY;
    nb.nb_Flags = COF_SHOW_HIDE; /* "Show interface" in Exchange = start now */
    nb.nb_Pri = cxPri;
    nb.nb_Port = cxPort;
    if (!(broker = CxBroker(&nb, &err))) {
        rc = err == CBERR_DUP ? RETURN_OK : RETURN_FAIL;
        goto out;
    } /* a second start = start now */
    /* Hot key: filter -> report to our port -> and swallow the event, so that no other program sees it. */
    if ((f = CxFilter(popKey))) {
        AttachCxObj(broker, f);
        AttachCxObj(f, CxSender(cxPort, EVT_HOTKEY));
        AttachCxObj(f, CxTranslate(NULL));
    }
    /* All other events run past watch_input(). */
    if ((watch = CxCustom(watch_input, 0))) AttachCxObj(broker, watch);
    if (!watch || CxObjError(broker)) goto out;

    if (!(tr = (struct timerequest *)CreateIORequest(tPort, sizeof *tr)) ||
        OpenDevice("timer.device", UNIT_VBLANK, (struct IORequest *)tr, 0))
        goto out;
    timerOn = TRUE;

    lang_init();
    news_init();
    logmsg("%s started, language %s, %ld news in the cache", (ULONG)(GN_NAME " " GN_VERSION), (ULONG)langCode,
           news ? news->count : 0);
    ActivateCxObj(broker, TRUE);
    tr->tr_node.io_Command = TR_ADDREQUEST;
    tr->tr_time.tv_secs = 1;
    tr->tr_time.tv_micro = 0;
    SendIO((struct IORequest *)tr);
    if (now || once) saver_start();
    rc = RETURN_OK;

    /* ---- main loop: sleep until something happens ---- */
    while (run) {
        ULONG sig = Wait(1UL << cxPort->mp_SigBit | 1UL << tPort->mp_SigBit | fetchSig | inputSig | SIGBREAKF_CTRL_C);
        CxMsg *m;
        /* messages from commodities.library: hot key, or a command from Exchange */
        while ((m = (CxMsg *)GetMsg(cxPort))) {
            ULONG type = CxMsgType(m);
            LONG id = CxMsgID(m);
            ReplyMsg((struct Message *)m);
            if (type == CXM_IEVENT) {
                if (id == EVT_HOTKEY && !active) {
                    saver_start();
                }
            } else if (type == CXM_COMMAND)
                switch (id) {
                case CXCMD_DISABLE:
                    ActivateCxObj(broker, FALSE);
                    enabled = FALSE;
                    break;
                case CXCMD_ENABLE:
                    ActivateCxObj(broker, TRUE);
                    enabled = TRUE;
                    idleSeconds = 0;
                    break;
                case CXCMD_UNIQUE:
                case CXCMD_APPEAR:
                    if (enabled) saver_start();
                    break;
                case CXCMD_DISAPPEAR: saver_stop(); break;
                case CXCMD_KILL: run = FALSE; break;
                }
        }
        if (sig & SIGBREAKF_CTRL_C) run = FALSE;
        if (stopView && active) {
            saver_stop();
            if (once) run = FALSE;
        }
        if (sig & fetchSig && active && !isBlack) { /* download finished */
            if (showsMessage)
                next_item();
            else
                view_status();
        }
        /* one second has passed: order the next one first, then do the work */
        if (CheckIO((struct IORequest *)tr)) {
            WaitIO((struct IORequest *)tr);
            tr->tr_node.io_Command = TR_ADDREQUEST;
            tr->tr_time.tv_secs = 1;
            tr->tr_time.tv_micro = 0;
            SendIO((struct IORequest *)tr);
            if (active)
                saver_second();
            else if (enabled && cfg.timeout && ++idleSeconds >= cfg.timeout * 60)
                saver_start();
        }
    }
    saver_stop();
out:
    if (broker) DeleteCxObjAll(broker);
    if (timerOn) {
        if (!CheckIO((struct IORequest *)tr)) AbortIO((struct IORequest *)tr);
        WaitIO((struct IORequest *)tr);
        news_exit();
        lang_exit();
        CloseDevice((struct IORequest *)tr);
    }
    if (tr) DeleteIORequest((struct IORequest *)tr);
    if (tPort) DeleteMsgPort(tPort);
    if (cxPort) {
        struct Message *m;
        while ((m = GetMsg(cxPort)))
            ReplyMsg(m);
        DeleteMsgPort(cxPort);
    }
    if (fs >= 0) FreeSignal(fs);
    if (is >= 0) FreeSignal(is);
    if (IconBase) CloseLibrary(IconBase);
    if (CxBase) CloseLibrary(CxBase);
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    ((struct Process *)mainTask)->pr_WindowPtr = oldWin;
    return rc;
}

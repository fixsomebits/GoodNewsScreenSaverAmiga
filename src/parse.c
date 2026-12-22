/* GoodNews ScreenSaver for AmigaOS - RSS/Atom parser
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A feed is an XML file with a list of news. The two common formats:
 *
 *      RSS                                         Atom
 *      <rss> ... <item>                            <feed> ... <entry>
 *        <title>Headline</title>                     <title>Headline</title>
 *        <link>https://...</link>                    <link href="https://..."/>
 *        <description>Teaser</description>           <summary>Teaser</summary>
 *        <pubDate>Tue, 22 Dec 2026 ...</pubDate>     <updated>2026-12-22T19:54:00+01:00</updated>
 *      </item>                                     </entry>
 *
 * This is no complete XML parser. It searches only for these elements - this is short, fast and does not stumble over
 * the many feeds that are not quite correct.
 *
 * The texts go through two stages, because the teaser is usually HTML packed into XML:
 *
 *      &lt;p&gt;Caf&amp;eacute;&lt;/p&gt;   --xml_decode()-->   <p>Caf&eacute;</p>   --html_to_text()-->   Cafe (with accent)
 *
 * CHARACTER SET: feeds use UTF-8, the Amiga uses Latin-1. Internally the texts are in Windows-1252, i.e. Latin-1 plus
 * typographic quotes, dashes and the euro sign in the otherwise unused range 0x80..0x9F.
 */
#include <stdlib.h>
#include "common.h"

/* Unicode values of the characters 0x80..0x9F of Windows-1252, 0 = not used */
const UWORD cp1252[32] = {0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                          0x2039, 0x0152, 0,      0x017D, 0,      0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                          0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178};

/* The letters U+0100..U+017F (Polish, Czech, Turkish, ...) do not exist in Latin-1: use them without accents. */
/* clang-format off */
static const char latinA[] =
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
/* clang-format on */

/* Converts a Unicode value to our character set. Result 0: leave the character out (emoji, invisible characters). */
static int to_internal(ULONG c)
{
    int i;
    if (c == 9 || c == 10 || c == 13) return ' ';
    if (c < 32) return 0;
    if (c < 0x80) return c;
    if (c < 0xA0) return cp1252[c - 0x80] ? c : 0; /* wrongly declared Windows-1252 */
    if (c == 0xA0) return ' ';
    if (c == 0xAD) return 0;
    if (c < 0x100) return c;
    for (i = 0; i < 32; i++)
        if (cp1252[i] == c) return 0x80 + i;
    if (c < 0x180) return latinA[c - 0x100];
    if (c == 0x218 || c == 0x21A) return c == 0x218 ? 'S' : 'T';
    if (c == 0x219 || c == 0x21B) return c == 0x219 ? 's' : 't';
    if (c >= 0x2000 && c <= 0x200A || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0x2028 || c == 0x2029)
        return ' ';
    if (c == 0x2010 || c == 0x2011) return '-';
    if (c == 0x2012 || c == 0x2015) return 0x96;
    if (c == 0x2212) return '-';
    if (c >= 0x2080 && c <= 0x2089) return '0' + c - 0x2080; /* subscript digits: CO2 */
    if (c == 0x2032) return '\'';
    if (c == 0x201F) return 0x93;
    if (c >= 0x300 && c <= 0x36F) return 0; /* combining accents */
    if (c >= 0x200B && c <= 0x200F || c == 0xFEFF || c >= 0xFE00 && c <= 0xFE0F) return 0;
    if (c >= 0x2190 && c <= 0x2BFF || c >= 0xE000) return 0; /* symbols, emoji */
    return '?';
}

/* clang-format off */
static const struct { const char *n; UWORD u; } entities[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' },
    { "auml", 0xE4 }, { "ouml", 0xF6 }, { "uuml", 0xFC }, { "Auml", 0xC4 }, { "Ouml", 0xD6 }, { "Uuml", 0xDC }, { "szlig", 0xDF },
    { "eacute", 0xE9 }, { "egrave", 0xE8 }, { "ecirc", 0xEA }, { "euml", 0xEB }, { "Eacute", 0xC9 }, { "agrave", 0xE0 }, { "aacute", 0xE1 },
    { "acirc", 0xE2 }, { "atilde", 0xE3 }, { "ccedil", 0xE7 }, { "iacute", 0xED }, { "icirc", 0xEE }, { "iuml", 0xEF }, { "ntilde", 0xF1 },
    { "oacute", 0xF3 }, { "ocirc", 0xF4 }, { "otilde", 0xF5 }, { "ugrave", 0xF9 }, { "uacute", 0xFA }, { "igrave", 0xEC }, { "ograve", 0xF2 },
    { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "hellip", 0x2026 }, { "bdquo", 0x201E }, { "ldquo", 0x201C }, { "rdquo", 0x201D },
    { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "sbquo", 0x201A }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "euro", 0x20AC },
    { "bull", 0x2022 }, { "middot", 0xB7 }, { "copy", 0xA9 }, { "reg", 0xAE }, { "trade", 0x2122 }, { "deg", 0xB0 }, { "shy", 0xAD },
    { "sect", 0xA7 }, { "iexcl", 0xA1 }, { "iquest", 0xBF }, { "ordf", 0xAA }, { "ordm", 0xBA } };
/* clang-format on */

/* reads an entity at *s ('&'); returns the Unicode value and advances, or 0 if it is none */
static ULONG entity(const char **s, const char *e)
{
    const char *p = *s + 1, *q;
    LONG n, i;
    ULONG c;
    for (q = p; q < e && q - p < 10 && *q != ';'; q++)
        if (*q == '&' || *q == ' ' || *q == '<') return 0;
    if (q >= e || *q != ';') return 0;
    if (*p == '#') {
        c = (p[1] | 32) == 'x' ? strtoul(p + 2, NULL, 16) : strtoul(p + 1, NULL, 10);
        *s = q + 1;
        return c ? c : ' ';
    }
    n = q - p;
    for (i = 0; i < (LONG)(sizeof entities / sizeof entities[0]); i++)
        if (!strncmp(p, entities[i].n, n) && !entities[i].n[n]) {
            *s = q + 1;
            return entities[i].u;
        }
    return 0;
}

/* writes a Unicode value as UTF-8 (1 to 4 bytes) and returns the new write position */
static char *put_utf8(char *o, ULONG c)
{
    if (c < 0x80)
        *o++ = c;
    else if (c < 0x800) {
        *o++ = 0xC0 | (c >> 6);
        *o++ = 0x80 | (c & 63);
    } else if (c < 0x10000) {
        *o++ = 0xE0 | (c >> 12);
        *o++ = 0x80 | ((c >> 6) & 63);
        *o++ = 0x80 | (c & 63);
    } else {
        *o++ = 0xF0 | ((c >> 18) & 7);
        *o++ = 0x80 | ((c >> 12) & 63);
        *o++ = 0x80 | ((c >> 6) & 63);
        *o++ = 0x80 | (c & 63);
    }
    return o;
}

/* Reads the next character as Unicode and advances. In UTF-8 the first byte tells how many bytes belong together:
 * 110xxxxx = 2, 1110xxxx = 3, 11110xxx = 4; the following ones look like 10xxxxxx and carry 6 bits each. */
static ULONG get_char(const char **s, const char *e, BOOL utf8)
{
    const UBYTE *p = (const UBYTE *)*s;
    LONG left = e - *s;
    ULONG c = p[0];
    if (utf8 && c >= 0xC2) {
        if (c < 0xE0 && left > 1 && (p[1] & 0xC0) == 0x80) {
            *s += 2;
            return ((c & 31) << 6) | (p[1] & 63);
        }
        if (c >= 0xE0 && c < 0xF0 && left > 2 && (p[1] & 0xC0) == 0x80) {
            *s += 3;
            return ((c & 15) << 12) | ((p[1] & 63) << 6) | (p[2] & 63);
        }
        if (c >= 0xF0 && left > 3) {
            *s += 4;
            return ((c & 7) << 18) | ((p[1] & 63) << 12) | ((p[2] & 63) << 6) | (p[3] & 63);
        }
    }
    *s += 1;
    return c;
}

/* Stage 1, XML: resolves entities (&lt; -> <) and removes the frame of CDATA sections, whose content is taken over
 * literally. Works in place, because the result is never longer than the source. */
static void xml_decode(char *t, BOOL utf8)
{
    const char *s = t, *e = t + strlen(t);
    char *o = t;
    BOOL cdata = FALSE;
    while (s < e) {
        ULONG c;
        if (!cdata && !strncmp(s, "<![CDATA[", 9)) {
            cdata = TRUE;
            s += 9;
            continue;
        }
        if (cdata && !strncmp(s, "]]>", 3)) {
            cdata = FALSE;
            s += 3;
            continue;
        }
        if (!cdata && *s == '&' && (c = entity(&s, e))) {
            o = put_utf8(o, c);
            continue;
        }
        *o++ = *s++;
    }
    *o = 0;
}

/* Does a tag with this name begin here (behind the "<")? */
static BOOL tag_is(const char *s, const char *name)
{
    LONG n = strlen(name), i;
    for (i = 0; i < n; i++)
        if ((s[i] | 32) != name[i]) return FALSE;
    return s[n] == '>' || s[n] == ' ' || s[n] == '\n' || s[n] == '/' || s[n] == '\t' || s[n] == '\r';
}

/* Stage 2, HTML: removes the tags, resolves the entities, converts the characters and joins multiple spaces and line
 * breaks to one space. The content of scripts, styles and picture captions is skipped completely. */
static void html_to_text(char *d, LONG size, const char *s, BOOL utf8)
{
    const char *e = s + strlen(s);
    LONG n = 0;
    BOOL space = TRUE;
    while (s < e && n < size - 1) {
        ULONG c;
        int k;
        if (*s == '<' && s + 1 < e && ((s[1] | 32) >= 'a' && (s[1] | 32) <= 'z' || s[1] == '/' || s[1] == '!')) {
            const char *stop = NULL;
            if (tag_is(s + 1, "script"))
                stop = "</script";
            else if (tag_is(s + 1, "style"))
                stop = "</style";
            else if (tag_is(s + 1, "figcaption"))
                stop = "</figcaption";
            if (stop) {
                const char *q = strstr(s, stop);
                if (q) s = q;
            }
            while (s < e && *s != '>')
                s++;
            s++;
            c = ' ';
        } else if (!(*s == '&' && (c = entity(&s, e))))
            c = get_char(&s, e, utf8);
        if (!(k = to_internal(c))) continue;
        if (k == ' ') {
            if (space) continue;
            space = TRUE;
        } else
            space = FALSE;
        d[n++] = k;
    }
    while (n && d[n - 1] == ' ')
        n--;
    d[n] = 0;
}

/* shortens a text at a word boundary and adds "..." */
static void clip(char *t, LONG max)
{
    LONG n = strlen(t);
    if (n <= max) return;
    n = max - 2;
    while (n > max / 2 && t[n] != ' ')
        n--;
    while (n > 0 && (t[n - 1] == ' ' || t[n - 1] == ',' || t[n - 1] == '.'))
        n--;
    t[n] = (char)0x85;
    t[n + 1] = 0;
}

/* ---- dates ---- */
/* Number of days since 1.1.1978, the first day of AmigaDOS. cum[] = days before the beginning of each month. The simple
 * rule for leap years (every 4 years) is correct until 2099. */
static LONG days_from_1978(LONG y, LONG m, LONG d)
{
    static const UWORD cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    LONG n = (y - 1978) * 365 + (y - 1977) / 4 + cum[m - 1] + d - 1;
    if (m > 2 && !(y & 3)) n++;
    return n;
}

/* reads a number and advances */
static LONG num(const char **s)
{
    LONG v = 0;
    while (**s >= '0' && **s <= '9')
        v = v * 10 + *(*s)++ - '0';
    return v;
}

/* Understands the date formats of RSS and Atom (see above). Result: minutes since 1.1.1978 in UTC, 0 = unreadable. */
static LONG parse_date(const char *s)
{
    static const char mon[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    LONG y, m = 0, d, hh = 0, mm = 0, off = 0, i;
    while (*s && (*s < '0' || *s > '9'))
        s++;
    if (!*s) return 0;
    d = num(&s);
    if (*s == '-' && d > 1900) { /* 2026-12-22T19:54:00+01:00 */
        y = d;
        s++;
        m = num(&s);
        if (*s) s++;
        d = num(&s);
        if (*s) s++;
    } else { /* Tue, 22 Dec 2026 19:54:00 +0100 */
        while (*s == ' ' || *s == '-')
            s++;
        for (i = 0; i < 12; i++)
            if ((s[0] | 32) == mon[i * 3] && (s[1] | 32) == mon[i * 3 + 1] && (s[2] | 32) == mon[i * 3 + 2])
                m = i + 1;
        while (*s && *s != ' ' && *s != '-')
            s++;
        while (*s == ' ' || *s == '-')
            s++;
        y = num(&s);
        if (y < 100) y += 2000;
        while (*s == ' ')
            s++;
    }
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1990 || y > 2090) return 0;
    if (*s >= '0' && *s <= '9') {
        hh = num(&s);
        if (*s == ':') {
            s++;
            mm = num(&s);
        }
    }
    /* time zone: +0100, +01:00, Z, GMT or an abbreviation */
    while (*s && *s != '+' && *s != '-' && *s != 'E' && *s != 'P' && *s != 'C' && *s != 'M')
        s++;
    if (*s == '+' || *s == '-') {
        LONG sg = *s++ == '-' ? -1 : 1, h = 0, k;
        for (k = 0; k < 2 && *s >= '0' && *s <= '9'; k++)
            h = h * 10 + *s++ - '0';
        if (*s == ':') s++;
        off = sg * (h * 60 + num(&s));
    } else if (!strncmp(s, "CET", 3))
        off = 60;
    else if (!strncmp(s, "CEST", 4))
        off = 120;
    else if (!strncmp(s, "EST", 3))
        off = -300;
    else if (!strncmp(s, "EDT", 3))
        off = -240;
    else if (!strncmp(s, "PST", 3))
        off = -480;
    else if (!strncmp(s, "PDT", 3))
        off = -420;
    return days_from_1978(y, m, d) * 1440 + hh * 60 + mm - off;
}

/* ---- elements ---- */

/* Returns the content of the first element <name ...>...</name> as a new string (free with FreeVec) or NULL. */
static char *element(const char *item, const char *name)
{
    const char *p = item, *b, *e;
    char *r, close[32];
    LONG n = strlen(name);
    fmt(close, "</%s>", name);
    while ((p = strchr(p, '<'))) {
        p++;
        if (strncmp(p, name, n) || !(p[n] == '>' || p[n] == ' ' || p[n] == '\t' || p[n] == '\n' || p[n] == '\r'))
            continue;
        if (!(b = strchr(p, '>'))) return NULL;
        if (b[-1] == '/') continue; /* empty element */
        b++;
        if (!(e = strstr(b, close))) return NULL;
        if (!(r = AllocVec(e - b + 1, MEMF_ANY))) return NULL;
        CopyMem((APTR)b, r, e - b);
        r[e - b] = 0;
        return r;
    }
    return NULL;
}

/* reads an element and runs it through both stages; FALSE if it does not exist or is empty */
static BOOL text_element(char *d, LONG size, const char *item, const char *name, BOOL utf8)
{
    char *t = element(item, name);
    d[0] = 0;
    if (!t) return FALSE;
    xml_decode(t, utf8);
    html_to_text(d, size, t, utf8);
    FreeVec(t);
    return d[0] != 0;
}

static LONG date_element(const char *item, const char *name)
{
    char *t = element(item, name);
    LONG r = 0;
    if (t) {
        r = parse_date(t);
        FreeVec(t);
    }
    return r;
}

/* Atom: <link rel="alternate" href="..."/>. There may be several links; "alternate" (or none) is the article itself. */
static void atom_link(char *d, LONG size, const char *item)
{
    const char *p = item, *q, *e;
    d[0] = 0;
    while ((p = strstr(p, "<link"))) {
        char quote;
        p += 5;
        if (!(e = strchr(p, '>')) || !(q = strstr(p, "href=")) || q > e) continue;
        if ((q = q + 5, quote = *q++, quote != '"' && quote != '\'')) continue;
        {
            const char *rel = strstr(p, "rel=");
            BOOL alt = !rel || rel > e || !strncmp(rel + 5, "alternate", 9);
            if (alt || !d[0]) {
                LONG n = 0;
                while (n < size - 1 && q[n] && q[n] != quote) {
                    d[n] = q[n];
                    n++;
                }
                d[n] = 0;
                xml_decode(d, TRUE);
            }
            if (alt) return;
        }
        p = e;
    }
}

/* Removes advertising at the end: WordPress adds "Der Beitrag ... erschien zuerst auf ..." / "The post ... appeared first on ..." */
static void cut_footer(char *t)
{
    static const char *const a[] = {"Der Beitrag ",
                                    "The post ",
                                    "L\x92"
                                    "article ",
                                    "L'articolo ",
                                    "La entrada ",
                                    "O post ",
                                    "Het bericht "};
    int i;
    char *p, *last;
    for (i = 0; i < (int)(sizeof a / sizeof a[0]); i++) {
        for (last = NULL, p = t; (p = strstr(p, a[i])); p++)
            last = p;
        if (last && last > t &&
            (strstr(last, "erschien zuerst") || strstr(last, "appeared first") || strstr(last, "est apparu") ||
             strstr(last, "proviene da") || strstr(last, "aparece primero") || strstr(last, "se public") ||
             strstr(last, "apareceu primeiro") || strstr(last, "verscheen eerst"))) {
            while (last > t && last[-1] == ' ')
                last--;
            *last = 0;
            return;
        }
    }
}

/* Reads a complete feed and adds its news to the store. Returns the number of news added, or -1 if the data is no feed
 * (e.g. an HTML error page). "source" is the name shown above the headline. */
LONG parse_feed(struct NewsStore *s, char *data, LONG len, const char *source)
{
    char *p = data, *work, *e, save;
    LONG added = 0;
    BOOL utf8 = TRUE, atom;
    const char *open, *close;

    if ((e = strstr(data, "?>")) && e - data < 200) { /* <?xml ... encoding="..."?> */
        *e = 0;
        for (p = data; *p; p++)
            if (!strncmp(p, "encoding=", 9) && ((p[10] | 32) == 'i' || (p[10] | 32) == 'w')) utf8 = FALSE;
        *e = '?';
        p = data;
    }
    if (strstr(data, "<rss") || strstr(data, "<rdf:RDF"))
        atom = FALSE;
    else if (strstr(data, "<feed"))
        atom = TRUE;
    else
        return -1;
    open = atom ? "<entry" : "<item";
    close = atom ? "</entry>" : "</item>";
    if (!(work = AllocVec(4096, MEMF_ANY))) return 0;

    while (added < 60 && !fetchAbort && (p = strstr(p, open))) {
        char *title = work, *text = work + 512, *link = work + 3072;
        LONG date;
        LONG c = p[strlen(open)];
        if (c != '>' && c != ' ' && c != '\n' && c != '\r' && c != '\t') {
            p++;
            continue;
        } /* <items> */
        if (!(e = strstr(p, close))) break;
        /* put an end mark behind this item, so that no search can run into the next one */
        save = *e;
        *e = 0;
        text_element(title, 512, p, "title", utf8);
        if (!text_element(text, 2400, p, atom ? "summary" : "description", utf8))
            if (!text_element(text, 2400, p, "content", utf8)) text_element(text, 2400, p, "content:encoded", utf8);
        link[0] = 0;
        if (atom)
            atom_link(link, 1000, p);
        else
            text_element(link, 1000, p, "link", utf8);
        date = date_element(p, "pubDate");
        if (!date) date = date_element(p, "dc:date");
        if (!date) date = date_element(p, "published");
        if (!date) date = date_element(p, "updated");
        cut_footer(text);
        clip(title, 240);
        clip(text, 600);
        *e = save;
        p = e;
        if (strlen(link) > 300) link[0] = 0;
        if (title[0] && strlen(text) >= 40) { /* only a headline: skip, like the Windows version */
            if (cfg.maxAge && date && clock_is_set() && now_minutes() - gmt_offset() - date > cfg.maxAge * 1440)
                continue;
            if (store_add(s, title, text, link, source, date)) added++;
        }
    }
    FreeVec(work);
    return added;
}

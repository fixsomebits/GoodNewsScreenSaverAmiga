/* GoodNews ScreenSaver for AmigaOS - http/https download (bsdsocket.library, AmiSSL)
 * Copyright (c) 2026 Markus Debus
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Everything in this file is called by the download process only: the library bases of bsdsocket.library and AmiSSL
 * belong to the process that has opened them and must not be used by another one.
 *
 * net_get()  -> follows redirections, calls for each address
 *   get_once()  -> split_url()     https://host:port/path
 *                  tcp_connect()   connection via the TCP/IP stack (Roadshow, Miami, AmiTCP, UAE, ...)
 *                  ssl_open()      encryption via AmiSSL (OpenSSL as an Amiga library)
 *                  send request, receive answer, separate header and content
 */
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <proto/bsdsocket.h>
#include <proto/amissl.h>
#include <proto/amisslmaster.h>
#include <amissl/amissl.h>
#include <amissl/tags.h>
#include <libraries/amisslmaster.h>
#include <stdlib.h>
#include "common.h"

#define MAX_FEED (1024 * 1024) /* larger answers are cut off */
#define BLOCK    32768

struct Library *SocketBase, *AmiSSLMasterBase, *AmiSSLBase, *AmiSSLExtBase;
static SSL_CTX *ctx; /* settings and certificates that are common to all encrypted connections */
static int netErrno;
LONG netHttpStatus; /* status of the last answer: 200 = OK, 404 = not found, ... (for the log) */

LONG net_open(void)
{
    if (!(SocketBase = OpenLibrary("bsdsocket.library", 4))) return ERR_NOTCP;
    return ERR_NONE;
}

/* Opens AmiSSL when the first https address comes along. Whoever only uses http feeds does not need AmiSSL.
 * The certificates of the certification authorities come from the drawer AmiSSL:Certs. */
static BOOL ssl_open(void)
{
    if (ctx) return TRUE;
    if (!AmiSSLMasterBase && !(AmiSSLMasterBase = OpenLibrary("amisslmaster.library", AMISSLMASTER_MIN_VERSION)))
        return FALSE;
    if (!AmiSSLBase) {
        if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION, AmiSSL_UsesOpenSSLStructs, FALSE, AmiSSL_GetAmiSSLBase,
                           (ULONG)&AmiSSLBase, AmiSSL_GetAmiSSLExtBase, (ULONG)&AmiSSLExtBase, AmiSSL_SocketBase,
                           (ULONG)SocketBase, AmiSSL_ErrNoPtr, (ULONG)&netErrno, TAG_DONE) != 0) {
            AmiSSLBase = NULL;
            return FALSE;
        }
    }
    OPENSSL_init_ssl(OPENSSL_INIT_SSL_DEFAULT | OPENSSL_INIT_ADD_ALL_CIPHERS | OPENSSL_INIT_ADD_ALL_DIGESTS, NULL);
    if (!(ctx = SSL_CTX_new(TLS_client_method()))) return FALSE;
    SSL_CTX_set_default_verify_paths(ctx);
    SSL_CTX_set_verify(ctx, cfg.verify ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, NULL);
    /* Many Amigas have no battery backed clock. The certificate chain and the host name are still checked,
     * only the validity period cannot be judged before the clock has been set. */
    if (!clock_is_set()) X509_VERIFY_PARAM_set_flags(SSL_CTX_get0_param(ctx), X509_V_FLAG_NO_CHECK_TIME);
    return TRUE;
}

/* releases everything in the opposite order */
void net_close(void)
{
    if (ctx) SSL_CTX_free(ctx);
    ctx = NULL;
    if (AmiSSLBase) CloseAmiSSL();
    AmiSSLBase = AmiSSLExtBase = NULL;
    if (AmiSSLMasterBase) CloseLibrary(AmiSSLMasterBase);
    AmiSSLMasterBase = NULL;
    if (SocketBase) CloseLibrary(SocketBase);
    SocketBase = NULL;
}

struct Url {
    BOOL https;
    char host[128];
    LONG port;
    const char *path;
};

/* takes an address apart; FALSE if it is neither http:// nor https:// */
static BOOL split_url(const char *url, struct Url *u)
{
    const char *p, *e;
    char *c;
    LONG n;
    if (!strncmp(url, "https://", 8)) {
        u->https = TRUE;
        p = url + 8;
    } else if (!strncmp(url, "http://", 7)) {
        u->https = FALSE;
        p = url + 7;
    } else
        return FALSE;
    for (e = p; *e && *e != '/' && *e != '?'; e++)
        ;
    n = e - p;
    if (n < 1 || n >= (LONG)sizeof u->host) return FALSE;
    memcpy(u->host, p, n);
    u->host[n] = 0;
    u->port = u->https ? 443 : 80;
    if ((c = strchr(u->host, ':'))) {
        *c = 0;
        u->port = atol(c + 1);
    }
    u->path = *e == '/' ? e : "/";
    return TRUE;
}

/* Resolves the host name and connects. Returns the socket or -1. The time limits of 20 seconds make sure that a server
 * that does not answer cannot block the update forever. */
static LONG tcp_connect(const char *host, LONG port)
{
    struct hostent *h;
    struct sockaddr_in sa;
    struct timeval tv;
    LONG s;
    if (!(h = gethostbyname((STRPTR)host))) return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_len = sizeof sa;
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    memcpy(&sa.sin_addr, h->h_addr, 4);
    if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) return -1;
    memset(&tv, 0, sizeof tv);
    *(LONG *)&tv = 20; /* seconds; the field has different names in the various SDKs */
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
        CloseSocket(s);
        return -1;
    }
    return s;
}

/* sends n bytes, encrypted if ssl is set; send() may take only a part at a time */
static BOOL send_all(LONG s, SSL *ssl, const char *p, LONG n)
{
    while (n > 0) {
        LONG r = ssl ? SSL_write(ssl, p, n) : send(s, (APTR)p, n, 0);
        if (r <= 0) return FALSE;
        p += r;
        n -= r;
    }
    return TRUE;
}

/* Searches a line like "Location: ..." in the header of the answer (upper/lower case does not matter) and copies its
 * value to out. NULL if there is no such line. The header block has to end with a 0 byte. */
static char *header(char *h, const char *name, char *out, LONG size)
{
    LONG n = strlen(name), i;
    char *p = h;
    while ((p = strchr(p, '\n'))) {
        p++;
        for (i = 0; i < n && (p[i] | 32) == (name[i] | 32); i++)
            ;
        if (i == n && p[n] == ':') {
            p += n + 1;
            while (*p == ' ')
                p++;
            for (i = 0; i < size - 1 && p[i] && p[i] != '\r' && p[i] != '\n'; i++)
                out[i] = p[i];
            out[i] = 0;
            return out;
        }
    }
    return NULL;
}

/* Some servers send the content in pieces ("chunked"): length in hexadecimal digits, line end, data, line end, ... until
 * a piece has the length 0. Joins the pieces in place and returns the new length. */
static LONG unchunk(char *d, LONG len)
{
    char *s = d, *o = d, *end = d + len;
    while (s < end) {
        LONG n = strtol(s, &s, 16);
        while (s < end && *s != '\n')
            s++;
        s++;
        if (n <= 0 || s >= end) break;
        if (n > end - s) n = end - s;
        memmove(o, s, n);
        o += n;
        s += n;
        while (s < end && (*s == '\r' || *s == '\n'))
            s++;
    }
    *o = 0;
    return o - d;
}

/* Loads one address. Results:
 *   ERR_NONE and *data set     -> content; the caller frees it with FreeVec()
 *   ERR_NONE and location set  -> the server refers to another address
 *   ERR_...                    -> failed
 * All errors jump to "done", where everything is released that has been opened up to then. */
static LONG get_once(const char *url, char **data, LONG *len, char *location, LONG locsize)
{
    struct Url u;
    char *req = NULL, *buf = NULL, *body, tmp[80];
    LONG s = -1, err = ERR_CONNECT, have = 0, size = 0, n;
    BOOL viaProxy = cfg.proxy[0] != 0;
    SSL *ssl = NULL;

    location[0] = 0;
    netHttpStatus = 0;
    if (!split_url(url, &u)) return ERR_HTTP;
    if (u.https && !ssl_open()) return ERR_NOSSL;
    if (!(req = AllocVec(2048, MEMF_ANY))) return ERR_MEMORY;

    /* 1. connection to the server or to the proxy */
    if (viaProxy) {
        char ph[80], *c;
        scopy(ph, cfg.proxy, sizeof ph);
        if ((c = strchr(ph, ':'))) *c = 0;
        s = tcp_connect(ph, c ? atol(c + 1) : 8080);
    } else
        s = tcp_connect(u.host, u.port);
    if (s < 0) goto done;

    /* 2. encryption; behind a proxy, it first has to open a "tunnel" to the server */
    if (u.https) {
        if (viaProxy) {
            fmt(req, "CONNECT %s:%ld HTTP/1.1\r\nHost: %s:%ld\r\n\r\n", u.host, u.port, u.host, u.port);
            if (!send_all(s, NULL, req, strlen(req))) goto done;
            for (n = 0; n < 2000; n++) { /* read the answer up to the empty line */
                if (recv(s, req + n, 1, 0) != 1) goto done;
                if (n >= 3 && !memcmp(req + n - 3, "\r\n\r\n", 4)) break;
            }
            if (n < 12 || memcmp(req + 9, "200", 3)) goto done;
        }
        if (!(ssl = SSL_new(ctx))) {
            err = ERR_MEMORY;
            goto done;
        }
        SSL_set_fd(ssl, s);
        SSL_set_tlsext_host_name(ssl, u.host); /* one server often hosts many domains: which one do we want? */
        if (cfg.verify && !SSL_set1_dnsname(ssl, u.host)) goto done;
        if (SSL_connect(ssl) != 1) {
            LONG v = SSL_get_verify_result(ssl);
            if (cfg.verify && v != X509_V_OK) {
                err = ERR_CERT;
                logmsg("  certificate: %s", X509_verify_cert_error_string(v));
            }
            goto done;
        }
    }
    /* 3. request. HTTP/1.0 and "Connection: close": the end of the connection is the end of the content. */
    if (strlen(u.path) > 1200) {
        err = ERR_HTTP;
        goto done;
    }
    fmt(req,
        "GET %s%s%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: GoodNews/" GN_VERSION " (AmigaOS; +https://" GN_URL ")\r\n"
        "Accept: application/rss+xml, application/atom+xml, application/xml, text/xml, */*;q=0.5\r\n"
        "Connection: close\r\n\r\n",
        viaProxy && !u.https ? "http://" : "", viaProxy && !u.https ? u.host : "", u.path, u.host);
    if (!send_all(s, ssl, req, strlen(req))) goto done;

    /* 4. receive until the server closes the connection; the buffer grows as required */
    for (;;) {
        if (fetchAbort) goto done;
        if (have + BLOCK + 1 > size) { /* enlarge the buffer */
            char *nb;
            size = size ? size * 2 : 4 * BLOCK;
            if (size > MAX_FEED + 2 * BLOCK) break;
            if (!(nb = AllocVec(size, MEMF_ANY))) {
                err = ERR_MEMORY;
                goto done;
            }
            if (buf) {
                CopyMem(buf, nb, have);
                FreeVec(buf);
            }
            buf = nb;
        }
        n = ssl ? SSL_read(ssl, buf + have, BLOCK) : recv(s, buf + have, BLOCK, 0);
        if (n <= 0) break;
        have += n;
    }
    if (!buf || have < 12) goto done;
    /* 5. "HTTP/1.1 200 OK", header lines, empty line, content */
    buf[have] = 0;
    err = ERR_HTTP;
    if (strncmp(buf, "HTTP/", 5) || !(body = strstr(buf, "\r\n\r\n"))) goto done;
    *body = 0;
    body += 4;
    netHttpStatus = atol(strchr(buf, ' ') ? strchr(buf, ' ') + 1 : "0");
    if (netHttpStatus >= 301 && netHttpStatus <= 308 && netHttpStatus != 304) {
        if (header(buf, "location", location, locsize)) err = ERR_NONE;
        goto done;
    }
    if (netHttpStatus != 200) goto done;
    n = have - (body - buf);
    if (header(buf, "transfer-encoding", tmp, sizeof tmp) && ieq(tmp, "chunked")) n = unchunk(body, n);
    memmove(buf, body, n + 1);
    *data = buf;
    *len = n;
    buf = NULL;
    err = ERR_NONE;
done:
    if (ssl) {
        if (err == ERR_NONE) SSL_shutdown(ssl);
        SSL_free(ssl);
        ERR_clear_error();
    }
    if (s >= 0) CloseSocket(s);
    if (buf) FreeVec(buf);
    if (req) FreeVec(req);
    return err;
}

/* Loads an address and follows up to five redirections (e.g. from http to https). */
LONG net_get(const char *url, char **data, LONG *len)
{
    char cur[512], loc[512];
    int hops;
    LONG err = ERR_HTTP;
    scopy(cur, url, sizeof cur);
    for (hops = 0; hops < 6 && !fetchAbort; hops++) {
        err = get_once(cur, data, len, loc, sizeof loc);
        if (err != ERR_NONE || !loc[0]) return err;
        if (loc[0] == '/' && loc[1] == '/') {
            scopy(cur, "https:", sizeof cur);
            sadd(cur, loc, sizeof cur);
        } else if (loc[0] == '/') { /* relative to the host */
            char *p = strchr(cur + 8, '/');
            if (p) *p = 0;
            sadd(cur, loc, sizeof cur);
        } else
            scopy(cur, loc, sizeof cur);
        err = ERR_HTTP;
    }
    return err;
}

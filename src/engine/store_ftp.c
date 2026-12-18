/*
 * Twenty20 engine: FTP store: a backup set in a directory on an FTP server.
 *
 *   ftp://user:password@host:port/path/to/set
 *
 * Passive mode, binary. Every transfer gets a control connection of its
 * own (an idle one is kept for the next), so a set can read one file while
 * it writes another. Uploads are checked with SIZE when they end; reads
 * from an offset use REST.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>

#include "store_impl.h"
#include "util.h"

#define TIMEOUT 60              /* seconds without a byte before giving up */
#define CONNECT_SECS 15         /* to reach the server */
#define MAXIDLE 2               /* control connections kept for reuse */
#define SKIP_MAX (256L * 1024)  /* a seek this far forward reads instead */

typedef struct conn {
    int fd;
    char buf[1024];
    int have, at;
    char last[300];             /* the server's last reply line, for messages */
    struct conn *next;
} conn;

typedef struct {
    struct t20_store base;
    char *host, *user, *pass, *dir, *where;
    unsigned short port;
    struct sockaddr_in addr;
    conn *main;                 /* for SIZE, NLST, DELE, RNFR... */
    conn *idle;
    int nidle;
} ftpstore;

typedef struct {
    struct t20_out base;
    ftpstore *st;
    conn *c;
    int dfd, err;
    char *name;
} ftpout;

typedef struct {
    struct t20_in base;
    ftpstore *st;
    conn *c;
    int dfd;                    /* -1: no transfer going */
    char *name;
    uint64_t pos;
} ftpin;

static const t20_store_ops ftp_ops;

/* ---- sockets ------------------------------------------------------------------ */
/* MagiCNet (MagiC's network) differs from MiNT-Net in two ways that matter
 * here: fcntl(F_GETFL) on a socket gives nonsense (99), and after F_SETFL
 * every select() on it fails with EACCES while recv and send still work.
 * So under MagiC sockets stay blocking, and if select fails anyway the
 * call just goes ahead without waiting. */
#ifdef __MINT__
extern int __mint;                  /* mintlib: MiNT's version, 0 if not MiNT */
#define UNDER_MINT (__mint != 0)
#else
#define UNDER_MINT 1
#endif
static int select_broken;           /* MagiC: select() refused, don't wait */

/* wait until the socket can be read or written: a fifth of a second at a
 * time, letting the program redraw its windows in between */
static int wait_secs(int fd, int wr, int secs)
{
    fd_set s;
    struct timeval tv;
    int r, slices = secs * 5;
    if (select_broken) return 1;
    for (;;) {
        FD_ZERO(&s);
        FD_SET(fd, &s);
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        r = select(fd + 1, wr ? NULL : &s, wr ? &s : NULL, NULL, &tv);
        if (r > 0) return 1;
        if (r < 0 && errno != EINTR) {
            if (UNDER_MINT) return 0;
            select_broken = 1;      /* let the blocking call do the waiting */
            t20_log(T20_INFO, "select() refused (%s): waiting without it", strerror(errno));
            return 1;
        }
        if (r == 0 && --slices <= 0) {
            errno = ETIMEDOUT;
            return 0;
        }
        t20_busy();
    }
}

static int wait_fd(int fd, int wr)
{
    return wait_secs(fd, wr, TIMEOUT);
}

static int send_all(int fd, const void *p, size_t n)
{
    const char *q = p;
    while (n) {
        ssize_t k;
        if (!wait_fd(fd, 1)) return -1;
        k = send(fd, q, n, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        q += k;
        n -= (size_t)k;
    }
    return 0;
}

static long recv_some(int fd, void *p, size_t n)
{
    ssize_t k;
    if (!wait_fd(fd, 0)) return -1;
    do k = recv(fd, p, n, 0); while (k < 0 && errno == EINTR);
    return (long)k;
}

/* The TCP receive window of data connections, in KB (0: the system's).
 * A small one keeps a fast server from sending more than a few packets
 * at a time: some Atari network cards lose packets in longer bursts and
 * then wait for TCP to resend. On a Raven 68060 a 4 KB window got 226 KB/s
 * from a NAS where 8 KB and more got 40. T20_FTP_WINDOW changes it. */
#define FTP_WINDOW_KB 4

static int data_window(void)
{
    static int kb = -1;
    if (kb < 0) {
        const char *e = getenv("T20_FTP_WINDOW");
        kb = e && *e ? atoi(e) : FTP_WINDOW_KB;
        if (kb < 0) kb = 0;
        if (kb > 64) kb = 64;
    }
    return kb * 1024;
}

/* rcvbuf: the receive window, set before connecting so the server sees it */
static int connect_to(const struct sockaddr_in *a, int rcvbuf)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0), fl, err = 0;
    socklen_t len = sizeof err;
    if (fd < 0) return -1;
    if (rcvbuf > 0) setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    /* without waiting, so a server that isn't there gives up in CONNECT_SECS
     * (not under MagiC: see above) */
    fl = UNDER_MINT ? fcntl(fd, F_GETFL, 0) : -1;
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    if (connect(fd, (const struct sockaddr *)a, sizeof *a) != 0) {
        if (errno != EINPROGRESS && errno != EINTR) goto fail;
        if (!wait_secs(fd, 1, CONNECT_SECS)) goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err) {
            if (err) errno = err;
            goto fail;
        }
    }
    if (fl >= 0) fcntl(fd, F_SETFL, fl);
    return fd;
fail:
    err = errno;
    close(fd);
    errno = err;
    return -1;
}

/* ---- the control connection ---------------------------------------------------- */
static int get_line(conn *c, char *line, size_t n)
{
    size_t k = 0;
    for (;;) {
        char ch;
        if (c->at == c->have) {
            long r = recv_some(c->fd, c->buf, sizeof c->buf);
            if (r <= 0) {               /* say why, not the last reply */
                snprintf(c->last, sizeof c->last, "%s",
                         r == 0 ? "the server closed the connection"
                         : errno == ETIMEDOUT ? "no reply from the server" : strerror(errno));
                return -1;
            }
            c->have = (int)r;
            c->at = 0;
        }
        ch = c->buf[c->at++];
        if (ch == '\n') break;
        if (ch != '\r' && k + 1 < n) line[k++] = ch;
    }
    line[k] = 0;
    return 0;
}

/* the reply's code (a multi-line reply ends with "NNN "), or -1 (c->last says why) */
static int reply(conn *c)
{
    char line[300];
    if (get_line(c, line, sizeof line) != 0) return -1;
    if (strlen(line) >= 4 && line[3] == '-') {
        char end[5];
        memcpy(end, line, 3);
        end[3] = ' ';
        end[4] = 0;
        do {
            if (get_line(c, line, sizeof line) != 0) return -1;
        } while (strncmp(line, end, 4) != 0);
    }
    snprintf(c->last, sizeof c->last, "%s", line);
    if (!isdigit((unsigned char)line[0])) return -1;
    return atoi(line);
}

static int cmd(conn *c, const char *fmt, ...)
{
    char b[400];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(b, sizeof b - 2, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof b - 2) return -1;
    b[n++] = '\r';
    b[n++] = '\n';
    if (send_all(c->fd, b, (size_t)n) != 0) {
        snprintf(c->last, sizeof c->last, "the connection was lost");
        return -1;
    }
    return reply(c);
}

static void conn_free(conn *c)
{
    if (!c) return;
    if (c->fd >= 0) close(c->fd);
    free(c);
}

static void ftp_err(ftpstore *st, conn *c, const char *what)
{
    t20_log(T20_ERROR, "%s: %s: %s", st->where, what, c ? c->last : "no connection");
}

/* change to the set's directory; make: make what is missing */
static int go_dir(ftpstore *st, conn *c, int make)
{
    char *d, *p, *q;
    int r;
    if (!*st->dir) return 0;
    if (cmd(c, "CWD %s", st->dir) / 100 == 2) return 0;
    if (!make) return -1;
    d = t20_strdup(st->dir);
    p = d;
    if (*p == '/') {
        if (cmd(c, "CWD /") / 100 != 2) { free(d); return -1; }
        p++;
    }
    r = 0;
    while (*p && r == 0) {
        q = strchr(p, '/');
        if (q) *q = 0;
        if (*p && cmd(c, "CWD %s", p) / 100 != 2) {
            if (cmd(c, "MKD %s", p) / 100 != 2 || cmd(c, "CWD %s", p) / 100 != 2) r = -1;
        }
        p = q ? q + 1 : p + strlen(p);
    }
    free(d);
    return r;
}

static conn *login(ftpstore *st, int make)
{
    conn *c = t20_alloc(sizeof *c);
    int k;
    c->fd = connect_to(&st->addr, 0);
    if (c->fd < 0) {
        t20_log(T20_ERROR, "%s: can't connect: %s", st->where, strerror(errno));
        free(c);
        return NULL;
    }
    if (reply(c) / 100 != 2) { ftp_err(st, c, "the server didn't greet"); goto fail; }
    k = cmd(c, "USER %s", st->user);
    if (k == 331) k = cmd(c, "PASS %s", st->pass);
    if (k / 100 != 2) { ftp_err(st, c, "login refused"); goto fail; }
    if (cmd(c, "TYPE I") / 100 != 2) { ftp_err(st, c, "binary mode refused"); goto fail; }
    if (go_dir(st, c, make) != 0) { ftp_err(st, c, "no such directory"); goto fail; }
    return c;
fail:
    conn_free(c);
    return NULL;
}

static conn *conn_get(ftpstore *st)
{
    conn *c = st->idle;
    if (c) {
        st->idle = c->next;
        st->nidle--;
        c->next = NULL;
        if (cmd(c, "NOOP") / 100 == 2) return c;   /* still there? */
        conn_free(c);
    }
    return login(st, 0);
}

static void conn_put(ftpstore *st, conn *c)
{
    if (!c) return;
    if (st->nidle >= MAXIDLE) {
        cmd(c, "QUIT");
        conn_free(c);
        return;
    }
    c->next = st->idle;
    st->idle = c;
    st->nidle++;
}

/* PASV, and connect to the port it gives (at the control connection's address) */
static int data_open(ftpstore *st, conn *c)
{
    struct sockaddr_in a = st->addr;
    unsigned v[6];
    char *p;
    int fd;
    if (cmd(c, "PASV") != 227 || (p = strchr(c->last, '(')) == NULL ||
        sscanf(p + 1, "%u,%u,%u,%u,%u,%u", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) {
        ftp_err(st, c, "passive mode refused");
        return -1;
    }
    a.sin_port = htons((unsigned short)(v[4] * 256 + v[5]));
    fd = connect_to(&a, data_window());
    if (fd < 0) t20_log(T20_ERROR, "%s: no data connection: %s", st->where, strerror(errno));
    return fd;
}

static int size_of(ftpstore *st, conn *c, const char *name, uint64_t *size)
{
    (void)st;
    if (cmd(c, "SIZE %s", name) != 213) return -1;
    *size = strtoull(c->last + 4, NULL, 10);
    return 0;
}

/* the main connection, logged in again if the server dropped it */
static conn *main_conn(ftpstore *st)
{
    if (st->main && cmd(st->main, "NOOP") / 100 != 2) {
        conn_free(st->main);
        st->main = NULL;
    }
    if (!st->main) st->main = login(st, 0);
    return st->main;
}

/* ---- the store ----------------------------------------------------------------- */
static char *pct_decode(const char *s, size_t n)
{
    char *d = t20_alloc(n + 1), *o = d;
    size_t i;
    for (i = 0; i < n; i++) {
        if (s[i] == '%' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) &&
            isxdigit((unsigned char)s[i + 2])) {
            char h[3] = { s[i + 1], s[i + 2], 0 };
            *o++ = (char)strtol(h, NULL, 16);
            i += 2;
        } else {
            *o++ = s[i];
        }
    }
    *o = 0;
    return d;
}

t20_store *t20_store_ftp(const char *url, int make)
{
    ftpstore *st;
    const char *p = url + 6, *at, *slash, *colon, *hostend;
    struct hostent *he;
    size_t n;

#ifdef SIGPIPE
    signal(SIGPIPE, SIG_IGN);       /* a lost connection is an error, not the end */
#endif
    st = t20_alloc(sizeof *st);
    st->base.ops = &ftp_ops;
    slash = strchr(p, '/');
    if (!slash) slash = p + strlen(p);
    at = memchr(p, '@', (size_t)(slash - p));
    if (at) {
        const char *q;
        for (q = at; q < slash; q++) if (*q == '@') at = q;    /* the last @ */
        colon = memchr(p, ':', (size_t)(at - p));
        if (colon) {
            st->user = pct_decode(p, (size_t)(colon - p));
            st->pass = pct_decode(colon + 1, (size_t)(at - colon - 1));
        } else {
            st->user = pct_decode(p, (size_t)(at - p));
            st->pass = t20_strdup("");
        }
        p = at + 1;
    } else {
        st->user = t20_strdup("anonymous");
        st->pass = t20_strdup("twenty20@");
    }
    colon = memchr(p, ':', (size_t)(slash - p));
    hostend = colon ? colon : slash;
    st->host = t20_strndup(p, (size_t)(hostend - p));
    st->port = colon ? (unsigned short)atoi(colon + 1) : 21;
    st->dir = pct_decode(slash, strlen(slash));
    n = strlen(st->dir);
    while (n > 1 && st->dir[n - 1] == '/') st->dir[--n] = 0;
    if (st->port != 21)
        st->where = t20_sprintf("ftp://%s@%s:%u%s", st->user, st->host, st->port, st->dir);
    else
        st->where = t20_sprintf("ftp://%s@%s%s", st->user, st->host, st->dir);

    st->addr.sin_family = AF_INET;
    st->addr.sin_port = htons(st->port);
    if (inet_aton(st->host, &st->addr.sin_addr) == 0) {
        he = gethostbyname(st->host);
        if (!he || he->h_addrtype != AF_INET) {
            t20_log(T20_ERROR, "%s: no such host", st->where);
            ftp_ops.close(&st->base);
            return NULL;
        }
        memcpy(&st->addr.sin_addr, he->h_addr_list[0], sizeof st->addr.sin_addr);
    }
    st->main = login(st, make);
    if (!st->main) {
        ftp_ops.close(&st->base);
        return NULL;
    }
    return &st->base;
}

static void x_close(t20_store *s)
{
    ftpstore *st = (ftpstore *)s;
    conn *c;
    if (st->main) { cmd(st->main, "QUIT"); conn_free(st->main); }
    while ((c = st->idle) != NULL) {
        st->idle = c->next;
        cmd(c, "QUIT");
        conn_free(c);
    }
    free(st->host); free(st->user); free(st->pass); free(st->dir); free(st->where);
    free(st);
}

static const char *x_where(const t20_store *s)
{
    return ((const ftpstore *)s)->where;
}

/* ---- writing ------------------------------------------------------------------- */
static t20_out *x_create(t20_store *s, const char *name)
{
    ftpstore *st = (ftpstore *)s;
    conn *m = main_conn(st), *c;
    ftpout *o;
    uint64_t sz;
    int dfd, k;

    if (!m) return NULL;
    if (size_of(st, m, name, &sz) == 0) {
        t20_log(T20_ERROR, "%s/%s already exists", st->where, name);
        return NULL;
    }
    if ((c = conn_get(st)) == NULL) return NULL;
    if ((dfd = data_open(st, c)) < 0) { conn_free(c); return NULL; }
    k = cmd(c, "STOR %s", name);
    if (k != 125 && k != 150) {
        ftp_err(st, c, name);
        close(dfd);
        conn_put(st, c);
        return NULL;
    }
    o = t20_alloc(sizeof *o);
    o->base.ops = &ftp_ops;
    o->st = st;
    o->c = c;
    o->dfd = dfd;
    o->name = t20_strdup(name);
    return &o->base;
}

static int x_write(t20_out *out, const void *p, uint32_t n)
{
    ftpout *o = (ftpout *)out;
    if (o->err) return T20_ERR;
    if (n && send_all(o->dfd, p, n) != 0) {
        t20_log(T20_ERROR, "%s/%s: the upload broke off", o->st->where, o->name);
        o->err = 1;
        return T20_ERR;
    }
    return T20_OK;
}

static int x_out_close(t20_out *out)
{
    ftpout *o = (ftpout *)out;
    ftpstore *st = o->st;
    int r = o->err ? T20_ERR : T20_OK, k;
    uint64_t sz;

    close(o->dfd);
    k = reply(o->c);
    if (k < 0 && r == T20_OK) {
        /* No reply after the upload: some servers (or routers) drop a
         * control connection that was quiet for the whole upload, though
         * the data arrived. Ask on a new connection how much the server has. */
        conn *n;
        t20_log(T20_WARN, "%s/%s: %s after the upload; checking the file",
                st->where, o->name, o->c->last);
        conn_free(o->c);
        o->c = NULL;
        if ((n = login(st, 0)) != NULL && size_of(st, n, o->name, &sz) == 0 &&
            sz == o->base.pos) {
            conn_put(st, n);
        } else {
            t20_log(T20_ERROR, "%s/%s: the upload didn't arrive whole", st->where, o->name);
            conn_free(n);
            r = T20_ERR;
        }
        free(o->name);
        free(o);
        return r;
    }
    if (k / 100 != 2) {
        if (r == T20_OK) ftp_err(st, o->c, o->name);
        r = T20_ERR;
    } else if (r == T20_OK) {
        if (size_of(st, o->c, o->name, &sz) != 0 || sz != o->base.pos) {
            t20_log(T20_ERROR, "%s/%s: the server has a different size than was sent",
                    st->where, o->name);
            r = T20_ERR;
        }
    }
    if (r == T20_OK) conn_put(st, o->c);
    else conn_free(o->c);
    free(o->name);
    free(o);
    return r;
}

static void x_abort(t20_out *out)
{
    ftpout *o = (ftpout *)out;
    ftpstore *st = o->st;
    conn *m;
    close(o->dfd);
    reply(o->c);
    conn_free(o->c);
    if ((m = main_conn(st)) != NULL) cmd(m, "DELE %s", o->name);
    free(o->name);
    free(o);
}

/* ---- reading ------------------------------------------------------------------- */
static int in_start(ftpin *i, uint64_t offset)
{
    ftpstore *st = i->st;
    int k;
    if (!i->c && (i->c = conn_get(st)) == NULL) return -1;
    if ((i->dfd = data_open(st, i->c)) < 0) return -1;
    if (offset && cmd(i->c, "REST %llu", (unsigned long long)offset) != 350) {
        ftp_err(st, i->c, "can't start part-way into a file");
        close(i->dfd);
        i->dfd = -1;
        return -1;
    }
    k = cmd(i->c, "RETR %s", i->name);
    if (k != 125 && k != 150) {
        ftp_err(st, i->c, i->name);
        close(i->dfd);
        i->dfd = -1;
        return -1;
    }
    i->pos = offset;
    return 0;
}

/* stop a transfer before its end: the connection is dropped, not reused */
static void in_drop(ftpin *i)
{
    if (i->dfd >= 0) {
        close(i->dfd);
        i->dfd = -1;
        conn_free(i->c);
        i->c = NULL;
    }
}

static t20_in *x_open(t20_store *s, const char *name, uint64_t offset)
{
    ftpin *i = t20_alloc(sizeof *i);
    i->base.ops = &ftp_ops;
    i->st = (ftpstore *)s;
    i->dfd = -1;
    i->name = t20_strdup(name);
    if (in_start(i, offset) != 0) {
        if (i->c) conn_put(i->st, i->c);
        free(i->name);
        free(i);
        return NULL;
    }
    return &i->base;
}

static long x_read(t20_in *in, void *p, uint32_t n)
{
    ftpin *i = (ftpin *)in;
    long k;
    if (i->dfd < 0) return 0;
    k = recv_some(i->dfd, p, n);
    if (k > 0) {
        i->pos += (uint64_t)k;
        return k;
    }
    close(i->dfd);
    i->dfd = -1;
    if (k == 0 && reply(i->c) / 100 == 2) return 0;      /* the end */
    t20_log(T20_ERROR, "%s/%s: the download broke off", i->st->where, i->name);
    conn_free(i->c);
    i->c = NULL;
    return -1;
}

static int x_seek(t20_in *in, uint64_t offset)
{
    ftpin *i = (ftpin *)in;
    if (i->dfd >= 0 && offset >= i->pos && offset - i->pos <= (uint64_t)SKIP_MAX) {
        char buf[4096];
        while (i->pos < offset) {
            uint64_t want = offset - i->pos;
            long k = x_read(in, buf, want < sizeof buf ? (uint32_t)want : sizeof buf);
            if (k <= 0) break;
        }
        if (i->pos == offset) return T20_OK;
    }
    in_drop(i);
    return in_start(i, offset) == 0 ? T20_OK : T20_ERR;
}

static void x_in_close(t20_in *in)
{
    ftpin *i = (ftpin *)in;
    if (i->dfd >= 0) in_drop(i);
    else if (i->c) conn_put(i->st, i->c);
    free(i->name);
    free(i);
}

/* ---- the directory -------------------------------------------------------------- */
static int x_list(t20_store *s, t20_listfn fn, void *ctx)
{
    ftpstore *st = (ftpstore *)s;
    conn *m = main_conn(st);
    t20_buf b = { 0 };
    char chunk[2048], *line, *next;
    int dfd, k, r = T20_OK;
    long got;

    if (!m || (dfd = data_open(st, m)) < 0) return T20_ERR;
    k = cmd(m, "NLST");
    if (k == 450 || k == 550) {        /* some servers: nothing there */
        close(dfd);
        return T20_OK;
    }
    if (k != 125 && k != 150) {
        ftp_err(st, m, "can't list the directory");
        close(dfd);
        return T20_ERR;
    }
    while ((got = recv_some(dfd, chunk, sizeof chunk)) > 0) t20_buf_mem(&b, chunk, (size_t)got);
    close(dfd);
    if (got < 0 || reply(m) / 100 != 2) {
        ftp_err(st, m, "the list broke off");
        t20_buf_free(&b);
        return T20_ERR;
    }
    t20_buf_u8(&b, 0);
    for (line = (char *)b.p; line && *line && r == T20_OK; line = next) {
        char *e, *name;
        uint64_t sz;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        e = line + strlen(line);
        while (e > line && (e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        name = strrchr(line, '/');
        name = name ? name + 1 : line;
        if (!*name || *name == '.') continue;
        if (size_of(st, m, name, &sz) != 0) continue;   /* a directory */
        r = fn(name, sz, ctx);
    }
    t20_buf_free(&b);
    return r;
}

static int x_remove(t20_store *s, const char *name)
{
    ftpstore *st = (ftpstore *)s;
    conn *m = main_conn(st);
    if (!m) return T20_ERR;
    if (cmd(m, "DELE %s", name) / 100 != 2) { ftp_err(st, m, name); return T20_ERR; }
    return T20_OK;
}

static int x_rename(t20_store *s, const char *from, const char *to)
{
    ftpstore *st = (ftpstore *)s;
    conn *m = main_conn(st);
    if (!m) return T20_ERR;
    if (cmd(m, "RNFR %s", from) != 350 || cmd(m, "RNTO %s", to) / 100 != 2) {
        ftp_err(st, m, from);
        return T20_ERR;
    }
    return T20_OK;
}

static const t20_store_ops ftp_ops = {
    0, x_close, x_where, x_create, x_write, x_out_close, x_abort,
    x_open, x_read, x_seek, x_in_close, x_list, x_remove, x_rename
};

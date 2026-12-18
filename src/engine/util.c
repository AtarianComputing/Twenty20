/*
 * Twenty20 engine: small helpers shared by every part.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

/* ---- log ------------------------------------------------------------- */
static t20_logfn log_fn;
static void *log_ctx;

static t20_busyfn busy_fn;
static void *busy_ctx;

void t20_set_busy(t20_busyfn fn, void *ctx)
{
    busy_fn = fn;
    busy_ctx = ctx;
}

void t20_busy(void)
{
    if (busy_fn) busy_fn(busy_ctx);
}

void t20_set_log(t20_logfn fn, void *ctx)
{
    log_fn = fn;
    log_ctx = ctx;
}

void t20_log(int level, const char *fmt, ...)
{
    char msg[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (log_fn)
        log_fn(level, msg, log_ctx);
    else
        fprintf(stderr, "%s%s\n",
                level == T20_ERROR ? "error: " : level == T20_WARN ? "warning: " : "",
                msg);
}

/* ---- memory ------------------------------------------------------------ */
static void oom(void)
{
    fputs("Twenty20: out of memory\n", stderr);
    exit(70);
}

void *t20_alloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p) oom();
    return p;
}

void *t20_realloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) oom();
    return p;
}

char *t20_strdup(const char *s)
{
    return t20_strndup(s, strlen(s));
}

char *t20_strndup(const char *s, size_t n)
{
    char *d = t20_alloc(n + 1);
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

char *t20_sprintf(const char *fmt, ...)
{
    va_list ap;
    int n;
    char *s;

    va_start(ap, fmt);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    s = t20_alloc((size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf(s, (size_t)n + 1, fmt, ap);
    va_end(ap);
    return s;
}

/* ---- byte buffers ---------------------------------------------------- */
void t20_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

void t20_put64(uint8_t *p, uint64_t v)
{
    t20_put32(p, (uint32_t)(v >> 32));
    t20_put32(p + 4, (uint32_t)v);
}

uint32_t t20_get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

uint64_t t20_get64(const uint8_t *p)
{
    return ((uint64_t)t20_get32(p) << 32) | t20_get32(p + 4);
}

void t20_buf_mem(t20_buf *b, const void *p, size_t n)
{
    T20_GROW(b->p, b->len + n, b->cap);
    memcpy(b->p + b->len, p, n);
    b->len += n;
}

void t20_buf_u8(t20_buf *b, uint8_t v)
{
    t20_buf_mem(b, &v, 1);
}

void t20_buf_u16(t20_buf *b, uint16_t v)
{
    uint8_t x[2] = { (uint8_t)(v >> 8), (uint8_t)v };
    t20_buf_mem(b, x, 2);
}

void t20_buf_u32(t20_buf *b, uint32_t v)
{
    uint8_t x[4];
    t20_put32(x, v);
    t20_buf_mem(b, x, 4);
}

void t20_buf_u64(t20_buf *b, uint64_t v)
{
    uint8_t x[8];
    t20_put64(x, v);
    t20_buf_mem(b, x, 8);
}

void t20_buf_str(t20_buf *b, const char *s)
{
    size_t n = strlen(s);
    if (n > 0xffff) n = 0xffff;
    t20_buf_u16(b, (uint16_t)n);
    t20_buf_mem(b, s, n);
}

void t20_buf_free(t20_buf *b)
{
    free(b->p);
    b->p = NULL;
    b->len = b->cap = 0;
}

const uint8_t *t20_rd_mem(t20_rd *r, size_t n)
{
    const uint8_t *p;
    if (r->bad || r->len - r->pos < n) {
        r->bad = 1;
        return NULL;
    }
    p = r->p + r->pos;
    r->pos += n;
    return p;
}

uint8_t t20_rd_u8(t20_rd *r)
{
    const uint8_t *p = t20_rd_mem(r, 1);
    return p ? p[0] : 0;
}

uint16_t t20_rd_u16(t20_rd *r)
{
    const uint8_t *p = t20_rd_mem(r, 2);
    return p ? (uint16_t)((p[0] << 8) | p[1]) : 0;
}

uint32_t t20_rd_u32(t20_rd *r)
{
    const uint8_t *p = t20_rd_mem(r, 4);
    return p ? t20_get32(p) : 0;
}

uint64_t t20_rd_u64(t20_rd *r)
{
    const uint8_t *p = t20_rd_mem(r, 8);
    return p ? t20_get64(p) : 0;
}

char *t20_rd_str(t20_rd *r)
{
    uint16_t n = t20_rd_u16(r);
    const uint8_t *p = t20_rd_mem(r, n);
    return p ? t20_strndup((const char *)p, n) : t20_strdup("");
}

/* ---- CRC-32 ------------------------------------------------------------ */
static uint32_t crc_table[256];

uint32_t t20_crc32(uint32_t crc, const void *p, size_t n)
{
    const uint8_t *s = p;

    if (!crc_table[1]) {
        uint32_t i, j, c;
        for (i = 0; i < 256; i++) {
            c = i;
            for (j = 0; j < 8; j++)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
    }
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *s++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

/* ---- paths --------------------------------------------------------------- */
char *t20_path_norm(const char *p)
{
    char *s = t20_strdup(p), *q;
    size_t n;

#ifdef __MINT__
    for (q = s; *q; q++)
        if (*q == '\\') *q = '/';
#else
    (void)q;
#endif
    /* drop trailing slashes, but keep "/" and "C:/" */
    n = strlen(s);
    while (n > 1 && s[n - 1] == '/' && !(n == 3 && s[1] == ':'))
        s[--n] = 0;
    if (n == 2 && s[1] == ':') {           /* "C:" means the drive's root */
        s = t20_realloc(s, 4);
        strcpy(s + 2, "/");
    }
    return s;
}

char *t20_path_join(const char *a, const char *b)
{
    size_t n = strlen(a);
    if (!*b) return t20_strdup(a);
    if (n && a[n - 1] == '/')
        return t20_sprintf("%s%s", a, b);
    return t20_sprintf("%s/%s", a, b);
}

const char *t20_basename(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

int t20_match(const char *pat, const char *s)
{
    const char *star = NULL, *back = NULL;

    while (*s) {
        if (*pat == '*') {
            star = ++pat;
            back = s;
        } else if (*pat == '?' ||
                   tolower((unsigned char)*pat) == tolower((unsigned char)*s)) {
            pat++;
            s++;
        } else if (star) {
            pat = star;
            s = ++back;
        } else {
            return 0;
        }
    }
    while (*pat == '*') pat++;
    return *pat == 0;
}

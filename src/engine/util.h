/*
 * Twenty20 engine: small helpers shared by every part.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_UTIL_H
#define T20_UTIL_H

#include <stddef.h>
#include <stdint.h>

/* results of engine calls */
#define T20_OK          0
#define T20_ERR        -1   /* failed; the log says why */
#define T20_STOPPED    -2   /* the user stopped it */
#define T20_OUTOFDATE  -3   /* the set has a finished session the catalog lacks */

/* ---- log ------------------------------------------------------------- */
enum { T20_INFO, T20_WARN, T20_ERROR };
typedef void (*t20_logfn)(int level, const char *msg, void *ctx);
void t20_set_log(t20_logfn fn, void *ctx);

/* called now and then during long work (scanning a folder, reading a
 * record), so a GUI can redraw its windows */
typedef void (*t20_busyfn)(void *ctx);
void t20_set_busy(t20_busyfn fn, void *ctx);
void t20_busy(void);
void t20_log(int level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* ---- memory (out of memory is fatal) ---------------------------------- */
void *t20_alloc(size_t n);            /* zeroed */
void *t20_realloc(void *p, size_t n);
char *t20_strdup(const char *s);
char *t20_strndup(const char *s, size_t n);
char *t20_sprintf(const char *fmt, ...)
    __attribute__((format(printf, 1, 2)));

/* grow an array to hold at least n items: T20_GROW(arr, count+1, cap) */
#define T20_GROW(arr, n, cap)                                              \
    do {                                                                   \
        if ((size_t)(n) > (cap)) {                                         \
            size_t nc_ = (cap) ? (cap) * 2 : 16;                           \
            while (nc_ < (size_t)(n)) nc_ *= 2;                            \
            (arr) = t20_realloc((arr), nc_ * sizeof *(arr));               \
            (cap) = nc_;                                                   \
        }                                                                  \
    } while (0)

/* ---- growing byte buffer ---------------------------------------------- */
typedef struct {
    uint8_t *p;
    size_t len, cap;
} t20_buf;

void t20_buf_u8(t20_buf *b, uint8_t v);
void t20_buf_u16(t20_buf *b, uint16_t v);
void t20_buf_u32(t20_buf *b, uint32_t v);
void t20_buf_u64(t20_buf *b, uint64_t v);
void t20_buf_str(t20_buf *b, const char *s);       /* u16 length + bytes */
void t20_buf_mem(t20_buf *b, const void *p, size_t n);
void t20_buf_free(t20_buf *b);

/* reading a buffer; a short buffer sets bad and returns zeros */
typedef struct {
    const uint8_t *p;
    size_t len, pos;
    int bad;
} t20_rd;

uint8_t  t20_rd_u8(t20_rd *r);
uint16_t t20_rd_u16(t20_rd *r);
uint32_t t20_rd_u32(t20_rd *r);
uint64_t t20_rd_u64(t20_rd *r);
char    *t20_rd_str(t20_rd *r);                    /* allocated */
const uint8_t *t20_rd_mem(t20_rd *r, size_t n);

/* big-endian numbers in byte arrays */
void     t20_put32(uint8_t *p, uint32_t v);
void     t20_put64(uint8_t *p, uint64_t v);
uint32_t t20_get32(const uint8_t *p);
uint64_t t20_get64(const uint8_t *p);

/* ---- CRC-32 (IEEE) ------------------------------------------------------ */
uint32_t t20_crc32(uint32_t crc, const void *p, size_t n);  /* start with 0 */

/* ---- paths ------------------------------------------------------------- */
/* Paths inside the engine use '/'; on the Atari a '\' typed by the user is
 * turned into '/' (mintlib accepts both). */
char *t20_path_norm(const char *p);                  /* allocated */
char *t20_path_join(const char *a, const char *b);   /* allocated */
const char *t20_basename(const char *p);

/* glob match, '*' and '?', ignoring case */
int t20_match(const char *pat, const char *s);

#endif

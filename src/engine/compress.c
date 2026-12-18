/*
 * Twenty20 engine: Fast compression (see compress.h for the format).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "compress.h"
#include "util.h"

#define MINMATCH 4
#define HBITS    13
#define LASTLIT  5           /* a block ends with at least this many literals */

int t20_compressible(const char *name)
{
    static const char *const packed[] = {
        "ZIP", "LZH", "LHA", "ARC", "ARJ", "RAR", "7Z", "GZ", "TGZ", "BZ2", "XZ", "Z",
        "ZOO", "LZ", "LZMA", "ZST", "GIF", "JPG", "JPEG", "PNG", "MP3", "MP2", "OGG",
        "FLAC", "MPG", "MPEG", "MP4", "AVI", "MOV", "MKV", "WEBP", "CAB", "DMG", "SIT",
        "SEA", "HQX", "MSA", NULL
    };
    const char *dot = strrchr(name, '.');
    char ext[8];
    int i;
    if (!dot || strlen(dot + 1) >= sizeof ext) return 1;
    for (i = 0; dot[1 + i]; i++) ext[i] = (char)toupper((unsigned char)dot[1 + i]);
    ext[i] = 0;
    for (i = 0; packed[i]; i++) if (!strcmp(ext, packed[i])) return 0;
    return 1;
}

size_t t20_lz_bound(size_t n)
{
    return n + n / 255 + 16;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned hash4(const uint8_t *p)
{
    return (rd32(p) * 2654435761u) >> (32 - HBITS);
}

/* a length past 15, as 255s and a last byte */
static uint8_t *put_len(uint8_t *o, size_t n)
{
    while (n >= 255) { *o++ = 255; n -= 255; }
    *o++ = (uint8_t)n;
    return o;
}

static uint8_t *put_seq(uint8_t *o, const uint8_t *lit, size_t nlit, size_t mlen, size_t off)
{
    uint8_t *tok = o++;
    size_t ml = mlen ? mlen - MINMATCH : 0;
    *tok = (uint8_t)((nlit >= 15 ? 15 : nlit) << 4 | (ml >= 15 ? 15 : ml));
    if (nlit >= 15) o = put_len(o, nlit - 15);
    memcpy(o, lit, nlit);
    o += nlit;
    if (mlen) {
        *o++ = (uint8_t)(off >> 8);
        *o++ = (uint8_t)off;
        if (ml >= 15) o = put_len(o, ml - 15);
    }
    return o;
}

size_t t20_lz_pack(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
    uint16_t table[1u << HBITS];
    const uint8_t *ip = in, *anchor = in, *end = in + n;
    const uint8_t *mflimit = n > LASTLIT + MINMATCH ? end - LASTLIT - MINMATCH : in;
    uint8_t *o = out;

    if (cap < t20_lz_bound(n) || n > T20_LZ_BLOCK) return 0;
    memset(table, 0, sizeof table);
    /* table holds position + 1 (0: none) in 16 bits: fine for 64 KB - 1 */
    while (ip < mflimit) {
        unsigned h = hash4(ip);
        size_t cand = table[h];
        const uint8_t *ref = cand ? in + cand - 1 : NULL;
        table[h] = (uint16_t)(ip - in + 1 > 65535 ? 0 : ip - in + 1);
        if (ref && ip - ref <= 65535 && ip > ref && rd32(ref) == rd32(ip)) {
            const uint8_t *m = ip + MINMATCH, *r = ref + MINMATCH;
            const uint8_t *mend = end - LASTLIT;
            while (m < mend && *m == *r) { m++; r++; }
            o = put_seq(o, anchor, (size_t)(ip - anchor), (size_t)(m - ip), (size_t)(ip - ref));
            ip = m;
            anchor = ip;
            if (ip < mflimit) {             /* a hint for what follows */
                unsigned h2 = hash4(ip - 2);
                table[h2] = (uint16_t)(ip - 2 - in + 1 > 65535 ? 0 : ip - 2 - in + 1);
            }
        } else {
            ip++;
        }
        if ((size_t)(o - out) >= n) return 0;
    }
    o = put_seq(o, anchor, (size_t)(end - anchor), 0, 0);
    return (size_t)(o - out) < n ? (size_t)(o - out) : 0;
}

/* a length past 15; -1 if the input runs out */
static long get_len(const uint8_t **ip, const uint8_t *end)
{
    long n = 0;
    for (;;) {
        uint8_t b;
        if (*ip >= end) return -1;
        b = *(*ip)++;
        n += b;
        if (b != 255) return n;
        if (n > 0x1000000) return -1;
    }
}

long t20_lz_unpack(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
    const uint8_t *ip = in, *end = in + n;
    uint8_t *o = out, *oend = out + cap;

    while (ip < end) {
        unsigned tok = *ip++;
        long lit = tok >> 4, ml = tok & 15, off;
        if (lit == 15) {
            long k = get_len(&ip, end);
            if (k < 0) return -1;
            lit += k;
        }
        if (lit > end - ip || lit > oend - o) return -1;
        memcpy(o, ip, (size_t)lit);
        o += lit;
        ip += lit;
        if (ip == end) break;                  /* the last literals */
        if (end - ip < 2) return -1;
        off = (long)ip[0] << 8 | ip[1];
        ip += 2;
        if (ml == 15) {
            long k = get_len(&ip, end);
            if (k < 0) return -1;
            ml += k;
        }
        ml += MINMATCH;
        if (off == 0 || off > o - out || ml > oend - o) return -1;
        {   /* byte by byte: the match may overlap what it makes */
            const uint8_t *r = o - off;
            while (ml--) *o++ = *r++;
        }
    }
    return (long)(o - out);
}

size_t t20_pack_blocks(const uint8_t *in, size_t n, uint8_t **out)
{
    size_t nblocks = (n + T20_LZ_BLOCK - 1) / T20_LZ_BLOCK, at = 0, o = 0;
    uint8_t *buf = malloc(nblocks * 4 + n + 16);
    uint8_t *tmp = malloc(t20_lz_bound(T20_LZ_BLOCK));

    *out = NULL;
    if (!buf || !tmp) {                        /* short of memory: store it as it is */
        free(buf);
        free(tmp);
        return 0;
    }

    while (at < n) {
        size_t len = n - at > T20_LZ_BLOCK ? T20_LZ_BLOCK : n - at;
        size_t k = t20_lz_pack(in + at, len, tmp, t20_lz_bound(T20_LZ_BLOCK));
        if (k) {
            t20_put32(buf + o, (uint32_t)k);
            memcpy(buf + o + 4, tmp, k);
            o += 4 + k;
        } else {
            t20_put32(buf + o, T20_LZ_RAW | (uint32_t)len);
            memcpy(buf + o + 4, in + at, len);
            o += 4 + len;
        }
        at += len;
    }
    free(tmp);
    if (o >= n - n / 32) {                     /* saves less than 3% */
        free(buf);
        return 0;
    }
    *out = buf;
    return o;
}

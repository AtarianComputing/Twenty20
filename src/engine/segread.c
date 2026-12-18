/*
 * Twenty20 engine: reading segments record by record.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdlib.h>
#include <string.h>

#include "format.h"
#include "segread.h"

#define CHUNK 65536u

char *t20_seg_name(uint32_t segno)
{
    return t20_sprintf(T20_SEG_NAME_FMT, (unsigned long)segno);
}

/* read exactly n bytes; returns n, or fewer at the end of the file */
static uint32_t read_n(t20_in *in, void *p, uint32_t n)
{
    uint32_t got = 0;
    long r;
    while (got < n && (r = t20_in_read(in, (uint8_t *)p + got, n - got)) > 0)
        got += (uint32_t)r;
    return got;
}

int t20_seg_read(t20_store *st, uint32_t segno, const uint8_t *set_id,
                 t20_seghdr *hdr, t20_recfn fn, void *ctx)
{
    char *name = t20_seg_name(segno);
    t20_in *in = t20_store_open(st, name, 0);
    uint8_t h[T20_SEG_HDR_LEN], fixed[T20_REC_FIXED], crcb[4];
    uint8_t *chunk = NULL, *meta = NULL;
    uint64_t pos;
    t20_buf keep = { 0 };
    int result = T20_ERR;

    if (!in) {
        free(name);
        return T20_ERR;
    }
    if (read_n(in, h, sizeof h) != sizeof h || memcmp(h, T20_SEG_MAGIC, 8) != 0) {
        t20_log(T20_ERROR, "%s is not a Twenty20 segment", name);
        goto out;
    }
    if (hdr) {
        memcpy(hdr->set_id, h + 8, 8);
        hdr->segno = t20_get32(h + 16);
        hdr->session = t20_get32(h + 20);
        hdr->created = (int64_t)t20_get64(h + 24);
    }
    if (set_id && memcmp(h + 8, set_id, 8) != 0) {
        t20_log(T20_ERROR, "%s belongs to another backup set", name);
        goto out;
    }
    if (t20_get32(h + 16) != segno) {
        t20_log(T20_ERROR, "%s says it is segment %lu", name,
                (unsigned long)t20_get32(h + 16));
        goto out;
    }

    chunk = t20_alloc(CHUNK);
    pos = T20_SEG_HDR_LEN;
    for (;;) {
        t20_busy();
        t20_record rec;
        uint32_t got = read_n(in, fixed, sizeof fixed), crc;
        uint64_t left;

        if (got == 0) {                      /* clean end */
            result = T20_OK;
            break;
        }
        memset(&rec, 0, sizeof rec);
        rec.rec_off = pos;
        if (got != sizeof fixed || t20_get32(fixed) != T20_REC_MAGIC) {
            t20_log(T20_WARN, "%s: cut short or damaged at %lu", name, (unsigned long)pos);
            break;
        }
        rec.type = fixed[4];
        rec.flags = fixed[5];
        rec.meta_len = t20_get32(fixed + 8);
        rec.data_len = t20_get64(fixed + 12);
        if (rec.meta_len > 0x100000u) {
            t20_log(T20_WARN, "%s: damaged record at %lu", name, (unsigned long)pos);
            break;
        }
        free(meta);
        meta = t20_alloc(rec.meta_len + 1);
        if (read_n(in, meta, rec.meta_len) != rec.meta_len ||
            read_n(in, crcb, 4) != 4) {
            t20_log(T20_WARN, "%s: cut short at %lu", name, (unsigned long)pos);
            break;
        }
        crc = t20_crc32(0, fixed, sizeof fixed);
        crc = t20_crc32(crc, meta, rec.meta_len);
        if (crc != t20_get32(crcb)) {
            t20_log(T20_WARN, "%s: damaged record at %lu", name, (unsigned long)pos);
            break;
        }
        rec.meta = meta;
        rec.data_off = pos + sizeof fixed + rec.meta_len + 4;

        /* the data: checked as it streams past; small kinds are kept */
        keep.len = 0;
        left = rec.data_len;
        crc = 0;
        while (left) {
            uint32_t n = left > CHUNK ? CHUNK : (uint32_t)left;
            t20_busy();
            if (read_n(in, chunk, n) != n) break;
            crc = t20_crc32(crc, chunk, n);
            if (rec.type == T20_REC_SNAPSHOT || rec.type == T20_REC_SYMLINK)
                t20_buf_mem(&keep, chunk, n);
            left -= n;
        }
        if (left || read_n(in, crcb, 4) != 4) {
            t20_log(T20_WARN, "%s: cut short at %lu", name, (unsigned long)pos);
            break;
        }
        rec.data_crc = crc;
        rec.data_ok = crc == t20_get32(crcb);
        if (rec.type == T20_REC_SNAPSHOT || rec.type == T20_REC_SYMLINK) {
            t20_buf_u8(&keep, 0);
            rec.data = keep.p;
        }
        pos = rec.data_off + rec.data_len + 4;
        if (fn && fn(&rec, ctx) != T20_OK) {
            result = T20_STOPPED;
            break;
        }
    }
out:
    t20_buf_free(&keep);
    free(meta);
    free(chunk);
    t20_in_close(in);
    free(name);
    return result;
}

int t20_seg_read_one(t20_store *st, uint32_t segno, uint64_t rec_off,
                     t20_record *rec)
{
    char *name = t20_seg_name(segno);
    t20_in *in = t20_store_open(st, name, rec_off);
    uint8_t fixed[T20_REC_FIXED], crcb[4];
    uint8_t *meta = NULL, *data = NULL;
    uint32_t crc;

    memset(rec, 0, sizeof *rec);
    if (!in) {
        free(name);
        return T20_ERR;
    }
    if (read_n(in, fixed, sizeof fixed) != sizeof fixed ||
        t20_get32(fixed) != T20_REC_MAGIC)
        goto bad;
    rec->type = fixed[4];
    rec->flags = fixed[5];
    rec->meta_len = t20_get32(fixed + 8);
    rec->data_len = t20_get64(fixed + 12);
    if (rec->meta_len > 0x100000u || rec->data_len > 0x7fffffffu) goto bad;
    meta = t20_alloc(rec->meta_len + 1);
    if (read_n(in, meta, rec->meta_len) != rec->meta_len || read_n(in, crcb, 4) != 4)
        goto bad;
    crc = t20_crc32(t20_crc32(0, fixed, sizeof fixed), meta, rec->meta_len);
    if (crc != t20_get32(crcb)) goto bad;
    data = t20_alloc((size_t)rec->data_len + 1);
    if (read_n(in, data, (uint32_t)rec->data_len) != rec->data_len ||
        read_n(in, crcb, 4) != 4)
        goto bad;
    rec->rec_off = rec_off;
    rec->data_off = rec_off + sizeof fixed + rec->meta_len + 4;
    rec->meta = meta;
    rec->data = data;
    rec->data_crc = t20_crc32(0, data, (size_t)rec->data_len);
    rec->data_ok = rec->data_crc == t20_get32(crcb);
    t20_in_close(in);
    free(name);
    return rec->data_ok ? T20_OK : T20_ERR;
bad:
    t20_log(T20_ERROR, "%s: damaged record at %lu", name, (unsigned long)rec_off);
    free(meta);
    free(data);
    memset(rec, 0, sizeof *rec);
    t20_in_close(in);
    free(name);
    return T20_ERR;
}

void t20_record_free(t20_record *rec)
{
    free((void *)rec->meta);
    free((void *)rec->data);
    memset(rec, 0, sizeof *rec);
}

int t20_filemeta_decode(const t20_record *rec, t20_filemeta *fm)
{
    t20_rd r = { rec->meta, rec->meta_len, 0, 0 };
    fm->path = t20_rd_str(&r);
    t20_meta_decode(&r, &fm->m);
    fm->session = t20_rd_u32(&r);
    if (r.bad) {
        free(fm->path);
        fm->path = NULL;
        return T20_ERR;
    }
    return T20_OK;
}

int t20_snapmeta_decode(const t20_record *rec, t20_snapmeta *sm)
{
    t20_rd r = { rec->meta, rec->meta_len, 0, 0 };
    sm->source = t20_rd_str(&r);
    sm->session = t20_rd_u32(&r);
    sm->time = (int64_t)t20_rd_u64(&r);
    sm->count = t20_rd_u32(&r);
    if (r.bad) {
        free(sm->source);
        sm->source = NULL;
        return T20_ERR;
    }
    return T20_OK;
}

int t20_endmeta_decode(const t20_record *rec, t20_endmeta *em)
{
    t20_rd r = { rec->meta, rec->meta_len, 0, 0 };
    em->session = t20_rd_u32(&r);
    em->time = (int64_t)t20_rd_u64(&r);
    em->files = t20_rd_u32(&r);
    em->bytes = t20_rd_u64(&r);
    em->first_seg = t20_rd_u32(&r);
    return r.bad ? T20_ERR : T20_OK;
}

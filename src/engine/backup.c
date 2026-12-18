/*
 * Twenty20 engine: backing up into a set.
 *
 * A backup is one session: its records go into new segments (never into
 * old ones), then a Snapshot record for each source, then an END record.
 * Only after the END record is on the disk (and read back, with verify)
 * is the catalog saved. A backup that stops before that leaves segments the
 * catalog doesn't know; the next backup puts them aside.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "backup.h"
#include "compress.h"
#include "format.h"
#include "scan.h"
#include "segread.h"

#define CHUNK 65536u

typedef struct {
    t20_set *s;
    const t20_backup_opts *o;
    t20_backup_result *r;
    t20_out *out;
    uint32_t seg, first_seg, session;
    int64_t now;
    uint8_t *chunk;
    t20_progress pr;
    int stop;
    long written;            /* files written, for test_crash_after */
} job;

static int tick(job *j)
{
    if (!j->stop && j->o->progress && j->o->progress(&j->pr, j->o->ctx))
        j->stop = 1;
    return j->stop;
}

/* ---- segments ------------------------------------------------------------ */
static int seg_open(job *j)
{
    uint8_t h[T20_SEG_HDR_LEN];
    char *name = t20_seg_name(j->seg);

    j->out = t20_store_create(j->s->st, name);
    free(name);
    if (!j->out) return T20_ERR;
    memset(h, 0, sizeof h);
    memcpy(h, T20_SEG_MAGIC, 8);
    memcpy(h + 8, j->s->id, 8);
    t20_put32(h + 16, j->seg);
    t20_put32(h + 20, j->session);
    t20_put64(h + 24, (uint64_t)j->now);
    return t20_out_write(j->out, h, sizeof h);
}

static int seg_close(job *j)
{
    int r = T20_OK;
    if (j->out) {
        r = t20_out_close(j->out);
        j->out = NULL;
    }
    return r;
}

/* make room for a record of len bytes: a new segment when this one is full */
static int seg_room(job *j, uint64_t len)
{
    if (j->out && t20_out_pos(j->out) > T20_SEG_HDR_LEN &&
        t20_out_pos(j->out) + len > j->s->seg_limit) {
        if (seg_close(j) != T20_OK) return T20_ERR;
        j->seg++;
    }
    if (!j->out) return seg_open(j);
    return T20_OK;
}

/* write a record's head (magic to hdr_crc); returns its offset */
static int rec_head(job *j, uint8_t type, uint8_t flags, const t20_buf *meta,
                    uint64_t data_len, uint64_t *rec_off, uint64_t *data_off)
{
    uint8_t fixed[T20_REC_FIXED], crcb[4];
    uint32_t crc;

    if (seg_room(j, T20_REC_FIXED + meta->len + 4 + data_len + 4) != T20_OK)
        return T20_ERR;
    *rec_off = t20_out_pos(j->out);
    t20_put32(fixed, T20_REC_MAGIC);
    fixed[4] = type;
    fixed[5] = flags;
    fixed[6] = fixed[7] = 0;
    t20_put32(fixed + 8, (uint32_t)meta->len);
    t20_put64(fixed + 12, data_len);
    crc = t20_crc32(0, fixed, sizeof fixed);
    crc = t20_crc32(crc, meta->p, meta->len);
    t20_put32(crcb, crc);
    if (t20_out_write(j->out, fixed, sizeof fixed) != T20_OK ||
        t20_out_write(j->out, meta->p, (uint32_t)meta->len) != T20_OK ||
        t20_out_write(j->out, crcb, 4) != T20_OK)
        return T20_ERR;
    *data_off = t20_out_pos(j->out);
    return T20_OK;
}

static int rec_tail(job *j, uint32_t crc)
{
    uint8_t crcb[4];
    t20_put32(crcb, crc);
    return t20_out_write(j->out, crcb, 4);
}

/* a whole record from memory */
static int rec_write(job *j, uint8_t type, const t20_buf *meta, const void *data,
                     uint32_t len, uint64_t *rec_off)
{
    uint64_t data_off;
    if (rec_head(j, type, 0, meta, len, rec_off, &data_off) != T20_OK ||
        t20_out_write(j->out, data, len) != T20_OK ||
        rec_tail(j, t20_crc32(0, data, len)) != T20_OK)
        return T20_ERR;
    return T20_OK;
}

/* ---- one file --------------------------------------------------------------- */
/* Read the whole file into memory for packing; NULL when memory is short
 * (then it is stored as it is, read as it goes). A file that shrank is
 * padded and flagged. */
static uint8_t *read_whole(job *j, FILE *in, const char *path, uint64_t size,
                           uint8_t *flags, int *stopped)
{
    uint8_t *buf = malloc((size_t)size);
    size_t at = 0;
    if (!buf) return NULL;
    while (at < size) {
        size_t want = size - at > CHUNK ? CHUNK : (size_t)(size - at);
        size_t got = fread(buf + at, 1, want, in);
        if (got < want) {
            memset(buf + at + got, 0, want - got);
            if (!(*flags & T20_RF_INCOMPLETE)) {
                t20_log(T20_WARN, "%s changed while it was backed up: stored incomplete", path);
                *flags |= T20_RF_INCOMPLETE;
            }
        }
        at += want;
        j->pr.bytes_done += want;
        if (tick(j)) {
            *stopped = 1;
            break;
        }
    }
    return buf;
}

/* Store the file at path. Returns T20_OK and fills f; T20_ERR when the file
 * can't be read (logged; the set is fine); T20_STOPPED; or -10 when the set
 * can't be written (fatal). */
#define SET_FAILED -10

static int store_file(job *j, const char *path, const char *origin,
                      const t20_meta *m, t20_file *f)
{
    t20_buf meta = { 0 };
    uint64_t rec_off, data_off, left;
    uint32_t crc = 0;
    uint8_t flags = 0;
    FILE *in = NULL;
    char target[1024];
    long tlen = 0;
    int r = T20_OK, stopped = 0;
    uint8_t *whole = NULL;
    uint64_t stored = m->size;

    /* open it first: if that fails nothing is written */
    if (m->type == T20_T_SYMLINK) {
        tlen = readlink(path, target, sizeof target - 1);
        if (tlen < 0) {
            t20_log(T20_ERROR, "%s: %s", path, strerror(errno));
            return T20_ERR;
        }
    } else if ((in = fopen(path, "rb")) == NULL) {
        t20_log(T20_ERROR, "%s: %s", path, strerror(errno));
        return T20_ERR;
    }

    t20_buf_str(&meta, origin);
    t20_meta_encode(&meta, m);
    t20_buf_u32(&meta, j->session);

    if (m->type == T20_T_SYMLINK) {
        if (rec_write(j, T20_REC_SYMLINK, &meta, target, (uint32_t)tlen, &rec_off) != T20_OK) {
            t20_buf_free(&meta);
            return SET_FAILED;
        }
        data_off = rec_off + T20_REC_FIXED + meta.len + 4;
        crc = t20_crc32(0, target, (size_t)tlen);
        left = 0;
        j->pr.bytes_done += (uint64_t)tlen;
    } else if (j->s->compress && m->size > 64 && m->size <= T20_COMPRESS_MAX &&
               t20_compressible(path) &&
               (whole = read_whole(j, in, path, m->size, &flags, &stopped)) != NULL) {
        /* packed in memory, so the record's length is known first */
        uint8_t *packed = NULL;
        size_t plen = stopped ? 0 : t20_pack_blocks(whole, (size_t)m->size, &packed);
        const uint8_t *data = plen ? packed : whole;
        uint64_t dlen = plen ? plen : m->size;
        if (fgetc(in) != EOF)
            t20_log(T20_WARN, "%s grew while it was backed up: stored as it was", path);
        fclose(in);
        if (stopped) {
            free(whole);
            t20_buf_free(&meta);
            return T20_STOPPED;
        }
        if (plen) flags |= T20_RF_COMPRESSED;
        crc = t20_crc32(0, data, (size_t)dlen);
        if (rec_head(j, T20_REC_FILE, flags, &meta, dlen, &rec_off, &data_off) != T20_OK ||
            t20_out_write(j->out, data, (uint32_t)dlen) != T20_OK ||
            rec_tail(j, crc) != T20_OK) {
            free(whole);
            free(packed);
            t20_buf_free(&meta);
            return SET_FAILED;
        }
        free(whole);
        free(packed);
        stored = dlen;
        left = 0;
    } else {
        if (rec_head(j, T20_REC_FILE, 0, &meta, m->size, &rec_off, &data_off) != T20_OK) {
            fclose(in);
            t20_buf_free(&meta);
            return SET_FAILED;
        }
        left = m->size;
        while (left) {
            uint32_t want = left > CHUNK ? CHUNK : (uint32_t)left;
            size_t got = fread(j->chunk, 1, want, in);
            if (got < want) {
                /* the file shrank (or can't be read further): pad it, so
                 * the record keeps the length it announced */
                memset(j->chunk + got, 0, want - got);
                if (!(flags & T20_RF_INCOMPLETE)) {
                    t20_log(T20_WARN, "%s changed while it was backed up: stored incomplete",
                            path);
                    flags |= T20_RF_INCOMPLETE;
                }
            }
            crc = t20_crc32(crc, j->chunk, want);
            if (t20_out_write(j->out, j->chunk, want) != T20_OK) {
                fclose(in);
                t20_buf_free(&meta);
                return SET_FAILED;
            }
            left -= want;
            j->pr.bytes_done += want;
            if (tick(j)) {
                r = T20_STOPPED;
                break;
            }
        }
        if (r == T20_OK && fgetc(in) != EOF)
            t20_log(T20_WARN, "%s grew while it was backed up: stored as it was", path);
        fclose(in);
        if (r == T20_STOPPED) {
            t20_buf_free(&meta);
            return r;
        }
        if (rec_tail(j, crc) != T20_OK) {
            t20_buf_free(&meta);
            return SET_FAILED;
        }
    }
    t20_buf_free(&meta);

    memset(f, 0, sizeof *f);
    f->path = (char *)origin;
    f->m = *m;
    f->flags = flags;
    f->crc = crc;
    f->session = j->session;
    f->seg = j->seg;
    f->rec_off = rec_off;
    f->data_off = data_off;
    f->stored = m->type == T20_T_SYMLINK ? (uint64_t)tlen : stored;
    if (flags & T20_RF_INCOMPLETE) j->r->errors++;
    return T20_OK;
}

/* ---- one source -------------------------------------------------------------- */
static int backup_source(job *j, const char *source, const t20_skip *skip, int nskip)
{
    t20_scan sc;
    t20_buf meta = { 0 }, data = { 0 };
    t20_snapshot snap;
    uint64_t rec_off;
    uint32_t i;
    int r = T20_OK;

    t20_log(T20_INFO, "Scanning %s", source);
    j->pr.phase = "Scanning";
    j->pr.current = source;
    if (tick(j)) return T20_STOPPED;
    if (t20_scan_source(source, j->o->sel, skip, nskip, &sc) != T20_OK) {
        j->r->errors++;                  /* logged; the other sources go on */
        return T20_OK;
    }
    j->r->errors += sc.errors;
    j->r->files_chosen += sc.files;
    j->pr.phase = "Copying";
    j->pr.files_total += sc.files;
    j->pr.bytes_total += sc.bytes;

    for (i = 0; i < sc.n && r == T20_OK; i++) {
        t20_entry *e = &sc.e[i];
        long idx;
        char *rel, *path, *origin;
        t20_file f;
        int k;

        if (e->m.type != T20_T_FILE && e->m.type != T20_T_SYMLINK) continue;
        idx = t20_cat_match(j->s->cat, e->name, &e->m);
        if (idx >= 0) {                              /* already in the set */
            e->seg = j->s->cat->files[idx].seg;
            e->rec_off = j->s->cat->files[idx].rec_off;
            j->r->files_matched++;
            j->pr.files_done++;
            j->pr.bytes_total -= e->m.size;
            continue;
        }
        rel = t20_entry_path(sc.e, i);
        path = t20_path_join(source, rel);
        origin = t20_path_join(source, rel);
        j->pr.current = path;
        if (tick(j)) {
            r = T20_STOPPED;
        } else if ((k = store_file(j, path, origin, &e->m, &f)) == T20_OK) {
            t20_cat_add_file(j->s->cat, &f);
            e->seg = f.seg;
            e->rec_off = f.rec_off;
            j->r->files_copied++;
            j->r->bytes_copied += f.stored;
            j->written++;
            if (j->o->test_crash_after && j->written >= j->o->test_crash_after)
                r = T20_STOPPED, j->stop = 2;
        } else if (k == T20_ERR) {
            j->r->errors++;                          /* unreadable: left out */
        } else {
            r = k == SET_FAILED ? T20_ERR : k;
            if (k == SET_FAILED) j->stop = 3;
        }
        j->pr.files_done++;
        j->pr.current = NULL;
        free(rel);
        free(path);
        free(origin);
    }

    if (r == T20_OK) {
        t20_buf_str(&meta, source);
        t20_buf_u32(&meta, j->session);
        t20_buf_u64(&meta, (uint64_t)j->now);
        t20_buf_u32(&meta, sc.n);
        t20_snap_encode(&data, sc.e, sc.n);
        if (rec_write(j, T20_REC_SNAPSHOT, &meta, data.p, (uint32_t)data.len, &rec_off) != T20_OK) {
            r = T20_ERR;
            j->stop = 3;
        } else {
            memset(&snap, 0, sizeof snap);
            snap.source = t20_strdup(source);
            snap.session = j->session;
            snap.time = j->now;
            snap.seg = j->seg;
            snap.rec_off = rec_off;
            snap.count = sc.n;
            snap.e = sc.e;                           /* the catalog takes them */
            t20_cat_add_snapshot(j->s->cat, &snap);
            sc.e = NULL;
            sc.n = 0;
        }
    }
    t20_buf_free(&meta);
    t20_buf_free(&data);
    t20_scan_free(&sc);
    return r;
}

/* ---- the backup -------------------------------------------------------------- */
int t20_backup(t20_set *s, const t20_backup_opts *o, t20_backup_result *res)
{
    job j;
    t20_skip skip[1];
    int nskip = 0, i, r = T20_OK;
    t20_buf meta = { 0 };
    uint64_t rec_off;

    memset(res, 0, sizeof *res);
    if (o->recycle) {
        t20_log(T20_INFO, "Recycle: emptying the set");
        if (t20_set_recycle(s) != T20_OK) return T20_ERR;
    } else {
        r = t20_set_check(s);
        if (r != T20_OK) return r;
    }

    memset(&j, 0, sizeof j);
    j.s = s;
    j.o = o;
    j.r = res;
    j.session = s->cat->next_session;
    j.seg = j.first_seg = s->cat->next_segment;
    j.now = (int64_t)time(NULL);
    j.chunk = t20_alloc(CHUNK);
    res->session = j.session;

    /* never back up the set into itself */
    if (t20_store_local(s->st) && t20_stat_dir(t20_store_where(s->st), &skip[0]) == T20_OK)
        nskip = 1;

    for (i = 0; i < o->nsources && r == T20_OK; i++) {
        char *src = t20_path_norm(o->sources[i]);
        r = backup_source(&j, src, skip, nskip);
        free(src);
    }

    if (j.stop == 2) {                         /* test: the "crash" */
        seg_close(&j);
        free(j.chunk);
        return T20_STOPPED;
    }
    if (r == T20_OK) {
        t20_buf_u32(&meta, j.session);
        t20_buf_u64(&meta, (uint64_t)j.now);
        t20_buf_u32(&meta, (uint32_t)res->files_copied);
        t20_buf_u64(&meta, res->bytes_copied);
        t20_buf_u32(&meta, j.first_seg);
        if (rec_write(&j, T20_REC_END, &meta, "", 0, &rec_off) != T20_OK) r = T20_ERR;
        t20_buf_free(&meta);
    }
    if (seg_close(&j) != T20_OK) r = T20_ERR;
    free(j.chunk);
    if (r != T20_OK) {
        /* the segments stay unfinished; the next backup puts them aside.
         * Reload the catalog so this run leaves no trace in memory. */
        t20_catalog *c = t20_cat_load(s->st, s->id);
        if (c) {
            t20_cat_free(s->cat);
            s->cat = c;
        }
        if (r == T20_STOPPED) t20_log(T20_WARN, "stopped: the set is as it was before");
        else {
            res->broke_off = 1;
            res->errors++;
            t20_log(T20_WARN, "the backup broke off: the set is as it was before");
        }
        return r;
    }

    if (o->verify) {
        unsigned long recs, bad;
        int k;
        t20_log(T20_INFO, "Verifying");
        j.pr.files_total = res->files_copied;
        k = t20_set_verify(s, j.first_seg, j.seg, &recs, &bad, &j.pr, o->progress, o->ctx);
        if (k == T20_STOPPED) {
            /* the backup is whole: keep it, unchecked */
            res->verify_stopped = 1;
            t20_log(T20_WARN, "verify stopped: the backup is saved but wasn't checked");
        } else if (k != T20_OK) {
            t20_log(T20_ERROR, "verify: %lu of %lu records are bad", bad, recs);
            res->errors += bad ? bad : 1;
        }
    }

    {
        t20_session ss;
        ss.no = j.session;
        ss.time = j.now;
        ss.first_seg = j.first_seg;
        ss.last_seg = j.seg;
        ss.files = (uint32_t)res->files_copied;
        ss.bytes = res->bytes_copied;
        t20_cat_add_session(s->cat, &ss);
    }
    if (o->test_no_catalog) return T20_OK;
    if (t20_cat_save(s->cat, s->st) != T20_OK) return T20_ERR;
    return res->errors ? T20_ERR : T20_OK;
}

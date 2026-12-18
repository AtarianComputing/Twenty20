/*
 * Twenty20 engine: a backup set.
 *
 * SET.INF is text, one "key = value" per line:
 *   format, name, id (16 hex digits), created (Unix time), segment_limit
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "format.h"
#include "segread.h"
#include "set.h"

/* ---- segment names in the store -------------------------------------------- */
typedef struct {
    uint32_t *n;
    size_t count, cap;
    int has_inf;
} seglist;

static int list_cb(const char *name, uint64_t size, void *ctx)
{
    seglist *l = ctx;
    unsigned long n;
    char ext[4];

    (void)size;
    if (strcmp(name, T20_SET_INF) == 0) l->has_inf = 1;
    if (strlen(name) == 12 && (name[0] == 'S' || name[0] == 's') &&
        sscanf(name + 1, "%7lu.%3s", &n, ext) == 2 &&
        (strcmp(ext, "SEG") == 0 || strcmp(ext, "seg") == 0) && n > 0) {
        T20_GROW(l->n, l->count + 1, l->cap);
        l->n[l->count++] = (uint32_t)n;
    }
    return T20_OK;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static int list_segments(t20_store *st, seglist *l)
{
    memset(l, 0, sizeof *l);
    if (t20_store_list(st, list_cb, l) != T20_OK) return T20_ERR;
    qsort(l->n, l->count, sizeof *l->n, cmp_u32);
    return T20_OK;
}

/* ---- SET.INF ------------------------------------------------------------- */
static void make_id(uint8_t id[8])
{
    /* unique enough to tell sets apart: time, process, clock, an address */
    uint32_t a = (uint32_t)time(NULL), b = (uint32_t)getpid();
    uint32_t c = (uint32_t)clock(), d = (uint32_t)(uintptr_t)&a;
    uint8_t mix[16];
    t20_put32(mix, a);
    t20_put32(mix + 4, b);
    t20_put32(mix + 8, c);
    t20_put32(mix + 12, d);
    t20_put32(id, t20_crc32(0, mix, 16));
    t20_put32(id + 4, t20_crc32(0x5a5a5a5au, mix, 16) ^ a);
}

static int write_inf(t20_set *s)
{
    char *t = t20_sprintf(
        "# Twenty20 backup set. Don't edit or delete the files in this folder.\n"
        "format = 1\n"
        "name = %s\n"
        "id = %02x%02x%02x%02x%02x%02x%02x%02x\n"
        "created = %lld\n"
        "segment_limit = %llu\n"
        "compression = %s\n",
        s->name, s->id[0], s->id[1], s->id[2], s->id[3], s->id[4], s->id[5],
        s->id[6], s->id[7], (long long)s->created, (unsigned long long)s->seg_limit,
        s->compress ? "fast" : "none");
    int r = t20_store_put(s->st, T20_SET_INF, t, (uint32_t)strlen(t));
    free(t);
    return r;
}

static char *trim(char *s)
{
    char *e;
    while (isspace((unsigned char)*s)) s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static int read_inf(t20_set *s)
{
    char *text = t20_store_get(s->st, T20_SET_INF, NULL), *line, *next;
    int have_id = 0, format = 0;

    if (!text) {
        t20_log(T20_ERROR, "%s is not a Twenty20 backup set (no %s)",
                t20_store_where(s->st), T20_SET_INF);
        return T20_ERR;
    }
    for (line = text; line; line = next) {
        char *eq, *k, *v;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (*line == '#' || !(eq = strchr(line, '='))) continue;
        *eq = 0;
        k = trim(line);
        v = trim(eq + 1);
        if (!strcmp(k, "format")) format = atoi(v);
        else if (!strcmp(k, "name")) { free(s->name); s->name = t20_strdup(v); }
        else if (!strcmp(k, "created")) s->created = strtoll(v, NULL, 10);
        else if (!strcmp(k, "segment_limit")) s->seg_limit = strtoull(v, NULL, 10);
        else if (!strcmp(k, "compression")) s->compress = !strcmp(v, "fast");
        else if (!strcmp(k, "id") && strlen(v) == 16) {
            int i;
            for (i = 0; i < 8; i++) {
                unsigned x;
                sscanf(v + 2 * i, "%2x", &x);
                s->id[i] = (uint8_t)x;
            }
            have_id = 1;
        }
    }
    free(text);
    if (format != 1 || !have_id) {
        t20_log(T20_ERROR, "%s: %s is damaged or from a newer Twenty20",
                t20_store_where(s->st), T20_SET_INF);
        return T20_ERR;
    }
    if (!s->name) s->name = t20_strdup("Backup");
    if (s->seg_limit < 1024 * 1024) s->seg_limit = T20_SEG_LIMIT_DEFAULT;
    return T20_OK;
}

/* ---- create, open, close ---------------------------------------------------- */
t20_set *t20_set_create(const char *dir, const char *name, uint64_t seg_limit,
                        int compress)
{
    t20_set *s;
    seglist l;

    t20_store *st = t20_store_at(dir, 1);
    if (!st) return NULL;
    if (list_segments(st, &l) != T20_OK) {
        t20_store_close(st);
        return NULL;
    }
    free(l.n);
    if (l.has_inf || l.count) {
        t20_log(T20_ERROR, "%s already holds a backup set", t20_store_where(st));
        t20_store_close(st);
        return NULL;
    }
    s = t20_alloc(sizeof *s);
    s->st = st;
    s->name = t20_strdup(name);
    s->created = (int64_t)time(NULL);
    s->seg_limit = seg_limit ? seg_limit : T20_SEG_LIMIT_DEFAULT;
    s->compress = compress;
    make_id(s->id);
    s->cat = t20_cat_new(s->id);
    if (write_inf(s) != T20_OK || t20_cat_save(s->cat, s->st) != T20_OK) {
        t20_set_close(s);
        return NULL;
    }
    return s;
}

static t20_set *open_set(const char *dir, int want_catalog)
{
    t20_set *s;
    t20_store *st = t20_store_at(dir, 0);

    if (!st) return NULL;
    s = t20_alloc(sizeof *s);
    s->st = st;
    if (read_inf(s) != T20_OK) {
        t20_set_close(s);
        return NULL;
    }
    if (!want_catalog) {
        s->cat = t20_cat_new(s->id);
        return s;
    }
    s->cat = t20_cat_load(st, s->id);
    if (!s->cat) {
        t20_log(T20_ERROR, "%s: the catalog is missing or damaged: rebuild it",
                t20_store_where(st));
        t20_set_close(s);
        return NULL;
    }
    return s;
}

t20_set *t20_set_open(const char *dir)
{
    return open_set(dir, 1);
}

t20_set *t20_set_open_nocatalog(const char *dir)
{
    return open_set(dir, 0);
}

void t20_set_close(t20_set *s)
{
    if (!s) return;
    t20_cat_free(s->cat);
    t20_store_close(s->st);
    free(s->name);
    free(s);
}

/* ---- segments the catalog doesn't know --------------------------------- */
static void put_aside(t20_set *s, uint32_t segno)
{
    char *from = t20_seg_name(segno);
    char *to = t20_sprintf(T20_SEG_CUT_FMT, (unsigned long)segno);
    t20_log(T20_WARN, "%s is from a backup that didn't finish: renamed to %s",
            from, to);
    t20_store_rename(s->st, from, to);
    free(from);
    free(to);
}

/* the sizes of the segments from first on */
typedef struct {
    uint32_t first;
    uint32_t *n;
    uint64_t *size;
    size_t count, cap, cap2;
} segsizes;

static int size_cb(const char *name, uint64_t size, void *ctx)
{
    segsizes *z = ctx;
    unsigned long n;
    char ext[4];
    if (strlen(name) == 12 && (name[0] == 'S' || name[0] == 's') &&
        sscanf(name + 1, "%7lu.%3s", &n, ext) == 2 &&
        (strcmp(ext, "SEG") == 0 || strcmp(ext, "seg") == 0) && n >= z->first) {
        T20_GROW(z->n, z->count + 1, z->cap);
        T20_GROW(z->size, z->count + 1, z->cap2);
        z->n[z->count] = (uint32_t)n;
        z->size[z->count++] = size;
    }
    return T20_OK;
}

/* Does the segment end with an END record (a finished backup)? A session's
 * END record is the last thing written to its last segment, so only the
 * segment's tail is read: a few hundred bytes, not the whole segment (which
 * over FTP could take many minutes). */
#define TAIL 512
static int ends_session(t20_store *st, uint32_t segno, uint64_t size)
{
    uint8_t b[TAIL];
    char *name;
    t20_in *in;
    uint32_t len, got = 0, k;
    long r;

    if (size < T20_SEG_HDR_LEN + T20_REC_FIXED + 8) return 0;
    len = size - T20_SEG_HDR_LEN < TAIL ? (uint32_t)(size - T20_SEG_HDR_LEN) : TAIL;
    name = t20_seg_name(segno);
    in = t20_store_open(st, name, size - len);
    free(name);
    if (!in) return 0;
    while (got < len && (r = t20_in_read(in, b + got, len - got)) > 0) got += (uint32_t)r;
    t20_in_close(in);
    if (got != len) return 0;
    for (k = 0; k + T20_REC_FIXED + 8 <= len; k++) {
        uint32_t mlen;
        if (t20_get32(b + k) != T20_REC_MAGIC || b[k + 4] != T20_REC_END) continue;
        mlen = t20_get32(b + k + 8);
        if (t20_get64(b + k + 12) != 0 ||                     /* no data */
            (uint64_t)k + T20_REC_FIXED + mlen + 8 != len)     /* ends the segment */
            continue;
        if (t20_crc32(0, b + k, T20_REC_FIXED + mlen) == t20_get32(b + k + T20_REC_FIXED + mlen))
            return 1;
    }
    return 0;
}

int t20_set_check(t20_set *s)
{
    seglist l;
    size_t i;
    int ended = 0;

    segsizes z;

    memset(&z, 0, sizeof z);
    z.first = s->cat->next_segment;
    if (t20_store_list(s->st, size_cb, &z) != T20_OK) return T20_ERR;
    for (i = 0; i < z.count && !ended; i++)
        ended = ends_session(s->st, z.n[i], z.size[i]);
    free(z.n);
    free(z.size);
    if (!z.count) return T20_OK;                  /* nothing unknown: the usual case */
    if (list_segments(s->st, &l) != T20_OK) return T20_ERR;
    if (ended) {
        free(l.n);
        t20_log(T20_ERROR, "the catalog is out of date: update it first");
        return T20_OUTOFDATE;
    }
    for (i = 0; i < l.count; i++)
        if (l.n[i] >= s->cat->next_segment) put_aside(s, l.n[i]);
    free(l.n);
    return T20_OK;
}

/* records of one session, gathered until its END record */
typedef struct {
    t20_set *s;
    uint32_t segno, session;
    t20_file *files;
    size_t nfiles, capfiles;
    t20_snapshot *snaps;
    size_t nsnaps, capsnaps;
    int ended;
    t20_endmeta end;
    int bad;
} pending;

static void pending_clear(pending *p)
{
    size_t i;
    for (i = 0; i < p->nfiles; i++) free(p->files[i].path);
    for (i = 0; i < p->nsnaps; i++) t20_snapshot_free(&p->snaps[i]);
    p->nfiles = p->nsnaps = 0;
    p->ended = 0;
}

static int gather(const t20_record *rec, void *ctx)
{
    pending *p = ctx;

    if (rec->type == T20_REC_FILE || rec->type == T20_REC_SYMLINK) {
        t20_filemeta fm;
        t20_file f;
        if (t20_filemeta_decode(rec, &fm) != T20_OK) { p->bad = 1; return T20_OK; }
        memset(&f, 0, sizeof f);
        f.path = fm.path;
        f.m = fm.m;
        f.flags = rec->flags;
        f.crc = rec->data_crc;
        f.session = fm.session;
        f.seg = p->segno;
        f.rec_off = rec->rec_off;
        f.data_off = rec->data_off;
        f.stored = rec->data_len;
        if (!rec->data_ok) {
            t20_log(T20_WARN, "%s: damaged in segment %lu", f.path, (unsigned long)p->segno);
            f.seg = T20_NOSEG;
        }
        T20_GROW(p->files, p->nfiles + 1, p->capfiles);
        p->files[p->nfiles++] = f;
    } else if (rec->type == T20_REC_SNAPSHOT) {
        t20_snapmeta sm;
        t20_snapshot sn;
        if (t20_snapmeta_decode(rec, &sm) != T20_OK || !rec->data_ok) {
            p->bad = 1;
            return T20_OK;
        }
        memset(&sn, 0, sizeof sn);
        sn.source = sm.source;
        sn.session = sm.session;
        sn.time = sm.time;
        sn.count = sm.count;
        sn.seg = p->segno;
        sn.rec_off = rec->rec_off;
        sn.e = t20_snap_decode(rec->data, (size_t)rec->data_len, sm.count);
        if (!sn.e) {
            free(sn.source);
            p->bad = 1;
            return T20_OK;
        }
        T20_GROW(p->snaps, p->nsnaps + 1, p->capsnaps);
        p->snaps[p->nsnaps++] = sn;
    } else if (rec->type == T20_REC_END) {
        if (t20_endmeta_decode(rec, &p->end) == T20_OK) p->ended = 1;
    }
    return T20_OK;
}

static void commit(pending *p)
{
    t20_catalog *c = p->s->cat;
    t20_session ss;
    size_t i;

    for (i = 0; i < p->nfiles; i++) t20_cat_add_file(c, &p->files[i]);
    for (i = 0; i < p->nsnaps; i++) {
        t20_cat_add_snapshot(c, &p->snaps[i]);   /* takes the entries */
        p->snaps[i].e = NULL;
        p->snaps[i].source = NULL;
    }
    ss.no = p->end.session;
    ss.time = p->end.time;
    ss.first_seg = p->end.first_seg;
    ss.last_seg = p->segno;
    ss.files = p->end.files;
    ss.bytes = p->end.bytes;
    t20_cat_add_session(c, &ss);
    t20_log(T20_INFO, "added session %lu from the segments", (unsigned long)ss.no);
    p->nsnaps = 0;
    pending_clear(p);
}

/* move what q gathered into p */
static void merge(pending *p, pending *q)
{
    size_t i;
    for (i = 0; i < q->nfiles; i++) {
        T20_GROW(p->files, p->nfiles + 1, p->capfiles);
        p->files[p->nfiles++] = q->files[i];
    }
    for (i = 0; i < q->nsnaps; i++) {
        T20_GROW(p->snaps, p->nsnaps + 1, p->capsnaps);
        p->snaps[p->nsnaps++] = q->snaps[i];
    }
    if (q->ended) {
        p->ended = 1;
        p->end = q->end;
    }
    p->segno = q->segno;
    q->nfiles = q->nsnaps = 0;
    q->ended = 0;
}

int t20_set_update(t20_set *s)
{
    seglist l;
    pending p, q;
    size_t i, k, start = 0;
    uint32_t cur = 0;            /* session being gathered, 0 for none */
    int added = 0;

    if (list_segments(s->st, &l) != T20_OK) return T20_ERR;
    memset(&p, 0, sizeof p);
    memset(&q, 0, sizeof q);
    p.s = q.s = s;
    for (i = 0; i < l.count; i++) {
        t20_seghdr h;
        if (l.n[i] < s->cat->next_segment) continue;
        q.segno = l.n[i];
        q.bad = 0;
        memset(&h, 0, sizeof h);
        if (t20_seg_read(s->st, l.n[i], s->id, &h, gather, &q) != T20_OK)
            q.bad = 1;
        if (cur && h.session != cur) {           /* that session never finished */
            for (k = start; k < i; k++) put_aside(s, l.n[k]);
            pending_clear(&p);
            cur = 0;
        }
        if (!cur) start = i;
        if (q.bad) {                             /* damaged: its session is lost */
            for (k = start; k <= i; k++) put_aside(s, l.n[k]);
            pending_clear(&p);
            pending_clear(&q);
            cur = 0;
            continue;
        }
        cur = h.session;
        merge(&p, &q);
        if (p.ended && p.end.session == cur) {
            commit(&p);
            added++;
            cur = 0;
        }
    }
    if (cur)
        for (k = start; k < l.count; k++) put_aside(s, l.n[k]);
    pending_clear(&p);
    pending_clear(&q);
    free(p.files);
    free(p.snaps);
    free(q.files);
    free(q.snaps);
    free(l.n);
    if (added && t20_cat_save(s->cat, s->st) != T20_OK) return T20_ERR;
    if (!added) t20_log(T20_INFO, "the catalog is up to date");
    return T20_OK;
}

/* ---- rebuild and older Snapshots -------------------------------------------------- */
int t20_set_rebuild(t20_set *s)
{
    t20_cat_reset(s->cat);                /* next_segment = 1: read them all */
    t20_log(T20_INFO, "Rebuilding the catalog from the segments");
    if (t20_set_update(s) != T20_OK) return T20_ERR;
    /* update saves only when it found sessions; an empty set still needs one */
    return t20_cat_save(s->cat, s->st);
}

t20_snapshot *t20_set_snapshot(t20_set *s, const char *source, uint32_t session)
{
    t20_catalog *c = s->cat;
    t20_snapshot *out = NULL;
    const t20_snapshot *ref = NULL;
    t20_record rec;
    t20_snapmeta sm;
    size_t i;

    for (i = 0; i < c->nlatest; i++)
        if (!strcmp(c->latest[i].source, source) &&
            (!session || c->latest[i].session == session)) {
            const t20_snapshot *l = &c->latest[i];
            uint32_t k;
            out = t20_alloc(sizeof *out);
            *out = *l;
            out->source = t20_strdup(l->source);
            out->e = t20_alloc((size_t)l->count * sizeof *out->e + 1);
            for (k = 0; k < l->count; k++) {
                out->e[k] = l->e[k];
                out->e[k].name = t20_strdup(l->e[k].name);
            }
            return out;
        }
    for (i = 0; i < c->nolder; i++)
        if (!strcmp(c->older[i].source, source) && c->older[i].session == session)
            ref = &c->older[i];
    if (!ref) {
        t20_log(T20_ERROR, "no Snapshot of %s from session %lu", source,
                (unsigned long)session);
        return NULL;
    }
    if (t20_seg_read_one(s->st, ref->seg, ref->rec_off, &rec) != T20_OK) return NULL;
    if (rec.type != T20_REC_SNAPSHOT || t20_snapmeta_decode(&rec, &sm) != T20_OK) {
        t20_log(T20_ERROR, "segment %lu: no Snapshot at %lu", (unsigned long)ref->seg,
                (unsigned long)ref->rec_off);
        t20_record_free(&rec);
        return NULL;
    }
    out = t20_alloc(sizeof *out);
    *out = *ref;
    out->source = sm.source;
    out->e = t20_snap_decode(rec.data, (size_t)rec.data_len, sm.count);
    t20_record_free(&rec);
    if (!out->e) {
        t20_log(T20_ERROR, "the Snapshot of %s from session %lu is damaged", source,
                (unsigned long)session);
        t20_snapshot_free(out);
        free(out);
        return NULL;
    }
    return out;
}

/* ---- recycle ----------------------------------------------------------------- */
int t20_set_recycle(t20_set *s)
{
    seglist l;
    size_t i;
    int r = T20_OK;

    if (list_segments(s->st, &l) != T20_OK) return T20_ERR;
    for (i = 0; i < l.count; i++) {
        char *name = t20_seg_name(l.n[i]);
        if (t20_store_remove(s->st, name) != T20_OK) r = T20_ERR;
        free(name);
    }
    free(l.n);
    if (r != T20_OK) return r;
    t20_cat_reset(s->cat);
    return t20_cat_save(s->cat, s->st);
}

/* ---- verify -------------------------------------------------------------- */
typedef struct {
    uint32_t segno;
    unsigned long records, bad;
    uint64_t before;                /* bytes of the segments already read */
    t20_progress *pr;
    t20_progressfn fn;
    void *ctx;
    int stop;
} vstate;

static int verify_cb(const t20_record *rec, void *ctx)
{
    vstate *v = ctx;
    v->records++;
    if (!rec->data_ok) {
        v->bad++;
        t20_log(T20_ERROR, "segment %lu: record at %lu doesn't match its checksum",
                (unsigned long)v->segno, (unsigned long)rec->rec_off);
    }
    if (v->fn) {
        if (rec->type == T20_REC_FILE || rec->type == T20_REC_SYMLINK) v->pr->files_done++;
        v->pr->bytes_done = v->before + rec->data_off + rec->data_len + 4;
        if (v->fn(v->pr, v->ctx)) {
            v->stop = 1;
            return T20_STOPPED;
        }
    }
    return T20_OK;
}

/* the sizes of segments first..last, for the progress */
typedef struct {
    uint32_t first, last;
    uint64_t *size;                 /* [n - first] */
} vsize;

static int vsize_cb(const char *name, uint64_t size, void *ctx)
{
    vsize *z = ctx;
    unsigned long n;
    char ext[4];
    if (strlen(name) == 12 && (name[0] == 'S' || name[0] == 's') &&
        sscanf(name + 1, "%7lu.%3s", &n, ext) == 2 &&
        (strcmp(ext, "SEG") == 0 || strcmp(ext, "seg") == 0) &&
        n >= z->first && n <= z->last)
        z->size[n - z->first] = size;
    return T20_OK;
}

int t20_set_verify(t20_set *s, uint32_t first_seg, uint32_t last_seg,
                   unsigned long *records, unsigned long *bad,
                   t20_progress *pr, t20_progressfn fn, void *ctx)
{
    vstate v;
    vsize z;
    uint32_t n;

    memset(&v, 0, sizeof v);
    memset(&z, 0, sizeof z);
    if (pr && fn && last_seg >= first_seg) {
        z.first = first_seg;
        z.last = last_seg;
        z.size = t20_alloc((size_t)(last_seg - first_seg + 1) * sizeof *z.size);
        memset(z.size, 0, (size_t)(last_seg - first_seg + 1) * sizeof *z.size);
        t20_store_list(s->st, vsize_cb, &z);
        v.pr = pr;
        v.fn = fn;
        v.ctx = ctx;
        pr->phase = "Verifying";
        pr->current = NULL;
        pr->files_done = 0;
        pr->bytes_done = 0;
        pr->bytes_total = 0;
        for (n = first_seg; n <= last_seg; n++) pr->bytes_total += z.size[n - first_seg];
        if (fn(pr, ctx)) v.stop = 1;
    }
    for (n = first_seg; n <= last_seg && !v.stop; n++) {
        v.segno = n;
        if (t20_seg_read(s->st, n, s->id, NULL, verify_cb, &v) != T20_OK && !v.stop) v.bad++;
        if (z.size) v.before += z.size[n - first_seg];
    }
    free(z.size);
    if (records) *records = v.records;
    if (bad) *bad = v.bad;
    if (v.stop) return T20_STOPPED;
    return v.bad ? T20_ERR : T20_OK;
}

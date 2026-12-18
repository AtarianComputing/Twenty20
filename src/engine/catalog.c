/*
 * Twenty20 engine: the catalog, an index of a backup set.
 *
 * CATALOG.CAT: "T20CAT" 0 1 | set id (8) | next_session u32 |
 * next_segment u32 | chunks. A chunk is tag (4) | length u32 | payload |
 * CRC-32 of the payload. Chunks: SESS, FILE, OLDR (every Snapshot),
 * LATE (latest Snapshot of each source, with entries), END.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdlib.h>
#include <string.h>

#include "catalog.h"
#include "format.h"

/* ---- meta and entries ---------------------------------------------------- */
void t20_meta_encode(t20_buf *b, const t20_meta *m)
{
    t20_buf_u8(b, m->type);
    t20_buf_u64(b, m->size);
    t20_buf_u64(b, (uint64_t)m->mtime);
    t20_buf_u64(b, (uint64_t)m->atime);
    t20_buf_u64(b, (uint64_t)m->ctime);
    t20_buf_u32(b, m->mode);
    t20_buf_u32(b, m->uid);
    t20_buf_u32(b, m->gid);
    t20_buf_u16(b, m->attr);
}

void t20_meta_decode(t20_rd *r, t20_meta *m)
{
    m->type = t20_rd_u8(r);
    m->size = t20_rd_u64(r);
    m->mtime = (int64_t)t20_rd_u64(r);
    m->atime = (int64_t)t20_rd_u64(r);
    m->ctime = (int64_t)t20_rd_u64(r);
    m->mode = t20_rd_u32(r);
    m->uid = t20_rd_u32(r);
    m->gid = t20_rd_u32(r);
    m->attr = t20_rd_u16(r);
}

void t20_snap_encode(t20_buf *b, const t20_entry *e, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        t20_buf_u32(b, e[i].parent);
        t20_buf_str(b, e[i].name);
        t20_meta_encode(b, &e[i].m);
        t20_buf_u32(b, e[i].seg);
        t20_buf_u64(b, e[i].rec_off);
    }
}

static void snap_entries_decode(t20_rd *r, t20_entry *e, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        e[i].parent = t20_rd_u32(r);
        e[i].name = t20_rd_str(r);
        t20_meta_decode(r, &e[i].m);
        e[i].seg = t20_rd_u32(r);
        e[i].rec_off = t20_rd_u64(r);
        /* a parent always comes first */
        if (e[i].parent != T20_TOP && e[i].parent >= i) r->bad = 1;
    }
}

t20_entry *t20_snap_decode(const uint8_t *p, size_t len, uint32_t n)
{
    t20_rd r = { p, len, 0, 0 };
    t20_entry *e = t20_alloc((size_t)n * sizeof *e + 1);
    uint32_t i;

    snap_entries_decode(&r, e, n);
    if (!r.bad && r.pos == r.len) return e;
    for (i = 0; i < n; i++) free(e[i].name);
    free(e);
    return NULL;
}

char *t20_entry_path(const t20_entry *e, uint32_t i)
{
    char *p = t20_strdup(e[i].name), *q;
    while (e[i].parent != T20_TOP) {
        i = e[i].parent;
        q = t20_sprintf("%s/%s", e[i].name, p);
        free(p);
        p = q;
    }
    return p;
}

void t20_snapshot_free(t20_snapshot *s)
{
    uint32_t i;
    if (s->e) {
        for (i = 0; i < s->count; i++) free(s->e[i].name);
        free(s->e);
        s->e = NULL;
    }
    free(s->source);
    s->source = NULL;
}

/* ---- matching -------------------------------------------------------------- */
static uint32_t key_hash(const char *name, const t20_meta *m)
{
    uint32_t h = 2166136261u;
    const unsigned char *s = (const unsigned char *)name;
    while (*s) h = (h ^ *s++) * 16777619u;
    h = (h ^ (uint32_t)m->size) * 16777619u;
    h = (h ^ (uint32_t)(m->size >> 32)) * 16777619u;
    h = (h ^ (uint32_t)m->mtime) * 16777619u;
    h = (h ^ m->type) * 16777619u;
    return h;
}

static int key_eq(const t20_file *f, const char *name, const t20_meta *m)
{
    return f->m.type == m->type && f->m.size == m->size &&
           f->m.mtime == m->mtime && strcmp(t20_basename(f->path), name) == 0;
}

static void hash_put(t20_catalog *c, size_t idx)
{
    const t20_file *f = &c->files[idx];
    size_t mask = c->hashcap - 1;
    size_t h = key_hash(t20_basename(f->path), &f->m) & mask;
    while (c->hash[h]) h = (h + 1) & mask;
    c->hash[h] = (uint32_t)idx + 1;
}

static void hash_rebuild(t20_catalog *c)
{
    size_t i, cap = 1024;
    while (cap < c->nfiles * 2 + 2) cap *= 2;
    free(c->hash);
    c->hash = t20_alloc(cap * sizeof *c->hash);
    c->hashcap = cap;
    for (i = 0; i < c->nfiles; i++) hash_put(c, i);
}

long t20_cat_match(const t20_catalog *c, const char *name, const t20_meta *m)
{
    size_t mask = c->hashcap - 1;
    size_t h = key_hash(name, m) & mask;
    uint32_t v;

    while ((v = c->hash[h]) != 0) {
        /* an unreadable file stays in the list but never matches */
        const t20_file *f = &c->files[v - 1];
        if (f->seg != T20_NOSEG && key_eq(f, name, m)) return (long)(v - 1);
        h = (h + 1) & mask;
    }
    return -1;
}

/* ---- building -------------------------------------------------------------- */
t20_catalog *t20_cat_new(const uint8_t set_id[8])
{
    t20_catalog *c = t20_alloc(sizeof *c);
    memcpy(c->set_id, set_id, 8);
    c->next_session = 1;
    c->next_segment = 1;
    hash_rebuild(c);
    return c;
}

size_t t20_cat_add_file(t20_catalog *c, const t20_file *f)
{
    size_t i = c->nfiles;
    T20_GROW(c->files, i + 1, c->capfiles);
    c->files[i] = *f;
    c->files[i].path = t20_strdup(f->path);
    c->nfiles++;
    if (c->nfiles * 2 > c->hashcap)
        hash_rebuild(c);
    else
        hash_put(c, i);
    return i;
}

void t20_cat_add_session(t20_catalog *c, const t20_session *s)
{
    T20_GROW(c->sess, c->nsess + 1, c->capsess);
    c->sess[c->nsess++] = *s;
    if (s->no >= c->next_session) c->next_session = s->no + 1;
    if (s->last_seg >= c->next_segment) c->next_segment = s->last_seg + 1;
}

void t20_cat_add_snapshot(t20_catalog *c, t20_snapshot *s)
{
    size_t i;
    t20_snapshot ref = *s;

    ref.source = t20_strdup(s->source);
    ref.e = NULL;
    T20_GROW(c->older, c->nolder + 1, c->capolder);
    c->older[c->nolder++] = ref;

    for (i = 0; i < c->nlatest; i++) {
        if (strcmp(c->latest[i].source, s->source) == 0) {
            if (c->latest[i].session > s->session) {   /* keep the newer one */
                t20_snapshot_free(s);
                return;
            }
            t20_snapshot_free(&c->latest[i]);
            c->latest[i] = *s;
            return;
        }
    }
    T20_GROW(c->latest, c->nlatest + 1, c->caplatest);
    c->latest[c->nlatest++] = *s;
}

void t20_cat_reset(t20_catalog *c)
{
    size_t i;
    for (i = 0; i < c->nfiles; i++) free(c->files[i].path);
    for (i = 0; i < c->nlatest; i++) t20_snapshot_free(&c->latest[i]);
    for (i = 0; i < c->nolder; i++) t20_snapshot_free(&c->older[i]);
    c->nfiles = c->nsess = c->nlatest = c->nolder = 0;
    c->next_session = 1;
    c->next_segment = 1;
    hash_rebuild(c);
}

void t20_cat_free(t20_catalog *c)
{
    if (!c) return;
    t20_cat_reset(c);
    free(c->files);
    free(c->sess);
    free(c->latest);
    free(c->older);
    free(c->hash);
    free(c);
}

/* ---- saving and loading -------------------------------------------------- */
static void chunk(t20_buf *out, const char *tag, t20_buf *payload)
{
    t20_buf_mem(out, tag, 4);
    t20_buf_u32(out, (uint32_t)payload->len);
    t20_buf_mem(out, payload->p, payload->len);
    t20_buf_u32(out, t20_crc32(0, payload->p, payload->len));
    t20_buf_free(payload);
}

static void snapref_encode(t20_buf *b, const t20_snapshot *s)
{
    t20_buf_str(b, s->source);
    t20_buf_u32(b, s->session);
    t20_buf_u64(b, (uint64_t)s->time);
    t20_buf_u32(b, s->seg);
    t20_buf_u64(b, s->rec_off);
    t20_buf_u32(b, s->count);
}

static void snapref_decode(t20_rd *r, t20_snapshot *s)
{
    s->source = t20_rd_str(r);
    s->session = t20_rd_u32(r);
    s->time = (int64_t)t20_rd_u64(r);
    s->seg = t20_rd_u32(r);
    s->rec_off = t20_rd_u64(r);
    s->count = t20_rd_u32(r);
}

int t20_cat_save(const t20_catalog *c, t20_store *st)
{
    t20_buf out = { 0 }, b = { 0 };
    size_t i;
    int r;

    t20_buf_mem(&out, T20_CAT_MAGIC, 8);
    t20_buf_mem(&out, c->set_id, 8);
    t20_buf_u32(&out, c->next_session);
    t20_buf_u32(&out, c->next_segment);

    t20_buf_u32(&b, (uint32_t)c->nsess);
    for (i = 0; i < c->nsess; i++) {
        const t20_session *s = &c->sess[i];
        t20_buf_u32(&b, s->no);
        t20_buf_u64(&b, (uint64_t)s->time);
        t20_buf_u32(&b, s->first_seg);
        t20_buf_u32(&b, s->last_seg);
        t20_buf_u32(&b, s->files);
        t20_buf_u64(&b, s->bytes);
    }
    chunk(&out, "SESS", &b);

    t20_buf_u32(&b, (uint32_t)c->nfiles);
    for (i = 0; i < c->nfiles; i++) {
        const t20_file *f = &c->files[i];
        t20_buf_str(&b, f->path);
        t20_meta_encode(&b, &f->m);
        t20_buf_u8(&b, f->flags);
        t20_buf_u32(&b, f->crc);
        t20_buf_u32(&b, f->session);
        t20_buf_u32(&b, f->seg);
        t20_buf_u64(&b, f->rec_off);
        t20_buf_u64(&b, f->data_off);
        t20_buf_u64(&b, f->stored);
    }
    chunk(&out, "FILE", &b);

    t20_buf_u32(&b, (uint32_t)c->nolder);
    for (i = 0; i < c->nolder; i++) snapref_encode(&b, &c->older[i]);
    chunk(&out, "OLDR", &b);

    t20_buf_u32(&b, (uint32_t)c->nlatest);
    for (i = 0; i < c->nlatest; i++) {
        snapref_encode(&b, &c->latest[i]);
        t20_snap_encode(&b, c->latest[i].e, c->latest[i].count);
    }
    chunk(&out, "LATE", &b);

    chunk(&out, "END ", &b);

    r = t20_store_put(st, T20_CATALOG, out.p, (uint32_t)out.len);
    t20_buf_free(&out);
    return r;
}

static int load_from(t20_catalog *c, const uint8_t *p, size_t len)
{
    t20_rd r = { p, len, 0, 0 };
    const uint8_t *m = t20_rd_mem(&r, 8);
    uint32_t i, n;

    if (!m || memcmp(m, T20_CAT_MAGIC, 8) != 0) return T20_ERR;
    m = t20_rd_mem(&r, 8);
    if (!m || memcmp(m, c->set_id, 8) != 0) {
        t20_log(T20_ERROR, "the catalog belongs to another backup set");
        return T20_ERR;
    }
    c->next_session = t20_rd_u32(&r);
    c->next_segment = t20_rd_u32(&r);

    while (!r.bad) {
        const uint8_t *tag = t20_rd_mem(&r, 4);
        uint32_t clen = t20_rd_u32(&r);
        const uint8_t *cp = t20_rd_mem(&r, clen);
        uint32_t crc = t20_rd_u32(&r);
        t20_rd q;

        if (r.bad) break;
        if (t20_crc32(0, cp, clen) != crc) {
            t20_log(T20_ERROR, "catalog chunk %.4s is damaged", (const char *)tag);
            return T20_ERR;
        }
        q.p = cp; q.len = clen; q.pos = 0; q.bad = 0;

        if (memcmp(tag, "END ", 4) == 0) {
            hash_rebuild(c);
            return T20_OK;
        } else if (memcmp(tag, "SESS", 4) == 0) {
            n = t20_rd_u32(&q);
            for (i = 0; i < n && !q.bad; i++) {
                t20_session s;
                s.no = t20_rd_u32(&q);
                s.time = (int64_t)t20_rd_u64(&q);
                s.first_seg = t20_rd_u32(&q);
                s.last_seg = t20_rd_u32(&q);
                s.files = t20_rd_u32(&q);
                s.bytes = t20_rd_u64(&q);
                T20_GROW(c->sess, c->nsess + 1, c->capsess);
                c->sess[c->nsess++] = s;
            }
        } else if (memcmp(tag, "FILE", 4) == 0) {
            n = t20_rd_u32(&q);
            if (n > clen) q.bad = 1;
            T20_GROW(c->files, n, c->capfiles);
            for (i = 0; i < n && !q.bad; i++) {
                t20_file *f = &c->files[c->nfiles++];
                f->path = t20_rd_str(&q);
                t20_meta_decode(&q, &f->m);
                f->flags = t20_rd_u8(&q);
                f->crc = t20_rd_u32(&q);
                f->session = t20_rd_u32(&q);
                f->seg = t20_rd_u32(&q);
                f->rec_off = t20_rd_u64(&q);
                f->data_off = t20_rd_u64(&q);
                f->stored = t20_rd_u64(&q);
            }
        } else if (memcmp(tag, "OLDR", 4) == 0) {
            n = t20_rd_u32(&q);
            for (i = 0; i < n && !q.bad; i++) {
                t20_snapshot s = { 0 };
                snapref_decode(&q, &s);
                T20_GROW(c->older, c->nolder + 1, c->capolder);
                c->older[c->nolder++] = s;
            }
        } else if (memcmp(tag, "LATE", 4) == 0) {
            n = t20_rd_u32(&q);
            for (i = 0; i < n && !q.bad; i++) {
                t20_snapshot s = { 0 };
                snapref_decode(&q, &s);
                if (s.count > clen) { q.bad = 1; free(s.source); break; }
                s.e = t20_alloc((size_t)s.count * sizeof *s.e + 1);
                snap_entries_decode(&q, s.e, s.count);
                T20_GROW(c->latest, c->nlatest + 1, c->caplatest);
                c->latest[c->nlatest++] = s;
            }
        }
        /* unknown chunks are skipped: newer versions may add some */
        if (q.bad) {
            t20_log(T20_ERROR, "catalog chunk %.4s is damaged", (const char *)tag);
            return T20_ERR;
        }
    }
    t20_log(T20_ERROR, "the catalog is cut short");
    return T20_ERR;
}

t20_catalog *t20_cat_load(t20_store *st, const uint8_t set_id[8])
{
    static const char *const names[] = { T20_CATALOG, T20_CATALOG_BAK };
    int k;

    for (k = 0; k < 2; k++) {
        uint32_t len;
        char *p = t20_store_get(st, names[k], &len);
        t20_catalog *c;

        if (!p) continue;
        c = t20_cat_new(set_id);
        if (load_from(c, (const uint8_t *)p, len) == T20_OK) {
            free(p);
            if (k)
                t20_log(T20_WARN, "%s was missing or damaged: using %s",
                        T20_CATALOG, T20_CATALOG_BAK);
            return c;
        }
        free(p);
        t20_cat_free(c);
        t20_log(T20_WARN, "%s can't be read", names[k]);
    }
    return NULL;
}

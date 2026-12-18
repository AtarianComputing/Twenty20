/*
 * Twenty20 engine: the catalog, an index of a backup set.
 *
 * It lists every stored file (where it is, and what it was), every session,
 * the latest Snapshot of each source in full, and where every older
 * Snapshot is in the segments.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_CATALOG_H
#define T20_CATALOG_H

#include <stdint.h>

#include "store.h"
#include "util.h"

/* what a file was when it was backed up (also used by the scanner) */
typedef struct {
    uint8_t type;            /* T20_T_* */
    uint64_t size;
    int64_t mtime, atime, ctime;
    uint32_t mode, uid, gid;
    uint16_t attr;           /* GEMDOS attributes (0 elsewhere) */
} t20_meta;

/* a stored copy of a file or symlink */
typedef struct {
    char *path;              /* where it was backed up from: source + '/' + path */
    t20_meta m;
    uint8_t flags;           /* T20_RF_* */
    uint32_t crc;            /* CRC-32 of the data as stored */
    uint32_t session;
    uint32_t seg;            /* segment number */
    uint64_t rec_off;        /* record's offset in the segment */
    uint64_t data_off;       /* data's offset in the segment */
    uint64_t stored;         /* bytes stored */
} t20_file;

/* one item of a Snapshot. Entries are in tree order; a parent comes
 * before its children. */
#define T20_TOP 0xffffffffu  /* parent of top-level entries */
typedef struct {
    uint32_t parent;
    char *name;
    t20_meta m;
    uint32_t seg;            /* the stored copy: segment and record offset, */
    uint64_t rec_off;        /* or T20_NOSEG for folders and unread files */
} t20_entry;

typedef struct {
    char *source;            /* the source as given, e.g. "C:/" */
    uint32_t session;
    int64_t time;
    uint32_t seg;            /* where the Snapshot record is */
    uint64_t rec_off;
    uint32_t count;          /* entries */
    t20_entry *e;            /* only for the latest Snapshot of a source */
} t20_snapshot;

typedef struct {
    uint32_t no;
    int64_t time;
    uint32_t first_seg, last_seg;
    uint32_t files;          /* files stored */
    uint64_t bytes;          /* bytes stored */
} t20_session;

typedef struct {
    uint8_t set_id[8];
    uint32_t next_session;   /* number the next backup gets */
    uint32_t next_segment;   /* number the next segment gets */

    t20_session *sess;
    size_t nsess, capsess;
    t20_file *files;
    size_t nfiles, capfiles;
    t20_snapshot *latest;    /* one per source, with entries */
    size_t nlatest, caplatest;
    t20_snapshot *older;     /* every Snapshot ever saved, without entries */
    size_t nolder, capolder;

    /* matching: name + size + mtime + type -> file index */
    uint32_t *hash;
    size_t hashcap;
} t20_catalog;

t20_catalog *t20_cat_new(const uint8_t set_id[8]);
void t20_cat_free(t20_catalog *c);
void t20_cat_reset(t20_catalog *c);      /* empty it, as for Recycle */

int t20_cat_save(const t20_catalog *c, t20_store *st);
t20_catalog *t20_cat_load(t20_store *st, const uint8_t set_id[8]);

/* the stored copy that matches m and the file name, or -1 */
long t20_cat_match(const t20_catalog *c, const char *name, const t20_meta *m);
/* add a stored copy (path is copied); returns its index */
size_t t20_cat_add_file(t20_catalog *c, const t20_file *f);
/* add a session; add a Snapshot (takes ownership of s->e and s->source) */
void t20_cat_add_session(t20_catalog *c, const t20_session *s);
void t20_cat_add_snapshot(t20_catalog *c, t20_snapshot *s);

void t20_snapshot_free(t20_snapshot *s);
/* entries of a Snapshot record's data */
void t20_snap_encode(t20_buf *b, const t20_entry *e, uint32_t n);
t20_entry *t20_snap_decode(const uint8_t *p, size_t len, uint32_t n);
/* path of entry i, from the top of its source (allocated) */
char *t20_entry_path(const t20_entry *e, uint32_t i);

void t20_meta_encode(t20_buf *b, const t20_meta *m);
void t20_meta_decode(t20_rd *r, t20_meta *m);

#endif

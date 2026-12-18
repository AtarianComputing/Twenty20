/*
 * Twenty20 engine: a backup set.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_SET_H
#define T20_SET_H

#include <stdint.h>

#include "catalog.h"
#include "progress.h"
#include "store.h"

#define T20_SEG_LIMIT_DEFAULT (64ul * 1024 * 1024)

typedef struct {
    t20_store *st;
    char *name;
    uint8_t id[8];
    int64_t created;
    uint64_t seg_limit;      /* a new segment is started past this size */
    int compress;            /* Fast compression for new backups */
    t20_catalog *cat;
} t20_set;

/* make a new set in dir (made if missing; it must not hold a set) */
t20_set *t20_set_create(const char *dir, const char *name, uint64_t seg_limit,
                        int compress);
/* open a set and its catalog */
t20_set *t20_set_open(const char *dir);
/* open a set whose catalog is missing or damaged, with an empty catalog
 * (for t20_set_rebuild) */
t20_set *t20_set_open_nocatalog(const char *dir);
void t20_set_close(t20_set *s);

/* Look for segments the catalog doesn't know. Unfinished ones (a backup
 * that stopped part-way) are renamed to .CUT and reported. Returns T20_OK,
 * or T20_OUTOFDATE if there are finished sessions the catalog lacks (run
 * t20_set_update). */
int t20_set_check(t20_set *s);

/* Add finished sessions the catalog lacks, from the segments; unfinished
 * segments are put aside as in t20_set_check. Saves the catalog. */
int t20_set_update(t20_set *s);

/* Recreate the catalog from all the segments (the old one is kept as
 * CATALOG.BAK). Saves the catalog. */
int t20_set_rebuild(t20_set *s);

/* the Snapshot of source from session (0: the latest), with entries;
 * free with t20_snapshot_free and free() */
t20_snapshot *t20_set_snapshot(t20_set *s, const char *source, uint32_t session);

/* Recycle: remove every segment and empty the catalog (the set and its
 * name stay). Saves the catalog. */
int t20_set_recycle(t20_set *s);

/* Read every segment and check every record. Returns T20_OK when all is
 * readable and matches its CRC, T20_STOPPED when fn asked to stop. With
 * pr and fn, progress is reported in pr: phase "Verifying", bytes read of
 * the segments' size, file records read (files_total is the caller's). */
int t20_set_verify(t20_set *s, uint32_t first_seg, uint32_t last_seg,
                   unsigned long *records, unsigned long *bad,
                   t20_progress *pr, t20_progressfn fn, void *ctx);

#endif

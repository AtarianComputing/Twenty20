/*
 * Twenty20 engine: reading segments record by record.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_SEGREAD_H
#define T20_SEGREAD_H

#include <stdint.h>

#include "catalog.h"
#include "store.h"

typedef struct {
    uint32_t segno;
    uint32_t session;
    uint8_t set_id[8];
    int64_t created;
} t20_seghdr;

typedef struct {
    uint8_t type, flags;
    uint64_t rec_off, data_off, data_len;
    const uint8_t *meta;
    uint32_t meta_len;
    const uint8_t *data;     /* only for Snapshot and symlink records */
    uint32_t data_crc;       /* CRC-32 of the data as read */
    int data_ok;             /* the data matched its stored CRC */
} t20_record;

/* called for every record; return T20_OK to go on */
typedef int (*t20_recfn)(const t20_record *rec, void *ctx);

/* Read segment segno from start to end. Returns T20_OK if the whole file
 * was made of good records, T20_ERR if it is cut short or damaged (the
 * records before the damage were still passed to fn). A missing set_id
 * check is skipped when set_id is NULL. */
int t20_seg_read(t20_store *st, uint32_t segno, const uint8_t *set_id,
                 t20_seghdr *hdr, t20_recfn fn, void *ctx);

/* decoded meta of the record types */
typedef struct {
    char *path;
    t20_meta m;
    uint32_t session;
} t20_filemeta;
int t20_filemeta_decode(const t20_record *rec, t20_filemeta *fm);

typedef struct {
    char *source;
    uint32_t session;
    int64_t time;
    uint32_t count;
} t20_snapmeta;
int t20_snapmeta_decode(const t20_record *rec, t20_snapmeta *sm);

typedef struct {
    uint32_t session;
    int64_t time;
    uint32_t files;
    uint64_t bytes;
    uint32_t first_seg;
} t20_endmeta;
int t20_endmeta_decode(const t20_record *rec, t20_endmeta *em);

/* Read the record at rec_off in segment segno, keeping its meta and data
 * (for Snapshots: don't use it for big files). Free with t20_record_free. */
int t20_seg_read_one(t20_store *st, uint32_t segno, uint64_t rec_off,
                     t20_record *rec);
void t20_record_free(t20_record *rec);

char *t20_seg_name(uint32_t segno);    /* allocated */

#endif

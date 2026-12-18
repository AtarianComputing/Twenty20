/*
 * Twenty20 engine: reading a source's tree into Snapshot entries.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_SCAN_H
#define T20_SCAN_H

#include <stdint.h>

#include "catalog.h"
#include "select.h"

/* a folder never to back up (the set's own folder), by device and inode */
typedef struct {
    unsigned long dev, ino;
} t20_skip;

typedef struct {
    t20_entry *e;            /* tree order: a parent before its children */
    uint32_t n, cap;
    uint32_t files;          /* chosen files and symlinks */
    uint64_t bytes;          /* their size */
    unsigned long errors;
} t20_scan;

/* is the source a folder; fill its device and inode */
int t20_stat_dir(const char *path, t20_skip *id);

/* Scan source (a normalised path) with selector sel. Folders in skip are
 * left out. Folders end up in the result only if they hold chosen files,
 * or are empty and the selector keeps empty folders. */
int t20_scan_source(const char *source, const t20_selector *sel,
                    const t20_skip *skip, int nskip, t20_scan *out);
void t20_scan_free(t20_scan *sc);

/* read a file's details without following a symlink */
int t20_lstat(const char *path, t20_meta *m);

#endif

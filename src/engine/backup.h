/*
 * Twenty20 engine: backing up into a set.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_BACKUP_H
#define T20_BACKUP_H

#include <stdint.h>

#include "select.h"
#include "set.h"

typedef struct {
    const char *phase;        /* "Scanning", "Copying", "Verifying" */
    const char *current;      /* the file at hand, or NULL */
    unsigned long files_done, files_total;
    uint64_t bytes_done, bytes_total;
} t20_progress;

/* called often (at least every 64 KB); return nonzero to stop. A GUI
 * handles its events here. */
typedef int (*t20_progressfn)(const t20_progress *p, void *ctx);

typedef struct {
    const char *const *sources;
    int nsources;
    const t20_selector *sel;
    int recycle;              /* empty the set first */
    int verify;               /* read the new segments back */
    t20_progressfn progress;
    void *ctx;
    /* for the tests: stop dead after writing this many files (as if the
     * machine crashed), or finish but don't save the catalog */
    long test_crash_after;
    int test_no_catalog;
} t20_backup_opts;

typedef struct {
    uint32_t session;
    unsigned long files_chosen;   /* files and symlinks the selector chose */
    unsigned long files_copied;   /* new to the set */
    unsigned long files_matched;  /* already in the set */
    unsigned long errors;
    uint64_t bytes_copied;
    int broke_off;                /* the set couldn't be written: no session was added */
} t20_backup_result;

/* T20_OK; T20_ERR (some files failed, or the set failed); T20_STOPPED;
 * T20_OUTOFDATE (update the catalog first) */
int t20_backup(t20_set *s, const t20_backup_opts *o, t20_backup_result *r);

#endif

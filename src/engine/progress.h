/*
 * Twenty20 engine: progress reports from long jobs (backup, verify,
 * restore, Duplicate).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_PROGRESS_H
#define T20_PROGRESS_H

#include <stdint.h>

typedef struct {
    const char *phase;        /* "Scanning", "Copying", "Verifying" */
    const char *current;      /* the file at hand, or NULL */
    unsigned long files_done, files_total;
    uint64_t bytes_done, bytes_total;
} t20_progress;

/* called often (at least every 64 KB); return nonzero to stop. A GUI
 * handles its events here. */
typedef int (*t20_progressfn)(const t20_progress *p, void *ctx);

#endif

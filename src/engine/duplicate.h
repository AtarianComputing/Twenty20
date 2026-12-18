/*
 * Twenty20 engine: Duplicate, a folder-to-folder copy.
 *
 * Copies what the selector chooses from a source to a destination folder (on
 * another disk, a network drive over NFS, ...), leaving files that are already
 * the same (type, size and date) alone. With remove_extra the destination is
 * made a mirror: what isn't in the source is removed (a folder holding a
 * backup set is never touched). Each file is copied under a temporary name and
 * only then put in place.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_DUPLICATE_H
#define T20_DUPLICATE_H

#include "backup.h"
#include "select.h"

typedef struct {
    const char *source, *dest;
    const t20_selector *sel;
    int remove_extra;         /* mirror: remove what isn't in the source */
    int verify;               /* read each copy back and compare */
    t20_progressfn progress;
    void *ctx;
} t20_duplicate_opts;

typedef struct {
    unsigned long files_chosen;   /* files and symlinks in the source */
    unsigned long files_copied;
    unsigned long files_same;     /* already the same: left alone */
    unsigned long folders_made;
    unsigned long removed;        /* with remove_extra */
    unsigned long errors;
    uint64_t bytes_copied;
} t20_duplicate_result;

/* T20_OK; T20_ERR (some files failed; logged); T20_STOPPED */
int t20_duplicate(const t20_duplicate_opts *o, t20_duplicate_result *r);

#endif

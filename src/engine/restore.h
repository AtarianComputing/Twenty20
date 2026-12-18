/*
 * Twenty20 engine: restoring from a set.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_RESTORE_H
#define T20_RESTORE_H

#include "backup.h"
#include "set.h"

/* how a Snapshot is restored into the destination folder */
enum {
    T20_RM_VOLUME = 1,  /* make it exactly as it was: also removes what the
                           Snapshot doesn't have */
    T20_RM_REPLACE,     /* put the files back where they were, replacing the
                           ones that differ; nothing else is touched */
    T20_RM_RETRIEVE,    /* copy files and folders in; never replace anything
                           (a name in use gets a ~1 name) */
    T20_RM_FILES        /* copy just the files into the one folder */
};

typedef struct {
    int method;                  /* T20_RM_* */
    const char **only;           /* restore only these paths (relative to the
                                    source; * and ? allowed; a folder brings
                                    everything in it). NULL: all */
    int nonly;
    const char *chosen;          /* or: one flag per Snapshot entry (a folder
                                    flagged brings only the entries flagged
                                    in it). NULL: use only */
    t20_progressfn progress;
    void *ctx;
} t20_restore_opts;

typedef struct {
    unsigned long files_restored, files_same, folders_made, removed,
                  renamed, errors;
    uint64_t bytes_restored;
} t20_restore_result;

/* restore a Snapshot (from t20_set_snapshot) into the folder dest */
int t20_restore_snapshot(t20_set *s, const t20_snapshot *snap, const char *dest,
                         const t20_restore_opts *o, t20_restore_result *r);

/* restore stored files (indexes into s->cat->files, e.g. from a search) into
 * dest: with folders, under their full path (C:/A/B.TXT -> dest/C/A/B.TXT);
 * without, all in dest. Never replaces anything. */
int t20_restore_files(t20_set *s, const size_t *idx, size_t n, const char *dest,
                      int folders, const t20_restore_opts *o, t20_restore_result *r);

#endif

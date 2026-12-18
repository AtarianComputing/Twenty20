/*
 * Twenty20 engine: file system helpers shared by restore and duplicate.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_FS_H
#define T20_FS_H

#include "catalog.h"

/* the file at hand is the one wanted: same type, size and date */
int t20_fs_same(const t20_meta *have, const t20_meta *want);
/* clear read-only so it can be replaced or removed */
void t20_fs_writable(const char *path);
/* remove a file, read-only or not: T20_OK or T20_ERR */
int t20_fs_remove(const char *path);
/* set dates, mode, owner and GEMDOS attributes */
void t20_fs_set_meta(const char *path, const t20_meta *m);
/* make a folder and the folders on the way: T20_OK or T20_ERR (logged) */
int t20_fs_mkdir_p(const char *path);

#endif

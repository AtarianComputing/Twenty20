/*
 * Twenty20 engine: file system helpers shared by restore and duplicate.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utime.h>

#ifdef __MINT__
#include <mint/mintbind.h>
#endif

#include "format.h"
#include "fs.h"
#include "util.h"

int t20_fs_same(const t20_meta *have, const t20_meta *want)
{
    if (have->type != want->type) return 0;
    if (want->type == T20_T_DIR) return 1;
    if (want->type == T20_T_SYMLINK) return have->size == want->size;
    return have->size == want->size && have->mtime == want->mtime;
}

void t20_fs_writable(const char *path)
{
    struct stat st;
    if (lstat(path, &st) == 0 && !S_ISLNK(st.st_mode))
        chmod(path, (st.st_mode & 07777) | 0200);
#ifdef __MINT__
    Fattrib(path, 1, 0);
#endif
}

int t20_fs_remove(const char *path)
{
    if (remove(path) == 0) return T20_OK;
    t20_fs_writable(path);
    return remove(path) == 0 ? T20_OK : T20_ERR;
}

void t20_fs_set_meta(const char *path, const t20_meta *m)
{
    struct utimbuf u;

    if (m->type == T20_T_SYMLINK) return;
    if (m->mode) chmod(path, m->mode & 07777);
    if (geteuid() == 0 && chown(path, m->uid, m->gid) != 0) {
        /* not every file system has owners: fine */
    }
    u.actime = (time_t)(m->atime ? m->atime : m->mtime);
    u.modtime = (time_t)m->mtime;
    utime(path, &u);
#ifdef __MINT__
    if (m->attr & 0x07)                /* read-only, hidden, system */
        Fattrib(path, 1, m->attr & 0x27);
#endif
}

int t20_fs_mkdir_p(const char *path)
{
    char *p = t20_strdup(path), *q;
    int r = T20_OK;
    struct stat st;

    for (q = p + 1; ; q++) {
        if (*q == '/' || *q == 0) {
            char c = *q;
            *q = 0;
            if (!(q - p == 2 && p[1] == ':') &&       /* not "C:" */
                stat(p, &st) != 0 && mkdir(p, 0777) != 0 && errno != EEXIST) {
                t20_log(T20_ERROR, "%s: %s", p, strerror(errno));
                r = T20_ERR;
                break;
            }
            *q = c;
            if (!c) break;
        }
    }
    free(p);
    return r;
}


/*
 * Twenty20 engine: reading a source's tree into Snapshot entries.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "format.h"
#include "scan.h"

#ifdef __MINT__
#include <mint/mintbind.h>

/* MiNT's XATTR, for the GEMDOS attribute byte (mintlib's stat lacks it) */
struct t20_xattr {
    unsigned short mode;
    long index;
    unsigned short dev, rdev, nlink, uid, gid;
    long size, blksize, nblocks;
    unsigned short mtime, mdate, atime, adate, ctime, cdate;
    unsigned short attr, reserved2;
    long reserved3[2];
};

static uint16_t gemdos_attr(const char *path)
{
    struct t20_xattr xa;
    if (Fxattr(1, path, &xa) != 0) return 0;     /* 1: don't follow links */
    return xa.attr;
}
#else
static uint16_t gemdos_attr(const char *path)
{
    (void)path;
    return 0;
}
#endif

int t20_lstat(const char *path, t20_meta *m)
{
    struct stat sb;

    if (lstat(path, &sb) != 0) return T20_ERR;
    memset(m, 0, sizeof *m);
    if (S_ISREG(sb.st_mode)) m->type = T20_T_FILE;
    else if (S_ISDIR(sb.st_mode)) m->type = T20_T_DIR;
    else if (S_ISLNK(sb.st_mode)) m->type = T20_T_SYMLINK;
    else m->type = 0;                         /* devices, pipes: not backed up */
    m->size = m->type == T20_T_DIR ? 0 : (uint64_t)sb.st_size;
    m->mtime = (int64_t)sb.st_mtime;
    m->atime = (int64_t)sb.st_atime;
    m->ctime = (int64_t)sb.st_ctime;
    m->mode = (uint32_t)sb.st_mode;
    m->uid = (uint32_t)sb.st_uid;
    m->gid = (uint32_t)sb.st_gid;
    m->attr = gemdos_attr(path);
    return T20_OK;
}

int t20_stat_dir(const char *path, t20_skip *id)
{
    struct stat sb;
    if (stat(path, &sb) != 0 || !S_ISDIR(sb.st_mode)) return T20_ERR;
    if (id) {
        id->dev = (unsigned long)sb.st_dev;
        id->ino = (unsigned long)sb.st_ino;
    }
    return T20_OK;
}

typedef struct {
    const t20_selector *sel;
    const t20_skip *skip;
    int nskip;
    int mint_root;           /* the source is MiNT's root: leave out kern, proc... */
    t20_scan *out;
} scanner;

static int cmp_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static uint32_t add_entry(t20_scan *sc, uint32_t parent, const char *name,
                          const t20_meta *m)
{
    t20_entry *e;
    T20_GROW(sc->e, (size_t)sc->n + 1, sc->cap);
    e = &sc->e[sc->n];
    memset(e, 0, sizeof *e);
    e->parent = parent;
    e->name = t20_strdup(name);
    e->m = *m;
    e->seg = T20_NOSEG;
    return sc->n++;
}

static void drop_from(t20_scan *sc, uint32_t from)
{
    while (sc->n > from) free(sc->e[--sc->n].name);
}

static int skipped_dir(const scanner *s, const char *path)
{
    struct stat sb;
    int i;
    if (stat(path, &sb) != 0) return 0;
    for (i = 0; i < s->nskip; i++)
        if (s->skip[i].dev == (unsigned long)sb.st_dev &&
            s->skip[i].ino == (unsigned long)sb.st_ino)
            return 1;
    return 0;
}

/* read folder dir (its path from the top: rel) into entries under parent */
static void scan_dir(scanner *s, const char *dir, const char *rel,
                     uint32_t parent, int depth)
{
    static const char *const pseudo[] = { "kern", "proc", "dev", "pipe", "shm", NULL };
    DIR *d = opendir(dir);
    struct dirent *de;
    char **names = NULL;
    size_t nnames = 0, cap = 0, i;

    t20_busy();

    if (!d) {
        t20_log(T20_ERROR, "%s: %s", dir, strerror(errno));
        s->out->errors++;
        return;
    }
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        T20_GROW(names, nnames + 1, cap);
        names[nnames++] = t20_strdup(de->d_name);
    }
    closedir(d);
    qsort(names, nnames, sizeof *names, cmp_names);

    for (i = 0; i < nnames; i++) {
        char *path = t20_path_join(dir, names[i]);
        char *relp = *rel ? t20_sprintf("%s/%s", rel, names[i]) : t20_strdup(names[i]);
        t20_meta m;
        int k, pseudo_dir = 0;

        if (depth == 0 && s->mint_root)
            for (k = 0; pseudo[k]; k++)
                if (!strcmp(names[i], pseudo[k])) pseudo_dir = 1;

        if (pseudo_dir) {
            /* not a real folder */
        } else if (t20_lstat(path, &m) != T20_OK) {
            t20_log(T20_ERROR, "%s: %s", path, strerror(errno));
            s->out->errors++;
        } else if (m.type == T20_T_DIR) {
            if (!t20_sel_skip_dir(s->sel, names[i], depth) && !skipped_dir(s, path)) {
                uint32_t me = add_entry(s->out, parent, names[i], &m);
                uint32_t before = s->out->n;
                DIR *probe;
                int empty = 1;

                scan_dir(s, path, relp, me, depth + 1);
                if (s->out->n == before) {
                    /* nothing chosen inside: keep it only if it is really
                     * empty and the selector keeps empty folders */
                    if ((probe = opendir(path)) != NULL) {
                        while ((de = readdir(probe)) != NULL)
                            if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) {
                                empty = 0;
                                break;
                            }
                        closedir(probe);
                    }
                    if (!(empty && s->sel->keep_empty)) drop_from(s->out, me);
                }
            }
        } else if (m.type == T20_T_FILE || m.type == T20_T_SYMLINK) {
            if (t20_sel_file(s->sel, relp, &m)) {
                add_entry(s->out, parent, names[i], &m);
                s->out->files++;
                s->out->bytes += m.size;
            }
        }
        free(path);
        free(relp);
        free(names[i]);
    }
    free(names);
}

int t20_scan_source(const char *source, const t20_selector *sel,
                    const t20_skip *skip, int nskip, t20_scan *out)
{
    scanner s;

    memset(out, 0, sizeof *out);
    if (t20_stat_dir(source, NULL) != T20_OK) {
        t20_log(T20_ERROR, "%s is not a folder or drive", source);
        return T20_ERR;
    }
    s.sel = sel;
    s.skip = skip;
    s.nskip = nskip;
    s.out = out;
#ifdef __MINT__
    s.mint_root = !strcmp(source, "/") || !strcmp(source, "u:/") || !strcmp(source, "U:/");
#else
    s.mint_root = 0;
#endif
    scan_dir(&s, source, "", T20_TOP, 0);
    return T20_OK;
}

void t20_scan_free(t20_scan *sc)
{
    drop_from(sc, 0);
    free(sc->e);
    memset(sc, 0, sizeof *sc);
}

/*
 * Twenty20 engine: Duplicate (see duplicate.h).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "duplicate.h"
#include "format.h"
#include "fs.h"
#include "scan.h"
#include "util.h"

#define CHUNK 65536u
#define TMPNAME "T20DUP.$$$"

typedef struct {
    const t20_duplicate_opts *o;
    t20_duplicate_result *r;
    uint8_t *chunk, *chunk2;
    t20_progress pr;
    int stop;
} job;

static int tick(job *j)
{
    if (!j->stop && j->o->progress && j->o->progress(&j->pr, j->o->ctx))
        j->stop = 1;
    return j->stop;
}

/* copy from to tmp; T20_OK, T20_ERR (logged) or T20_STOPPED */
static int copy_data(job *j, const char *from, const char *tmp, uint32_t *crc)
{
    FILE *in = fopen(from, "rb"), *out;
    size_t got;
    int r = T20_OK;

    *crc = 0;
    if (!in) {
        t20_log(T20_ERROR, "%s: %s", from, strerror(errno));
        return T20_ERR;
    }
    if ((out = fopen(tmp, "wb")) == NULL) {
        t20_log(T20_ERROR, "%s: %s", tmp, strerror(errno));
        fclose(in);
        return T20_ERR;
    }
    while ((got = fread(j->chunk, 1, CHUNK, in)) > 0) {
        *crc = t20_crc32(*crc, j->chunk, got);
        if (fwrite(j->chunk, 1, got, out) != got) {
            t20_log(T20_ERROR, "%s: %s", tmp, strerror(errno));
            r = T20_ERR;
            break;
        }
        j->pr.bytes_done += got;
        if (tick(j)) {
            r = T20_STOPPED;
            break;
        }
    }
    if (r == T20_OK && ferror(in)) {
        t20_log(T20_ERROR, "%s: %s", from, strerror(errno));
        r = T20_ERR;
    }
    fclose(in);
    if (fclose(out) != 0 && r == T20_OK) {
        t20_log(T20_ERROR, "%s: %s", tmp, strerror(errno));
        r = T20_ERR;
    }
    if (r != T20_OK) remove(tmp);
    return r;
}

/* read the copy back: its checksum must be the source's */
static int check_copy(job *j, const char *tmp, uint32_t want)
{
    FILE *f = fopen(tmp, "rb");
    uint32_t crc = 0;
    size_t got;
    if (!f) return T20_ERR;
    while ((got = fread(j->chunk2, 1, CHUNK, f)) > 0) {
        crc = t20_crc32(crc, j->chunk2, got);
        if (tick(j)) break;
    }
    fclose(f);
    return crc == want ? T20_OK : T20_ERR;
}

/* one file or symlink */
static void dup_file(job *j, const char *from, const char *to, const t20_meta *m)
{
    t20_meta have;
    int there = t20_lstat(to, &have) == T20_OK;

    if (there && t20_fs_same(&have, m)) {
        if (m->type == T20_T_SYMLINK) {          /* the target may differ */
            char a[1024], b[1024];
            long la = readlink(from, a, sizeof a - 1), lb = readlink(to, b, sizeof b - 1);
            if (la >= 0 && la == lb && !memcmp(a, b, (size_t)la)) {
                j->r->files_same++;
                return;
            }
        } else {
            j->r->files_same++;
            j->pr.bytes_done += m->size;
            return;
        }
    }

    if (m->type == T20_T_SYMLINK) {
        char target[1024];
        long n = readlink(from, target, sizeof target - 1);
        if (n < 0) {
            t20_log(T20_ERROR, "%s: %s", from, strerror(errno));
            j->r->errors++;
            return;
        }
        target[n] = 0;
        if (there && (have.type == T20_T_DIR || t20_fs_remove(to) != T20_OK)) {
            t20_log(T20_ERROR, "%s: can't replace it", to);
            j->r->errors++;
            return;
        }
        if (symlink(target, to) != 0) {
            t20_log(T20_ERROR, "%s: %s", to, strerror(errno));
            j->r->errors++;
            return;
        }
        j->r->files_copied++;
        return;
    } else {
        char *dir = t20_strdup(to), *sl = strrchr(dir, '/'), *tmp;
        uint32_t crc;
        int k;
        if (sl) *sl = 0;
        tmp = t20_path_join(dir, TMPNAME);
        free(dir);
        k = copy_data(j, from, tmp, &crc);
        if (k == T20_OK && j->o->verify && !j->stop && check_copy(j, tmp, crc) != T20_OK) {
            t20_log(T20_ERROR, "%s: the copy doesn't read back the same", to);
            remove(tmp);
            k = T20_ERR;
        }
        if (k == T20_OK && there) {
            if (have.type == T20_T_DIR) {
                t20_log(T20_ERROR, "%s is a folder: the file isn't copied", to);
                k = T20_ERR;
            } else if (t20_fs_remove(to) != T20_OK) {
                t20_log(T20_ERROR, "%s: can't replace it: %s", to, strerror(errno));
                k = T20_ERR;
            }
            if (k != T20_OK) remove(tmp);
        }
        if (k == T20_OK && rename(tmp, to) != 0) {
            t20_log(T20_ERROR, "%s: %s", to, strerror(errno));
            remove(tmp);
            k = T20_ERR;
        }
        free(tmp);
        if (k == T20_OK) {
            t20_fs_set_meta(to, m);
            j->r->files_copied++;
            j->r->bytes_copied += m->size;
        } else if (k == T20_ERR) {
            j->r->errors++;
        }
    }
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* mirror: remove what is in dest but not in the source's scan */
static void remove_extra(job *j, const t20_scan *src, const char *dest)
{
    char **have = t20_alloc((size_t)src->n * sizeof *have + 1);
    t20_scan sc;
    uint32_t i;

    for (i = 0; i < src->n; i++) have[i] = t20_entry_path(src->e, i);
    qsort(have, src->n, sizeof *have, cmp_str);
    if (t20_scan_source(dest, t20_selector_find("all"), NULL, 0, &sc) == T20_OK) {
        /* a folder with a backup set in it is left whole */
        char *keep = t20_alloc((size_t)sc.n + 1);
        for (i = 0; i < sc.n; i++)
            if (sc.e[i].m.type == T20_T_FILE && sc.e[i].parent != T20_TOP &&
                t20_match(T20_SET_INF, sc.e[i].name))
                keep[sc.e[i].parent] = 1;
        for (i = 0; i < sc.n; i++)
            if (sc.e[i].parent != T20_TOP && keep[sc.e[i].parent]) keep[i] = 1;
        for (i = 0; i < sc.n; i++)                  /* and the folders above it */
            if (keep[i]) {
                uint32_t p = sc.e[i].parent;
                while (p != T20_TOP && !keep[p]) {
                    keep[p] = 1;
                    p = sc.e[p].parent;
                }
            }
        for (i = sc.n; i-- > 0;) {                   /* what's in a folder first */
            char *rel, *path;
            if (keep[i]) continue;
            rel = t20_entry_path(sc.e, i);
            if (bsearch(&rel, have, src->n, sizeof *have, cmp_str)) {
                free(rel);
                continue;
            }
            path = t20_path_join(dest, rel);
            if (sc.e[i].m.type == T20_T_DIR) {
                if (rmdir(path) == 0) j->r->removed++;
            } else if (t20_fs_remove(path) == T20_OK) {
                j->r->removed++;
            } else {
                t20_log(T20_ERROR, "%s: can't remove it: %s", path, strerror(errno));
                j->r->errors++;
            }
            free(path);
            free(rel);
        }
        free(keep);
        t20_scan_free(&sc);
    }
    for (i = 0; i < src->n; i++) free(have[i]);
    free(have);
}

/* is b the same as a or inside it */
static int inside(const char *a, const char *b)
{
    size_t n = strlen(a);
    if (n && a[n - 1] == '/') n--;
    return !strncasecmp(a, b, n) && (b[n] == 0 || b[n] == '/');
}

int t20_duplicate(const t20_duplicate_opts *o, t20_duplicate_result *r)
{
    job j;
    t20_scan sc;
    t20_skip skip;
    char *src = t20_path_norm(o->source), *dest = t20_path_norm(o->dest);
    uint32_t i;
    int nskip = 0, ret;

    memset(r, 0, sizeof *r);
    memset(&j, 0, sizeof j);
    j.o = o;
    j.r = r;
    if (inside(dest, src)) {
        t20_log(T20_ERROR, "the source %s is inside the destination %s", src, dest);
        free(src);
        free(dest);
        return T20_ERR;
    }
    if (t20_fs_mkdir_p(dest) != T20_OK) {
        free(src);
        free(dest);
        return T20_ERR;
    }
    /* the destination may be inside the source: don't copy it into itself */
    if (inside(src, dest) && t20_stat_dir(dest, &skip) == T20_OK) nskip = 1;

    j.pr.phase = "Scanning";
    tick(&j);
    t20_log(T20_INFO, "Duplicating %s to %s", src, dest);
    if (t20_scan_source(src, o->sel, nskip ? &skip : NULL, nskip, &sc) != T20_OK) {
        free(src);
        free(dest);
        return T20_ERR;
    }
    r->errors += sc.errors;
    r->files_chosen = sc.files;
    j.pr.files_total = sc.files;
    j.pr.bytes_total = sc.bytes;
    j.pr.phase = "Copying";
    j.chunk = t20_alloc(CHUNK);
    j.chunk2 = t20_alloc(CHUNK);

    for (i = 0; i < sc.n && !j.stop; i++) {
        char *rel = t20_entry_path(sc.e, i);
        char *from = t20_path_join(src, rel), *to = t20_path_join(dest, rel);
        const t20_meta *m = &sc.e[i].m;
        j.pr.current = from;
        if (m->type == T20_T_DIR) {
            t20_meta have;
            if (t20_lstat(to, &have) != T20_OK) {
                if (t20_fs_mkdir_p(to) == T20_OK) r->folders_made++;
                else r->errors++;
            } else if (have.type != T20_T_DIR) {
                t20_log(T20_ERROR, "%s is in the way of a folder", to);
                r->errors++;
            }
        } else {
            dup_file(&j, from, to, m);
            j.pr.files_done++;
        }
        tick(&j);
        free(rel);
        free(from);
        free(to);
    }
    j.pr.current = NULL;
    /* folder dates last: filling a folder changes its date */
    for (i = sc.n; i-- > 0 && !j.stop;)
        if (sc.e[i].m.type == T20_T_DIR) {
            char *rel = t20_entry_path(sc.e, i), *to = t20_path_join(dest, rel);
            t20_fs_set_meta(to, &sc.e[i].m);
            free(rel);
            free(to);
        }
    if (o->remove_extra && !j.stop) {
        j.pr.phase = "Removing";
        tick(&j);
        remove_extra(&j, &sc, dest);
    }
    t20_scan_free(&sc);
    free(j.chunk);
    free(j.chunk2);
    ret = j.stop ? T20_STOPPED : r->errors ? T20_ERR : T20_OK;
    t20_log(ret == T20_STOPPED ? T20_WARN : T20_INFO,
            "Duplicate %s: %lu files, %lu copied (%llu bytes), %lu already the same, "
            "%lu removed, %lu problems",
            ret == T20_STOPPED ? "stopped" : "done", r->files_chosen, r->files_copied,
            (unsigned long long)r->bytes_copied, r->files_same, r->removed, r->errors);
    free(src);
    free(dest);
    return ret;
}

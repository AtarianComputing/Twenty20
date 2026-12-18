/*
 * Twenty20 engine: restoring from a set.
 *
 * Every file is first written under a temporary name in its folder and its
 * checksum checked; only then is the old file (if any) replaced. A damaged
 * copy in the set never costs you the file you still have.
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
#include "restore.h"
#include "scan.h"
#include "segread.h"
#include "store.h"

#define CHUNK 65536u
#define TMPNAME "T20RST.$$$"
#define LINK_MAX_LEN 4096u

typedef struct {
    t20_set *s;
    const t20_restore_opts *o;
    t20_restore_result *r;
    uint8_t *chunk;
    t20_progress pr;
    int stop;
} job;

static int tick(job *j)
{
    if (!j->stop && j->o->progress && j->o->progress(&j->pr, j->o->ctx))
        j->stop = 1;
    return j->stop;
}

/* ---- the file system ------------------------------------------------------ */
static int exists(const char *path, t20_meta *m)
{
    return t20_lstat(path, m) == T20_OK;
}

static int same(const t20_meta *have, const t20_meta *want)
{
    if (have->type != want->type) return 0;
    if (want->type == T20_T_DIR) return 1;
    if (want->type == T20_T_SYMLINK) return have->size == want->size;
    return have->size == want->size && have->mtime == want->mtime;
}

static void make_writable(const char *path)
{
    struct stat st;
    if (lstat(path, &st) == 0 && !S_ISLNK(st.st_mode))
        chmod(path, (st.st_mode & 07777) | 0200);
#ifdef __MINT__
    Fattrib(path, 1, 0);
#endif
}

static int remove_file(const char *path)
{
    if (remove(path) == 0) return T20_OK;
    make_writable(path);
    return remove(path) == 0 ? T20_OK : T20_ERR;
}

static void set_meta(const char *path, const t20_meta *m)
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

static int mkdir_p(const char *path)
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

/* a free name in dir like name: NAME~1.TXT, staying 8.3 when name is */
static char *unique(const char *dir, const char *name)
{
    const char *dot = strrchr(name, '.');
    size_t blen, elen;
    int n;

    if (!dot || dot == name) dot = name + strlen(name);
    blen = (size_t)(dot - name);
    elen = strlen(dot);
    for (n = 1; n < 100000; n++) {
        char suf[8], *cand, *path;
        size_t keep = blen;
        t20_meta m;
        sprintf(suf, "~%d", n);
        if (blen <= 8 && elen <= 4 && blen + strlen(suf) > 8)
            keep = 8 - strlen(suf);
        cand = t20_sprintf("%.*s%s%s", (int)keep, name, suf, dot);
        path = t20_path_join(dir, cand);
        free(cand);
        if (!exists(path, &m)) return path;
        free(path);
    }
    return NULL;
}

static char *dir_of(const char *path)
{
    const char *sl = strrchr(path, '/');
    if (!sl) return t20_strdup(".");
    if (sl == path) return t20_strdup("/");
    if (sl == path + 2 && path[1] == ':') return t20_strndup(path, 3);
    return t20_strndup(path, (size_t)(sl - path));
}

/* ---- reading a stored copy -------------------------------------------------- */
static int read_n(t20_in *in, void *p, uint32_t n)
{
    uint32_t got = 0;
    while (got < n) {
        long k = t20_in_read(in, (uint8_t *)p + got, n - got);
        if (k <= 0) return T20_ERR;
        got += (uint32_t)k;
    }
    return T20_OK;
}

/* Copy the record at seg/rec_off: a file's data into the new file tmp, or a
 * symlink's target into link (LINK_MAX_LEN). */
static int fetch(job *j, uint32_t seg, uint64_t rec_off, const char *tmp, char *link)
{
    char *name = t20_seg_name(seg);
    t20_in *in = t20_store_open(j->s->st, name, rec_off);
    uint8_t fixed[T20_REC_FIXED], crcb[4], *meta = NULL;
    uint32_t meta_len, crc;
    uint64_t left;
    FILE *out = NULL;
    int r = T20_ERR, type;

    if (!in) {
        t20_log(T20_ERROR, "%s can't be read", name);
        free(name);
        return T20_ERR;
    }
    if (read_n(in, fixed, sizeof fixed) != T20_OK || t20_get32(fixed) != T20_REC_MAGIC)
        goto bad;
    type = fixed[4];
    meta_len = t20_get32(fixed + 8);
    left = t20_get64(fixed + 12);
    if ((type != T20_REC_FILE && type != T20_REC_SYMLINK) || meta_len > 0x100000u ||
        (type == T20_REC_SYMLINK) != (link != NULL) ||
        (link && left >= LINK_MAX_LEN))
        goto bad;
    meta = t20_alloc(meta_len + 1);
    if (read_n(in, meta, meta_len) != T20_OK || read_n(in, crcb, 4) != T20_OK ||
        t20_crc32(t20_crc32(0, fixed, sizeof fixed), meta, meta_len) != t20_get32(crcb))
        goto bad;

    crc = 0;
    if (link) {
        if (read_n(in, link, (uint32_t)left) != T20_OK) goto bad;
        link[left] = 0;
        crc = t20_crc32(0, link, (size_t)left);
    } else {
        if ((out = fopen(tmp, "wb")) == NULL) {
            t20_log(T20_ERROR, "%s: %s", tmp, strerror(errno));
            r = -2;
            goto done;
        }
        while (left) {
            uint32_t want = left > CHUNK ? CHUNK : (uint32_t)left;
            if (read_n(in, j->chunk, want) != T20_OK) goto bad;
            crc = t20_crc32(crc, j->chunk, want);
            if (fwrite(j->chunk, 1, want, out) != want) {
                t20_log(T20_ERROR, "%s: %s", tmp, strerror(errno));
                r = -2;
                goto done;
            }
            left -= want;
            j->pr.bytes_done += want;
            if (tick(j)) {
                r = T20_STOPPED;
                goto done;
            }
        }
        if (fclose(out) != 0) {
            out = NULL;
            t20_log(T20_ERROR, "%s: %s", tmp, strerror(errno));
            r = -2;
            goto done;
        }
        out = NULL;
    }
    if (read_n(in, crcb, 4) != T20_OK || crc != t20_get32(crcb)) goto bad;
    r = T20_OK;
    goto done;
bad:
    t20_log(T20_ERROR, "%s: the copy at %lu is damaged", name, (unsigned long)rec_off);
    r = T20_ERR;
done:
    if (out) fclose(out);
    if (r != T20_OK && !link) remove(tmp);
    t20_in_close(in);
    free(meta);
    free(name);
    return r;
}

/* Put the stored copy at path (replacing what's there). */
static int place(job *j, const t20_meta *m, uint32_t seg, uint64_t rec_off,
                 const char *path)
{
    char link[LINK_MAX_LEN];
    char *dir, *tmp;
    t20_meta have;
    int r;

    if (seg == T20_NOSEG) {
        t20_log(T20_ERROR, "%s: no copy of it in the set (it couldn't be read when "
                "it was backed up)", path);
        return T20_ERR;
    }
    j->pr.current = path;
    if (tick(j)) return T20_STOPPED;

    if (m->type == T20_T_SYMLINK) {
        if ((r = fetch(j, seg, rec_off, NULL, link)) != T20_OK) return r;
        if (exists(path, &have) && remove_file(path) != T20_OK) {
            t20_log(T20_ERROR, "%s: can't replace it: %s", path, strerror(errno));
            return T20_ERR;
        }
        if (symlink(link, path) != 0) {
            t20_log(T20_ERROR, "%s: can't make the link (to %s): %s", path, link,
                    strerror(errno));
            return T20_ERR;
        }
        j->r->files_restored++;
        return T20_OK;
    }

    dir = dir_of(path);
    tmp = t20_path_join(dir, TMPNAME);
    free(dir);
    remove(tmp);
    r = fetch(j, seg, rec_off, tmp, NULL);
    if (r == T20_OK) {
        if (exists(path, &have) && remove_file(path) != T20_OK) {
            t20_log(T20_ERROR, "%s: can't replace it: %s", path, strerror(errno));
            remove(tmp);
            r = T20_ERR;
        } else if (rename(tmp, path) != 0) {
            t20_log(T20_ERROR, "%s: %s", path, strerror(errno));
            remove(tmp);
            r = T20_ERR;
        } else {
            set_meta(path, m);
            j->r->files_restored++;
            j->r->bytes_restored += m->size;
        }
    }
    free(tmp);
    return r == -2 ? T20_ERR : r;
}

/* ---- choosing ------------------------------------------------------------------ */
/* ch[i]: 0 not restored, 1 restored, 2 a folder only needed for what's in it */
static char *choose(const t20_snapshot *sn, const t20_restore_opts *o)
{
    char *ch = t20_alloc((size_t)sn->count + 1);
    uint32_t i;
    int k;

    for (i = 0; i < sn->count; i++) {
        const t20_entry *e = &sn->e[i];
        if (o->chosen) {
            ch[i] = o->chosen[i] ? 1 : 0;
            continue;
        }
        if (!o->only) {
            ch[i] = 1;
            continue;
        }
        if (e->parent != T20_TOP && ch[e->parent] == 1) {
            ch[i] = 1;
            continue;
        }
        {
            char *p = t20_entry_path(sn->e, i);
            for (k = 0; k < o->nonly && !ch[i]; k++) {
                const char *pat = o->only[k];
                size_t n;
                while (*pat == '/') pat++;
                n = strlen(pat);
                while (n && pat[n - 1] == '/') n--;
                {
                    char *pp = t20_strndup(pat, n);
                    if (t20_match(pp, p)) ch[i] = 1;
                    free(pp);
                }
            }
            free(p);
        }
    }
    for (i = sn->count; i-- > 0;)
        if (ch[i] && sn->e[i].parent != T20_TOP && !ch[sn->e[i].parent])
            ch[sn->e[i].parent] = 2;
    return ch;
}

/* ---- Restore entire volume: remove what the Snapshot doesn't have ---------------- */
typedef struct {
    char *path;
    int type;
} pathtype;

static int cmp_pt(const void *a, const void *b)
{
    return strcmp(((const pathtype *)a)->path, ((const pathtype *)b)->path);
}

static void remove_extra(job *j, const t20_snapshot *sn, const char *dest)
{
    pathtype *have = t20_alloc((size_t)sn->count * sizeof *have + 1);
    t20_skip skip;
    t20_scan sc;
    uint32_t i;
    int nskip = 0;

    for (i = 0; i < sn->count; i++) {
        have[i].path = t20_entry_path(sn->e, i);
        have[i].type = sn->e[i].m.type;
    }
    qsort(have, sn->count, sizeof *have, cmp_pt);
    /* never touch the set itself, if it's in there */
    if (t20_store_local(j->s->st) && t20_stat_dir(t20_store_where(j->s->st), &skip) == T20_OK)
        nskip = 1;
    if (t20_scan_source(dest, t20_selector_find("all"), &skip, nskip, &sc) == T20_OK) {
        /* nor any other backup set: a folder with a SET.INF is left whole */
        char *keep = t20_alloc((size_t)sc.n + 1);
        for (i = 0; i < sc.n; i++)
            if (sc.e[i].m.type == T20_T_FILE && sc.e[i].parent != T20_TOP &&
                t20_match(T20_SET_INF, sc.e[i].name))
                keep[sc.e[i].parent] = 1;
        for (i = 0; i < sc.n; i++)
            if (sc.e[i].parent != T20_TOP && keep[sc.e[i].parent]) keep[i] = 1;
        for (i = sc.n; i-- > 0;) {                   /* what's in a folder first */
            pathtype key, *hit;
            char *path;
            int is_dir = sc.e[i].m.type == T20_T_DIR;

            if (keep[i]) continue;

            key.path = t20_entry_path(sc.e, i);
            hit = bsearch(&key, have, sn->count, sizeof *have, cmp_pt);
            /* kept: in the Snapshot, unless it's a file where the Snapshot
             * has a folder (a folder where it has a file goes later, once
             * it's empty) */
            if (hit && (is_dir || hit->type != T20_T_DIR)) {
                free(key.path);
                continue;
            }
            path = t20_path_join(dest, key.path);
            if (is_dir) {
                if (rmdir(path) == 0) j->r->removed++;   /* not empty: the set */
            } else if (remove_file(path) == T20_OK) {
                j->r->removed++;
            } else {
                t20_log(T20_ERROR, "%s: can't remove it: %s", path, strerror(errno));
                j->r->errors++;
            }
            free(path);
            free(key.path);
        }
        free(keep);
        t20_scan_free(&sc);
    }
    for (i = 0; i < sn->count; i++) free(have[i].path);
    free(have);
}

/* ---- restoring a Snapshot ------------------------------------------------------------- */
int t20_restore_snapshot(t20_set *s, const t20_snapshot *sn, const char *dest_in,
                         const t20_restore_opts *o, t20_restore_result *res)
{
    job j;
    char *dest = t20_path_norm(dest_in);
    char *ch, **dpath;
    uint32_t i;
    int r = T20_OK;

    memset(res, 0, sizeof *res);
    memset(&j, 0, sizeof j);
    j.s = s;
    j.o = o;
    j.r = res;
    if (o->method == T20_RM_VOLUME && (o->only || o->chosen)) {
        t20_log(T20_ERROR, "a whole volume is restored whole: no paths to choose");
        free(dest);
        return T20_ERR;
    }
    if (mkdir_p(dest) != T20_OK) {
        free(dest);
        return T20_ERR;
    }
    ch = choose(sn, o);
    for (i = 0; i < sn->count; i++)
        if (ch[i] == 1 && sn->e[i].m.type != T20_T_DIR) {
            j.pr.files_total++;
            j.pr.bytes_total += sn->e[i].m.size;
        }
    j.chunk = t20_alloc(CHUNK);
    j.pr.phase = "Restoring";
    if (o->method == T20_RM_VOLUME) {
        j.pr.phase = "Removing";
        tick(&j);
        remove_extra(&j, sn, dest);
        j.pr.phase = "Restoring";
    }

    dpath = t20_alloc((size_t)sn->count * sizeof *dpath + 1);
    for (i = 0; i < sn->count && r != T20_STOPPED; i++) {
        const t20_entry *e = &sn->e[i];
        const char *base;
        char *path;
        t20_meta have;
        int k;

        if (!ch[i]) continue;
        if (o->method == T20_RM_FILES) {
            if (e->m.type == T20_T_DIR) continue;
            base = dest;
        } else {
            base = e->parent == T20_TOP ? dest : dpath[e->parent];
            if (!base) continue;                     /* its folder failed */
        }
        path = t20_path_join(base, e->name);

        if (e->m.type == T20_T_DIR) {
            if (exists(path, &have) && have.type != T20_T_DIR) {
                if (o->method == T20_RM_VOLUME && remove_file(path) == T20_OK) {
                    res->removed++;
                } else if (o->method == T20_RM_RETRIEVE) {
                    free(path);
                    path = unique(base, e->name);
                    res->renamed++;
                } else {
                    t20_log(T20_ERROR, "%s: a file is in the way of the folder", path);
                    res->errors++;
                    free(path);
                    continue;
                }
            }
            if (path && !exists(path, &have)) {
                if (mkdir(path, 0777) != 0) {
                    t20_log(T20_ERROR, "%s: %s", path, strerror(errno));
                    res->errors++;
                    free(path);
                    continue;
                }
                res->folders_made++;
            } else if (!path) {
                t20_log(T20_ERROR, "%s: no free name for it", e->name);
                res->errors++;
                continue;
            }
            dpath[i] = path;
            continue;
        }

        if (exists(path, &have)) {
            if (same(&have, &e->m)) {
                res->files_same++;
                j.pr.files_done++;
                j.pr.bytes_total -= e->m.size;
                free(path);
                continue;
            }
            if (o->method == T20_RM_RETRIEVE || o->method == T20_RM_FILES) {
                free(path);
                path = unique(base, e->name);
                res->renamed++;
            } else if (have.type == T20_T_DIR) {
                if (o->method != T20_RM_VOLUME || rmdir(path) != 0) {
                    t20_log(T20_ERROR, "%s: a folder is in the way of the file", path);
                    res->errors++;
                    free(path);
                    continue;
                }
                res->removed++;
            }
        }
        k = path ? place(&j, &e->m, e->seg, e->rec_off, path) : T20_ERR;
        if (k == T20_STOPPED) r = T20_STOPPED;
        else if (k != T20_OK) res->errors++;
        j.pr.files_done++;
        free(path);
    }
    /* folders' dates last: restoring into them changed them */
    for (i = sn->count; i-- > 0;) {
        if (dpath[i] && ch[i] == 1 && r != T20_STOPPED) set_meta(dpath[i], &sn->e[i].m);
        free(dpath[i]);
    }
    free(dpath);
    free(ch);
    free(j.chunk);
    free(dest);
    if (r == T20_STOPPED) {
        t20_log(T20_WARN, "stopped");
        return r;
    }
    return res->errors ? T20_ERR : T20_OK;
}

/* ---- restoring stored files (from a search) ----------------------------------------------- */
int t20_restore_files(t20_set *s, const size_t *idx, size_t n, const char *dest_in,
                      int folders, const t20_restore_opts *o, t20_restore_result *res)
{
    job j;
    char *dest = t20_path_norm(dest_in);
    size_t i;
    int r = T20_OK;

    memset(res, 0, sizeof *res);
    memset(&j, 0, sizeof j);
    j.s = s;
    j.o = o;
    j.r = res;
    if (mkdir_p(dest) != T20_OK) {
        free(dest);
        return T20_ERR;
    }
    j.chunk = t20_alloc(CHUNK);
    j.pr.phase = "Restoring";
    for (i = 0; i < n; i++) {
        j.pr.files_total++;
        j.pr.bytes_total += s->cat->files[idx[i]].m.size;
    }
    for (i = 0; i < n && r != T20_STOPPED; i++) {
        const t20_file *f = &s->cat->files[idx[i]];
        char *path, *dir;
        t20_meta have;
        int k;

        if (folders) {
            /* C:/A/B.TXT -> dest/C/A/B.TXT; /home/x -> dest/home/x */
            char *rel = t20_strdup(f->path), *p = rel, *q;
            for (q = rel; *q; q++)
                if (*q == ':') memmove(q, q + 1, strlen(q));
            while (*p == '/') p++;
            path = t20_path_join(dest, p);
            free(rel);
        } else {
            path = t20_path_join(dest, t20_basename(f->path));
        }
        dir = dir_of(path);
        if (mkdir_p(dir) != T20_OK) {
            res->errors++;
            free(dir);
            free(path);
            continue;
        }
        if (exists(path, &have)) {
            if (same(&have, &f->m)) {
                res->files_same++;
                free(dir);
                free(path);
                continue;
            }
            free(path);
            path = unique(dir, t20_basename(f->path));
            res->renamed++;
        }
        free(dir);
        k = path ? place(&j, &f->m, f->seg, f->rec_off, path) : T20_ERR;
        if (k == T20_STOPPED) r = T20_STOPPED;
        else if (k != T20_OK) res->errors++;
        j.pr.files_done++;
        free(path);
    }
    free(j.chunk);
    free(dest);
    if (r == T20_STOPPED) return r;
    return res->errors ? T20_ERR : T20_OK;
}

/*
 * Twenty20 engine: Folder store (local drive, NFS mount, cartridge).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "store.h"
#include "util.h"

struct t20_store {
    char *dir;
};

struct t20_out {
    FILE *f;
    char *path;
    uint64_t pos;
    int err;
};

struct t20_in {
    FILE *f;
};

static char *fpath(t20_store *st, const char *name)
{
    return t20_path_join(st->dir, name);
}

t20_store *t20_store_folder(const char *dir, int make)
{
    struct stat sb;
    t20_store *st;
    char *d = t20_path_norm(dir);

    if (stat(d, &sb) != 0) {
        if (!make || mkdir(d, 0777) != 0) {
            t20_log(T20_ERROR, "%s: %s", d, strerror(errno));
            free(d);
            return NULL;
        }
    } else if (!S_ISDIR(sb.st_mode)) {
        t20_log(T20_ERROR, "%s is not a folder", d);
        free(d);
        return NULL;
    }
    st = t20_alloc(sizeof *st);
    st->dir = d;
    return st;
}

void t20_store_close(t20_store *st)
{
    if (!st) return;
    free(st->dir);
    free(st);
}

const char *t20_store_where(const t20_store *st)
{
    return st->dir;
}

t20_out *t20_store_create(t20_store *st, const char *name)
{
    t20_out *o;
    char *p = fpath(st, name);
    struct stat sb;
    FILE *f;

    if (stat(p, &sb) == 0) {
        t20_log(T20_ERROR, "%s already exists", p);
        free(p);
        return NULL;
    }
    f = fopen(p, "wb");
    if (!f) {
        t20_log(T20_ERROR, "%s: %s", p, strerror(errno));
        free(p);
        return NULL;
    }
    o = t20_alloc(sizeof *o);
    o->f = f;
    o->path = p;
    return o;
}

int t20_out_write(t20_out *o, const void *p, uint32_t n)
{
    if (o->err) return T20_ERR;
    if (n && fwrite(p, 1, n, o->f) != n) {
        t20_log(T20_ERROR, "%s: %s", o->path, strerror(errno));
        o->err = 1;
        return T20_ERR;
    }
    o->pos += n;
    return T20_OK;
}

uint64_t t20_out_pos(const t20_out *o)
{
    return o->pos;
}

int t20_out_close(t20_out *o)
{
    int r = o->err ? T20_ERR : T20_OK;

    if (fflush(o->f) != 0 || fsync(fileno(o->f)) != 0) {
        if (!o->err)
            t20_log(T20_ERROR, "%s: %s", o->path, strerror(errno));
        r = T20_ERR;
    }
    if (fclose(o->f) != 0) r = T20_ERR;
    free(o->path);
    free(o);
    return r;
}

void t20_out_abort(t20_out *o)
{
    fclose(o->f);
    remove(o->path);
    free(o->path);
    free(o);
}

t20_in *t20_store_open(t20_store *st, const char *name, uint64_t offset)
{
    char *p = fpath(st, name);
    FILE *f = fopen(p, "rb");
    t20_in *i;

    if (!f) {
        t20_log(T20_ERROR, "%s: %s", p, strerror(errno));
        free(p);
        return NULL;
    }
    if (offset && fseeko(f, (off_t)offset, SEEK_SET) != 0) {
        t20_log(T20_ERROR, "%s: cannot seek: %s", p, strerror(errno));
        fclose(f);
        free(p);
        return NULL;
    }
    free(p);
    i = t20_alloc(sizeof *i);
    i->f = f;
    return i;
}

long t20_in_read(t20_in *i, void *p, uint32_t n)
{
    size_t r = fread(p, 1, n, i->f);
    if (r == 0 && ferror(i->f)) return -1;
    return (long)r;
}

int t20_in_seek(t20_in *i, uint64_t offset)
{
    return fseeko(i->f, (off_t)offset, SEEK_SET) == 0 ? T20_OK : T20_ERR;
}

void t20_in_close(t20_in *i)
{
    if (!i) return;
    fclose(i->f);
    free(i);
}

int t20_store_list(t20_store *st, t20_listfn fn, void *ctx)
{
    DIR *d = opendir(st->dir);
    struct dirent *e;
    int r = T20_OK;

    if (!d) {
        t20_log(T20_ERROR, "%s: %s", st->dir, strerror(errno));
        return T20_ERR;
    }
    while ((e = readdir(d)) != NULL) {
        struct stat sb;
        char *p;
        if (e->d_name[0] == '.') continue;
        p = fpath(st, e->d_name);
        if (stat(p, &sb) == 0 && S_ISREG(sb.st_mode))
            r = fn(e->d_name, (uint64_t)sb.st_size, ctx);
        free(p);
        if (r != T20_OK) break;
    }
    closedir(d);
    return r;
}

int t20_store_remove(t20_store *st, const char *name)
{
    char *p = fpath(st, name);
    int r = remove(p);
    if (r != 0) t20_log(T20_ERROR, "%s: %s", p, strerror(errno));
    free(p);
    return r == 0 ? T20_OK : T20_ERR;
}

int t20_store_rename(t20_store *st, const char *from, const char *to)
{
    char *a = fpath(st, from), *b = fpath(st, to);
    int r = rename(a, b);
    if (r != 0) t20_log(T20_ERROR, "%s: %s", a, strerror(errno));
    free(a);
    free(b);
    return r == 0 ? T20_OK : T20_ERR;
}

int t20_store_put(t20_store *st, const char *name, const void *p, uint32_t n)
{
    /* write BASE.TMP, keep NAME as BASE.BAK, then rename BASE.TMP to NAME */
    const char *dot = strchr(name, '.');
    char *tmp = t20_sprintf("%.*s.TMP", (int)(dot ? (size_t)(dot - name) : strlen(name)), name);
    char *a = fpath(st, tmp), *b = fpath(st, name);
    t20_out *o;
    int r;

    remove(a);
    o = t20_store_create(st, tmp);
    if (!o) {
        r = T20_ERR;
        goto done;
    }
    r = t20_out_write(o, p, n);
    if (t20_out_close(o) != T20_OK) r = T20_ERR;
    if (r == T20_OK) {
        /* keep the old file as BASE.BAK; rename() over a file fails on GEMDOS */
        char *bak = t20_sprintf("%.*s.BAK", (int)(dot ? (size_t)(dot - name) : strlen(name)), name);
        char *c = fpath(st, bak);
        remove(c);
        rename(b, c);                  /* fails harmlessly the first time */
        free(c);
        free(bak);
        if (rename(a, b) != 0) {
            t20_log(T20_ERROR, "%s: %s", b, strerror(errno));
            r = T20_ERR;
        }
    }
done:
    free(tmp);
    free(a);
    free(b);
    return r;
}

char *t20_store_get(t20_store *st, const char *name, uint32_t *n)
{
    t20_in *i = t20_store_open(st, name, 0);
    t20_buf b = { 0 };
    char chunk[4096];
    long r;

    if (!i) return NULL;
    while ((r = t20_in_read(i, chunk, sizeof chunk)) > 0)
        t20_buf_mem(&b, chunk, (size_t)r);
    t20_in_close(i);
    if (r < 0) {
        t20_buf_free(&b);
        return NULL;
    }
    t20_buf_u8(&b, 0);
    if (n) *n = (uint32_t)(b.len - 1);
    return (char *)b.p;
}

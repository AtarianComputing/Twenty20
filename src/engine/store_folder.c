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

#include "store_impl.h"
#include "util.h"

typedef struct {
    struct t20_store base;
    char *dir;
} fstore;

typedef struct {
    struct t20_out base;
    FILE *f;
    char *path;
    int err;
} fout;

typedef struct {
    struct t20_in base;
    FILE *f;
} fin;

static const t20_store_ops folder_ops;

static char *fpath(t20_store *st, const char *name)
{
    return t20_path_join(((fstore *)st)->dir, name);
}

t20_store *t20_store_folder(const char *dir, int make)
{
    struct stat sb;
    fstore *st;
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
    st->base.ops = &folder_ops;
    st->dir = d;
    return &st->base;
}

static void f_close(t20_store *st)
{
    free(((fstore *)st)->dir);
    free(st);
}

static const char *f_where(const t20_store *st)
{
    return ((const fstore *)st)->dir;
}

static t20_out *f_create(t20_store *st, const char *name)
{
    fout *o;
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
    o->base.ops = &folder_ops;
    o->f = f;
    o->path = p;
    return &o->base;
}

static int f_write(t20_out *out, const void *p, uint32_t n)
{
    fout *o = (fout *)out;
    if (o->err) return T20_ERR;
    if (n && fwrite(p, 1, n, o->f) != n) {
        t20_log(T20_ERROR, "%s: %s", o->path, strerror(errno));
        o->err = 1;
        return T20_ERR;
    }
    return T20_OK;
}

static int f_out_close(t20_out *out)
{
    fout *o = (fout *)out;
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

static void f_abort(t20_out *out)
{
    fout *o = (fout *)out;
    fclose(o->f);
    remove(o->path);
    free(o->path);
    free(o);
}

static t20_in *f_open(t20_store *st, const char *name, uint64_t offset)
{
    char *p = fpath(st, name);
    FILE *f = fopen(p, "rb");
    fin *i;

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
    i->base.ops = &folder_ops;
    i->f = f;
    return &i->base;
}

static long f_read(t20_in *in, void *p, uint32_t n)
{
    fin *i = (fin *)in;
    size_t r = fread(p, 1, n, i->f);
    if (r == 0 && ferror(i->f)) return -1;
    return (long)r;
}

static int f_seek(t20_in *in, uint64_t offset)
{
    return fseeko(((fin *)in)->f, (off_t)offset, SEEK_SET) == 0 ? T20_OK : T20_ERR;
}

static void f_in_close(t20_in *in)
{
    fclose(((fin *)in)->f);
    free(in);
}

static int f_list(t20_store *st, t20_listfn fn, void *ctx)
{
    const char *dir = ((fstore *)st)->dir;
    DIR *d = opendir(dir);
    struct dirent *e;
    int r = T20_OK;

    if (!d) {
        t20_log(T20_ERROR, "%s: %s", dir, strerror(errno));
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

static int f_remove(t20_store *st, const char *name)
{
    char *p = fpath(st, name);
    int r = remove(p);
    if (r != 0) t20_log(T20_ERROR, "%s: %s", p, strerror(errno));
    free(p);
    return r == 0 ? T20_OK : T20_ERR;
}

static int f_rename(t20_store *st, const char *from, const char *to)
{
    char *a = fpath(st, from), *b = fpath(st, to);
    int r = rename(a, b);
    if (r != 0) t20_log(T20_ERROR, "%s: %s", a, strerror(errno));
    free(a);
    free(b);
    return r == 0 ? T20_OK : T20_ERR;
}

static const t20_store_ops folder_ops = {
    1, f_close, f_where, f_create, f_write, f_out_close, f_abort,
    f_open, f_read, f_seek, f_in_close, f_list, f_remove, f_rename
};

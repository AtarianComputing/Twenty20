/*
 * Twenty20 engine: the store calls, passed on to the kind of store.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "store_impl.h"
#include "util.h"

int t20_is_url(const char *where)
{
    return strncmp(where, "ftp://", 6) == 0 || strncmp(where, "FTP://", 6) == 0;
}

t20_store *t20_store_at(const char *where, int make)
{
    return t20_is_url(where) ? t20_store_ftp(where, make) : t20_store_folder(where, make);
}

void t20_store_close(t20_store *st) { if (st) st->ops->close(st); }
const char *t20_store_where(const t20_store *st) { return st->ops->where(st); }
int t20_store_local(const t20_store *st) { return st->ops->local; }

t20_out *t20_store_create(t20_store *st, const char *name)
{
    return st->ops->create(st, name);
}

int t20_out_write(t20_out *o, const void *p, uint32_t n)
{
    int r = o->ops->out_write(o, p, n);
    if (r == T20_OK) o->pos += n;
    return r;
}

uint64_t t20_out_pos(const t20_out *o) { return o->pos; }
int t20_out_close(t20_out *o) { return o->ops->out_close(o); }
void t20_out_abort(t20_out *o) { o->ops->out_abort(o); }

t20_in *t20_store_open(t20_store *st, const char *name, uint64_t offset)
{
    return st->ops->open(st, name, offset);
}

long t20_in_read(t20_in *i, void *p, uint32_t n) { return i->ops->in_read(i, p, n); }
int t20_in_seek(t20_in *i, uint64_t offset) { return i->ops->in_seek(i, offset); }
void t20_in_close(t20_in *i) { if (i) i->ops->in_close(i); }

int t20_store_list(t20_store *st, t20_listfn fn, void *ctx)
{
    return st->ops->list(st, fn, ctx);
}

int t20_store_remove(t20_store *st, const char *name)
{
    return st->ops->remove(st, name);
}

int t20_store_rename(t20_store *st, const char *from, const char *to)
{
    return st->ops->rename(st, from, to);
}

static int has_cb(const char *name, uint64_t size, void *ctx)
{
    (void)size;
    if (!strcmp(name, (const char *)ctx)) return T20_STOPPED;   /* found: stop */
    return T20_OK;
}

int t20_store_put(t20_store *st, const char *name, const void *p, uint32_t n)
{
    /* write BASE.TMP, keep NAME as BASE.BAK, then rename BASE.TMP to NAME */
    const char *dot = strchr(name, '.');
    int blen = (int)(dot ? (size_t)(dot - name) : strlen(name));
    char *tmp = t20_sprintf("%.*s.TMP", blen, name);
    char *bak = t20_sprintf("%.*s.BAK", blen, name);
    t20_out *o;
    int r;

    if (t20_store_list(st, has_cb, tmp) == T20_STOPPED) t20_store_remove(st, tmp);
    o = t20_store_create(st, tmp);
    if (!o) {
        r = T20_ERR;
        goto done;
    }
    r = t20_out_write(o, p, n);
    if (t20_out_close(o) != T20_OK) r = T20_ERR;
    if (r == T20_OK) {
        /* rename() over a file fails on GEMDOS: move the old one away first */
        if (t20_store_list(st, has_cb, (void *)name) == T20_STOPPED) {
            if (t20_store_list(st, has_cb, bak) == T20_STOPPED) t20_store_remove(st, bak);
            t20_store_rename(st, name, bak);
        }
        r = t20_store_rename(st, tmp, name);
    }
done:
    free(tmp);
    free(bak);
    return r;
}

char *t20_store_get(t20_store *st, const char *name, uint32_t *n)
{
    t20_in *i = t20_store_open(st, name, 0);
    t20_buf b = { 0 };
    char chunk[8192];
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

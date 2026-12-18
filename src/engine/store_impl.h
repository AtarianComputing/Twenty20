/*
 * Twenty20 engine: what a kind of store (Folder, FTP) provides.
 * Only the store files include this.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_STORE_IMPL_H
#define T20_STORE_IMPL_H

#include "store.h"

typedef struct t20_store_ops {
    int local;                   /* its files are on a drive here */
    void (*close)(t20_store *st);
    const char *(*where)(const t20_store *st);
    t20_out *(*create)(t20_store *st, const char *name);
    int (*out_write)(t20_out *o, const void *p, uint32_t n);
    int (*out_close)(t20_out *o);
    void (*out_abort)(t20_out *o);
    t20_in *(*open)(t20_store *st, const char *name, uint64_t offset);
    long (*in_read)(t20_in *i, void *p, uint32_t n);
    int (*in_seek)(t20_in *i, uint64_t offset);
    void (*in_close)(t20_in *i);
    int (*list)(t20_store *st, t20_listfn fn, void *ctx);
    int (*remove)(t20_store *st, const char *name);
    int (*rename)(t20_store *st, const char *from, const char *to);
} t20_store_ops;

/* each kind's own structs start with these */
struct t20_store { const t20_store_ops *ops; };
struct t20_out { const t20_store_ops *ops; uint64_t pos; };
struct t20_in { const t20_store_ops *ops; };

#endif

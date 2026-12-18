/*
 * Twenty20 engine: where a backup set's files live.
 *
 * A store holds the set's flat list of files (SET.INF, segments, the catalog
 * copy). Folder sets keep them in a directory; FTP sets on a server.
 * Everything above this layer only uses these calls.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_STORE_H
#define T20_STORE_H

#include <stdint.h>

typedef struct t20_store t20_store;
typedef struct t20_out t20_out;   /* a file being written */
typedef struct t20_in t20_in;     /* a file being read */

typedef int (*t20_listfn)(const char *name, uint64_t size, void *ctx);

/* a store: a folder, or an FTP directory given as
 * ftp://user:password@host:port/path; make creates the directory if it is
 * missing */
t20_store *t20_store_at(const char *where, int make);
t20_store *t20_store_folder(const char *dir, int make);
t20_store *t20_store_ftp(const char *url, int make);
int t20_is_url(const char *where);                  /* ftp://... */
int t20_store_local(const t20_store *st);           /* on a drive here */
void t20_store_close(t20_store *st);
const char *t20_store_where(const t20_store *st);   /* for messages */

/* writing: create fails if the file exists */
t20_out *t20_store_create(t20_store *st, const char *name);
int t20_out_write(t20_out *o, const void *p, uint32_t n);
uint64_t t20_out_pos(const t20_out *o);
int t20_out_close(t20_out *o);        /* flushes to the disk; T20_OK or T20_ERR */
void t20_out_abort(t20_out *o);       /* close and remove: the file is unwanted */

/* reading from an offset */
t20_in *t20_store_open(t20_store *st, const char *name, uint64_t offset);
long t20_in_read(t20_in *i, void *p, uint32_t n);   /* bytes read, 0 at end, -1 error */
int t20_in_seek(t20_in *i, uint64_t offset);
void t20_in_close(t20_in *i);

int t20_store_list(t20_store *st, t20_listfn fn, void *ctx);
int t20_store_remove(t20_store *st, const char *name);
int t20_store_rename(t20_store *st, const char *from, const char *to);

/* small whole files (SET.INF) */
int t20_store_put(t20_store *st, const char *name, const void *p, uint32_t n);
char *t20_store_get(t20_store *st, const char *name, uint32_t *n);  /* allocated, 0-terminated */

#endif

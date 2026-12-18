/*
 * Twenty20 engine: selectors, which choose the files to back up.
 *
 * A selector has Include and Exclude rules; a file is chosen when an
 * Include rule matches and no Exclude rule does. A rule matches a file by
 * its name, or by the name of a folder it is in.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_SELECT_H
#define T20_SELECT_H

#include <stddef.h>
#include <stdint.h>

#include "catalog.h"

enum { T20_R_FILE, T20_R_FOLDER };

/* A rule: every part given must match. As text (SELECT.CNF, t20cli):
 *   file|folder PATTERN [top] [larger N] [smaller N] [newer DAYS] [older DAYS]
 * N in bytes, or with K or M; a PATTERN with spaces in "quotes". */
typedef struct {
    const char *pat;         /* wildcard, '*' and '?', any case */
    unsigned char what;      /* T20_R_FILE: the file's name; T20_R_FOLDER: a folder it's in */
    unsigned char top_only;  /* only at the top of the source */
    uint64_t larger, smaller;           /* the file's size: 0 = any */
    unsigned short newer, older;        /* changed within / not for DAYS: 0 = any */
} t20_rule;

typedef struct {
    const char *name;        /* short name, e.g. "documents" */
    const char *title;       /* e.g. "Documents" */
    const t20_rule *inc;     /* ended by a rule with pat NULL */
    const t20_rule *exc;
    int keep_empty;          /* keep empty folders in the Snapshot */
} t20_selector;

/* the built-in selectors, then the custom ones; NULL past the end */
const t20_selector *t20_selector_builtin(int i);
const t20_selector *t20_selector_find(const char *name);

/* custom selectors */
int t20_selector_custom(const t20_selector *s);     /* is it one */
t20_selector *t20_selector_add(const char *title);   /* a new, empty one */
void t20_selector_remove(const t20_selector *s);
void t20_selector_clear(t20_selector *s);           /* no rules */
int t20_selector_rename(t20_selector *s, const char *title);
int t20_selector_rule(t20_selector *s, int exclude, const char *text);   /* T20_OK or T20_ERR */
int t20_selectors_load(const char *file);           /* replaces the custom ones */
int t20_selectors_save(const char *file);
/* a rule as text, and back (r->pat is allocated: free it) */
void t20_rule_text(const t20_rule *r, char *buf, size_t n);
int t20_rule_parse(const char *text, t20_rule *r);

/* the folder (at depth 0 = the top of the source) and everything in it is
 * excluded, so it needn't be read */
int t20_sel_skip_dir(const t20_selector *s, const char *name, int depth);
/* is the file at path (from the top of the source, '/' separated) chosen;
 * m: its size and dates (NULL: rules about them don't match) */
int t20_sel_file(const t20_selector *s, const char *path, const t20_meta *m);

#endif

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

enum { T20_R_FILE, T20_R_FOLDER };

typedef struct {
    const char *pat;         /* wildcard, '*' and '?', any case */
    unsigned char what;      /* T20_R_FILE: the file's name; T20_R_FOLDER: a folder it's in */
    unsigned char top_only;  /* only at the top of the source */
} t20_rule;

typedef struct {
    const char *name;        /* short name, e.g. "documents" */
    const char *title;       /* e.g. "Documents" */
    const t20_rule *inc;     /* ended by a rule with pat NULL */
    const t20_rule *exc;
    int keep_empty;          /* keep empty folders in the Snapshot */
} t20_selector;

const t20_selector *t20_selector_builtin(int i);   /* NULL past the end */
const t20_selector *t20_selector_find(const char *name);

/* the folder (at depth 0 = the top of the source) and everything in it is
 * excluded, so it needn't be read */
int t20_sel_skip_dir(const t20_selector *s, const char *name, int depth);
/* is the file at path (from the top of the source, '/' separated) chosen */
int t20_sel_file(const t20_selector *s, const char *path);

#endif

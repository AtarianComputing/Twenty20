/*
 * Twenty20 engine: selectors, which choose the files to back up.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "select.h"
#include "util.h"

#define FILE_R(p)   { p, T20_R_FILE, 0, 0, 0, 0, 0 }
#define TOPFILE(p)  { p, T20_R_FILE, 1, 0, 0, 0, 0 }
#define FOLDER(p)   { p, T20_R_FOLDER, 0, 0, 0, 0, 0 }
#define TOPDIR(p)   { p, T20_R_FOLDER, 1, 0, 0, 0, 0 }
#define END_R       { NULL, 0, 0, 0, 0, 0, 0 }

/* folders that hold the system, at the top of a drive */
#define SYSTEM_DIRS \
    TOPDIR("AUTO"), TOPDIR("MINT"), TOPDIR("FREEMINT"), TOPDIR("MULTITOS"), \
    TOPDIR("GEMSYS"), TOPDIR("CPX"), TOPDIR("MAGIC")

#define PROGRAMS \
    FILE_R("*.PRG"), FILE_R("*.APP"), FILE_R("*.TOS"), FILE_R("*.TTP"), \
    FILE_R("*.GTP"), FILE_R("*.ACC"), FILE_R("*.ACX"), FILE_R("*.PRX")

static const t20_rule everything[] = { FILE_R("*"), END_R };
static const t20_rule nothing[] = { END_R };

static const t20_rule temporary[] = {
    FILE_R("*.TMP"), FILE_R("*.BAK"), FILE_R("*.$$$"), FILE_R("*~"),
    FOLDER("TMP"), FOLDER("TEMP"), FOLDER("CACHE"),
    END_R
};

static const t20_rule not_documents[] = {
    PROGRAMS,
    FILE_R("*.CPX"), FILE_R("*.SLB"), FILE_R("*.LDG"), FILE_R("*.KM"),
    FILE_R("*.XFS"), FILE_R("*.XDD"), FILE_R("*.XIF"),
    SYSTEM_DIRS,
    END_R
};

static const t20_rule programs[] = { PROGRAMS, END_R };
static const t20_rule system_dirs[] = { SYSTEM_DIRS, END_R };

static const t20_rule system_files[] = {
    SYSTEM_DIRS,
    TOPFILE("*.INF"), TOPFILE("*.CNF"), TOPFILE("*.SYS"), TOPFILE("*.RAM"),
    END_R
};

static const t20_selector builtins[] = {
    { "all", "All Files", everything, nothing, 1 },
    { "notemp", "All Except Temporary", everything, temporary, 1 },
    { "documents", "Documents", everything, not_documents, 1 },
    { "programs", "Programs", programs, system_dirs, 0 },
    { "system", "System", system_files, nothing, 0 },
};

#define NBUILTIN ((int)(sizeof builtins / sizeof builtins[0]))

/* ---- custom selectors ------------------------------------------------------------ */
typedef struct {
    t20_selector s;          /* first: a t20_selector * points here */
    t20_rule *inc, *exc;     /* each ended by a rule with pat NULL */
    int ninc, nexc;
    char *name;
} custom;

static custom **customs;
static int ncustom;

const t20_selector *t20_selector_builtin(int i)
{
    if (i < 0) return NULL;
    if (i < NBUILTIN) return &builtins[i];
    i -= NBUILTIN;
    return i < ncustom ? &customs[i]->s : NULL;
}

const t20_selector *t20_selector_find(const char *name)
{
    int i;
    const t20_selector *s;
    for (i = 0; (s = t20_selector_builtin(i)) != NULL; i++)
        if (t20_match(s->name, name) || t20_match(s->title, name)) return s;
    return NULL;
}

static custom *as_custom(const t20_selector *s)
{
    int i;
    for (i = 0; i < ncustom; i++) if (&customs[i]->s == s) return customs[i];
    return NULL;
}

int t20_selector_custom(const t20_selector *s)
{
    return as_custom(s) != NULL;
}

static void free_rules(t20_rule *r, int n)
{
    int i;
    for (i = 0; i < n; i++) free((char *)r[i].pat);
    free(r);
}

void t20_selector_clear(t20_selector *sel)
{
    custom *c = as_custom(sel);
    if (!c) return;
    free_rules(c->inc, c->ninc);
    free_rules(c->exc, c->nexc);
    c->inc = t20_alloc(sizeof *c->inc);
    c->exc = t20_alloc(sizeof *c->exc);
    c->ninc = c->nexc = 0;
    c->s.inc = c->inc;
    c->s.exc = c->exc;
}

int t20_selector_rename(t20_selector *sel, const char *title)
{
    custom *c = as_custom(sel);
    if (!c || !*title) return T20_ERR;
    free(c->name);
    c->name = t20_strdup(title);
    c->s.name = c->s.title = c->name;
    return T20_OK;
}

t20_selector *t20_selector_add(const char *title)
{
    custom *c = t20_alloc(sizeof *c);
    customs = t20_realloc(customs, (size_t)(ncustom + 1) * sizeof *customs);
    customs[ncustom++] = c;
    c->name = t20_strdup(title);
    c->s.name = c->s.title = c->name;
    c->s.keep_empty = 1;
    c->inc = t20_alloc(sizeof *c->inc);
    c->exc = t20_alloc(sizeof *c->exc);
    c->s.inc = c->inc;
    c->s.exc = c->exc;
    return &c->s;
}

void t20_selector_remove(const t20_selector *sel)
{
    int i;
    for (i = 0; i < ncustom; i++) {
        custom *c = customs[i];
        if (&c->s != sel) continue;
        free_rules(c->inc, c->ninc);
        free_rules(c->exc, c->nexc);
        free(c->name);
        free(c);
        memmove(customs + i, customs + i + 1, (size_t)(ncustom - i - 1) * sizeof *customs);
        ncustom--;
        return;
    }
}

/* ---- rules as text ---------------------------------------------------------------- */
static const char *word(const char *p, char *w, size_t n)
{
    size_t k = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        p++;
        while (*p && *p != '"') { if (k + 1 < n) w[k++] = *p; p++; }
        if (*p == '"') p++;
    } else {
        while (*p && *p != ' ' && *p != '\t') { if (k + 1 < n) w[k++] = *p; p++; }
    }
    w[k] = 0;
    return p;
}

static int number(const char *w, uint64_t *v)
{
    char *e;
    unsigned long long n = strtoull(w, &e, 10);
    if (e == w) return -1;
    if (*e == 'k' || *e == 'K') { n *= 1024; e++; }
    else if (*e == 'm' || *e == 'M') { n *= 1024 * 1024; e++; }
    if (*e) return -1;
    *v = n;
    return 0;
}

int t20_rule_parse(const char *text, t20_rule *r)
{
    char w[256], pat[256];
    const char *p = text;
    uint64_t v;
    memset(r, 0, sizeof *r);
    p = word(p, w, sizeof w);
    if (!strcmp(w, "file")) r->what = T20_R_FILE;
    else if (!strcmp(w, "folder")) r->what = T20_R_FOLDER;
    else return T20_ERR;
    p = word(p, pat, sizeof pat);
    if (!*pat) return T20_ERR;
    for (;;) {
        p = word(p, w, sizeof w);
        if (!*w) break;
        if (!strcmp(w, "top")) { r->top_only = 1; continue; }
        if (strcmp(w, "larger") && strcmp(w, "smaller") && strcmp(w, "newer") &&
            strcmp(w, "older"))
            return T20_ERR;
        {
            char num[64];
            p = word(p, num, sizeof num);
            if (number(num, &v) != 0) return T20_ERR;
        }
        if (!strcmp(w, "larger")) r->larger = v;
        else if (!strcmp(w, "smaller")) r->smaller = v;
        else if (v == 0 || v > 60000) return T20_ERR;
        else if (!strcmp(w, "newer")) r->newer = (unsigned short)v;
        else r->older = (unsigned short)v;
    }
    r->pat = t20_strdup(pat);
    return T20_OK;
}

static void size_text(char *b, size_t n, uint64_t v)
{
    if (v && v % (1024 * 1024) == 0) snprintf(b, n, "%lluM", (unsigned long long)(v >> 20));
    else if (v && v % 1024 == 0) snprintf(b, n, "%lluK", (unsigned long long)(v >> 10));
    else snprintf(b, n, "%llu", (unsigned long long)v);
}

void t20_rule_text(const t20_rule *r, char *buf, size_t n)
{
    char sz[32];
    size_t k;
    k = (size_t)snprintf(buf, n, strchr(r->pat, ' ') ? "%s \"%s\"" : "%s %s",
                         r->what == T20_R_FOLDER ? "folder" : "file", r->pat);
    if (r->top_only && k < n) k += (size_t)snprintf(buf + k, n - k, " top");
    if (r->larger && k < n) {
        size_text(sz, sizeof sz, r->larger);
        k += (size_t)snprintf(buf + k, n - k, " larger %s", sz);
    }
    if (r->smaller && k < n) {
        size_text(sz, sizeof sz, r->smaller);
        k += (size_t)snprintf(buf + k, n - k, " smaller %s", sz);
    }
    if (r->newer && k < n) k += (size_t)snprintf(buf + k, n - k, " newer %u", r->newer);
    if (r->older && k < n) snprintf(buf + k, n - k, " older %u", r->older);
}

int t20_selector_rule(t20_selector *sel, int exclude, const char *text)
{
    custom *c = as_custom(sel);
    t20_rule r, **arr;
    int *cnt;
    if (!c || t20_rule_parse(text, &r) != T20_OK) return T20_ERR;
    arr = exclude ? &c->exc : &c->inc;
    cnt = exclude ? &c->nexc : &c->ninc;
    *arr = t20_realloc(*arr, (size_t)(*cnt + 2) * sizeof **arr);
    (*arr)[(*cnt)++] = r;
    memset(&(*arr)[*cnt], 0, sizeof r);
    c->s.inc = c->inc;
    c->s.exc = c->exc;
    return T20_OK;
}

/* ---- SELECT.CNF ------------------------------------------------------------------- */
int t20_selectors_load(const char *file)
{
    FILE *f = fopen(file, "r");
    char ln[400];
    t20_selector *cur = NULL;
    int lineno = 0, r = T20_OK;

    while (ncustom) t20_selector_remove(&customs[ncustom - 1]->s);
    if (!f) return T20_OK;                    /* none yet */
    while (fgets(ln, sizeof ln, f)) {
        char *k = ln, *v, *e;
        lineno++;
        while (*k == ' ' || *k == '\t') k++;
        e = k + strlen(k);
        while (e > k && isspace((unsigned char)e[-1])) *--e = 0;
        if (!*k || *k == '#') continue;
        if ((v = strchr(k, '=')) == NULL) goto bad;
        *v++ = 0;
        for (e = v - 1; e > k && isspace((unsigned char)e[-1]); ) *--e = 0;
        while (*v == ' ' || *v == '\t') v++;
        if (!strcmp(k, "selector")) {
            if (!*v || t20_selector_find(v)) goto bad;     /* no name, or used */
            cur = t20_selector_add(v);
        } else if (cur && !strcmp(k, "keep_empty")) {
            cur->keep_empty = !strcmp(v, "yes");
        } else if (cur && (!strcmp(k, "include") || !strcmp(k, "exclude"))) {
            if (t20_selector_rule(cur, k[0] == 'e', v) != T20_OK) goto bad;
        } else {
            goto bad;
        }
        continue;
bad:
        t20_log(T20_WARN, "%s, line %d: not understood", file, lineno);
        r = T20_ERR;
    }
    fclose(f);
    return r;
}

int t20_selectors_save(const char *file)
{
    char *tmp = t20_sprintf("%s.$$$", file), rule[400];
    FILE *f = fopen(tmp, "w");
    int i, k;
    if (!f) {
        t20_log(T20_ERROR, "%s: can't be written", tmp);
        free(tmp);
        return T20_ERR;
    }
    fprintf(f, "# Twenty20 selectors: a file is backed up when an include rule\n"
               "# matches and no exclude rule does. A rule:\n"
               "#   file|folder PATTERN [top] [larger N] [smaller N] [newer DAYS] [older DAYS]\n");
    for (i = 0; i < ncustom; i++) {
        custom *c = customs[i];
        fprintf(f, "\nselector = %s\n", c->name);
        if (!c->s.keep_empty) fprintf(f, "keep_empty = no\n");
        for (k = 0; k < c->ninc; k++) {
            t20_rule_text(&c->inc[k], rule, sizeof rule);
            fprintf(f, "include = %s\n", rule);
        }
        for (k = 0; k < c->nexc; k++) {
            t20_rule_text(&c->exc[k], rule, sizeof rule);
            fprintf(f, "exclude = %s\n", rule);
        }
    }
    if (fclose(f) != 0) {
        remove(tmp);
        free(tmp);
        return T20_ERR;
    }
    remove(file);
    k = rename(tmp, file);
    free(tmp);
    return k == 0 ? T20_OK : T20_ERR;
}

/* ---- choosing ------------------------------------------------------------------------ */
int t20_sel_skip_dir(const t20_selector *s, const char *name, int depth)
{
    const t20_rule *r;
    for (r = s->exc; r->pat; r++)
        if (r->what == T20_R_FOLDER && (!r->top_only || depth == 0) &&
            !r->larger && !r->smaller && !r->newer && !r->older &&
            t20_match(r->pat, name))
            return 1;
    return 0;
}

/* the parts of a rule about size and dates */
static int cond_match(const t20_rule *r, const t20_meta *m)
{
    if (!r->larger && !r->smaller && !r->newer && !r->older) return 1;
    if (!m) return 0;
    if (r->larger && !(m->size > r->larger)) return 0;
    if (r->smaller && !(m->size < r->smaller)) return 0;
    if (r->newer || r->older) {
        int64_t age = (int64_t)time(NULL) - m->mtime;
        if (r->newer && age > (int64_t)r->newer * 86400) return 0;
        if (r->older && age < (int64_t)r->older * 86400) return 0;
    }
    return 1;
}

/* does rule r match the file at path */
static int rule_match(const t20_rule *r, const char *path, const t20_meta *m)
{
    const char *slash = strchr(path, '/');

    if (!cond_match(r, m)) return 0;
    if (r->what == T20_R_FILE) {
        if (r->top_only && slash) return 0;
        return t20_match(r->pat, t20_basename(path));
    }
    /* a folder on the way to the file */
    while (slash) {
        char name[256];
        size_t n = (size_t)(slash - path);
        if (n >= sizeof name) n = sizeof name - 1;
        memcpy(name, path, n);
        name[n] = 0;
        if (t20_match(r->pat, name)) return 1;
        if (r->top_only) return 0;
        path = slash + 1;
        slash = strchr(path, '/');
    }
    return 0;
}

int t20_sel_file(const t20_selector *s, const char *path, const t20_meta *m)
{
    const t20_rule *r;
    int in = 0;

    for (r = s->inc; r->pat && !in; r++)
        in = rule_match(r, path, m);
    if (!in) return 0;
    for (r = s->exc; r->pat; r++)
        if (rule_match(r, path, m)) return 0;
    return 1;
}

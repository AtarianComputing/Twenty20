/*
 * Twenty20 engine: selectors, which choose the files to back up.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <string.h>

#include "select.h"
#include "util.h"

#define FILE_R(p)   { p, T20_R_FILE, 0 }
#define TOPFILE(p)  { p, T20_R_FILE, 1 }
#define FOLDER(p)   { p, T20_R_FOLDER, 0 }
#define TOPDIR(p)   { p, T20_R_FOLDER, 1 }
#define END_R       { NULL, 0, 0 }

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

const t20_selector *t20_selector_builtin(int i)
{
    if (i < 0 || i >= (int)(sizeof builtins / sizeof builtins[0])) return NULL;
    return &builtins[i];
}

const t20_selector *t20_selector_find(const char *name)
{
    int i;
    const t20_selector *s;
    for (i = 0; (s = t20_selector_builtin(i)) != NULL; i++)
        if (t20_match(s->name, name) || t20_match(s->title, name)) return s;
    return NULL;
}

int t20_sel_skip_dir(const t20_selector *s, const char *name, int depth)
{
    const t20_rule *r;
    for (r = s->exc; r->pat; r++)
        if (r->what == T20_R_FOLDER && (!r->top_only || depth == 0) &&
            t20_match(r->pat, name))
            return 1;
    return 0;
}

/* does rule r match the file at path */
static int rule_match(const t20_rule *r, const char *path)
{
    const char *slash = strchr(path, '/');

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

int t20_sel_file(const t20_selector *s, const char *path)
{
    const t20_rule *r;
    int in = 0;

    for (r = s->inc; r->pat && !in; r++)
        in = rule_match(r, path);
    if (!in) return 0;
    for (r = s->exc; r->pat; r++)
        if (rule_match(r, path)) return 0;
    return 1;
}

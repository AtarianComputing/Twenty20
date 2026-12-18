/*
 * t20cli: command-line front end to the Twenty20 engine.
 * Builds as T20CLI.TTP for the Atari and as a plain binary on Linux.
 *
 * Copyright (C) 2026 AtarianComputing
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/version.h"
#include "../src/engine/backup.h"
#include "../src/engine/duplicate.h"
#include "../src/engine/format.h"
#include "../src/engine/restore.h"
#include "../src/engine/set.h"

/* exit codes */
#define EX_OK        0
#define EX_ERRORS    1     /* done, but with errors */
#define EX_USAGE     2
#define EX_OUTOFDATE 3     /* run "t20cli update" first */
#define EX_STOPPED   4

static void usage(FILE *f)
{
    fprintf(f,
        "usage: t20cli newset SET --name NAME [--segment-mb N] [--compress]\n"
        "       t20cli backup SET SOURCE... [--selector NAME] [--recycle] [--no-verify]\n"
        "       t20cli list SET [--files | --snapshot SOURCE]\n"
        "       t20cli snapshots SET\n"
        "       t20cli restore SET SOURCE --to DIR [--session N] [--method M] [PATH...]\n"
        "                 M: volume (needs --yes), replace, retrieve (default), files\n"
        "       t20cli find SET PATTERN\n"
        "       t20cli get SET ID... --to DIR [--folders]\n"
        "       t20cli verify SET\n"
        "       t20cli update SET\n"
        "       t20cli rebuild SET\n"
        "       t20cli duplicate SOURCE DEST [--selector NAME] [--mirror] [--no-verify]\n"
        "       t20cli selectors\n"
        "       t20cli --version | --help\n"
        "Put --selectors FILE first to use custom selectors (SELECT.CNF).\n"
        "\n"
        "SET is the folder that holds a backup set, or an FTP directory:\n"
        "ftp://user:password@host[:port]/path (%%40 for an @ in the password).\n"
        "SOURCE is a drive or folder.\n");
}

static void when(char *buf, size_t n, int64_t t)
{
    time_t tt = (time_t)t;
    struct tm *tm = localtime(&tt);
    if (!tm || !strftime(buf, n, "%Y-%m-%d %H:%M:%S", tm)) snprintf(buf, n, "?");
}

static const char *type_name(int t)
{
    return t == T20_T_DIR ? "dir" : t == T20_T_SYMLINK ? "link" : "file";
}

/* ---- commands ------------------------------------------------------------ */
static int cmd_newset(int argc, char **argv)
{
    const char *dir = NULL, *name = NULL;
    unsigned long mb = 0;
    t20_set *s;
    int i, compress = 0;

    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--name") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "--compress")) compress = 1;
        else if (!strcmp(argv[i], "--segment-mb") && i + 1 < argc) mb = strtoul(argv[++i], NULL, 10);
        else if (argv[i][0] != '-' && !dir) dir = argv[i];
        else { usage(stderr); return EX_USAGE; }
    }
    if (!dir || !name) { usage(stderr); return EX_USAGE; }
    s = t20_set_create(dir, name, (uint64_t)mb * 1024 * 1024, compress);
    if (!s) return EX_ERRORS;
    printf("Made the backup set \"%s\" in %s\n", s->name, t20_store_where(s->st));
    t20_set_close(s);
    return EX_OK;
}

static int cmd_backup(int argc, char **argv)
{
    const char *dir = NULL;
    const char **sources = calloc((size_t)argc + 1, sizeof *sources);
    t20_backup_opts o;
    t20_backup_result r;
    t20_set *s;
    int i, k;

    memset(&o, 0, sizeof o);
    o.sel = t20_selector_find("all");
    o.verify = 1;
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--selector") && i + 1 < argc) {
            o.sel = t20_selector_find(argv[++i]);
            if (!o.sel) {
                fprintf(stderr, "no selector called %s (see t20cli selectors)\n", argv[i]);
                free(sources);
                return EX_USAGE;
            }
        } else if (!strcmp(argv[i], "--recycle")) o.recycle = 1;
        else if (!strcmp(argv[i], "--no-verify")) o.verify = 0;
        else if (!strcmp(argv[i], "--test-crash-after") && i + 1 < argc)
            o.test_crash_after = strtol(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--test-no-catalog")) o.test_no_catalog = 1;
        else if (argv[i][0] == '-' && argv[i][1]) { usage(stderr); free(sources); return EX_USAGE; }
        else if (!dir) dir = argv[i];
        else sources[o.nsources++] = argv[i];
    }
    if (!dir || !o.nsources) { usage(stderr); free(sources); return EX_USAGE; }
    o.sources = sources;

    s = t20_set_open(dir);
    if (!s) { free(sources); return EX_ERRORS; }
    k = t20_backup(s, &o, &r);
    free(sources);
    if (k == T20_OUTOFDATE) {
        fprintf(stderr, "run \"t20cli update %s\" first\n", dir);
        t20_set_close(s);
        return EX_OUTOFDATE;
    }
    if (k == T20_STOPPED) {
        t20_set_close(s);
        return EX_STOPPED;
    }
    if (r.broke_off) {
        fprintf(stderr, "the backup broke off: the set is as it was before\n");
        t20_set_close(s);
        return EX_ERRORS;
    }
    printf("Session %lu: %lu chosen, %lu copied (%llu bytes), %lu already in the set, %lu errors\n",
           (unsigned long)r.session, r.files_chosen, r.files_copied,
           (unsigned long long)r.bytes_copied, r.files_matched, r.errors);
    t20_set_close(s);
    return k == T20_OK ? EX_OK : EX_ERRORS;
}

static int cmd_list(int argc, char **argv)
{
    const char *dir = NULL, *snap = NULL;
    int files = 0, i;
    size_t k;
    t20_set *s;
    t20_catalog *c;
    char t[32];

    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--files")) files = 1;
        else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) snap = argv[++i];
        else if (argv[i][0] != '-' && !dir) dir = argv[i];
        else { usage(stderr); return EX_USAGE; }
    }
    if (!dir) { usage(stderr); return EX_USAGE; }
    s = t20_set_open(dir);
    if (!s) return EX_ERRORS;
    c = s->cat;

    if (files) {
        for (k = 0; k < c->nfiles; k++) {
            const t20_file *f = &c->files[k];
            printf("%lu\t%s\t%llu\t%s\n", (unsigned long)f->session, type_name(f->m.type),
                   (unsigned long long)f->m.size, f->path);
        }
    } else if (snap) {
        char *want = t20_path_norm(snap);
        const t20_snapshot *sn = NULL;
        uint32_t e;
        for (k = 0; k < c->nlatest; k++)
            if (!strcmp(c->latest[k].source, want)) sn = &c->latest[k];
        free(want);
        if (!sn) {
            fprintf(stderr, "no Snapshot of %s in this set\n", snap);
            t20_set_close(s);
            return EX_ERRORS;
        }
        for (e = 0; e < sn->count; e++) {
            char *p = t20_entry_path(sn->e, e);
            const t20_entry *en = &sn->e[e];
            if (en->m.type == T20_T_DIR)
                printf("dir\t-\t%s\n", p);
            else if (en->seg == T20_NOSEG)
                printf("%s\tmissing\t%s\n", type_name(en->m.type), p);
            else
                printf("%s\t%llu\t%s\n", type_name(en->m.type),
                       (unsigned long long)en->m.size, p);
            free(p);
        }
    } else {
        uint64_t bytes = 0;
        printf("Set: %s\n", s->name);
        printf("Sessions: %lu\n", (unsigned long)c->nsess);
        for (k = 0; k < c->nsess; k++) {
            const t20_session *ss = &c->sess[k];
            when(t, sizeof t, ss->time);
            printf("  %lu  %s  %lu files  %llu bytes  segments %lu-%lu\n",
                   (unsigned long)ss->no, t, (unsigned long)ss->files,
                   (unsigned long long)ss->bytes, (unsigned long)ss->first_seg,
                   (unsigned long)ss->last_seg);
        }
        printf("Snapshots: %lu (latest of each source below)\n", (unsigned long)c->nolder);
        for (k = 0; k < c->nlatest; k++) {
            when(t, sizeof t, c->latest[k].time);
            printf("  %s  session %lu  %s  %lu items\n", c->latest[k].source,
                   (unsigned long)c->latest[k].session, t,
                   (unsigned long)c->latest[k].count);
        }
        for (k = 0; k < c->nfiles; k++) bytes += c->files[k].stored;
        printf("Stored: %lu files, %llu bytes\n", (unsigned long)c->nfiles,
               (unsigned long long)bytes);
    }
    t20_set_close(s);
    return EX_OK;
}

static int cmd_verify(int argc, char **argv)
{
    t20_set *s;
    unsigned long recs = 0, bad = 0;
    int k;

    if (argc != 1) { usage(stderr); return EX_USAGE; }
    s = t20_set_open(argv[0]);
    if (!s) return EX_ERRORS;
    if (s->cat->next_segment <= 1) {
        printf("The set is empty\n");
        t20_set_close(s);
        return EX_OK;
    }
    k = t20_set_verify(s, 1, s->cat->next_segment - 1, &recs, &bad, NULL, NULL, NULL);
    printf("Verified %lu records: %lu bad\n", recs, bad);
    t20_set_close(s);
    return k == T20_OK ? EX_OK : EX_ERRORS;
}

static int cmd_update(int argc, char **argv)
{
    t20_set *s;
    int k;

    if (argc != 1) { usage(stderr); return EX_USAGE; }
    s = t20_set_open(argv[0]);
    if (!s) return EX_ERRORS;
    k = t20_set_update(s);
    t20_set_close(s);
    return k == T20_OK ? EX_OK : EX_ERRORS;
}

static int cmd_snapshots(int argc, char **argv)
{
    t20_set *s;
    size_t k;
    char t[32];

    if (argc != 1) { usage(stderr); return EX_USAGE; }
    s = t20_set_open(argv[0]);
    if (!s) return EX_ERRORS;
    for (k = 0; k < s->cat->nolder; k++) {
        const t20_snapshot *sn = &s->cat->older[k];
        when(t, sizeof t, sn->time);
        printf("%lu\t%s\t%lu items\t%s\n", (unsigned long)sn->session, t,
               (unsigned long)sn->count, sn->source);
    }
    t20_set_close(s);
    return EX_OK;
}

static void print_restored(const t20_restore_result *r)
{
    printf("Restored %lu files (%llu bytes), %lu already there, %lu folders made, "
           "%lu removed, %lu renamed, %lu errors\n",
           r->files_restored, (unsigned long long)r->bytes_restored, r->files_same,
           r->folders_made, r->removed, r->renamed, r->errors);
}

static int cmd_restore(int argc, char **argv)
{
    const char *dir = NULL, *source = NULL, *to = NULL;
    const char **only = calloc((size_t)argc + 1, sizeof *only);
    unsigned long session = 0;
    int yes = 0, i, k;
    t20_restore_opts o;
    t20_restore_result r;
    t20_snapshot *sn;
    t20_set *s;
    char *src;

    memset(&o, 0, sizeof o);
    o.method = T20_RM_RETRIEVE;
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--to") && i + 1 < argc) to = argv[++i];
        else if (!strcmp(argv[i], "--session") && i + 1 < argc)
            session = strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--method") && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "volume")) o.method = T20_RM_VOLUME;
            else if (!strcmp(m, "replace")) o.method = T20_RM_REPLACE;
            else if (!strcmp(m, "retrieve")) o.method = T20_RM_RETRIEVE;
            else if (!strcmp(m, "files")) o.method = T20_RM_FILES;
            else { usage(stderr); free(only); return EX_USAGE; }
        } else if (!strcmp(argv[i], "--yes")) yes = 1;
        else if (argv[i][0] == '-' && argv[i][1]) { usage(stderr); free(only); return EX_USAGE; }
        else if (!dir) dir = argv[i];
        else if (!source) source = argv[i];
        else only[o.nonly++] = argv[i];
    }
    if (!dir || !source || !to) { usage(stderr); free(only); return EX_USAGE; }
    if (o.method == T20_RM_VOLUME && !yes) {
        fprintf(stderr, "--method volume makes %s exactly like the Snapshot: it removes "
                "everything there that the Snapshot doesn't have. Add --yes to do it.\n", to);
        free(only);
        return EX_USAGE;
    }
    if (o.method == T20_RM_VOLUME && o.nonly) {
        fprintf(stderr, "--method volume restores everything: leave out the paths\n");
        free(only);
        return EX_USAGE;
    }
    if (o.nonly) o.only = only;

    s = t20_set_open(dir);
    if (!s) { free(only); return EX_ERRORS; }
    src = t20_path_norm(source);
    sn = t20_set_snapshot(s, src, (uint32_t)session);
    free(src);
    if (!sn) {
        t20_set_close(s);
        free(only);
        return EX_ERRORS;
    }
    k = t20_restore_snapshot(s, sn, to, &o, &r);
    t20_snapshot_free(sn);
    free(sn);
    free(only);
    t20_set_close(s);
    if (k == T20_STOPPED) return EX_STOPPED;
    print_restored(&r);
    return k == T20_OK ? EX_OK : EX_ERRORS;
}

static int cmd_find(int argc, char **argv)
{
    t20_set *s;
    size_t k;
    unsigned long found = 0;
    char t[32];

    if (argc != 2) { usage(stderr); return EX_USAGE; }
    s = t20_set_open(argv[0]);
    if (!s) return EX_ERRORS;
    /* a pattern with a / matches the whole path, otherwise the name */
    for (k = 0; k < s->cat->nfiles; k++) {
        const t20_file *f = &s->cat->files[k];
        const char *what = strchr(argv[1], '/') ? f->path : t20_basename(f->path);
        if (!t20_match(argv[1], what)) continue;
        when(t, sizeof t, f->m.mtime);
        printf("%lu\t%lu\t%s\t%llu\t%s%s\n", (unsigned long)k, (unsigned long)f->session,
               t, (unsigned long long)f->m.size, f->path,
               f->seg == T20_NOSEG ? "\t(damaged)" : "");
        found++;
    }
    t20_set_close(s);
    return found ? EX_OK : EX_ERRORS;
}

static int cmd_get(int argc, char **argv)
{
    const char *dir = NULL, *to = NULL;
    size_t *idx = calloc((size_t)argc + 1, sizeof *idx), n = 0;
    int folders = 0, i, k;
    t20_restore_opts o;
    t20_restore_result r;
    t20_set *s;

    memset(&o, 0, sizeof o);
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--to") && i + 1 < argc) to = argv[++i];
        else if (!strcmp(argv[i], "--folders")) folders = 1;
        else if (argv[i][0] == '-') { usage(stderr); free(idx); return EX_USAGE; }
        else if (!dir) dir = argv[i];
        else idx[n++] = strtoul(argv[i], NULL, 10);
    }
    if (!dir || !to || !n) { usage(stderr); free(idx); return EX_USAGE; }
    s = t20_set_open(dir);
    if (!s) { free(idx); return EX_ERRORS; }
    for (i = 0; i < (int)n; i++)
        if (idx[i] >= s->cat->nfiles) {
            fprintf(stderr, "no file %lu in the set (see t20cli find)\n", (unsigned long)idx[i]);
            t20_set_close(s);
            free(idx);
            return EX_USAGE;
        }
    k = t20_restore_files(s, idx, n, to, folders, &o, &r);
    free(idx);
    t20_set_close(s);
    if (k == T20_STOPPED) return EX_STOPPED;
    print_restored(&r);
    return k == T20_OK ? EX_OK : EX_ERRORS;
}

static int cmd_rebuild(int argc, char **argv)
{
    t20_set *s;
    int k;

    if (argc != 1) { usage(stderr); return EX_USAGE; }
    s = t20_set_open_nocatalog(argv[0]);
    if (!s) return EX_ERRORS;
    k = t20_set_rebuild(s);
    if (k == T20_OK)
        printf("Rebuilt the catalog: %lu sessions, %lu files\n",
               (unsigned long)s->cat->nsess, (unsigned long)s->cat->nfiles);
    t20_set_close(s);
    return k == T20_OK ? EX_OK : EX_ERRORS;
}

static int cmd_duplicate(int argc, char **argv)
{
    t20_duplicate_opts o;
    t20_duplicate_result r;
    int i, k;

    memset(&o, 0, sizeof o);
    o.sel = t20_selector_find("all");
    o.verify = 1;
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--selector") && i + 1 < argc) {
            o.sel = t20_selector_find(argv[++i]);
            if (!o.sel) {
                fprintf(stderr, "no selector called %s (see t20cli selectors)\n", argv[i]);
                return EX_USAGE;
            }
        } else if (!strcmp(argv[i], "--mirror")) o.remove_extra = 1;
        else if (!strcmp(argv[i], "--no-verify")) o.verify = 0;
        else if (argv[i][0] == '-' && argv[i][1]) { usage(stderr); return EX_USAGE; }
        else if (!o.source) o.source = argv[i];
        else if (!o.dest) o.dest = argv[i];
        else { usage(stderr); return EX_USAGE; }
    }
    if (!o.source || !o.dest) { usage(stderr); return EX_USAGE; }
    k = t20_duplicate(&o, &r);
    printf("Duplicated %lu files: %lu copied (%llu bytes), %lu already the same, "
           "%lu folders made, %lu removed, %lu problems\n",
           r.files_chosen, r.files_copied, (unsigned long long)r.bytes_copied, r.files_same,
           r.folders_made, r.removed, r.errors);
    return k == T20_OK ? EX_OK : k == T20_STOPPED ? EX_STOPPED : EX_ERRORS;
}

static int cmd_selectors(void)
{
    const t20_selector *sel;
    int i;
    const t20_rule *r;
    char text[400];
    for (i = 0; (sel = t20_selector_builtin(i)) != NULL; i++) {
        if (!t20_selector_custom(sel)) {
            printf("%-10s %s\n", sel->name, sel->title);
            continue;
        }
        printf("custom     %s\n", sel->title);
        for (r = sel->inc; r->pat; r++) {
            t20_rule_text(r, text, sizeof text);
            printf("  include  %s\n", text);
        }
        for (r = sel->exc; r->pat; r++) {
            t20_rule_text(r, text, sizeof text);
            printf("  exclude  %s\n", text);
        }
    }
    return EX_OK;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("%s %s\n", T20_NAME, T20_VERSION);
        return EX_OK;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        printf("%s %s: %s\n\n", T20_NAME, T20_VERSION, T20_TAGLINE);
        usage(stdout);
        return EX_OK;
    }
    /* t20cli --selectors FILE ...: custom selectors (SELECT.CNF) */
    if (argc >= 3 && !strcmp(argv[1], "--selectors")) {
        t20_selectors_load(argv[2]);         /* lines it can't read are reported */
        argv[2] = argv[0];
        argc -= 2;
        argv += 2;
    }
    if (argc >= 2) {
        const char *c = argv[1];
        if (!strcmp(c, "newset")) return cmd_newset(argc - 2, argv + 2);
        if (!strcmp(c, "backup")) return cmd_backup(argc - 2, argv + 2);
        if (!strcmp(c, "list")) return cmd_list(argc - 2, argv + 2);
        if (!strcmp(c, "verify")) return cmd_verify(argc - 2, argv + 2);
        if (!strcmp(c, "update")) return cmd_update(argc - 2, argv + 2);
        if (!strcmp(c, "snapshots")) return cmd_snapshots(argc - 2, argv + 2);
        if (!strcmp(c, "restore")) return cmd_restore(argc - 2, argv + 2);
        if (!strcmp(c, "find")) return cmd_find(argc - 2, argv + 2);
        if (!strcmp(c, "get")) return cmd_get(argc - 2, argv + 2);
        if (!strcmp(c, "rebuild")) return cmd_rebuild(argc - 2, argv + 2);
        if (!strcmp(c, "duplicate")) return cmd_duplicate(argc - 2, argv + 2);
        if (!strcmp(c, "selectors") && argc == 2) return cmd_selectors();
    }
    usage(stderr);
    return EX_USAGE;
}

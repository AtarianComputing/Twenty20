/*
 * Twenty20: a backup program for FreeMiNT and MagiC.
 *
 * The GEM program: the main window with its tabs, backup sets, volumes, the
 * backup summary, the window that shows a backup at work, and the log.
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
#include <ctype.h>
#include <gem.h>
#include <mint/osbind.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "version.h"
#include "engine/backup.h"
#include "engine/format.h"
#include "engine/restore.h"
#include "engine/select.h"
#include "engine/set.h"
#include "engine/store.h"
#include "ui/ui.h"

#define MAXSETS  16
#define MAXSRC   16
#define MAXVOL   48
#define PATHLEN  200
#define NONE     (-32768)

/* ---- settings: TWENTY20.CNF ------------------------------------------------ */
static struct {
    int look;
    char font[64], font_small[64];
    char sets[MAXSETS][PATHLEN];        /* known backup sets */
    short nsets;
    char subvol[MAXVOL][PATHLEN];       /* Subvolumes */
    short nsubvol;
    /* the last backup */
    char set[PATHLEN];
    char src[MAXSRC][PATHLEN];
    short nsrc;
    int selector, recycle, verify;
    long log_kb;
} cfg;

static char cfg_dir[PATHLEN];           /* where the program is, ends in '\' */
static char cfg_file[PATHLEN + 16], log_file[PATHLEN + 16];

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
    *e = 0;
    return s;
}

/* copies what fits (not inlined: GCC would warn wherever it might not fit) */
__attribute__((noinline)) static void copy(char *d, const char *s, size_t n)
{
    snprintf(d, n, "%s", s);
}

static void cfg_defaults(void)
{
    memset(&cfg, 0, sizeof cfg);
    cfg.look = LOOK_GOMINT;
    copy(cfg.font, "JIBO09.FNT", sizeof cfg.font);
    copy(cfg.font_small, "JINN08.FNT", sizeof cfg.font_small);
    cfg.verify = 1;
    cfg.log_kb = 1024;
}

static void cfg_load(void)
{
    FILE *f = fopen(cfg_file, "r");
    char ln[300];
    cfg_defaults();
    if (!f) return;
    while (fgets(ln, sizeof ln, f)) {
        char *k = trim(ln), *v = strchr(k, '=');
        const t20_selector *sel;
        if (*k == '#' || !v) continue;
        *v++ = 0;
        k = trim(k);
        v = trim(v);
        if (!strcmp(k, "look")) cfg.look = !strcmp(v, "atari") ? LOOK_ATARI : LOOK_GOMINT;
        else if (!strcmp(k, "font")) copy(cfg.font, v, sizeof cfg.font);
        else if (!strcmp(k, "font_small")) copy(cfg.font_small, v, sizeof cfg.font_small);
        else if (!strcmp(k, "set") && cfg.nsets < MAXSETS) copy(cfg.sets[cfg.nsets++], v, PATHLEN);
        else if (!strcmp(k, "subvolume") && cfg.nsubvol < MAXVOL) copy(cfg.subvol[cfg.nsubvol++], v, PATHLEN);
        else if (!strcmp(k, "last_set")) copy(cfg.set, v, PATHLEN);
        else if (!strcmp(k, "last_source") && cfg.nsrc < MAXSRC) copy(cfg.src[cfg.nsrc++], v, PATHLEN);
        else if (!strcmp(k, "last_selector")) {
            int i;
            for (i = 0; (sel = t20_selector_builtin(i)) != NULL; i++)
                if (!strcmp(sel->name, v)) cfg.selector = i;
        } else if (!strcmp(k, "last_recycle")) cfg.recycle = atoi(v) != 0;
        else if (!strcmp(k, "last_verify")) cfg.verify = atoi(v) != 0;
        else if (!strcmp(k, "log_limit")) cfg.log_kb = atol(v);
    }
    fclose(f);
}

static void cfg_save(void)
{
    char tmp[PATHLEN + 16];
    FILE *f;
    short i;
    snprintf(tmp, sizeof tmp, "%sTWENTY20.$$$", cfg_dir);
    if ((f = fopen(tmp, "w")) == NULL) return;
    fprintf(f, "# Twenty20 settings\n");
    fprintf(f, "# look: gomint (Platinum, as GoMiNT) or atari (the look of your AES)\n");
    fprintf(f, "look = %s\n", cfg.look == LOOK_ATARI ? "atari" : "gomint");
    fprintf(f, "font = %s\nfont_small = %s\n", cfg.font, cfg.font_small);
    fprintf(f, "log_limit = %ld\n\n# backup sets\n", cfg.log_kb);
    for (i = 0; i < cfg.nsets; i++) fprintf(f, "set = %s\n", cfg.sets[i]);
    fprintf(f, "\n# Subvolumes: folders backed up as if they were drives\n");
    for (i = 0; i < cfg.nsubvol; i++) fprintf(f, "subvolume = %s\n", cfg.subvol[i]);
    fprintf(f, "\n# the last backup\nlast_set = %s\n", cfg.set);
    for (i = 0; i < cfg.nsrc; i++) fprintf(f, "last_source = %s\n", cfg.src[i]);
    fprintf(f, "last_selector = %s\n", t20_selector_builtin(cfg.selector)->name);
    fprintf(f, "last_recycle = %d\nlast_verify = %d\n", cfg.recycle, cfg.verify);
    if (fclose(f) != 0) { remove(tmp); return; }
    remove(cfg_file);
    rename(tmp, cfg_file);
}

/* ---- the log: TWENTY20.LOG ----------------------------------------------------- */
static char last_err[200];

static void log_line(const char *what, const char *msg)
{
    FILE *f = fopen(log_file, "a");
    time_t t = time(NULL);
    char when[24];
    if (!f) return;
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&t));
    fprintf(f, "%s  %s%s\n", when, what, msg);
    fclose(f);
}

static void engine_log(int level, const char *msg, void *ctx)
{
    (void)ctx;
    if (level == T20_ERROR) copy(last_err, msg, sizeof last_err);
    log_line(level == T20_ERROR ? "error: " : level == T20_WARN ? "warning: " : "", msg);
}

static void app_log(const char *fmt, ...)
{
    char msg[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    log_line("", msg);
}

/* keep the log under its limit: drop the oldest half */
static void log_trim(void)
{
    FILE *f = fopen(log_file, "rb");
    long len, keep;
    char *buf, *p;
    if (!f) return;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    if (len <= cfg.log_kb * 1024L || cfg.log_kb <= 0) { fclose(f); return; }
    keep = cfg.log_kb * 512L;
    buf = malloc((size_t)keep + 1);
    if (!buf) { fclose(f); return; }
    fseek(f, len - keep, SEEK_SET);
    keep = (long)fread(buf, 1, (size_t)keep, f);
    fclose(f);
    buf[keep] = 0;
    p = strchr(buf, '\n');
    p = p ? p + 1 : buf;
    if ((f = fopen(log_file, "wb")) != NULL) {
        fwrite(p, 1, strlen(p), f);
        fclose(f);
    }
    free(buf);
}

/* ---- small helpers ---------------------------------------------------------------- */
static void fmt_size(char *b, size_t n, uint64_t v)
{
    if (v < 1024) snprintf(b, n, "%lu bytes", (unsigned long)v);
    else if (v < 1024UL * 1024) snprintf(b, n, "%lu KB", (unsigned long)((v + 512) / 1024));
    else if (v < 1024UL * 1024 * 1024)
        snprintf(b, n, "%lu.%lu MB", (unsigned long)(v >> 20),
                 (unsigned long)((v & 0xFFFFF) * 10 >> 20));
    else
        snprintf(b, n, "%lu.%lu GB", (unsigned long)(v >> 30),
                 (unsigned long)((v & 0x3FFFFFFFUL) * 10 >> 30));
}

#ifdef T20_TEST
static short test_answer;               /* the test script answers the next alert */
#endif

/* an alert, with the text wrapped into its lines */
static short alert(short icon, const char *text, const char *buttons)
{
    char a[400], *o = a;
    const char *t = text;
    short lines = 0;
    o += sprintf(o, "[%d][", icon);
    while (*t && lines < 5) {
        short k = 0, brk = -1, i;
        while (t[k] && t[k] != '\n' && k < 30) {
            if (t[k] == ' ') brk = k;
            k++;
        }
        if (t[k] && t[k] != '\n' && brk > 0) k = brk;
        if (lines) *o++ = '|';
        for (i = 0; i < k; i++) {
            char ch = t[i];
            *o++ = ch == '[' ? '(' : ch == ']' ? ')' : ch == '|' ? '/' : ch;
        }
        t += k;
        while (*t == ' ' || *t == '\n') t++;
        lines++;
    }
    sprintf(o, "][%s]", buttons);
#ifdef T20_TEST
    if (test_answer) {
        short k = test_answer;
        test_answer = 0;
        app_log("test: alert %s -> %d", a, k);
        return k;
    }
#endif
    return form_alert(1, a);
}

static void err_alert(const char *what)
{
    char m[300];
    snprintf(m, sizeof m, "%s%s%s", what, last_err[0] ? "\n" : "", last_err);
    alert(3, m, " OK ");
}

static void set_name_of(const char *path, char *name, size_t n)
{
    t20_set *s;
    t20_set_log(NULL, NULL);
    s = t20_set_open_nocatalog(path);
    t20_set_log(engine_log, NULL);
    if (s) {
        copy(name, s->name, n);
        t20_set_close(s);
    } else {
        copy(name, "(not found)", n);
    }
}

/* ======================================================================
 * The window that shows a backup (or a tool) at work
 * ====================================================================== */
enum { X_PHASE = 1, X_FILE, X_BAR, X_FILES, X_DATA, X_SPEED, X_TIME, X_RESULT,
       X_PAUSE, X_STOP, X_LOG, X_OK };

static struct {
    ui_win w;
    char phase[40], file[PATHLEN], files[64], data[64], speed[32], elapsed[32],
         result[200];
    int bar, paused, stop, done, want_log, determinate;
    time_t start;
    clock_t last;
    t20_progress p;
} ex;

static void ex_build(ui_win *w)
{
    short W = w->ww, bw = 92, bh = ui_button_h(), y;
    ui_ctl *c;
    ui_add(w, CT_LABEL, X_PHASE, 12, 10, W - 24, hchar, ex.phase);
    c = ui_add(w, CT_LABEL, X_FILE, 12, 30, W - 24, ui_line_h(1), ex.file);
    c->flags = CF_SMALL;
    c = ui_add(w, CT_PROGRESS, X_BAR, 12, 46, W - 24, 12, NULL);
    c->val = &ex.bar;
    {   /* two columns of label and value, measured in the font in use */
        short lw = ui_text_w("Speed:", 0) + 8, c2 = W - 12 - lw - ui_text_w("000.0 MB/s", 0);
        if (!ex.determinate) {             /* a tool: only the time */
            ui_add(w, CT_LABEL, 0, 12, 68, lw, hchar, "Time:");
            ui_add(w, CT_LABEL, X_TIME, 12 + lw, 68, 100, hchar, ex.elapsed);
            goto rest;
        }
        ui_add(w, CT_LABEL, 0, 12, 68, lw, hchar, "Files:");
        ui_add(w, CT_LABEL, X_FILES, 12 + lw, 68, c2 - 24 - lw, hchar, ex.files);
        ui_add(w, CT_LABEL, 0, 12, 88, lw, hchar, "Data:");
        ui_add(w, CT_LABEL, X_DATA, 12 + lw, 88, c2 - 24 - lw, hchar, ex.data);
        ui_add(w, CT_LABEL, 0, c2, 68, lw, hchar, "Speed:");
        ui_add(w, CT_LABEL, X_SPEED, c2 + lw, 68, W - 12 - c2 - lw, hchar, ex.speed);
        ui_add(w, CT_LABEL, 0, c2, 88, lw, hchar, "Time:");
        ui_add(w, CT_LABEL, X_TIME, c2 + lw, 88, W - 12 - c2 - lw, hchar, ex.elapsed);
    }
rest:
    ui_add(w, CT_TEXT, X_RESULT, 12, 112, W - 24, 2 * hchar, ex.result);
    y = w->wh - bh - 12;
    if (!ex.done) {
        c = ui_add(w, CT_BUTTON, X_PAUSE, W - 2 * bw - 20, y, bw, bh, ex.paused ? "Go On" : "Pause");
        c->tag = "pause";
        c = ui_add(w, CT_BUTTON, X_STOP, W - bw - 12, y, bw, bh, "Stop");
        c->tag = "stop";
        c->flags = CF_CANCEL;
    } else {
        c = ui_add(w, CT_BUTTON, X_LOG, W - 2 * bw - 20, y, bw, bh, "Show Log");
        c->tag = "log";
        c = ui_add(w, CT_BUTTON, X_OK, W - bw - 12, y, bw, bh, "OK");
        c->tag = "ok";
        c->flags = CF_DEFAULT | CF_CANCEL;
    }
}

static int ex_action(ui_win *w, short id, short how)
{
    (void)how;
    switch (id) {
    case X_PAUSE:
        ex.paused = !ex.paused;
        copy(ex.phase, ex.paused ? "Paused" : ex.p.phase ? ex.p.phase : "", sizeof ex.phase);
        ui_rebuild(w);
        break;
    case X_STOP:
        ex.stop = 1;
        ex.paused = 0;
        copy(ex.phase, "Stopping...", sizeof ex.phase);
        ui_redraw_ctl(w, X_PHASE);
        break;
    case X_LOG:
        ex.want_log = 1;
        /* fall through */
    case X_OK:
    case UI_CLOSE:
        if (ex.done) return 1;
        break;
    }
    return 0;
}

static void ex_show(void)
{
    char a[24], b[24];
    long secs = (long)(time(NULL) - ex.start);
    const t20_progress *p = &ex.p;

    if (!ex.paused && !ex.stop && !ex.done && p->phase) copy(ex.phase, p->phase, sizeof ex.phase);
    if (ex.determinate) {
        snprintf(ex.files, sizeof ex.files, "%lu of %lu", p->files_done, p->files_total);
        fmt_size(a, sizeof a, p->bytes_done);
        fmt_size(b, sizeof b, p->bytes_total);
        snprintf(ex.data, sizeof ex.data, "%s of %s", a, b);
        ex.bar = p->bytes_total ? (int)(p->bytes_done * 1000 / p->bytes_total)
                                : p->files_total ? (int)(p->files_done * 1000L / p->files_total) : 0;
        if (secs > 0) {
            fmt_size(a, sizeof a, p->bytes_done / (uint64_t)secs);
            snprintf(ex.speed, sizeof ex.speed, "%s/s", a);
        } else {
            copy(ex.speed, "-", sizeof ex.speed);
        }
    }
    snprintf(ex.elapsed, sizeof ex.elapsed, "%ld:%02ld", secs / 60, secs % 60);
    ui_redraw(&ex.w, NULL);
}

static void ex_tick(int force)
{
    clock_t now = clock();
    if (force || (long)(now - ex.last) >= (long)(CLOCKS_PER_SEC / 5)) {
        ex.last = now;
        ex_show();
        ui_poll(&ex.w);
    }
}

static int ex_progress(const t20_progress *p, void *ctx)
{
    (void)ctx;
    ex.p = *p;
    {   /* shown the Atari way */
        char *q;
        copy(ex.file, p->current ? p->current : "", sizeof ex.file);
        for (q = ex.file; *q; q++) if (*q == '/') *q = '\\';
    }
    ex.p.current = NULL;
    ex_tick(0);
    while (ex.paused && !ex.stop && !ui_quit) ui_event(100, &ex.w);
    return ex.stop || ui_quit;
}

static void ex_busy(void *ctx)
{
    (void)ctx;
    ex_tick(0);
}

static int ex_begin(const char *title, const char *phase, int determinate)
{
    memset(&ex.p, 0, sizeof ex.p);
    ex.paused = ex.stop = ex.done = ex.want_log = 0;
    ex.determinate = determinate;
    ex.bar = 0;
    ex.files[0] = ex.data[0] = ex.speed[0] = ex.file[0] = ex.result[0] = 0;
    copy(ex.phase, phase, sizeof ex.phase);
    if (!determinate) copy(ex.files, "-", sizeof ex.files);
    ex.start = time(NULL);
    ex.last = 0;
    last_err[0] = 0;
    memset(&ex.w, 0, sizeof ex.w);
    copy(ex.w.title, title, sizeof ex.w.title);
    ex.w.ww = 440;
    ex.w.wh = 182;
    ex.w.build = ex_build;
    ex.w.action = ex_action;
    ex.w.h = -1;
    ex.w.modal = 1;
    if (!ui_open(&ex.w)) return 0;
    t20_set_busy(ex_busy, NULL);
    ex_tick(1);
    return 1;
}

static void log_open(void);

/* the work is over: show how it went and wait for OK */
static void ex_end(const char *phase, const char *result)
{
    t20_set_busy(NULL, NULL);
    ex.done = 1;
    copy(ex.phase, phase, sizeof ex.phase);
    copy(ex.result, result, sizeof ex.result);
    ex.file[0] = 0;
    if (!ex.stop) ex.bar = 1000;
    ui_rebuild(&ex.w);
    ex_show();
    ex.w.result = NONE;
    while (ex.w.result == NONE && !ui_quit) ui_event(100, &ex.w);
    ui_close(&ex.w);
    if (ex.want_log) log_open();
}

/* ======================================================================
 * Backup sets
 * ====================================================================== */
typedef struct {
    char name[64];
    unsigned long sessions, files;
    uint64_t bytes;
    int ok;
} setinfo;

static setinfo sinfo[MAXSETS];

static void sets_read(void)
{
    short i;
    t20_set_log(NULL, NULL);
    for (i = 0; i < cfg.nsets; i++) {
        t20_set *s = t20_set_open(cfg.sets[i]);
        setinfo *si = &sinfo[i];
        size_t k;
        memset(si, 0, sizeof *si);
        if (!s) {                         /* maybe just the catalog: the name at least */
            t20_set *n = t20_set_open_nocatalog(cfg.sets[i]);
            copy(si->name, n ? n->name : "(not found)", sizeof si->name);
            if (n) t20_set_close(n);
            continue;
        }
        copy(si->name, s->name, sizeof si->name);
        si->sessions = (unsigned long)s->cat->nsess;
        si->files = (unsigned long)s->cat->nfiles;
        for (k = 0; k < s->cat->nfiles; k++) si->bytes += s->cat->files[k].stored;
        si->ok = 1;
        t20_set_close(s);
    }
    t20_set_log(engine_log, NULL);
}

static void set_add(const char *path)
{
    short i;
    for (i = 0; i < cfg.nsets; i++) if (!strcmp(cfg.sets[i], path)) return;
    if (cfg.nsets >= MAXSETS) return;
    copy(cfg.sets[cfg.nsets++], path, PATHLEN);
    cfg_save();
}

/* the file selector, for a folder: gives the folder that was open */
static int choose_folder(const char *title, char *out, size_t n)
{
    char path[PATHLEN + 8], file[64] = "", *p;
    short btn = 0;
    if (*out) snprintf(path, sizeof path, "%s%s*.*", out,
                       out[strlen(out) - 1] == '\\' ? "" : "\\");
    else snprintf(path, sizeof path, "C:\\*.*");
    if (!fsel_exinput(path, file, &btn, (char *)title) || !btn) return 0;
    p = strrchr(path, '\\');
    if (p) *p = 0;
    if (strlen(path) == 2 && path[1] == ':') strcat(path, "\\");
    copy(out, path, n);
    return 1;
}

/* ---- where a set is: shown without its password ------------------------------- */
static void show_where(const char *loc, char *out, size_t n)
{
    const char *p, *at, *colon;
    copy(out, loc, n);
    if (!t20_is_url(loc)) return;
    p = loc + 6;
    at = strchr(p, '@');
    colon = strchr(p, ':');
    if (at && colon && colon < at && (!strchr(p, '/') || at < strchr(p, '/')))
        snprintf(out, n, "%.*s%s", (int)(colon - loc), loc, at);
}

/* ---- New Set, and Add Existing ---------------------------------------------------- */
enum { N_NAME = 1, N_FOLDER, N_CHOOSE, N_CANCEL, N_MAKE, N_LOCAL, N_FTP, N_HOST, N_USER,
       N_PASS, N_DIR };
static char ns_name[40], ns_folder[PATHLEN], ns_loc[PATHLEN + 140];
static char ns_host[64], ns_user[40], ns_pass[40], ns_dir[PATHLEN];
static int ns_kind;                   /* 0: a folder, 1: an FTP server */
static int ns_existing;               /* adding a set that is already there */

static short ns_row(ui_win *w, short y, short id, const char *label, char *buf, short len,
                    const char *tag, short wd)
{
    short lw = ui_text_w("Directory:", 0) + 14;
    ui_ctl *c;
    ui_add(w, CT_LABEL, 0, 12, y + 3, lw, hchar, label);
    c = ui_add(w, CT_FIELD, id, 12 + lw, y, wd ? wd : w->ww - lw - 24, hchar + 6, NULL);
    c->buf = buf; c->len = len; c->cur = (short)strlen(buf); c->tag = tag;
    return y + hchar + 6 + 8;
}

static void ns_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), y = 12, lw = ui_text_w("Directory:", 0) + 14;
    ui_ctl *c;
    if (!ns_existing) y = ns_row(w, y, N_NAME, "Name:", ns_name, sizeof ns_name, "name", 0);
    ui_add(w, CT_LABEL, 0, 12, y, lw, hchar, "Where:");
    c = ui_add(w, CT_RADIO, N_LOCAL, 12 + lw, y, 100, hchar, "Folder");
    c->val = &ns_kind; c->ival = 0; c->tag = "local";
    c = ui_add(w, CT_RADIO, N_FTP, 12 + lw + 110, y, 140, hchar, "FTP server");
    c->val = &ns_kind; c->ival = 1; c->tag = "ftp";
    y += hchar + 12;
    if (ns_kind == 0) {
        short bw = ui_text_w("Choose...", 0) + 24;
        ns_row(w, y, N_FOLDER, "Folder:", ns_folder, sizeof ns_folder, "folder",
               W - lw - 24 - bw - 8);
        ui_add(w, CT_BUTTON, N_CHOOSE, W - bw - 12, y - 1, bw, bh, "Choose...");
        y += hchar + 6 + 10;
        c = ui_add(w, CT_TEXT, 0, 12 + lw, y, W - lw - 24, 3 * (ui_line_h(1) + 1),
                   ns_existing ? "The folder that holds the set (its SET.INF)."
                   : "Twenty20 keeps the set in this folder and makes the folder if it "
                     "isn't there. Give the set a folder of its own, on another drive "
                     "than the ones you back up.");
        c->flags = CF_SMALL;
    } else {
        y = ns_row(w, y, N_HOST, "Server:", ns_host, sizeof ns_host, "host", 0);
        y = ns_row(w, y, N_USER, "User:", ns_user, sizeof ns_user, "user", 160);
        y = ns_row(w, y, N_PASS, "Password:", ns_pass, sizeof ns_pass, "password", 160);
        w->c[w->n - 1].flags |= CF_SECRET;
        y = ns_row(w, y, N_DIR, "Directory:", ns_dir, sizeof ns_dir, "directory", 0);
        c = ui_add(w, CT_TEXT, 0, 12 + lw, y - 2, W - lw - 24, 2 * (ui_line_h(1) + 1),
                   "Server: a name or address, :port if not 21. The password is kept in "
                   "TWENTY20.CNF as it is typed.");
        c->flags = CF_SMALL | CF_GREY;
    }
    c = ui_add(w, CT_BUTTON, N_CANCEL, W - 2 * 92 - 20, w->wh - bh - 12, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
    c = ui_add(w, CT_BUTTON, N_MAKE, W - 92 - 12, w->wh - bh - 12, 92, bh,
               ns_existing ? "Add" : "Make");
    c->flags = CF_DEFAULT; c->tag = "make";
}

/* a part of an ftp:// address: %XX for what would confuse it */
static void url_part(char *o, size_t n, const char *s)
{
    size_t k = 0;
    for (; *s && k + 4 < n; s++) {
        if (*s == '@' || *s == ':' || *s == '/' || *s == '%' || *s == ' ')
            k += (size_t)sprintf(o + k, "%%%02X", (unsigned char)*s);
        else
            o[k++] = *s;
    }
    o[k] = 0;
}

/* ns_loc from the fields; 0 if something is missing */
static int ns_location(void)
{
    char u[130], p[130], d[PATHLEN], *q;
    if (ns_kind == 0) {
        if (!*trim(ns_folder)) { alert(1, "Choose a folder for the backup set.", " OK "); return 0; }
        copy(ns_loc, ns_folder, sizeof ns_loc);
        return 1;
    }
    if (!*trim(ns_host)) { alert(1, "Type the FTP server's name or address.", " OK "); return 0; }
    copy(d, trim(ns_dir), sizeof d);
    for (q = d; *q; q++) if (*q == '\\') *q = '/';
    url_part(u, sizeof u, *trim(ns_user) ? ns_user : "anonymous");
    url_part(p, sizeof p, ns_pass);
    if (snprintf(ns_loc, sizeof ns_loc, "ftp://%s:%s@%s%s%s", u, p, trim(ns_host),
                 d[0] == '/' ? "" : "/", d) >= PATHLEN) {
        alert(1, "The server, user, password and directory are too long together.", " OK ");
        return 0;
    }
    return 1;
}

static int ns_action(ui_win *w, short id, short how)
{
    t20_set *s;
    char where[PATHLEN];
    (void)how;
    switch (id) {
    case N_LOCAL:
    case N_FTP:
        ui_rebuild(w);
        return 0;
    case N_CHOOSE:
        if (choose_folder(ns_existing ? "Folder of a backup set" : "Folder for the backup set",
                          ns_folder, sizeof ns_folder))
            ui_rebuild(w);
        return 0;
    case N_MAKE:
        if (!ns_existing && !*trim(ns_name)) {
            alert(1, "Give the backup set a name.", " OK ");
            return 0;
        }
        if (!ns_location()) return 0;
        last_err[0] = 0;
        graf_mouse(BUSY_BEE, NULL);
        s = ns_existing ? t20_set_open_nocatalog(ns_loc) : t20_set_create(ns_loc, ns_name, 0);
        graf_mouse(ARROW, NULL);
        if (!s) {
            err_alert(ns_existing ? "There is no backup set there."
                                  : "The backup set couldn't be made.");
            return 0;
        }
        show_where(ns_loc, where, sizeof where);
        app_log("%s the backup set \"%s\" in %s", ns_existing ? "Added" : "Made", s->name, where);
        t20_set_close(s);
        set_add(ns_loc);
        return 1;
    case N_CANCEL:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

/* make a set (existing: add one that is there); its location goes in made */
static int new_set(int existing, char *made, size_t n)
{
    static ui_win w;
    short lines = 3 * (ui_line_h(1) + 1);
    ns_existing = existing;
    ns_name[0] = 0;
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, existing ? " Add a Backup Set " : " New Backup Set ", sizeof w.title);
    w.ww = 460;
    /* tall enough for the FTP fields */
    w.wh = 12 + (existing ? 0 : hchar + 14) + hchar + 12 + 4 * (hchar + 14) + lines + 14 +
           ui_button_h() + 12;
    w.build = ns_build;
    w.action = ns_action;
    if (ui_modal(&w) != N_MAKE) return 0;
    copy(made, ns_loc, n);
    return 1;
}

/* ---- the set list ------------------------------------------------------------------ */
enum { S_LIST = 1, S_NEW, S_ADD, S_FORGET, S_CANCEL, S_OK };
static ui_list s_list;
static int s_pick;                     /* choosing a destination */

static void s_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    setinfo *si = &sinfo[row];
    (void)w;
    switch (col) {
    case 0: copy(b, si->name, n); break;
    case 1: if (si->ok) snprintf(b, n, "%lu", si->sessions); break;
    case 2: if (si->ok) fmt_size(b, n, si->bytes); break;
    case 3: show_where(cfg.sets[row], b, n); break;
    }
}

static short s_list_h(void) { return 4 + ui_line_h(1) + 5 + 7 * ui_list_row_h(); }

static void s_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), y;
    int nosel = s_list.sel < 0 || s_list.sel >= cfg.nsets;
    ui_ctl *c;
    s_list.n = cfg.nsets;
    s_list.ncols = 4;
    s_list.colw[0] = 140; s_list.colw[1] = 70; s_list.colw[2] = 80;
    s_list.head[0] = "Name"; s_list.head[1] = "Backups"; s_list.head[2] = "Stored";
    s_list.head[3] = "Where";
    s_list.cell = s_cell;
    s_list.checks = NULL;
    c = ui_add(w, CT_LIST, S_LIST, 12, 10, W - 24, s_list_h(), NULL);
    c->list = &s_list;
    c->tag = "sets";
    y = 10 + s_list_h() + 10;
    c = ui_add(w, CT_BUTTON, S_NEW, 12, y, 110, bh, "New Set...");
    c->tag = "new";
    c = ui_add(w, CT_BUTTON, S_ADD, 130, y, 130, bh, "Add Existing...");
    c->tag = "add";
    c = ui_add(w, CT_BUTTON, S_FORGET, 268, y, 90, bh, "Forget");
    c->tag = "forget";
    if (nosel) c->flags = CF_DISABLED;
    y = w->wh - bh - 12;
    if (s_pick) {
        c = ui_add(w, CT_BUTTON, S_CANCEL, W - 2 * 92 - 20, y, 92, bh, "Cancel");
        c->flags = CF_CANCEL;
        c = ui_add(w, CT_BUTTON, S_OK, W - 92 - 12, y, 92, bh, "Choose");
        c->tag = "choose";
        c->flags = CF_DEFAULT | (nosel ? CF_DISABLED : 0);
    } else {
        c = ui_add(w, CT_BUTTON, S_OK, W - 92 - 12, y, 92, bh, "Close");
        c->tag = "close";
        c->flags = CF_DEFAULT | CF_CANCEL;
    }
}

static void s_select_path(const char *path)
{
    short i;
    for (i = 0; i < cfg.nsets; i++) if (!strcmp(cfg.sets[i], path)) s_list.sel = i;
}

static int s_action(ui_win *w, short id, short how)
{
    char path[PATHLEN];
    short i;
    switch (id) {
    case S_LIST:
        ui_rebuild(w);
        return how == 1 && s_pick;        /* double click: choose */
    case S_NEW:
        if (new_set(0, path, sizeof path)) {
            sets_read();
            s_select_path(path);
            ui_rebuild(w);
        }
        return 0;
    case S_ADD:
        if (new_set(1, path, sizeof path)) {
            sets_read();
            s_select_path(path);
            ui_rebuild(w);
        }
        return 0;
    case S_FORGET: {
        char m[160];
        i = s_list.sel;
        if (i < 0 || i >= cfg.nsets) return 0;
        snprintf(m, sizeof m, "Forget the backup set \"%s\"? Its files stay where they are.",
                 sinfo[i].name);
        if (alert(2, m, "Cancel|Forget") != 2) return 0;
        memmove(cfg.sets[i], cfg.sets[i + 1], (size_t)(cfg.nsets - i - 1) * PATHLEN);
        memmove(&sinfo[i], &sinfo[i + 1], (size_t)(cfg.nsets - i - 1) * sizeof *sinfo);
        cfg.nsets--;
        s_list.sel = -1;
        cfg_save();
        ui_rebuild(w);
        return 0;
    }
    case S_OK:
    case S_CANCEL:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

/* the set list; pick: choose one, given back in out */
static int sets_window(int pick, char *out, size_t n)
{
    static ui_win w;
    short r;
    sets_read();
    s_pick = pick;
    s_list.sel = -1;
    s_list.top = 0;
    if (out) s_select_path(out);
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, pick ? " Choose a Backup Set " : " Backup Sets ", sizeof w.title);
    w.ww = 540;
    w.wh = 10 + s_list_h() + 10 + ui_button_h() + 14 + ui_button_h() + 12;
    w.build = s_build;
    w.action = s_action;
    r = ui_modal(&w);
    if (pick && r == S_OK && s_list.sel >= 0 && s_list.sel < cfg.nsets) {
        copy(out, cfg.sets[s_list.sel], n);
        return 1;
    }
    return 0;
}

/* ======================================================================
 * Volumes: drives and Subvolumes
 * ====================================================================== */
enum { V_LIST = 1, V_ADD, V_REMOVE, V_CANCEL, V_OK };
#define NVOLMAX (MAXVOL + 26)
static char vol[NVOLMAX][PATHLEN];
static char vol_sub[NVOLMAX];           /* a Subvolume */
static char vol_chk[NVOLMAX];
static short nvol;
static ui_list v_list;
static int v_pick;

static void vols_read(void)
{
    long map = Drvmap();
    short d, i;
    nvol = 0;
    for (d = 0; d < 26; d++) {
        if (!(map & (1L << d)) || d == 'U' - 'A') continue;   /* U: holds them all */
        snprintf(vol[nvol], PATHLEN, "%c:\\", 'A' + d);
        vol_sub[nvol++] = 0;
    }
    for (i = 0; i < cfg.nsubvol; i++) {
        copy(vol[nvol], cfg.subvol[i], PATHLEN);
        vol_sub[nvol++] = 1;
    }
}

static void v_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    (void)w;
    if (col == 0) copy(b, vol[row], n);
    else copy(b, vol_sub[row] ? "Subvolume" : "Drive", n);
}

static short v_list_h(void) { return 4 + 9 * ui_list_row_h(); }

static void v_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), y;
    ui_ctl *c;
    v_list.n = nvol;
    v_list.ncols = 2;
    v_list.colw[0] = W - 24 - 4 - 14 - 110;
    v_list.head[0] = NULL;
    v_list.cell = v_cell;
    v_list.checks = v_pick ? vol_chk : NULL;
    c = ui_add(w, CT_LIST, V_LIST, 12, 10, W - 24, v_list_h(), NULL);
    c->list = &v_list;
    c->tag = "volumes";
    y = 10 + v_list_h() + 10;
    c = ui_add(w, CT_BUTTON, V_ADD, 12, y, 140, bh, "Add Subvolume...");
    c->tag = "addsub";
    c = ui_add(w, CT_BUTTON, V_REMOVE, 160, y, 90, bh, "Remove");
    if (v_list.sel < 0 || v_list.sel >= nvol || !vol_sub[v_list.sel]) c->flags = CF_DISABLED;
    y = w->wh - bh - 12;
    if (v_pick) {
        short k, any = 0;
        for (k = 0; k < nvol; k++) any |= vol_chk[k];
        c = ui_add(w, CT_LABEL, 0, 12, y + 4, 200, ui_line_h(1), "Tick the ones to back up.");
        c->flags = CF_SMALL | CF_GREY;
        c = ui_add(w, CT_BUTTON, V_CANCEL, W - 2 * 92 - 20, y, 92, bh, "Cancel");
        c->flags = CF_CANCEL;
        c = ui_add(w, CT_BUTTON, V_OK, W - 92 - 12, y, 92, bh, "OK");
        c->tag = "ok";
        c->flags = CF_DEFAULT | (any ? 0 : CF_DISABLED);
    } else {
        c = ui_add(w, CT_BUTTON, V_OK, W - 92 - 12, y, 92, bh, "Close");
        c->tag = "close";
        c->flags = CF_DEFAULT | CF_CANCEL;
    }
}

static int v_action(ui_win *w, short id, short how)
{
    char path[PATHLEN];
    short i;
    switch (id) {
    case V_LIST:
        if (how == 1 && v_pick && v_list.sel >= 0) vol_chk[v_list.sel] = !vol_chk[v_list.sel];
        ui_rebuild(w);
        return 0;
    case V_ADD:
        path[0] = 0;
        if (choose_folder("Folder to back up as a Subvolume", path, sizeof path) &&
            cfg.nsubvol < MAXVOL) {
            for (i = 0; i < cfg.nsubvol; i++) if (!strcmp(cfg.subvol[i], path)) return 0;
            copy(cfg.subvol[cfg.nsubvol++], path, PATHLEN);
            cfg_save();
            vols_read();
            v_list.sel = nvol - 1;
            vol_chk[v_list.sel] = 1;
            ui_rebuild(w);
        }
        return 0;
    case V_REMOVE:
        i = v_list.sel;
        if (i < 0 || i >= nvol || !vol_sub[i]) return 0;
        {
            short k, s = i - (nvol - cfg.nsubvol);
            memmove(cfg.subvol[s], cfg.subvol[s + 1], (size_t)(cfg.nsubvol - s - 1) * PATHLEN);
            cfg.nsubvol--;
            for (k = i; k < nvol - 1; k++) vol_chk[k] = vol_chk[k + 1];
        }
        cfg_save();
        vols_read();
        v_list.sel = -1;
        ui_rebuild(w);
        return 0;
    case V_OK:
    case V_CANCEL:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

static int volumes_window(int pick)
{
    static ui_win w;
    short i, k, r;
    vols_read();
    memset(vol_chk, 0, sizeof vol_chk);
    for (i = 0; i < nvol; i++)
        for (k = 0; k < cfg.nsrc; k++) if (!strcmp(vol[i], cfg.src[k])) vol_chk[i] = 1;
    v_pick = pick;
    v_list.sel = -1;
    v_list.top = 0;
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, pick ? " Choose Sources " : " Volumes ", sizeof w.title);
    w.ww = 420;
    w.wh = 10 + v_list_h() + 10 + ui_button_h() + 14 + ui_button_h() + 12;
    w.build = v_build;
    w.action = v_action;
    r = ui_modal(&w);
    if (!pick || r != V_OK) return 0;
    cfg.nsrc = 0;
    for (i = 0; i < nvol && cfg.nsrc < MAXSRC; i++)
        if (vol_chk[i]) copy(cfg.src[cfg.nsrc++], vol[i], PATHLEN);
    cfg_save();
    return 1;
}

/* ======================================================================
 * Backup: the summary window, then the backup
 * ====================================================================== */
enum { B_SOURCES = 1, B_SRCBTN, B_DEST, B_DESTPATH, B_DESTBTN, B_SELECT, B_NORMAL,
       B_RECYCLE, B_VERIFY, B_CANCEL, B_GO };
static ui_list b_list;
static char b_setname[64], b_destshow[PATHLEN];
static const char *sel_items[8];
static short nsel_items;

static void b_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    (void)w; (void)col;
    copy(b, cfg.src[row], n);
}

static void b_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), lx = 12, y = 12;
    short vx = lx + ui_text_w("Destination:", 0) + 12;
    short bw = ui_text_w("Destination...", 0) + 24, vw = W - vx - bw - 24;
    ui_ctl *c;

    ui_add(w, CT_LABEL, 0, lx, y + 2, vx - lx, hchar, "Sources:");
    b_list.n = cfg.nsrc;
    b_list.ncols = 1;
    b_list.head[0] = NULL;
    b_list.cell = b_cell;
    b_list.sel = -1;
    c = ui_add(w, CT_LIST, B_SOURCES, vx, y, vw, 4 + 3 * ui_list_row_h(), NULL);
    c->list = &b_list;
    c = ui_add(w, CT_BUTTON, B_SRCBTN, W - bw - 12, y, bw, bh, "Sources...");
    c->tag = "sources";
    y += 4 + 3 * ui_list_row_h() + 12;

    ui_add(w, CT_LABEL, 0, lx, y, vx - lx, hchar, "Destination:");
    ui_add(w, CT_LABEL, B_DEST, vx, y, vw, hchar, cfg.set[0] ? b_setname : "(none chosen)");
    show_where(cfg.set, b_destshow, sizeof b_destshow);
    c = ui_add(w, CT_LABEL, B_DESTPATH, vx, y + hchar + 1, vw, ui_line_h(1), b_destshow);
    c->flags = CF_SMALL | CF_GREY;
    c = ui_add(w, CT_BUTTON, B_DESTBTN, W - bw - 12, y - 2, bw, bh, "Destination...");
    c->tag = "destination";
    y += hchar + ui_line_h(1) + 14;

    ui_add(w, CT_LABEL, 0, lx, y + 3, vx - lx, hchar, "Selecting:");
    c = ui_add(w, CT_POPUP, B_SELECT, vx, y, vw, hchar + 6, NULL);
    c->items = sel_items; c->nitems = nsel_items; c->val = &cfg.selector;
    c->tag = "selector";
    y += hchar + 18;

    ui_add(w, CT_LABEL, 0, lx, y, vx - lx, hchar, "Backup:");
    c = ui_add(w, CT_RADIO, B_NORMAL, vx, y, 110, hchar, "Normal");
    c->val = &cfg.recycle; c->ival = 0; c->tag = "normal";
    c = ui_add(w, CT_RADIO, B_RECYCLE, vx + ui_text_w("Normal", 0) + 40, y, 110, hchar, "Recycle");
    c->val = &cfg.recycle; c->ival = 1; c->tag = "recycle";
    y += hchar + 4;
    c = ui_add(w, CT_LABEL, 0, vx, y, W - vx - 12, ui_line_h(1),
               cfg.recycle ? "Recycle empties the set first, then copies everything."
                           : "Normal copies only what is new or changed.");
    c->flags = CF_SMALL | CF_GREY;
    y += ui_line_h(1) + 8;
    c = ui_add(w, CT_CHECK, B_VERIFY, vx, y, 240, hchar, "Verify after the backup");
    c->val = &cfg.verify; c->tag = "verify";

    y = w->wh - bh - 12;
    c = ui_add(w, CT_BUTTON, B_CANCEL, W - 2 * 92 - 20, y, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
    c = ui_add(w, CT_BUTTON, B_GO, W - 92 - 12, y, 92, bh, "Backup");
    c->flags = CF_DEFAULT | (cfg.nsrc && cfg.set[0] ? 0 : CF_DISABLED);
    c->tag = "backup";
}

static int b_action(ui_win *w, short id, short how)
{
    (void)how;
    switch (id) {
    case B_SRCBTN:
        if (volumes_window(1)) ui_rebuild(w);
        return 0;
    case B_DESTBTN:
        if (sets_window(1, cfg.set, sizeof cfg.set)) {
            set_name_of(cfg.set, b_setname, sizeof b_setname);
            cfg_save();
            ui_rebuild(w);
        }
        return 0;
    case B_NORMAL:
    case B_RECYCLE:
        ui_rebuild(w);
        return 0;
    case B_GO:
    case B_CANCEL:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

static void do_backup(void)
{
    t20_backup_opts o;
    t20_backup_result r;
    const char *srcs[MAXSRC];
    char title[100], res[200], a[24];
    t20_set *s;
    short i;
    int k;

    if (cfg.recycle) {
        char m[160];
        snprintf(m, sizeof m, "Recycle empties the backup set \"%s\" and starts it again. "
                 "Everything in it now is lost.", b_setname);
        if (alert(2, m, "Cancel|Recycle") != 2) return;
    }
    last_err[0] = 0;
    s = t20_set_open(cfg.set);
    if (!s) { err_alert("The backup set can't be opened."); return; }
    if (!cfg.recycle && t20_set_check(s) == T20_OUTOFDATE) {
        if (alert(2, "The set's catalog is missing a backup (the program or the "
                     "computer stopped before it was saved). Update the catalog now?",
                  "Cancel|Update") != 2 || t20_set_update(s) != T20_OK) {
            t20_set_close(s);
            return;
        }
    }
    memset(&o, 0, sizeof o);
    for (i = 0; i < cfg.nsrc; i++) srcs[i] = cfg.src[i];
    o.sources = srcs;
    o.nsources = cfg.nsrc;
    o.sel = t20_selector_builtin(cfg.selector);
    o.recycle = cfg.recycle;
    o.verify = cfg.verify;
    o.progress = ex_progress;
    snprintf(title, sizeof title, " Backup to %s ", s->name);
    app_log("Backup to \"%s\" (%s): %d source(s), selector %s%s", s->name, t20_store_where(s->st),
            cfg.nsrc, o.sel->name, cfg.recycle ? ", Recycle" : "");
    if (!ex_begin(title, "Starting", 1)) { t20_set_close(s); return; }
    k = t20_backup(s, &o, &r);
    fmt_size(a, sizeof a, r.bytes_copied);
    if (k == T20_STOPPED) {
        snprintf(res, sizeof res, "The backup was stopped. The set is as it was before.");
        app_log("Stopped");
    } else if (k == T20_OUTOFDATE) {
        snprintf(res, sizeof res, "The catalog is out of date: use Update Catalog on the "
                 "Tools tab.");
    } else {
        snprintf(res, sizeof res, "%lu files copied (%s), %lu already in the set. %lu %s%s",
                 r.files_copied, a, r.files_matched, r.errors,
                 r.errors == 1 ? "problem" : "problems",
                 r.errors ? ": see the log." : ".");
        app_log("Session %lu: %lu chosen, %lu copied (%s), %lu already in the set, %lu errors",
                (unsigned long)r.session, r.files_chosen, r.files_copied, a,
                r.files_matched, r.errors);
    }
    t20_set_close(s);
    ex_end(k == T20_STOPPED ? "Stopped" : k == T20_OK ? "Done" : "Done, with problems", res);
}

static void backup_window(void)
{
    static ui_win w;
    const t20_selector *sel;
    for (nsel_items = 0; nsel_items < 8 && (sel = t20_selector_builtin(nsel_items)) != NULL;
         nsel_items++)
        sel_items[nsel_items] = sel->title;
    if (cfg.set[0]) set_name_of(cfg.set, b_setname, sizeof b_setname);
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, " Immediate Backup ", sizeof w.title);
    w.ww = 520;
    w.wh = 12 + 4 + 3 * ui_list_row_h() + 12 + hchar + ui_line_h(1) + 14 + hchar + 18 +
           hchar + 4 + ui_line_h(1) + 8 + hchar + 18 + ui_button_h() + 12;
    w.build = b_build;
    w.action = b_action;
    if (ui_modal(&w) == B_GO) {
        cfg_save();
        do_backup();
    } else {
        cfg_save();
    }
}

/* ======================================================================
 * Tools: verify, update, rebuild
 * ====================================================================== */
enum { T_VERIFY, T_UPDATE, T_REBUILD };

static void do_tool(int what)
{
    static const char *const names[] = { "Verify", "Update Catalog", "Rebuild Catalog" };
    char path[PATHLEN], title[100], res[200];
    t20_set *s;
    int k;

    copy(path, cfg.set, sizeof path);
    if (!sets_window(1, path, sizeof path)) return;
    last_err[0] = 0;
    s = what == T_REBUILD ? t20_set_open_nocatalog(path) : t20_set_open(path);
    if (!s) { err_alert("The backup set can't be opened."); return; }
    snprintf(title, sizeof title, " %s: %s ", names[what], s->name);
    app_log("%s: \"%s\" (%s)", names[what], s->name, t20_store_where(s->st));
    if (!ex_begin(title, what == T_VERIFY ? "Verifying" : "Reading the segments", 0)) {
        t20_set_close(s);
        return;
    }
    if (what == T_VERIFY) {
        unsigned long recs = 0, bad = 0;
        if (s->cat->next_segment <= 1) {
            k = T20_OK;
            snprintf(res, sizeof res, "The set is empty.");
        } else {
            k = t20_set_verify(s, 1, s->cat->next_segment - 1, &recs, &bad);
            snprintf(res, sizeof res, "%lu records read: %lu bad.%s", recs, bad,
                     bad ? " See the log." : " Everything is fine.");
        }
        app_log("Verify: %s", res);
    } else if (what == T_UPDATE) {
        unsigned long before = (unsigned long)s->cat->nsess;
        k = t20_set_update(s);
        if (k == T20_OK)
            snprintf(res, sizeof res, "%lu backups added to the catalog.",
                     (unsigned long)s->cat->nsess - before);
        else
            snprintf(res, sizeof res, "The catalog couldn't be updated: see the log.");
    } else {
        k = t20_set_rebuild(s);
        if (k == T20_OK)
            snprintf(res, sizeof res, "The new catalog has %lu backups and %lu files.",
                     (unsigned long)s->cat->nsess, (unsigned long)s->cat->nfiles);
        else
            snprintf(res, sizeof res, "The catalog couldn't be rebuilt: see the log.");
    }
    t20_set_close(s);
    ex_end(k == T20_OK ? "Done" : "Done, with problems", res);
}

/* ======================================================================
 * The log window
 * ====================================================================== */
#define LOG_MAX 400
static char *log_lines[LOG_MAX];
static short nlog;
static ui_list l_list;
static ui_win lw;
enum { L_LIST = 1, L_RELOAD };

static void log_read(void)
{
    FILE *f = fopen(log_file, "r");
    char ln[300];
    short i;
    for (i = 0; i < nlog; i++) free(log_lines[i]);
    nlog = 0;
    if (!f) return;
    while (fgets(ln, sizeof ln, f)) {
        char *t = trim(ln), *d;
        if (nlog == LOG_MAX) {
            free(log_lines[0]);
            memmove(log_lines, log_lines + 1, (LOG_MAX - 1) * sizeof *log_lines);
            nlog--;
        }
        d = malloc(strlen(t) + 1);
        if (!d) break;
        strcpy(d, t);
        log_lines[nlog++] = d;
    }
    fclose(f);
}

static void l_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    (void)w; (void)col;
    copy(b, log_lines[row], n);
}

static void l_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h();
    ui_ctl *c;
    l_list.n = nlog;
    l_list.ncols = 1;
    l_list.cell = l_cell;
    c = ui_add(w, CT_LIST, L_LIST, 12, 10, W - 24, 4 + 14 * ui_list_row_h(), NULL);
    c->list = &l_list;
    c = ui_add(w, CT_BUTTON, L_RELOAD, W - 92 - 12, w->wh - bh - 12, 92, bh, "Reload");
    c->tag = "reload";
    c = ui_add(w, CT_LABEL, 0, 12, w->wh - bh - 8, W - 130, ui_line_h(1), log_file);
    c->flags = CF_SMALL | CF_GREY;
}

static int l_action(ui_win *w, short id, short how)
{
    (void)how;
    if (id == L_RELOAD) {
        log_read();
        l_list.top = nlog;
        ui_rebuild(w);
    } else if (id == UI_CLOSE) {
        ui_close(w);
    }
    return 0;
}

static void log_open(void)
{
    log_read();
    l_list.sel = -1;
    l_list.top = nlog;                 /* the newest lines */
    if (lw.h >= 0) {
        wind_set(lw.h, WF_TOP, 0, 0, 0, 0);
        ui_rebuild(&lw);
        return;
    }
    memset(&lw, 0, sizeof lw);
    lw.h = -1;
    copy(lw.title, " Twenty20 Log ", sizeof lw.title);
    lw.ww = 600;
    lw.wh = 10 + 4 + 14 * ui_list_row_h() + 10 + ui_button_h() + 12;
    lw.build = l_build;
    lw.action = l_action;
    ui_open(&lw);
}

/* ======================================================================
 * Restore
 * ====================================================================== */
static t20_set *rs_set;               /* the set restored from */

static void fmt_time(char *b, size_t n, int64_t t)
{
    time_t tt = (time_t)t;
    struct tm *tm = localtime(&tt);
    if (!tm) { copy(b, "-", n); return; }
    strftime(b, n, "%Y-%m-%d %H:%M", tm);
}

static void to_atari(char *p)
{
    for (; *p; p++) if (*p == '/') *p = '\\';
}

static int ci_cmp(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y) return x - y;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

/* ---- a line of text ------------------------------------------------------------------ */
enum { A_TEXT = 1, A_CANCEL, A_OK };
static char *ask_buf;
static short ask_len;
static const char *ask_prompt;

static void ask_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h();
    ui_ctl *c;
    ui_add(w, CT_TEXT, 0, 12, 10, W - 24, 2 * hchar + 2, ask_prompt);
    c = ui_add(w, CT_FIELD, A_TEXT, 12, 14 + 2 * hchar, W - 24, hchar + 6, NULL);
    c->buf = ask_buf; c->len = ask_len; c->cur = (short)strlen(ask_buf); c->tag = "text";
    c = ui_add(w, CT_BUTTON, A_CANCEL, W - 2 * 92 - 20, w->wh - bh - 12, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
    c = ui_add(w, CT_BUTTON, A_OK, W - 92 - 12, w->wh - bh - 12, 92, bh, "OK");
    c->flags = CF_DEFAULT; c->tag = "ok";
}

static int ask_action(ui_win *w, short id, short how)
{
    (void)w; (void)how;
    return id == A_OK || id == A_CANCEL || id == UI_CLOSE;
}

static int ask_text(const char *title, const char *prompt, char *buf, short len)
{
    static ui_win w;
    ask_buf = buf; ask_len = len; ask_prompt = prompt;
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, title, sizeof w.title);
    w.ww = 380;
    w.wh = 14 + 2 * hchar + hchar + 6 + 16 + ui_button_h() + 12;
    w.build = ask_build;
    w.action = ask_action;
    return ui_modal(&w) == A_OK;
}

/* ---- what to restore ------------------------------------------------------------------- */
enum { K_VOLUME = 1, K_SNAP, K_FIND, K_CANCEL };

static short k_cmd(ui_win *w, short y, short id, const char *label, const char *tag,
                   const char *text)
{
    short bw = ui_text_w("Files from a Backup...", 0) + 30;
    ui_ctl *c = ui_add(w, CT_BUTTON, id, 12, y, bw, ui_button_h(), label);
    c->tag = tag;
    ui_add(w, CT_TEXT, 0, 12 + bw + 14, y + 3, w->ww - bw - 38, 2 * hchar + 2, text);
    return y + 2 * hchar + 18;
}

static void k_build(ui_win *w)
{
    short y = 12, bh = ui_button_h();
    ui_ctl *c;
    y = k_cmd(w, y, K_VOLUME, "Whole Volume...", "volume",
              "Put a drive or Subvolume back exactly as it was in a backup.");
    y = k_cmd(w, y, K_SNAP, "Files from a Backup...", "snapshot",
              "Look through what a backup held and mark the files to get back.");
    k_cmd(w, y, K_FIND, "Find Files...", "find",
          "Find files by name in every backup in a set.");
    c = ui_add(w, CT_BUTTON, K_CANCEL, w->ww - 92 - 12, w->wh - bh - 12, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
}

static int k_action(ui_win *w, short id, short how)
{
    (void)w; (void)how;
    return id != 0;
}

/* ---- choosing a Snapshot ---------------------------------------------------------------- */
enum { P_LIST = 1, P_CANCEL, P_OK };
static ui_list p_list;

static const t20_snapshot *p_snap(short row)      /* the newest first */
{
    return &rs_set->cat->older[rs_set->cat->nolder - 1 - (size_t)row];
}

static void p_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    const t20_snapshot *sn = p_snap(row);
    (void)w;
    switch (col) {
    case 0: copy(b, sn->source, n); to_atari(b); break;
    case 1: snprintf(b, n, "%lu", (unsigned long)sn->session); break;
    case 2: fmt_time(b, n, sn->time); break;
    case 3: snprintf(b, n, "%lu", (unsigned long)sn->count); break;
    }
}

static short p_list_h(void) { return 4 + ui_line_h(1) + 5 + 8 * ui_list_row_h(); }

static void p_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h();
    ui_ctl *c;
    ui_add(w, CT_LABEL, 0, 12, 10, W - 24, hchar, "Choose the backup to restore from:");
    p_list.n = (short)rs_set->cat->nolder;
    p_list.ncols = 4;
    p_list.colw[1] = ui_text_w("Backup", 1) + 24;
    p_list.colw[2] = ui_text_w("2026-12-18 00:00", 0) + 20;
    p_list.colw[0] = W - 24 - 4 - 14 - p_list.colw[1] - p_list.colw[2] - ui_text_w("Items", 1) - 30;
    p_list.head[0] = "Source"; p_list.head[1] = "Backup"; p_list.head[2] = "Date";
    p_list.head[3] = "Items";
    p_list.cell = p_cell;
    c = ui_add(w, CT_LIST, P_LIST, 12, 14 + hchar, W - 24, p_list_h(), NULL);
    c->list = &p_list; c->tag = "snapshots";
    c = ui_add(w, CT_BUTTON, P_CANCEL, W - 2 * 92 - 20, w->wh - bh - 12, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
    c = ui_add(w, CT_BUTTON, P_OK, W - 92 - 12, w->wh - bh - 12, 92, bh, "Choose");
    c->flags = CF_DEFAULT | (p_list.sel < 0 ? CF_DISABLED : 0); c->tag = "choose";
}

static int p_action(ui_win *w, short id, short how)
{
    if (id == P_LIST) {
        ui_rebuild(w);
        return how == LA_OPEN;
    }
    return id == P_OK || id == P_CANCEL || id == UI_CLOSE;
}

/* choose a Snapshot of rs_set: gives the one in older[], or NULL */
static const t20_snapshot *choose_snapshot(void)
{
    static ui_win w;
    short r;
    if (!rs_set->cat->nolder) {
        alert(1, "There is nothing in this backup set yet.", " OK ");
        return NULL;
    }
    p_list.sel = 0;
    p_list.top = 0;
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, " Choose a Backup ", sizeof w.title);
    w.ww = 540;
    w.wh = 14 + hchar + p_list_h() + 14 + ui_button_h() + 12;
    w.build = p_build;
    w.action = p_action;
    r = ui_modal(&w);
    if ((r != P_OK && r != P_LIST) || p_list.sel < 0) return NULL;
    return p_snap(p_list.sel);
}

/* ---- the browser: a Snapshot's files as a tree, with marks -------------------------------- */
static t20_snapshot *rs_snap;         /* entries of the chosen Snapshot */
static char rs_desc[160];             /* "C:\SRC, backup 2 of 2026-..." */
static char *rs_mark, *rs_open, *rs_rowchk;
static unsigned char *rs_state, *rs_agg;
static uint64_t *rs_tot;              /* bytes in it (a folder: all inside) */
static uint32_t *rs_kfirst, *rs_kcount, *rs_kid, *rs_rows;
static unsigned short *rs_depth;
static uint32_t rs_nrows;
static ui_list br_list;
static unsigned long rs_nfiles;       /* marked */
static uint64_t rs_nbytes;
static char br_status[80];

static void rs_free(void)
{
    if (rs_snap) { t20_snapshot_free(rs_snap); free(rs_snap); rs_snap = NULL; }
    free(rs_mark); free(rs_open); free(rs_rowchk); free(rs_state); free(rs_agg);
    free(rs_tot); free(rs_kfirst); free(rs_kcount); free(rs_kid); free(rs_rows);
    free(rs_depth);
    rs_mark = rs_open = rs_rowchk = NULL;
    rs_state = rs_agg = NULL;
    rs_tot = NULL;
    rs_kfirst = rs_kcount = rs_kid = rs_rows = NULL;
    rs_depth = NULL;
}

#define KID_OF(p) ((p) == T20_TOP ? n : (p))

static int rs_cmp(const void *a, const void *b)
{
    uint32_t i = *(const uint32_t *)a, j = *(const uint32_t *)b;
    const t20_entry *x = &rs_snap->e[i], *y = &rs_snap->e[j];
    int r = 0;
    if (br_list.sortcol == 1) r = rs_tot[i] < rs_tot[j] ? -1 : rs_tot[i] > rs_tot[j];
    else if (br_list.sortcol == 2) r = x->m.mtime < y->m.mtime ? -1 : x->m.mtime > y->m.mtime;
    if (!r) r = ci_cmp(x->name, y->name);
    return br_list.sortdown ? -r : r;
}

static void rs_sort(void)
{
    uint32_t p, n = rs_snap->count;
    for (p = 0; p <= n; p++)
        if (rs_kcount[p] > 1)
            qsort(rs_kid + rs_kfirst[p], rs_kcount[p], sizeof *rs_kid, rs_cmp);
}

static int rs_setup(void)
{
    uint32_t n = rs_snap->count, i, at = 0;
    rs_mark = calloc(n + 1, 1);
    rs_open = calloc(n + 1, 1);
    rs_rowchk = calloc(n + 1, 1);
    rs_state = calloc(n + 1, 1);
    rs_agg = calloc(n + 1, 1);
    rs_tot = calloc(n + 1, sizeof *rs_tot);
    rs_kfirst = calloc(n + 2, sizeof *rs_kfirst);
    rs_kcount = calloc(n + 2, sizeof *rs_kcount);
    rs_kid = calloc(n + 1, sizeof *rs_kid);
    rs_rows = calloc(n + 1, sizeof *rs_rows);
    rs_depth = calloc(n + 1, sizeof *rs_depth);
    if (!rs_mark || !rs_open || !rs_rowchk || !rs_state || !rs_agg || !rs_tot || !rs_kfirst ||
        !rs_kcount || !rs_kid || !rs_rows || !rs_depth)
        return 0;
    /* what each folder holds (n: the top); a folder comes before what is in it */
    for (i = 0; i < n; i++) {
        uint32_t p = rs_snap->e[i].parent;
        rs_kcount[KID_OF(p)]++;
        rs_depth[i] = p == T20_TOP ? 0 : (unsigned short)(rs_depth[p] + 1);
    }
    for (i = 0; i <= n; i++) { rs_kfirst[i] = at; at += rs_kcount[i]; rs_kcount[i] = 0; }
    for (i = 0; i < n; i++) {
        uint32_t p = KID_OF(rs_snap->e[i].parent);
        rs_kid[rs_kfirst[p] + rs_kcount[p]++] = i;
    }
    for (i = n; i-- > 0;) {
        const t20_entry *e = &rs_snap->e[i];
        if (e->m.type != T20_T_DIR) rs_tot[i] = e->m.size;
        if (e->parent != T20_TOP) rs_tot[e->parent] += rs_tot[i];
    }
    br_list.sortable = 1;
    br_list.sortcol = 0;
    br_list.sortdown = 0;
    rs_sort();
    return 1;
}

/* marks of folders (all, some, none), and what is marked */
static void rs_states(void)
{
    uint32_t i, n = rs_snap->count;
    char a[24];
    memset(rs_agg, 0, n);
    rs_nfiles = 0;
    rs_nbytes = 0;
    for (i = n; i-- > 0;) {
        const t20_entry *e = &rs_snap->e[i];
        unsigned char g = rs_agg[i];          /* 1: something marked; 2: something not */
        if (e->m.type != T20_T_DIR || !rs_kcount[i]) g = rs_mark[i] ? 1 : 2;
        rs_state[i] = g == 1 ? 1 : g == 2 ? 0 : 2;
        if (e->m.type != T20_T_DIR && rs_mark[i]) { rs_nfiles++; rs_nbytes += e->m.size; }
        if (e->parent != T20_TOP) rs_agg[e->parent] |= g;
    }
    for (i = 0; i < rs_nrows; i++) rs_rowchk[i] = (char)rs_state[rs_rows[i]];
    fmt_size(a, sizeof a, rs_nbytes);
    snprintf(br_status, sizeof br_status, "%lu %s marked (%s)", rs_nfiles,
             rs_nfiles == 1 ? "file" : "files", a);
}

static void rs_add_rows(uint32_t node)
{
    uint32_t k;
    for (k = 0; k < rs_kcount[node]; k++) {
        uint32_t i = rs_kid[rs_kfirst[node] + k];
        if (rs_nrows >= 32000) return;
        rs_rows[rs_nrows++] = i;
        if (rs_open[i]) rs_add_rows(i);
    }
}

static void rs_layout(void)
{
    rs_nrows = 0;
    rs_add_rows(rs_snap->count);
    br_list.n = (short)rs_nrows;
    br_list.checks = rs_rowchk;
    rs_states();
}

static void rs_mark_all(uint32_t i, char v)
{
    uint32_t k;
    rs_mark[i] = v;
    for (k = 0; k < rs_kcount[i]; k++) rs_mark_all(rs_kid[rs_kfirst[i] + k], v);
}

static short br_tree(ui_win *w, short row, short *open)
{
    uint32_t i = rs_rows[row];
    (void)w;
    *open = rs_snap->e[i].m.type == T20_T_DIR && rs_kcount[i] ? rs_open[i] : -1;
    return (short)rs_depth[i];
}

static void br_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    uint32_t i = rs_rows[row];
    const t20_entry *e = &rs_snap->e[i];
    (void)w;
    switch (col) {
    case 0: snprintf(b, n, "%s%s", e->name, e->m.type == T20_T_DIR ? "\\" : ""); break;
    case 1: fmt_size(b, n, rs_tot[i]); break;
    case 2: fmt_time(b, n, e->m.mtime); break;
    }
}

enum { BR_LIST = 1, BR_STATUS, BR_ALL, BR_NONE, BR_FIND, BR_OK };

static short br_list_h(void) { return 4 + ui_line_h(1) + 5 + 16 * ui_list_row_h(); }

static void br_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), y;
    ui_ctl *c;
    c = ui_add(w, CT_LABEL, 0, 12, 8, W - 24, ui_line_h(1), rs_desc);
    c->flags = CF_SMALL | CF_GREY;
    br_list.ncols = 3;
    br_list.colw[1] = ui_text_w("999.9 MB", 0) + 24;
    br_list.colw[0] = W - 24 - 4 - 14 - br_list.colw[1] - ui_text_w("2026-12-18 00:00", 0) - 14;
    br_list.head[0] = "Name"; br_list.head[1] = "Size"; br_list.head[2] = "Modified";
    br_list.cell = br_cell;
    br_list.tree = br_tree;
    c = ui_add(w, CT_LIST, BR_LIST, 12, 12 + ui_line_h(1), W - 24, br_list_h(), NULL);
    c->list = &br_list; c->tag = "files";
    y = 12 + ui_line_h(1) + br_list_h() + 10;
    c = ui_add(w, CT_BUTTON, BR_ALL, 12, y, 96, bh, "Mark All");
    c->tag = "all";
    c = ui_add(w, CT_BUTTON, BR_NONE, 116, y, 106, bh, "Unmark All");
    c->tag = "none";
    c = ui_add(w, CT_BUTTON, BR_FIND, 230, y, 96, bh, "Find...");
    c->tag = "find";
    y = w->wh - bh - 12;
    ui_add(w, CT_LABEL, BR_STATUS, 12, y + 4, W - 130, hchar, br_status);
    c = ui_add(w, CT_BUTTON, BR_OK, W - 92 - 12, y, 92, bh, "OK");
    c->flags = CF_DEFAULT | CF_CANCEL; c->tag = "ok";
}

/* a pattern from what was typed: no * or ? means "has this in it" */
static void make_pattern(char *pat, size_t n, const char *in)
{
    char *q;
    if (strchr(in, '*') || strchr(in, '?')) copy(pat, in, n);
    else snprintf(pat, n, "*%s*", in);
    for (q = pat; *q; q++) if (*q == '\\') *q = '/';
}

/* mark what matches; open the folders it is in */
static unsigned long br_find(const char *in)
{
    char pat[80];
    uint32_t i, p;
    unsigned long found = 0;
    make_pattern(pat, sizeof pat, in);
    for (i = 0; i < rs_snap->count; i++) {
        if (!t20_match(pat, rs_snap->e[i].name)) continue;
        rs_mark_all(i, 1);
        for (p = rs_snap->e[i].parent; p != T20_TOP; p = rs_snap->e[p].parent) rs_open[p] = 1;
        found++;
    }
    return found;
}

static int br_action(ui_win *w, short id, short how)
{
    uint32_t i;
    switch (id) {
    case BR_LIST:
        if (how == LA_SORT) {
            rs_sort();
            rs_layout();
            br_list.sel = -1;
            ui_rebuild(w);
            return 0;
        }
        i = rs_rows[br_list.hit];
        if (how == LA_CHECK) {
            rs_mark_all(i, br_list.checks[br_list.hit] ? 1 : 0);
            rs_states();
        } else if (how == LA_TWIST || (how == LA_OPEN && rs_kcount[i])) {
            rs_open[i] = !rs_open[i];
            rs_layout();
        } else {
            return 0;
        }
        ui_rebuild(w);
        return 0;
    case BR_ALL:
    case BR_NONE:
        for (i = 0; i < rs_snap->count; i++) rs_mark[i] = id == BR_ALL;
        rs_states();
        ui_rebuild(w);
        return 0;
    case BR_FIND: {
        static char pat[64];
        char m[100];
        unsigned long k;
        if (!ask_text(" Find ", "Mark the files and folders with this in their names "
                      "(* and ? can be used):", pat, sizeof pat) || !*trim(pat))
            return 0;
        k = br_find(pat);
        rs_layout();
        ui_rebuild(w);
        if (!k) {
            snprintf(m, sizeof m, "Nothing has \"%s\" in its name.", pat);
            alert(1, m, " OK ");
        }
        return 0;
    }
    case BR_OK:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

static void browse(void)
{
    static ui_win w;
    br_list.sel = -1;
    br_list.top = 0;
    rs_layout();
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, " Files Chosen ", sizeof w.title);
    w.ww = 580;
    w.wh = 12 + ui_line_h(1) + br_list_h() + 10 + ui_button_h() + 14 + ui_button_h() + 12;
    w.build = br_build;
    w.action = br_action;
    ui_modal(&w);
}

/* ---- the restore summary ------------------------------------------------------------------- */
enum { R_TO = 1, R_CHOOSE, R_METHOD, R_FILES, R_CANCEL, R_GO };
static char rs_to[PATHLEN], rs_setname[64];
static int rs_volume, rs_method;
static const char *rs_methods[] = {
    "Replace the files that differ", "Copy in, replace nothing", "All files into one folder"
};

static void r_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), lx = 12, y = 12, fh = hchar + 6;
    short vx = lx + ui_text_w("Method:", 0) + 16, bw = ui_text_w("Files Chosen...", 0) + 24;
    ui_ctl *c;

    ui_add(w, CT_LABEL, 0, lx, y, vx - lx, hchar, "From:");
    ui_add(w, CT_LABEL, 0, vx, y, W - vx - 12, hchar, rs_setname);
    c = ui_add(w, CT_LABEL, 0, vx, y + hchar + 1, W - vx - 12, ui_line_h(1), rs_desc);
    c->flags = CF_SMALL | CF_GREY;
    y += hchar + ui_line_h(1) + 14;

    ui_add(w, CT_LABEL, 0, lx, y + 3, vx - lx, hchar, "To:");
    c = ui_add(w, CT_FIELD, R_TO, vx, y, W - vx - bw - 24, fh, NULL);
    c->buf = rs_to; c->len = sizeof rs_to; c->cur = (short)strlen(rs_to); c->tag = "to";
    c = ui_add(w, CT_BUTTON, R_CHOOSE, W - bw - 12, y - 1, bw, bh, "Choose...");
    c->tag = "choose";
    y += fh + 14;

    ui_add(w, CT_LABEL, 0, lx, y + 3, vx - lx, hchar, "Method:");
    if (rs_volume) {
        ui_add(w, CT_TEXT, 0, vx, y + 3, W - vx - 12, 2 * hchar + 2,
               "Make the folder exactly as it was: files and folders the backup "
               "didn't have are removed.");
    } else {
        c = ui_add(w, CT_POPUP, R_METHOD, vx, y, W - vx - bw - 24, fh, NULL);
        c->items = rs_methods; c->nitems = 3; c->val = &rs_method; c->tag = "method";
        y += fh + 14;
        ui_add(w, CT_LABEL, 0, lx, y + 3, vx - lx, hchar, "Files:");
        ui_add(w, CT_LABEL, 0, vx, y + 3, W - vx - bw - 24, hchar, br_status);
        c = ui_add(w, CT_BUTTON, R_FILES, W - bw - 12, y, bw, bh, "Files Chosen...");
        c->tag = "files";
    }

    y = w->wh - bh - 12;
    c = ui_add(w, CT_BUTTON, R_CANCEL, W - 2 * 92 - 20, y, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
    c = ui_add(w, CT_BUTTON, R_GO, W - 92 - 12, y, 92, bh, "Restore");
    c->flags = CF_DEFAULT | (rs_volume || rs_nfiles ? 0 : CF_DISABLED);
    c->tag = "restore";
}

static int r_action(ui_win *w, short id, short how)
{
    (void)how;
    switch (id) {
    case R_CHOOSE:
        if (choose_folder("Restore into this folder", rs_to, sizeof rs_to)) ui_rebuild(w);
        return 0;
    case R_FILES:
        browse();
        ui_rebuild(w);
        return 0;
    case R_GO:
        if (!*trim(rs_to)) { alert(1, "Choose the folder to restore into.", " OK "); return 0; }
        if (rs_volume) {
            char m[PATHLEN + 120];
            snprintf(m, sizeof m, "Make %s exactly as it was in the backup? Files and "
                     "folders in it that the backup didn't have are removed.", rs_to);
            if (alert(2, m, "Cancel|Restore") != 2) return 0;
        }
        return 1;
    case R_CANCEL:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

static void restore_result(char *res, size_t n, int k, const t20_restore_result *r)
{
    char a[24];
    fmt_size(a, sizeof a, r->bytes_restored);
    app_log("Restored %lu files (%s), %lu already there, %lu folders made, %lu removed, "
            "%lu renamed, %lu errors", r->files_restored, a, r->files_same, r->folders_made,
            r->removed, r->renamed, r->errors);
    if (k == T20_STOPPED) {
        snprintf(res, n, "Stopped after %lu files. The files restored so far are "
                 "complete.", r->files_restored);
        return;
    }
    snprintf(res, n, "%lu files restored (%s), %lu already there%s%s. %lu %s%s",
             r->files_restored, a, r->files_same,
             r->removed ? ", some removed" : "", r->renamed ? ", some renamed" : "",
             r->errors, r->errors == 1 ? "problem" : "problems",
             r->errors ? ": see the log." : ".");
}

static void restore_snapshot(const t20_snapshot *older)
{
    static ui_win w;
    t20_restore_opts o;
    t20_restore_result r;
    char t[24], title[100], res[200];
    uint32_t i;
    int k;

    rs_snap = t20_set_snapshot(rs_set, older->source, older->session);
    if (!rs_snap || !rs_setup()) {
        err_alert("The backup's list of files can't be read.");
        rs_free();
        return;
    }
    fmt_time(t, sizeof t, older->time);
    snprintf(rs_desc, sizeof rs_desc, "%s, backup %lu of %s", older->source,
             (unsigned long)older->session, t);
    to_atari(rs_desc);
    copy(rs_to, older->source, sizeof rs_to);
    to_atari(rs_to);
    if (rs_volume) for (i = 0; i < rs_snap->count; i++) rs_mark[i] = 1;
    rs_layout();
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, rs_volume ? " Restore a Whole Volume " : " Restore Files ", sizeof w.title);
    w.ww = 520;
    w.wh = 12 + hchar + ui_line_h(1) + 14 + hchar + 6 + 14 +
           (rs_volume ? 2 * hchar + 2 : hchar + 6 + 14 + ui_button_h()) + 18 +
           ui_button_h() + 12;
    w.build = r_build;
    w.action = r_action;
    if (ui_modal(&w) != R_GO) { rs_free(); return; }

    memset(&o, 0, sizeof o);
    o.method = rs_volume ? T20_RM_VOLUME
             : rs_method == 0 ? T20_RM_REPLACE : rs_method == 1 ? T20_RM_RETRIEVE : T20_RM_FILES;
    if (!rs_volume) {
        /* whole folders as folders; a folder partly marked is only made */
        rs_states();
        for (i = 0; i < rs_snap->count; i++) rs_mark[i] = rs_state[i] == 1;
        o.chosen = rs_mark;
    }
    o.progress = ex_progress;
    snprintf(title, sizeof title, " Restore from %s ", rs_setname);
    app_log("Restore from \"%s\": %s to %s (%s)", rs_setname, rs_desc, rs_to,
            rs_volume ? "whole volume" : rs_methods[rs_method]);
    if (!ex_begin(title, "Starting", 1)) { rs_free(); return; }
    last_err[0] = 0;
    k = t20_restore_snapshot(rs_set, rs_snap, rs_to, &o, &r);
    restore_result(res, sizeof res, k, &r);
    rs_free();
    ex_end(k == T20_STOPPED ? "Stopped" : k == T20_OK && !r.errors ? "Done"
           : "Done, with problems", res);
}

/* ---- Find Files: in every backup in a set ------------------------------------------------- */
#define MAXFOUND 2000
enum { F_PATTERN = 1, F_FIND, F_LIST, F_ALL, F_NONE, F_STATUS, F_TO, F_CHOOSE, F_FOLDERS,
       F_CANCEL, F_GO };
static char f_pat[64], f_status[80];
static size_t f_idx[MAXFOUND];
static char f_chk[MAXFOUND];
static short f_n;
static int f_folders = 1;
static ui_list f_list;

static void f_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    const t20_file *f = &rs_set->cat->files[f_idx[row]];
    (void)w;
    switch (col) {
    case 0: copy(b, t20_basename(f->path), n); break;
    case 1: snprintf(b, n, "%lu", (unsigned long)f->session); break;
    case 2: fmt_time(b, n, f->m.mtime); break;
    case 3: fmt_size(b, n, f->m.size); break;
    case 4: {
        size_t k = (size_t)(t20_basename(f->path) - f->path);
        if (k >= n) k = n - 1;
        memcpy(b, f->path, k);
        b[k] = 0;
        to_atari(b);
        break;
    }
    }
}

static void f_count(void)
{
    short i;
    unsigned long k = 0;
    uint64_t bytes = 0;
    char a[24];
    for (i = 0; i < f_n; i++)
        if (f_chk[i]) { k++; bytes += rs_set->cat->files[f_idx[i]].m.size; }
    fmt_size(a, sizeof a, bytes);
    snprintf(f_status, sizeof f_status, "%d found, %lu marked (%s)", f_n, k, a);
}

typedef struct { size_t idx; char chk; } fpair;

static int f_cmp(const void *a, const void *b)
{
    const t20_file *x = &rs_set->cat->files[((const fpair *)a)->idx],
                   *y = &rs_set->cat->files[((const fpair *)b)->idx];
    int r = 0;
    switch (f_list.sortcol) {
    case 1: r = x->session < y->session ? -1 : x->session > y->session; break;
    case 2: r = x->m.mtime < y->m.mtime ? -1 : x->m.mtime > y->m.mtime; break;
    case 3: r = x->m.size < y->m.size ? -1 : x->m.size > y->m.size; break;
    case 4: r = ci_cmp(x->path, y->path); break;
    }
    if (!r) r = ci_cmp(t20_basename(x->path), t20_basename(y->path));
    if (!r) r = x->session < y->session ? -1 : x->session > y->session;
    return f_list.sortdown ? -r : r;
}

static void f_sort(void)
{
    fpair *p = malloc((size_t)(f_n ? f_n : 1) * sizeof *p);
    short i;
    if (!p) return;
    for (i = 0; i < f_n; i++) { p[i].idx = f_idx[i]; p[i].chk = f_chk[i]; }
    qsort(p, (size_t)f_n, sizeof *p, f_cmp);
    for (i = 0; i < f_n; i++) { f_idx[i] = p[i].idx; f_chk[i] = p[i].chk; }
    free(p);
}

static void f_search(void)
{
    char pat[80];
    size_t k;
    int whole;
    make_pattern(pat, sizeof pat, f_pat);
    whole = strchr(pat, '/') != NULL;          /* with a folder: the whole path */
    f_n = 0;
    for (k = 0; k < rs_set->cat->nfiles && f_n < MAXFOUND; k++) {
        const t20_file *f = &rs_set->cat->files[k];
        if (f->seg == T20_NOSEG) continue;     /* damaged: nothing to restore */
        if (!t20_match(pat, whole ? f->path : t20_basename(f->path))) continue;
        f_idx[f_n] = k;
        f_chk[f_n++] = 1;
    }
    f_list.sel = -1;
    f_list.top = 0;
    f_sort();
    f_count();
}

static short f_list_h(void) { return 4 + ui_line_h(1) + 5 + 10 * ui_list_row_h(); }

static void f_build(ui_win *w)
{
    short W = w->ww, bh = ui_button_h(), fh = hchar + 6, y = 12, lx = 12;
    short vx = lx + ui_text_w("Find:", 0) + 14;
    short bw = ui_text_w("Choose...", 0) + 24;
    ui_ctl *c;
    short k;

    ui_add(w, CT_LABEL, 0, lx, y + 3, vx - lx, hchar, "Find:");
    c = ui_add(w, CT_FIELD, F_PATTERN, vx, y, W - vx - bw - 24, fh, NULL);
    c->buf = f_pat; c->len = sizeof f_pat; c->cur = (short)strlen(f_pat); c->tag = "pattern";
    c = ui_add(w, CT_BUTTON, F_FIND, W - bw - 12, y - 1, bw, bh, "Find");
    c->tag = "findnow";
    y += fh + 10;
    f_list.n = f_n;
    f_list.ncols = 5;
    f_list.colw[1] = ui_text_w("Backup", 1) + 16;
    f_list.colw[2] = ui_text_w("2026-12-18 00:00", 0) + 14;
    f_list.colw[3] = ui_text_w("999.9 MB", 0) + 16;
    f_list.colw[0] = (W - 24 - 4 - 14 - f_list.colw[1] - f_list.colw[2] - f_list.colw[3]) / 2 + 20;
    f_list.head[0] = "Name"; f_list.head[1] = "Backup"; f_list.head[2] = "Modified";
    f_list.head[3] = "Size"; f_list.head[4] = "Folder";
    f_list.cell = f_cell;
    f_list.checks = f_chk;
    f_list.sortable = 1;
    c = ui_add(w, CT_LIST, F_LIST, 12, y, W - 24, f_list_h(), NULL);
    c->list = &f_list; c->tag = "found";
    y += f_list_h() + 8;
    c = ui_add(w, CT_BUTTON, F_ALL, 12, y, 96, bh, "Mark All");
    c->tag = "all";
    c = ui_add(w, CT_BUTTON, F_NONE, 116, y, 106, bh, "Unmark All");
    c->tag = "none";
    ui_add(w, CT_LABEL, F_STATUS, 236, y + 4, W - 248, hchar, f_status);
    y += bh + 14;
    ui_add(w, CT_LABEL, 0, lx, y + 3, vx - lx, hchar, "To:");
    c = ui_add(w, CT_FIELD, F_TO, vx, y, W - vx - bw - 24, fh, NULL);
    c->buf = rs_to; c->len = sizeof rs_to; c->cur = (short)strlen(rs_to); c->tag = "to";
    c = ui_add(w, CT_BUTTON, F_CHOOSE, W - bw - 12, y - 1, bw, bh, "Choose...");
    c->tag = "choose";
    y += fh + 8;
    c = ui_add(w, CT_CHECK, F_FOLDERS, vx, y, 300, hchar, "Keep the folders they were in");
    c->val = &f_folders; c->tag = "folders";
    y = w->wh - bh - 12;
    c = ui_add(w, CT_BUTTON, F_CANCEL, W - 2 * 92 - 20, y, 92, bh, "Cancel");
    c->flags = CF_CANCEL; c->tag = "cancel";
    for (k = 0; k < f_n && !f_chk[k]; k++) ;
    c = ui_add(w, CT_BUTTON, F_GO, W - 92 - 12, y, 92, bh, "Restore");
    c->flags = CF_DEFAULT | (k < f_n ? 0 : CF_DISABLED); c->tag = "restore";
}

static int f_action(ui_win *w, short id, short how)
{
    short i;
    switch (id) {
    case F_FIND:
        if (!*trim(f_pat)) return 0;
        f_search();
        ui_rebuild(w);
        if (!f_n) alert(1, "No file in this backup set has a name like that.", " OK ");
        else if (f_n == MAXFOUND) alert(1, "Only the first 2000 files found are shown.", " OK ");
        return 0;
    case F_LIST:
        if (how == LA_SORT) f_sort();
        if (how == LA_SORT || how == LA_CHECK) { f_count(); ui_rebuild(w); }
        return 0;
    case F_ALL:
    case F_NONE:
        for (i = 0; i < f_n; i++) f_chk[i] = id == F_ALL;
        f_count();
        ui_rebuild(w);
        return 0;
    case F_CHOOSE:
        if (choose_folder("Restore into this folder", rs_to, sizeof rs_to)) ui_rebuild(w);
        return 0;
    case F_GO:
        if (!*trim(rs_to)) { alert(1, "Choose the folder to restore into.", " OK "); return 0; }
        return 1;
    case F_CANCEL:
    case UI_CLOSE:
        return 1;
    }
    return 0;
}

static void find_files(void)
{
    static ui_win w;
    static size_t idx[MAXFOUND];
    t20_restore_opts o;
    t20_restore_result r;
    char title[100], res[200];
    short i, n = 0;
    int k;

    f_n = 0;
    f_status[0] = 0;
    f_list.sortcol = 0;
    f_list.sortdown = 0;
    f_list.sel = -1;
    {
        size_t k = strlen(cfg_dir);
        if (k > sizeof rs_to - 10) k = sizeof rs_to - 10;
        memcpy(rs_to, cfg_dir, k);
        strcpy(rs_to + k, "RESTORED");
    }
    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, " Find Files ", sizeof w.title);
    w.ww = 580;
    w.wh = 12 + hchar + 6 + 10 + f_list_h() + 8 + ui_button_h() + 14 + hchar + 6 + 8 + hchar +
           18 + ui_button_h() + 12;
    w.build = f_build;
    w.action = f_action;
    if (ui_modal(&w) != F_GO) return;

    for (i = 0; i < f_n; i++) if (f_chk[i]) idx[n++] = f_idx[i];
    memset(&o, 0, sizeof o);
    o.progress = ex_progress;
    snprintf(title, sizeof title, " Restore from %s ", rs_setname);
    app_log("Restore from \"%s\": %d found files to %s", rs_setname, n, rs_to);
    if (!ex_begin(title, "Starting", 1)) return;
    last_err[0] = 0;
    k = t20_restore_files(rs_set, idx, (size_t)n, rs_to, f_folders, &o, &r);
    restore_result(res, sizeof res, k, &r);
    ex_end(k == T20_STOPPED ? "Stopped" : k == T20_OK && !r.errors ? "Done"
           : "Done, with problems", res);
}

/* ---- the Restore command ---------------------------------------------------------------- */
static void restore_flow(void)
{
    static ui_win w;
    char path[PATHLEN];
    const t20_snapshot *sn;
    short kind;

    memset(&w, 0, sizeof w);
    w.h = -1;
    copy(w.title, " Restore ", sizeof w.title);
    w.ww = 520;
    w.wh = 12 + 3 * (2 * hchar + 18) + ui_button_h() + 12;
    w.build = k_build;
    w.action = k_action;
    kind = ui_modal(&w);
    if (kind != K_VOLUME && kind != K_SNAP && kind != K_FIND) return;

    copy(path, cfg.set, sizeof path);
    if (!sets_window(1, path, sizeof path)) return;
    last_err[0] = 0;
    rs_set = t20_set_open(path);
    if (!rs_set) { err_alert("The backup set can't be opened."); return; }
    copy(rs_setname, rs_set->name, sizeof rs_setname);
    if (kind == K_FIND) {
        find_files();
    } else if ((sn = choose_snapshot()) != NULL) {
        rs_volume = kind == K_VOLUME;
        rs_method = 0;
        restore_snapshot(sn);
    }
    t20_set_close(rs_set);
    rs_set = NULL;
}

/* ======================================================================
 * The main window
 * ====================================================================== */
enum { MC_TAB = 1, MC_BACKUP = 10, MC_RESTORE, MC_DUPLICATE, MC_VERIFY, MC_UPDATE, MC_REBUILD,
       MC_LOOK, MC_SETS, MC_VOLUMES, MC_LOG, MC_SELLIST, MC_STATUS };
static ui_win mw;
static int page;
static const char *const tab_names[] = { "Backup", "Tools", "Sets", "Selectors", "Reports" };
static const char *const look_names[] = { "GoMiNT look", "Atari look" };
static ui_list m_sel;

static void m_sel_cell(ui_win *w, short row, short col, char *b, size_t n)
{
    const t20_selector *s = t20_selector_builtin(row);
    static const char *const what[] = {
        "every file and folder",
        "leaves out *.TMP, *.BAK and TMP, TEMP and CACHE folders",
        "leaves out programs and the system folders",
        "only programs (PRG, APP, TOS, TTP, ACC...)",
        "AUTO, MINT, GEMSYS, CPX and the settings at the top"
    };
    (void)w;
    if (col == 0) copy(b, s->title, n);
    else copy(b, row < 5 ? what[row] : "", n);
}

/* the command buttons: as wide as the longest label needs */
static short m_cmd_w(void)
{
    short w = ui_text_w("Rebuild Catalog...", 0) + 30;
    return w < 150 ? 150 : w;
}

/* a command: a big button and what it does */
static short m_cmd(ui_win *w, short y, short id, const char *label, const char *tag,
                   const char *text, int disabled)
{
    short bw = m_cmd_w();
    ui_ctl *c = ui_add(w, CT_BUTTON, id, 16, y, bw, ui_button_h(), label);
    c->tag = tag;
    if (disabled) c->flags = CF_DISABLED;
    c = ui_add(w, CT_TEXT, 0, 16 + bw + 16, y + 3, w->ww - bw - 48, 2 * hchar + 2, text);
    if (disabled) c->flags = CF_GREY;
    return y + 2 * hchar + 20;
}

static void m_build(ui_win *w)
{
    short W = w->ww, x = 16, y = 12, i, th = hchar + 6;
    ui_ctl *c;
    static char status[80];

    for (i = 0; i < 5; i++) {
        short tw = ui_text_w(tab_names[i], 0) + 26;
        c = ui_add(w, CT_TAB, MC_TAB + i, x, y, tw, th, tab_names[i]);
        c->val = &page; c->ival = i; c->tag = tab_names[i];
        x += tw + 4;
    }
    y += th + 6;
    ui_add(w, CT_LINE, 0, 16, y, W - 32, 2, NULL);
    y += 14;
    switch (page) {
    case 0:
        y = m_cmd(w, y, MC_BACKUP, "Backup...", "backup",
                  "Copy new and changed files from your drives into a backup set.", 0);
        y = m_cmd(w, y, MC_RESTORE, "Restore...", "restore",
                  "Get files back from a backup set: a whole volume, files you mark "
                  "in a backup, or files you find by name.", 0);
        m_cmd(w, y, MC_DUPLICATE, "Duplicate...", "duplicate",
              "Keep a copy of a folder up to date somewhere else. (A later version.)", 1);
        break;
    case 1:
        y = m_cmd(w, y, MC_VERIFY, "Verify...", "verify",
                  "Read a whole backup set back and check every copy in it.", 0);
        y = m_cmd(w, y, MC_UPDATE, "Update Catalog...", "update",
                  "Add backups the catalog is missing, after the program or the computer "
                  "stopped during a backup.", 0);
        y = m_cmd(w, y, MC_REBUILD, "Rebuild Catalog...", "rebuild",
                  "Make a new catalog from the backup set itself, if the catalog is lost "
                  "or damaged.", 0);
        c = ui_add(w, CT_POPUP, MC_LOOK, 16, y, m_cmd_w(), hchar + 6, NULL);
        c->items = look_names; c->nitems = 2; c->val = &cfg.look; c->tag = "look";
        ui_add(w, CT_TEXT, 0, 16 + m_cmd_w() + 16, y + 3, W - m_cmd_w() - 48, 2 * hchar + 2,
               "How Twenty20 looks: GoMiNT's Platinum style, or the plain Atari look "
               "of your AES.");
        break;
    case 2:
        y = m_cmd(w, y, MC_SETS, "Backup Sets...", "sets",
                  "Make new backup sets, add ones you already have, and forget the ones "
                  "you no longer use.", 0);
        m_cmd(w, y, MC_VOLUMES, "Volumes...", "volumes",
              "Your drives, and Subvolumes: folders you back up as if they were drives.", 0);
        break;
    case 3:
        m_sel.n = 5;
        m_sel.ncols = 2;
        m_sel.colw[0] = 170;
        m_sel.head[0] = "Selector"; m_sel.head[1] = "Chooses";
        m_sel.cell = m_sel_cell;
        m_sel.sel = -1;
        c = ui_add(w, CT_LIST, MC_SELLIST, 16, y, W - 32,
                   4 + ui_line_h(1) + 5 + 5 * ui_list_row_h(), NULL);
        c->list = &m_sel;
        c = ui_add(w, CT_TEXT, 0, 16, c->r.g_y + c->r.g_h + 8, W - 32, 2 * hchar + 2,
                   "A selector chooses what a backup copies. You can make your own in a "
                   "later version.");
        c->flags = CF_GREY;
        break;
    case 4:
        m_cmd(w, y, MC_LOG, "Log...", "log",
              "Everything Twenty20 has done, with any problems it found.", 0);
        break;
    }
    snprintf(status, sizeof status, "%s %s  -  %s", T20_NAME, T20_VERSION, T20_TAGLINE);
    c = ui_add(w, CT_LABEL, MC_STATUS, 16, w->wh - ui_line_h(1) - 8, W - 32, ui_line_h(1), status);
    c->flags = CF_SMALL | CF_GREY;
}

static int m_action(ui_win *w, short id, short how)
{
    (void)how;
    if (id >= MC_TAB && id < MC_TAB + 5) {
        ui_rebuild(w);
        return 0;
    }
    switch (id) {
    case MC_BACKUP:  backup_window(); break;
    case MC_RESTORE: restore_flow(); break;
    case MC_VERIFY:  do_tool(T_VERIFY); break;
    case MC_UPDATE:  do_tool(T_UPDATE); break;
    case MC_REBUILD: do_tool(T_REBUILD); break;
    case MC_SETS:    sets_window(0, NULL, 0); break;
    case MC_VOLUMES: volumes_window(0); break;
    case MC_LOG:     log_open(); break;
    case MC_LOOK:
        ui_look = (short)cfg.look;
        cfg_save();
        ui_rebuild(w);
        ui_redraw_all();
        break;
    case UI_CLOSE:
        ui_quit = 1;
        break;
    }
    return 0;
}

static int app_key(short ks, short kr)
{
    if ((ks & 4) && ((kr & 0xff) == 17 || ((kr >> 8) & 0xff) == 0x10)) {   /* Control-Q */
        ui_quit = 1;
        return 1;
    }
    return 0;
}

/* ======================================================================
 * Test scripts (test builds only): T20TEST.TXT next to the program, one
 * command a line: wait TENTHS, mark NAME (writes T20MARK.TXT and waits
 * until it's gone), press TAG, focus TAG, type TEXT, select TAG ROW, check
 * TAG ROW (ROW -1: the last), twist TAG ROW, sort TAG COL, set TAG TEXT,
 * value TAG N, answer N (the next alert), close, look gomint|atari, quit.
 * ====================================================================== */
#ifdef T20_TEST
static char *script[200];
static short nscript, sstep;
static clock_t s_until;
static char mark_file[PATHLEN + 16];
static int s_busy;

static void script_load(void)
{
    char p[PATHLEN + 16], ln[200];
    FILE *f;
    snprintf(p, sizeof p, "%sT20TEST.TXT", cfg_dir);
    snprintf(mark_file, sizeof mark_file, "%sT20MARK.TXT", cfg_dir);
    if ((f = fopen(p, "r")) == NULL) return;
    while (nscript < 200 && fgets(ln, sizeof ln, f)) {
        char *t = trim(ln);
        if (!*t || *t == '#') continue;
        script[nscript] = malloc(strlen(t) + 1);
        if (script[nscript]) strcpy(script[nscript++], t);
    }
    fclose(f);
}

static void script_step(void)
{
    char cmd[200], *arg;
    ui_win *w;
    ui_ctl *c;
    FILE *f;

    if (s_busy || sstep >= nscript || (long)clock() < (long)s_until) return;
    if ((f = fopen(mark_file, "r")) != NULL) { fclose(f); return; }
    s_busy = 1;
    copy(cmd, script[sstep++], sizeof cmd);
    arg = strchr(cmd, ' ');
    if (arg) *arg++ = 0; else arg = cmd + strlen(cmd);
    w = ui_input_win(NULL);
    if (!strcmp(cmd, "wait")) {
        s_until = clock() + atol(arg) * CLOCKS_PER_SEC / 10;
    } else if (!strcmp(cmd, "mark")) {
        if ((f = fopen(mark_file, "w")) != NULL) { fputs(arg, f); fclose(f); }
    } else if (!strcmp(cmd, "press") && w && (c = ui_find_tag(w, arg)) != NULL) {
        s_busy = 0;                     /* a press may open a window: go on in there */
        ui_press(w, c);
        return;
    } else if (!strcmp(cmd, "focus") && w && (c = ui_find_tag(w, arg)) != NULL) {
        w->focus = (short)(c - w->c);
        c->cur = (short)strlen(c->buf);
        ui_redraw(w, NULL);
    } else if (!strcmp(cmd, "close") && w && w->action) {
        s_busy = 0;
        w->action(w, UI_CLOSE, 0);
        return;
    } else if ((!strcmp(cmd, "twist") || !strcmp(cmd, "sort")) && w) {
        char *n = strchr(arg, ' ');
        if (n) {
            *n++ = 0;
            if ((c = ui_find_tag(w, arg)) != NULL && c->list) {
                short row = (short)atoi(n);
                if (row < 0) row += c->list->n;
                s_busy = 0;
                ui_list_hit(w, c, row, cmd[0] == 't' ? LA_TWIST : LA_SORT);
                return;
            }
        }
    } else if ((!strcmp(cmd, "set") || !strcmp(cmd, "value")) && w) {
        char *v = strchr(arg, ' ');
        if (v) *v++ = 0; else v = arg + strlen(arg);
        if ((c = ui_find_tag(w, arg)) != NULL) {
            if (cmd[0] == 's' && c->buf) {
                copy(c->buf, v, (size_t)c->len);
                c->cur = (short)strlen(c->buf);
                ui_redraw(w, NULL);
            } else if (cmd[0] == 'v' && c->val) {
                *c->val = atoi(v);
                s_busy = 0;
                ui_redraw(w, NULL);
                if (w->action) w->action(w, c->id, 0);
                return;
            }
        }
    } else if (!strcmp(cmd, "type") && w) {
        ui_type(w, arg);
    } else if ((!strcmp(cmd, "select") || !strcmp(cmd, "check")) && w) {
        char *n = strchr(arg, ' ');
        if (n) {
            *n++ = 0;
            if ((c = ui_find_tag(w, arg)) != NULL && c->list) {
                short row = (short)atoi(n);
                if (row < 0) row += c->list->n;          /* -1: the last row */
                s_busy = 0;
                ui_list_pick(w, c, row, cmd[0] == 'c');
                return;
            }
        }
    } else if (!strcmp(cmd, "answer")) {
        test_answer = (short)atoi(arg);
    } else if (!strcmp(cmd, "look")) {
        cfg.look = !strcmp(arg, "atari") ? LOOK_ATARI : LOOK_GOMINT;
        ui_look = (short)cfg.look;
        ui_rebuild(&mw);
        ui_redraw_all();
    } else if (!strcmp(cmd, "quit")) {
        ui_quit = 1;
    } else {
        app_log("test: can't do \"%s %s\"", cmd, arg);
    }
    s_busy = 0;
}
#endif

/* ======================================================================
 * Main
 * ====================================================================== */
int main(void)
{
    char d[PATHLEN];

    if (!ui_init()) return 1;
    /* the program's folder: from its command line, or the current folder */
    {
        char cmd[PATHLEN], tail[130], *p;
        cmd[0] = 0;
        if (shel_read(cmd, tail) && (p = strrchr(cmd, '\\')) != NULL && strchr(cmd, ':')) {
            p[1] = 0;
            copy(cfg_dir, cmd, sizeof cfg_dir);
        } else {
            d[0] = 0;
            Dgetpath(d, 0);
            snprintf(cfg_dir, sizeof cfg_dir, "%c:%s\\", 'A' + Dgetdrv(), d);
        }
    }
    snprintf(cfg_file, sizeof cfg_file, "%sTWENTY20.CNF", cfg_dir);
    snprintf(log_file, sizeof log_file, "%sTWENTY20.LOG", cfg_dir);
    cfg_load();
    log_trim();
    ui_look = (short)cfg.look;
    ui_fonts(cfg_dir, cfg.font, cfg.font_small);
    t20_set_log(engine_log, NULL);
    ui_key_hook = app_key;
#ifdef T20_TEST
    script_load();
    ui_idle_hook = script_step;
#endif

    memset(&mw, 0, sizeof mw);
    mw.h = -1;
    lw.h = -1;
    copy(mw.title, " " T20_NAME " ", sizeof mw.title);
    mw.ww = 560;
    mw.wh = 12 + hchar + 6 + 6 + 14 + 4 * (2 * hchar + 20) + ui_line_h(1) + 16;
    mw.build = m_build;
    mw.action = m_action;
    if (!ui_open(&mw)) { ui_exit(); return 1; }

    while (!ui_quit) ui_event(100, NULL);

    if (lw.h >= 0) ui_close(&lw);
    ui_close(&mw);
    cfg_save();
    ui_exit();
    return 0;
}

/*
 * Twenty20 user interface: windows made of controls, in two looks.
 *
 *   GoMiNT: Platinum bevels, the .FNT fonts and #3366CC selection, drawn
 *           with the VDI (the drawing code comes from GoMiNT).
 *   Atari:  buttons and tabs are AES objects (objc_draw), text is in the
 *           system font, so it looks like the AES in use (XaAES, MagiC...).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <gem.h>
#include <mint/osbind.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ui.h"

short vh, ap_id, scr_w, scr_h, wchar, hchar, planes;
short ui_look = LOOK_GOMINT;
int ui_quit;
void (*ui_idle_hook)(void);
int (*ui_key_hook)(short kstate, short key);

static short wbox, hbox;
static short native_bg = C_LWHITE;
static short sys_h_normal = 13;          /* vst_height of the system font */

#define MAXWIN 8
static ui_win *wins[MAXWIN];

#define UI_NONE (-32768)
#define SBW 14                           /* scroll bar */
#define CB 11                            /* check box, radio button */
#define TREE_IN 12                       /* a tree's indent per level */

/* ======================================================================
 * Drawing primitives (from GoMiNT)
 * ====================================================================== */
short pen(short c)
{
    if (planes >= 8) {
        /* pens 8-15 are dark in the NVDI palette; use the cube instead */
        if (c == C_BLUE)  return NVDI_RGB(1, 2, 4);   /* #3366CC selection */
        if (c == C_LBLUE) return NVDI_RGB(4, 4, 5);
        return c;
    }
    if (planes >= 4) return c;
    return c == C_BLACK || c == C_LBLACK || c == C_BLUE ? C_BLACK : C_WHITE;
}

void ui_fill(short x, short y, short w, short h, short c)
{
    short p[4];
    if (w <= 0 || h <= 0) return;
    vsf_interior(vh, FIS_SOLID);
    vsf_color(vh, pen(c));
    p[0] = x; p[1] = y; p[2] = x + w - 1; p[3] = y + h - 1;
    v_bar(vh, p);
}

static void line(short x1, short y1, short x2, short y2, short c)
{
    short p[4];
    vsl_color(vh, pen(c));
    p[0] = x1; p[1] = y1; p[2] = x2; p[3] = y2;
    v_pline(vh, 2, p);
}

static void frame(short x, short y, short w, short h, short c)
{
    short p[10];
    vsl_color(vh, pen(c));
    p[0] = x; p[1] = y; p[2] = x + w - 1; p[3] = y;
    p[4] = x + w - 1; p[5] = y + h - 1; p[6] = x; p[7] = y + h - 1;
    p[8] = x; p[9] = y;
    v_pline(vh, 5, p);
}

/* raised or sunken 3D edge (Platinum style) */
static void bevel(const GRECT *r, int sunken)
{
    short x1 = r->g_x, y1 = r->g_y;
    short x2 = r->g_x + r->g_w - 1, y2 = r->g_y + r->g_h - 1;

    if (planes < 4) { frame(r->g_x, r->g_y, r->g_w, r->g_h, C_BLACK); return; }
    if (sunken) {
        line(x1, y1, x2, y1, C_LBLACK);  line(x1, y1, x1, y2, C_LBLACK);
        line(x1, y2, x2, y2, C_WHITE);   line(x2, y1, x2, y2, C_WHITE);
    } else {
        frame(x1, y1, r->g_w, r->g_h, C_BLACK);
        line(x1 + 1, y1 + 1, x2 - 1, y1 + 1, C_WHITE);
        line(x1 + 1, y1 + 1, x1 + 1, y2 - 1, C_WHITE);
        line(x1 + 1, y2 - 1, x2 - 1, y2 - 1, C_LBLACK);
        line(x2 - 1, y1 + 1, x2 - 1, y2 - 1, C_LBLACK);
    }
}

static void tri(short x, short y, int down, short c)   /* 7 wide arrow */
{
    short p[6];
    vsf_interior(vh, FIS_SOLID);
    vsf_color(vh, pen(c));
    if (down) { p[0] = x - 3; p[1] = y - 2; p[2] = x + 3; p[3] = y - 2; p[4] = x; p[5] = y + 1; }
    else      { p[0] = x - 3; p[1] = y + 1; p[2] = x + 3; p[3] = y + 1; p[4] = x; p[5] = y - 2; }
    v_fillarea(vh, 3, p);
}

/* a tree's triangle, 9 pixels: pointing right (closed) or down (open) */
static void twisty(short x, short y, int open, short c)
{
    short p[8];
    vsf_interior(vh, FIS_SOLID);
    vsf_color(vh, pen(c));
    vsf_perimeter(vh, 1);
    if (open) { p[0] = x - 4; p[1] = y - 2; p[2] = x + 4; p[3] = y - 2; p[4] = x; p[5] = y + 2; }
    else      { p[0] = x - 2; p[1] = y - 4; p[2] = x - 2; p[3] = y + 4; p[4] = x + 2; p[5] = y; }
    p[6] = p[0]; p[7] = p[1];
    v_fillarea(vh, 3, p);
    vsl_color(vh, pen(c));
    v_pline(vh, 4, p);
}

/* the clip rectangle, kept here too: blits and objc_draw ignore the VDI's */
static short clip_on, clip_xy[4];
static void set_clip(short on, short *xy)
{
    vs_clip(vh, on, xy);
    clip_on = on;
    if (on) memcpy(clip_xy, xy, sizeof clip_xy);
}

/* one AES object, drawn through the clip rectangle */
static void obj_draw(short type, short flags, short state, long spec, const GRECT *r)
{
    OBJECT o;
    short cx = 0, cy = 0, cw = scr_w, ch = scr_h;
    memset(&o, 0, sizeof o);
    o.ob_next = o.ob_head = o.ob_tail = -1;
    o.ob_type = type;
    o.ob_flags = flags | OF_LASTOB;
    o.ob_state = state;
    o.ob_spec.index = spec;
    o.ob_x = r->g_x; o.ob_y = r->g_y; o.ob_width = r->g_w; o.ob_height = r->g_h;
    if (clip_on) {
        cx = clip_xy[0]; cy = clip_xy[1];
        cw = clip_xy[2] - cx + 1; ch = clip_xy[3] - cy + 1;
    }
    objc_draw(&o, 0, 0, cx, cy, cw, ch);
}

/* ======================================================================
 * Text: GEM bitmap fonts (.FNT) read from disk, as in GoMiNT, or the
 * system font. y is always the top of a text line (ui_line_h high).
 * ====================================================================== */
typedef struct {
    short first, last, h, fw;
    short cap, base;
    unsigned short *offs;
    unsigned char  *data;
    MFDB fm;
} GFONT;

static GFONT font_normal, font_small;

static unsigned short rd16(const unsigned char *p, int le)
{
    return le ? (unsigned short)(p[0] | p[1] << 8) : (unsigned short)(p[0] << 8 | p[1]);
}

static unsigned long rd32(const unsigned char *p, int le)
{
    return le ? ((unsigned long)rd16(p + 2, 1) << 16) | rd16(p, 1)
              : ((unsigned long)rd16(p, 0) << 16) | rd16(p + 2, 0);
}

static int glyph_of(const GFONT *f, unsigned char ch)
{
    if (ch < f->first || ch > f->last) ch = '?';
    if (ch < f->first || ch > f->last) ch = (unsigned char)f->first;
    return ch - f->first;
}

/* load a GEM font file; both Motorola and Intel (PC) byte order */
static int font_load(GFONT *f, const char *path)
{
    unsigned char *buf;
    long fd, len, off, dat;
    short first, last, fw, fh, i, n;
    int le;

    if ((fd = Fopen(path, 0)) < 0) return 0;
    len = Fseek(0, (short)fd, 2); Fseek(0, (short)fd, 0);
    if (len < 88 || len > 65536L || !(buf = malloc(len))) { Fclose((short)fd); return 0; }
    if (Fread((short)fd, len, buf) != len) { Fclose((short)fd); free(buf); return 0; }
    Fclose((short)fd);

    for (le = 0; le < 2; le++) {
        first = (short)rd16(buf + 36, le); last = (short)rd16(buf + 38, le);
        fw = (short)rd16(buf + 80, le);    fh = (short)rd16(buf + 82, le);
        off = (long)rd32(buf + 72, le);    dat = (long)rd32(buf + 76, le);
        if (first >= 0 && first <= last && last <= 255 && fw > 0 && fh > 0 && fh < 64
            && off + 2L * (last - first + 2) <= len && dat + (long)fw * fh <= len)
            break;
    }
    if (le == 2) { free(buf); return 0; }

    n = last - first + 2;
    f->offs = malloc(2L * n);
    if (!f->offs) { free(buf); return 0; }
    for (i = 0; i < n; i++) f->offs[i] = rd16(buf + off + 2 * i, le);
    f->first = first; f->last = last; f->h = fh;
    {   /* the strip, rows padded to whole words, for blits */
        short fw2 = (fw + 1) & ~1, r;
        unsigned char *d = malloc((long)fw2 * fh);
        if (!d) { free(buf); free(f->offs); f->offs = NULL; return 0; }
        for (r = 0; r < fh; r++) {
            memcpy(d + (long)r * fw2, buf + dat + (long)r * fw, fw);
            if (fw2 > fw) d[(long)r * fw2 + fw] = 0;
        }
        f->data = d;
        f->fw = fw2;
        memset(&f->fm, 0, sizeof f->fm);
        f->fm.fd_addr = d;
        f->fm.fd_w = fw2 * 8;
        f->fm.fd_h = fh;
        f->fm.fd_wdwidth = fw2 / 2;
        f->fm.fd_nplanes = 1;
    }
    free(buf);
    {   /* the capital H: its first and last inked rows */
        int g = glyph_of(f, 'H');
        short x0 = f->offs[g], w = f->offs[g + 1] - x0, r, b;
        f->cap = -1; f->base = f->h - 1;
        for (r = 0; r < f->h; r++)
            for (b = 0; b < w; b++)
                if (f->data[(long)r * f->fw + ((x0 + b) >> 3)] & (0x80 >> ((x0 + b) & 7))) {
                    if (f->cap < 0) f->cap = r;
                    f->base = r;
                    break;
                }
        if (f->cap < 0) f->cap = 0;
    }
    return 1;
}

/* a font: a full path, or a name next to the settings, or in C:\GEMSYS */
static void font_find(GFONT *f, const char *dir, const char *name)
{
    char p[300];
    if (!name || !*name) return;
    if (strchr(name, ':') || strchr(name, '\\') || strchr(name, '/')) {
        font_load(f, name);
        return;
    }
    snprintf(p, sizeof p, "%s%s", dir, name);
    if (font_load(f, p)) return;
    snprintf(p, sizeof p, "c:\\gemsys\\%s", name);
    font_load(f, p);
}

void ui_fonts(const char *dir, const char *normal, const char *small)
{
    font_find(&font_normal, dir, normal);
    font_find(&font_small, dir, small);
}

static GFONT *fnt(int small)
{
    GFONT *f = small ? &font_small : &font_normal;
    return ui_look == LOOK_GOMINT && f->data ? f : NULL;
}

short ui_line_h(int small)
{
    GFONT *f = fnt(small);
    if (!small) return hchar;
    return f ? f->h + 1 : 9;
}

static short text_w_n(const char *s, short n, int small)
{
    GFONT *f = fnt(small);
    short w = 0, i;
    if (!f) {
        size_t l = strlen(s);
        return (short)(l < (size_t)n ? l : (size_t)n) * 8;
    }
    for (i = 0; i < n && s[i]; i++) {
        int g = glyph_of(f, (unsigned char)s[i]);
        w += f->offs[g + 1] - f->offs[g];
    }
    return w;
}

short ui_text_w(const char *s, int small) { return text_w_n(s, (short)strlen(s), small); }

static void text_n(short x, short y, const char *s, short n, short c, int small)
{
    GFONT *f = fnt(small);
    short p = pen(c);

    if (!f) {
        char t[160];
        short d;
        if (n > 159) n = 159;
        strncpy(t, s, n);
        t[n] = 0;
        vst_color(vh, p);
        if (small) vst_height(vh, 6, &d, &d, &d, &d);
        v_gtext(vh, x, y + (small ? 0 : (hchar - 16) / 2), t);
        if (small) vst_height(vh, sys_h_normal, &d, &d, &d, &d);
        return;
    }
    {
        short i, w, x0, cx0, cy0, cx1, cy1, cols[2], pxy[8];
        short lh = ui_line_h(small), cap = f->base - f->cap + 1;
        MFDB scr;
        y = y + (lh - cap) / 2 - f->cap;
        memset(&scr, 0, sizeof scr);
        cols[0] = p; cols[1] = 0;
        if (clip_on) { cx0 = clip_xy[0]; cy0 = clip_xy[1]; cx1 = clip_xy[2]; cy1 = clip_xy[3]; }
        else { cx0 = 0; cy0 = 0; cx1 = scr_w - 1; cy1 = scr_h - 1; }
        for (i = 0; i < n && s[i]; i++) {
            int g = glyph_of(f, (unsigned char)s[i]);
            short sx, sy = 0, dx = x, dy = y, ww, hh = f->h;
            x0 = f->offs[g]; w = f->offs[g + 1] - x0;
            sx = x0; ww = w;
            if (dx < cx0) { sx += cx0 - dx; ww -= cx0 - dx; dx = cx0; }
            if (dy < cy0) { sy += cy0 - dy; hh -= cy0 - dy; dy = cy0; }
            if (dx + ww - 1 > cx1) ww = cx1 - dx + 1;
            if (dy + hh - 1 > cy1) hh = cy1 - dy + 1;
            if (ww > 0 && hh > 0) {
                pxy[0] = sx; pxy[1] = sy; pxy[2] = sx + ww - 1; pxy[3] = sy + hh - 1;
                pxy[4] = dx; pxy[5] = dy; pxy[6] = dx + ww - 1; pxy[7] = dy + hh - 1;
                vrt_cpyfm(vh, MD_TRANS, pxy, &f->fm, &scr, cols);
            }
            x += w;
        }
    }
}

void ui_text(short x, short y, const char *s, short c, int small)
{
    text_n(x, y, s, (short)strlen(s), c, small);
}

/* text cut to maxw pixels, ending in "..." when cut */
void ui_text_fit(short x, short y, const char *s, short maxw, short c, int small)
{
    short n = (short)strlen(s), dots = ui_text_w("...", small);
    if (maxw <= 0) return;
    if (ui_text_w(s, small) <= maxw) { text_n(x, y, s, n, c, small); return; }
    while (n > 0 && text_w_n(s, n, small) + dots > maxw) n--;
    text_n(x, y, s, n, c, small);
    text_n(x + text_w_n(s, n, small), y, "...", 3, c, small);
}

/* a paragraph wrapped to w, at most maxl lines */
static void wrap(short x, short y, short w, const char *t, short maxl, short c, int small)
{
    char ln[200];
    short n = 0, lh = ui_line_h(small) + (small ? 1 : 0);
    while (*t && n < maxl) {
        short k = 0, brk = -1;
        while (t[k] && t[k] != '\n' && k < (short)sizeof ln - 1) {
            ln[k] = t[k];
            ln[k + 1] = 0;
            if (ui_text_w(ln, small) > w) break;
            if (t[k] == ' ') brk = k;
            k++;
        }
        if (t[k] && t[k] != '\n' && brk > 0) k = brk;
        ln[k] = 0;
        if (n == maxl - 1 && t[k] && t[k] != '\n') ui_text_fit(x, y + n * lh, t, w, c, small);
        else ui_text(x, y + n * lh, ln, c, small);
        t += k;
        if (*t == '\n') t++;
        while (*t == ' ') t++;
        n++;
    }
}

short ui_bg(void) { return ui_look == LOOK_GOMINT ? C_LWHITE : native_bg; }
short ui_button_h(void) { return hchar + 7; }
short ui_list_row_h(void) { return hchar + 2; }

/* ======================================================================
 * Setting up
 * ====================================================================== */
int ui_init(void)
{
    short in[11], out[57], i, d, attr[10];

    ap_id = appl_init();
    if (ap_id < 0) return 0;
    vh = graf_handle(&wchar, &hchar, &wbox, &hbox);
    for (i = 0; i < 10; i++) in[i] = 1;
    in[10] = 2;
    v_opnvwk(in, &vh, out);
    if (!vh) { appl_exit(); return 0; }
    scr_w = out[0] + 1;
    scr_h = out[1] + 1;
    vq_extnd(vh, 1, out);
    planes = out[4];
    vqt_attributes(vh, attr);
    sys_h_normal = attr[7] > 0 ? attr[7] : 13;
    vst_alignment(vh, 0, 5, &d, &d);
    vswr_mode(vh, MD_TRANS);
    vsf_perimeter(vh, 0);
    if (appl_getinfo(13, &i, &d, &d, &d) && objc_sysvar(0, BACKGRCOL, 0, 0, &i, &d) > 0)
        native_bg = i;
    graf_mouse(ARROW, NULL);
    return 1;
}

void ui_exit(void)
{
    v_clsvwk(vh);
    appl_exit();
}

/* ======================================================================
 * Controls
 * ====================================================================== */
void ui_clear(ui_win *w)
{
    w->n = 0;
    w->focus = -1;
}

ui_ctl *ui_add(ui_win *w, short type, short id, short x, short y, short wd, short ht,
               const char *label)
{
    ui_ctl *c;
    if (w->n >= UI_MAXCTL) return &w->c[UI_MAXCTL - 1];   /* never: sized by hand */
    c = &w->c[w->n++];
    memset(c, 0, sizeof *c);
    c->type = type;
    c->id = id;
    c->r.g_x = x; c->r.g_y = y; c->r.g_w = wd; c->r.g_h = ht;
    c->label = label;
    if (type == CT_FIELD && w->focus < 0) w->focus = (short)(w->n - 1);
    return c;
}

ui_ctl *ui_find(ui_win *w, short id)
{
    short i;
    for (i = 0; i < w->n; i++) if (w->c[i].id == id) return &w->c[i];
    return NULL;
}

ui_ctl *ui_find_tag(ui_win *w, const char *tag)
{
    short i;
    for (i = 0; i < w->n; i++)
        if (w->c[i].tag && !strcmp(w->c[i].tag, tag)) return &w->c[i];
    return NULL;
}

static GRECT absr(const ui_win *w, const ui_ctl *c)
{
    GRECT r = c->r;
    r.g_x += w->work.g_x;
    r.g_y += w->work.g_y;
    return r;
}

static int inr(short x, short y, const GRECT *r)
{
    return x >= r->g_x && y >= r->g_y && x < r->g_x + r->g_w && y < r->g_y + r->g_h;
}

static GRECT inset(GRECT r, short d)
{
    r.g_x += d; r.g_y += d; r.g_w -= 2 * d; r.g_h -= 2 * d;
    return r;
}

static const ui_ctl *pressed;            /* a button held down */

/* ---- each kind of control -------------------------------------------------- */
static void draw_button(const ui_ctl *c, GRECT r)
{
    int dis = c->flags & CF_DISABLED, down = c == pressed;
    short tw, col;

    if (ui_look == LOOK_ATARI) {
        GRECT b = inset(r, 3);
        ui_fill(r.g_x, r.g_y, r.g_w, r.g_h, ui_bg());
        obj_draw(G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT |
                 (c->flags & CF_DEFAULT ? OF_DEFAULT : 0),
                 (down ? OS_SELECTED : 0) | (dis ? OS_DISABLED : 0),
                 (long)c->label, &b);
        return;
    }
    col = dis ? C_LBLACK : down ? C_WHITE : C_BLACK;
    if (c->flags & CF_DEFAULT) {
        frame(r.g_x, r.g_y, r.g_w, r.g_h, C_BLACK);
        r = inset(r, 1);
    }
    ui_fill(r.g_x + 1, r.g_y + 1, r.g_w - 2, r.g_h - 2, down ? C_LBLACK : C_LWHITE);
    bevel(&r, down);
    tw = ui_text_w(c->label, 0);
    ui_text(r.g_x + (r.g_w - tw) / 2, r.g_y + (r.g_h - hchar) / 2, c->label, col, 0);
}

static void draw_tab(const ui_ctl *c, GRECT r)
{
    int on = c->val && *c->val == c->ival;
    short tw;

    if (ui_look == LOOK_ATARI) {
        GRECT b = inset(r, 3);
        ui_fill(r.g_x, r.g_y, r.g_w, r.g_h, ui_bg());
        obj_draw(G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_FL3DACT,
                 on ? OS_SELECTED : 0, (long)c->label, &b);
        return;
    }
    ui_fill(r.g_x + 1, r.g_y + 1, r.g_w - 2, r.g_h - 2, on ? C_BLUE : C_LWHITE);
    bevel(&r, on);
    tw = ui_text_w(c->label, 0);
    ui_text(r.g_x + (r.g_w - tw) / 2, r.g_y + (r.g_h - hchar) / 2, c->label,
            on ? C_WHITE : C_BLACK, 0);
}

static void draw_box(short x, short y, int on)
{
    ui_fill(x, y, CB, CB, C_WHITE);
    frame(x, y, CB, CB, C_BLACK);
    if (!on) return;
    if (on == 2) {                            /* some of what's inside */
        ui_fill(x + 3, y + CB / 2 - 1, CB - 6, 2, C_BLACK);
        return;
    }
    if (ui_look == LOOK_ATARI) {             /* a cross, as Atari programs do */
        line(x + 2, y + 2, x + CB - 3, y + CB - 3, C_BLACK);
        line(x + 2, y + CB - 3, x + CB - 3, y + 2, C_BLACK);
        line(x + 3, y + 2, x + CB - 3, y + CB - 4, C_BLACK);
        line(x + 2, y + CB - 4, x + CB - 4, y + 2, C_BLACK);
    } else {                                  /* a check mark */
        line(x + 2, y + 5, x + 4, y + 7, C_BLACK); line(x + 2, y + 6, x + 4, y + 8, C_BLACK);
        line(x + 4, y + 7, x + 8, y + 3, C_BLACK); line(x + 4, y + 8, x + 8, y + 4, C_BLACK);
    }
}

static void draw_check(const ui_ctl *c, GRECT r)
{
    short y = r.g_y + (r.g_h - CB) / 2;
    draw_box(r.g_x, y, c->val && *c->val);
    ui_text(r.g_x + CB + 6, r.g_y + (r.g_h - hchar) / 2, c->label,
            c->flags & CF_DISABLED ? C_LBLACK : C_BLACK, 0);
}

static void draw_bits(const char *const *rows, short n, short x, short y)
{
    short i, j;
    for (i = 0; i < n; i++)
        for (j = 0; rows[i][j]; ) {
            char ch = rows[i][j];
            short k = j;
            while (rows[i][k] == ch) k++;
            if (ch == '#') ui_fill(x + j, y + i, k - j, 1, C_BLACK);
            else if (ch == 'w') ui_fill(x + j, y + i, k - j, 1, C_WHITE);
            j = k;
        }
}

static void draw_radio(const ui_ctl *c, GRECT r)
{
    static const char *const ring[CB] = {
        "...#####...", ".##wwwww##.", ".#wwwwwww#.", "#wwwwwwwww#", "#wwwwwwwww#",
        "#wwwwwwwww#", "#wwwwwwwww#", "#wwwwwwwww#", ".#wwwwwww#.", ".##wwwww##.",
        "...#####..."
    };
    static const char *const dot[5] = { ".###.", "#####", "#####", "#####", ".###." };
    short y = r.g_y + (r.g_h - CB) / 2;
    draw_bits(ring, CB, r.g_x, y);
    if (c->val && *c->val == c->ival) draw_bits(dot, 5, r.g_x + 3, y + 3);
    ui_text(r.g_x + CB + 6, r.g_y + (r.g_h - hchar) / 2, c->label,
            c->flags & CF_DISABLED ? C_LBLACK : C_BLACK, 0);
}

static void draw_field(const ui_win *w, const ui_ctl *c, GRECT r)
{
    short start = 0, avail = r.g_w - 8, ty = r.g_y + (r.g_h - hchar) / 2;
    int focus = w->focus >= 0 && &w->c[w->focus] == c;
    char stars[256];
    const char *buf = c->buf;
    if (c->flags & CF_SECRET) {             /* a password */
        size_t k = strlen(c->buf);
        if (k > sizeof stars - 1) k = sizeof stars - 1;
        memset(stars, '*', k);
        stars[k] = 0;
        buf = stars;
    }

    ui_fill(r.g_x, r.g_y, r.g_w, r.g_h, C_WHITE);
    if (ui_look == LOOK_ATARI) {
        frame(r.g_x, r.g_y, r.g_w, r.g_h, C_BLACK);
    } else {
        bevel(&r, 1);
        frame(r.g_x + 1, r.g_y + 1, r.g_w - 2, r.g_h - 2, C_BLACK);
    }
    while (start < c->cur && text_w_n(buf + start, c->cur - start, 0) > avail - 2) start++;
    {   /* what fits from start */
        short n = (short)strlen(buf + start);
        while (n > 0 && text_w_n(buf + start, n, 0) > avail) n--;
        text_n(r.g_x + 4, ty, buf + start, n, C_BLACK, 0);
    }
    if (focus) {
        short cx = r.g_x + 4 + text_w_n(buf + start, c->cur - start, 0);
        line(cx, r.g_y + 3, cx, r.g_y + r.g_h - 4, C_BLACK);
    }
}

static void draw_popup(const ui_ctl *c, GRECT r)
{
    const char *t = c->val && *c->val >= 0 && *c->val < c->nitems ? c->items[*c->val] : "";
    short col = c->flags & CF_DISABLED ? C_LBLACK : C_BLACK;
    ui_fill(r.g_x, r.g_y, r.g_w - 1, r.g_h - 1, C_WHITE);
    frame(r.g_x, r.g_y, r.g_w - 1, r.g_h - 1, C_BLACK);
    line(r.g_x + 2, r.g_y + r.g_h - 1, r.g_x + r.g_w - 1, r.g_y + r.g_h - 1, C_BLACK);
    line(r.g_x + r.g_w - 1, r.g_y + 2, r.g_x + r.g_w - 1, r.g_y + r.g_h - 1, C_BLACK);
    ui_text_fit(r.g_x + 6, r.g_y + (r.g_h - 1 - hchar) / 2, t, r.g_w - 24, col, 0);
    tri(r.g_x + r.g_w - 11, r.g_y + r.g_h / 2, 1, col);
}

static void draw_progress(const ui_ctl *c, GRECT r)
{
    long v = c->val ? *c->val : 0;
    GRECT in = inset(r, 1);
    if (v < 0) v = 0;
    if (v > 1000) v = 1000;
    if (ui_look == LOOK_ATARI) frame(r.g_x, r.g_y, r.g_w, r.g_h, C_BLACK);
    else bevel(&r, 1);
    ui_fill(in.g_x, in.g_y, in.g_w, in.g_h, C_WHITE);
    ui_fill(in.g_x, in.g_y, (short)(in.g_w * v / 1000), in.g_h,
            ui_look == LOOK_ATARI ? C_BLACK : C_BLUE);
}

static void draw_frame(const ui_ctl *c, GRECT r)
{
    short lh = ui_line_h(0), y = r.g_y + lh / 2;
    if (ui_look == LOOK_ATARI) {
        frame(r.g_x, y, r.g_w, r.g_h - (y - r.g_y), C_BLACK);
    } else {
        frame(r.g_x, y, r.g_w - 1, r.g_h - (y - r.g_y) - 1, C_LBLACK);
        frame(r.g_x + 1, y + 1, r.g_w - 1, r.g_h - (y - r.g_y) - 1, C_WHITE);
    }
    if (c->label && *c->label) {
        short tw = ui_text_w(c->label, 0);
        ui_fill(r.g_x + 6, r.g_y, tw + 6, lh, ui_bg());
        ui_text(r.g_x + 9, r.g_y, c->label, C_BLACK, 0);
    }
}

/* ---- lists ------------------------------------------------------------------ */
typedef struct {
    GRECT box;               /* the whole list */
    GRECT rows;              /* where rows go (without header and scroll bar) */
    GRECT sb;                /* scroll bar */
    short hdr, rh, vis;
} lgeom;

static void list_geom(const ui_win *w, const ui_ctl *c, lgeom *g)
{
    const ui_list *l = c->list;
    g->box = absr(w, c);
    g->hdr = l->head[0] ? ui_line_h(1) + 5 : 0;
    g->rh = ui_list_row_h();
    g->rows.g_x = g->box.g_x + 2;
    g->rows.g_y = g->box.g_y + 2 + g->hdr;
    g->rows.g_w = g->box.g_w - 4 - SBW;
    g->rows.g_h = g->box.g_h - 4 - g->hdr;
    g->vis = g->rows.g_h / g->rh;
    g->sb.g_x = g->rows.g_x + g->rows.g_w;
    g->sb.g_y = g->rows.g_y;
    g->sb.g_w = SBW;
    g->sb.g_h = g->rows.g_h;
}

static void draw_sb(const GRECT *s, short vis, short n, short top)
{
    short sx = s->g_x, sy = s->g_y, sh = s->g_h, cx = sx + SBW / 2;

    if (ui_look == LOOK_ATARI) {
        GRECT a;
        short t;
        vsf_interior(vh, FIS_PATTERN);
        vsf_style(vh, 1);
        vsf_color(vh, pen(C_BLACK));
        {
            short p[4];
            p[0] = sx; p[1] = sy; p[2] = sx + SBW - 1; p[3] = sy + sh - 1;
            ui_fill(sx, sy, SBW, sh, C_WHITE);
            vsf_interior(vh, FIS_PATTERN);
            vsf_style(vh, 1);
            vsf_color(vh, pen(C_BLACK));
            v_bar(vh, p);
        }
        frame(sx, sy, SBW, sh, C_BLACK);
        a.g_x = sx; a.g_y = sy; a.g_w = SBW; a.g_h = SBW;
        obj_draw(G_BOXCHAR, 0, 0, (0x01L << 24) | (0x01L << 16) | 0x11F0, &a);
        a.g_y = sy + sh - SBW;
        obj_draw(G_BOXCHAR, 0, 0, (0x02L << 24) | (0x01L << 16) | 0x11F0, &a);
        if (n > vis) {
            short track = sh - 2 * SBW, th = track * vis / n;
            if (th < 8) th = 8;
            t = sy + SBW + (track - th) * top / (n - vis);
            ui_fill(sx, t, SBW, th, C_WHITE);
            frame(sx, t, SBW, th, C_BLACK);
        }
        return;
    }
    ui_fill(sx, sy, SBW, sh, C_LWHITE);
    line(sx, sy, sx, sy + sh - 1, C_BLACK);
    tri(cx, sy + 7, 0, n > vis ? C_BLACK : C_LBLACK);
    tri(cx, sy + sh - 7, 1, n > vis ? C_BLACK : C_LBLACK);
    line(sx, sy + SBW, sx + SBW - 1, sy + SBW, C_BLACK);
    line(sx, sy + sh - SBW - 1, sx + SBW - 1, sy + sh - SBW - 1, C_BLACK);
    if (n > vis) {
        short track = sh - 2 * SBW - 2, th = track * vis / n;
        GRECT t;
        if (th < 8) th = 8;
        t.g_x = sx + 1; t.g_y = sy + SBW + 1 + (track - th) * top / (n - vis);
        t.g_w = SBW - 1; t.g_h = th;
        ui_fill(t.g_x, t.g_y, t.g_w, t.g_h, C_LWHITE);
        bevel(&t, 0);
    }
}

static void draw_list(ui_win *w, ui_ctl *c)
{
    ui_list *l = c->list;
    lgeom g;
    short i, col, x;
    char buf[200];

    list_geom(w, c, &g);
    l->vis = g.vis;
    if (l->top > l->n - g.vis) l->top = l->n - g.vis;
    if (l->top < 0) l->top = 0;
    ui_fill(g.box.g_x, g.box.g_y, g.box.g_w, g.box.g_h, C_WHITE);
    if (ui_look == LOOK_ATARI) {
        frame(g.box.g_x, g.box.g_y, g.box.g_w, g.box.g_h, C_BLACK);
    } else {
        bevel(&g.box, 1);
        frame(g.box.g_x + 1, g.box.g_y + 1, g.box.g_w - 2, g.box.g_h - 2, C_BLACK);
    }
    if (g.hdr) {                                  /* column titles */
        x = g.rows.g_x;
        for (col = 0; col < l->ncols; col++) {
            GRECT h;
            short cw = col == l->ncols - 1 ? g.rows.g_x + g.rows.g_w + SBW - x : l->colw[col];
            h.g_x = x; h.g_y = g.box.g_y + 2; h.g_w = cw; h.g_h = g.hdr;
            ui_fill(h.g_x, h.g_y, h.g_w, h.g_h, ui_look == LOOK_ATARI ? ui_bg() : C_LWHITE);
            if (ui_look == LOOK_ATARI) frame(h.g_x, h.g_y, h.g_w, h.g_h, C_BLACK);
            else bevel(&h, 0);
            ui_text_fit(h.g_x + 4, h.g_y + 2, l->head[col] ? l->head[col] : "",
                        cw - (l->sortable ? 18 : 8), C_BLACK, 1);
            if (l->sortable && col == l->sortcol)
                tri(h.g_x + cw - 8, h.g_y + h.g_h / 2, l->sortdown, C_BLACK);
            x += cw;
        }
    }
    for (i = 0; i < g.vis && l->top + i < l->n; i++) {
        short row = l->top + i, y = g.rows.g_y + i * g.rh, tc = C_BLACK;
        x = g.rows.g_x + 4;
        if (row == l->sel) {
            ui_fill(g.rows.g_x, y, g.rows.g_w, g.rh, C_BLUE);
            if (ui_look == LOOK_ATARI) ui_fill(g.rows.g_x, y, g.rows.g_w, g.rh, C_BLACK);
            tc = C_WHITE;
        }
        if (l->checks) {
            draw_box(x, y + (g.rh - CB) / 2, l->checks[row]);
            x += CB + 6;
        }
        for (col = 0; col < l->ncols; col++) {
            short cw = col == l->ncols - 1 ? g.rows.g_x + g.rows.g_w - x
                                           : l->colw[col] - (col == 0 && l->checks ? CB + 6 : 0);
            if (col == 0 && l->tree) {            /* indent, and the triangle */
                short open, d = l->tree(w, row, &open), in = d * TREE_IN;
                if (open >= 0) twisty(x + in + 4, y + g.rh / 2, open, tc);
                in += TREE_IN;
                x += in;
                cw -= in;
            }
            buf[0] = 0;
            l->cell(w, row, col, buf, sizeof buf);
            ui_text_fit(x, y + 1, buf, cw - 8, tc, 0);
            x += cw;
        }
    }
    draw_sb(&g.sb, g.vis, l->n, l->top);
}

static void draw_ctl(ui_win *w, ui_ctl *c)
{
    GRECT r = absr(w, c);
    switch (c->type) {
    case CT_LABEL: {
        short col = c->flags & (CF_DISABLED | CF_GREY) ? C_LBLACK : C_BLACK;
        int small = c->flags & CF_SMALL;
        short x = r.g_x, ty = r.g_y + (r.g_h - ui_line_h(small)) / 2;
        if (c->flags & CF_RIGHT) {
            short tw = ui_text_w(c->label, small);
            if (tw < r.g_w) x += r.g_w - tw;
        }
        ui_text_fit(x, ty, c->label, r.g_w, col, small);
        break;
    }
    case CT_TEXT:
        wrap(r.g_x, r.g_y, r.g_w, c->label, r.g_h / ui_line_h(c->flags & CF_SMALL),
             c->flags & CF_GREY ? C_LBLACK : C_BLACK, c->flags & CF_SMALL);
        break;
    case CT_BUTTON:   draw_button(c, r); break;
    case CT_TAB:      draw_tab(c, r); break;
    case CT_CHECK:    draw_check(c, r); break;
    case CT_RADIO:    draw_radio(c, r); break;
    case CT_FIELD:    draw_field(w, c, r); break;
    case CT_POPUP:    draw_popup(c, r); break;
    case CT_LIST:     draw_list(w, c); break;
    case CT_PROGRESS: draw_progress(c, r); break;
    case CT_FRAME:    draw_frame(c, r); break;
    case CT_LINE:
        if (ui_look == LOOK_ATARI) line(r.g_x, r.g_y, r.g_x + r.g_w - 1, r.g_y, C_BLACK);
        else {
            line(r.g_x, r.g_y, r.g_x + r.g_w - 1, r.g_y, C_LBLACK);
            line(r.g_x, r.g_y + 1, r.g_x + r.g_w - 1, r.g_y + 1, C_WHITE);
        }
        break;
    }
}

/* ======================================================================
 * Windows
 * ====================================================================== */
static ui_win *paint_win;

static void draw_all(void)
{
    ui_win *w = paint_win;
    short i;
    ui_fill(w->work.g_x, w->work.g_y, w->work.g_w, w->work.g_h, ui_bg());
    for (i = 0; i < w->n; i++)
        if (w->c[i].type == CT_FRAME) draw_ctl(w, &w->c[i]);   /* frames first */
    for (i = 0; i < w->n; i++)
        if (w->c[i].type != CT_FRAME) draw_ctl(w, &w->c[i]);
    if (w->extra) w->extra(w);
}

static int clip_rect(const GRECT *a, GRECT *b)
{
    short x1 = a->g_x > b->g_x ? a->g_x : b->g_x;
    short y1 = a->g_y > b->g_y ? a->g_y : b->g_y;
    short x2 = a->g_x + a->g_w < b->g_x + b->g_w ? a->g_x + a->g_w : b->g_x + b->g_w;
    short y2 = a->g_y + a->g_h < b->g_y + b->g_h ? a->g_y + a->g_h : b->g_y + b->g_h;
    b->g_x = x1; b->g_y = y1; b->g_w = x2 - x1; b->g_h = y2 - y1;
    return b->g_w > 0 && b->g_h > 0;
}

void ui_redraw(ui_win *w, const GRECT *area)
{
    GRECT r, scr, all;
    short clip[4];
    if (!w || w->h < 0) return;
    if (!area) { all = w->work; area = &all; }
    scr.g_x = scr.g_y = 0; scr.g_w = scr_w; scr.g_h = scr_h;
    paint_win = w;
    wind_update(BEG_UPDATE);
    graf_mouse(M_OFF, NULL);
    wind_get(w->h, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
    while (r.g_w > 0 && r.g_h > 0) {
        if (clip_rect(area, &r) && clip_rect(&scr, &r) && clip_rect(&w->work, &r)) {
            clip[0] = r.g_x; clip[1] = r.g_y;
            clip[2] = r.g_x + r.g_w - 1; clip[3] = r.g_y + r.g_h - 1;
            set_clip(1, clip);
            draw_all();
        }
        wind_get(w->h, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
    }
    set_clip(0, clip);
    graf_mouse(M_ON, NULL);
    wind_update(END_UPDATE);
}

static void redraw_c(ui_win *w, const ui_ctl *c)
{
    GRECT r = inset(absr(w, c), -4);
    ui_redraw(w, &r);
}

void ui_redraw_ctl(ui_win *w, short id)
{
    ui_ctl *c = ui_find(w, id);
    if (c) redraw_c(w, c);
}

static ui_win *by_handle(short h)
{
    short i;
    for (i = 0; i < MAXWIN; i++) if (wins[i] && wins[i]->h == h) return wins[i];
    return NULL;
}

int ui_open(ui_win *w)
{
    short kind = NAME | MOVER | CLOSER, x, y, ox, oy, ow, oh, i;

    for (i = 0; i < MAXWIN && wins[i]; i++) ;
    if (i == MAXWIN) return 0;
    x = (scr_w - w->ww) / 2;
    y = (scr_h - w->wh) / 2;
    wind_calc(WC_BORDER, kind, x, y, w->ww, w->wh, &ox, &oy, &ow, &oh);
    if (oy < hbox + 1) oy = hbox + 1;
    if (ox < 0) ox = 0;
    w->h = wind_create(kind, ox, oy, ow, oh);
    if (w->h < 0) {
        form_alert(1, "[3][There are no more windows|for Twenty20.][ OK ]");
        return 0;
    }
    wins[i] = w;
    wind_set_str(w->h, WF_NAME, w->title);
    wind_open(w->h, ox, oy, ow, oh);
    wind_get(w->h, WF_WORKXYWH, &w->work.g_x, &w->work.g_y, &w->work.g_w, &w->work.g_h);
    ui_clear(w);
    if (w->build) w->build(w);
    return 1;
}

void ui_close(ui_win *w)
{
    short i;
    if (w->h < 0) return;
    wind_close(w->h);
    wind_delete(w->h);
    for (i = 0; i < MAXWIN; i++) if (wins[i] == w) wins[i] = NULL;
    w->h = -1;
}

void ui_rebuild(ui_win *w)
{
    char fbuf[8];
    short old = w->focus;
    (void)fbuf;
    ui_clear(w);
    if (w->build) w->build(w);
    if (old >= 0 && old < w->n && w->c[old].type == CT_FIELD) w->focus = old;
    ui_redraw(w, NULL);
}

static void do_action(ui_win *w, short id, short how)
{
    if (w->action && w->action(w, id, how)) w->result = id;
}

static ui_win *modals[MAXWIN];
static short nmodal;

short ui_modal(ui_win *w)
{
    w->modal = 1;
    w->result = UI_NONE;
    if (!ui_open(w)) return UI_CLOSE;
    modals[nmodal++] = w;
    while (w->result == UI_NONE && !ui_quit) ui_event(100, w);
    nmodal--;
    ui_close(w);
    return w->result == UI_NONE ? UI_CLOSE : w->result;
}

/* ======================================================================
 * Input
 * ====================================================================== */
static int track_button(ui_win *w, ui_ctl *c)
{
    short mx, my, mb, ks, was = -1;
    int in = 1;
    GRECT a = absr(w, c);
    do {
        graf_mkstate(&mx, &my, &mb, &ks);
        in = inr(mx, my, &a);
        if (in != was) {
            pressed = in ? c : NULL;
            redraw_c(w, c);
            was = (short)in;
        }
        if (mb & 1) evnt_timer(15);
    } while (mb & 1);
    pressed = NULL;
    if (in) redraw_c(w, c);
    return in;
}

static void refresh_radios(ui_win *w, const int *val)
{
    short i;
    for (i = 0; i < w->n; i++)
        if ((w->c[i].type == CT_RADIO || w->c[i].type == CT_TAB) && w->c[i].val == val)
            redraw_c(w, &w->c[i]);
}

short ui_popup_menu(const char *const *items, short n, short cur, short x, short y)
{
    OBJECT *t;
    MENU m, out;
    char **s;
    short i, maxw = 0, r = -1;

    if (n <= 0) return -1;
    t = calloc((size_t)n + 1, sizeof *t);
    s = calloc((size_t)n, sizeof *s);
    if (!t || !s) { free(t); free(s); return -1; }
    for (i = 0; i < n; i++) {
        size_t l = strlen(items[i]);
        s[i] = malloc(l + 5);
        if (!s[i]) { n = i; break; }
        sprintf(s[i], "  %s  ", items[i]);
        if ((short)(l + 4) > maxw) maxw = (short)(l + 4);
    }
    t[0].ob_next = -1; t[0].ob_head = 1; t[0].ob_tail = n;
    t[0].ob_type = G_BOX;
    t[0].ob_spec.index = 0x00FF1100L;
    t[0].ob_width = maxw * wchar; t[0].ob_height = n * hchar;
    for (i = 1; i <= n; i++) {
        t[i].ob_next = i < n ? i + 1 : 0;
        t[i].ob_head = t[i].ob_tail = -1;
        t[i].ob_type = G_STRING;
        t[i].ob_flags = OF_SELECTABLE | (i == n ? OF_LASTOB : 0);
        t[i].ob_state = i - 1 == cur ? OS_CHECKED : 0;
        t[i].ob_spec.free_string = s[i - 1];
        t[i].ob_y = (i - 1) * hchar;
        t[i].ob_width = maxw * wchar;
        t[i].ob_height = hchar;
    }
    memset(&m, 0, sizeof m);
    m.mn_tree = t;
    m.mn_menu = 0;
    m.mn_item = cur >= 0 && cur < n ? cur + 1 : 1;
    if (menu_popup(&m, x, y, &out) && out.mn_item > 0) r = out.mn_item - 1;
    for (i = 0; i < n; i++) free(s[i]);
    free(s);
    free(t);
    return r;
}

/* a press in a list's scroll bar, followed until the button comes up */
static void track_sb(ui_win *w, ui_ctl *c, const lgeom *g, short my)
{
    ui_list *l = c->list;
    short sy = g->sb.g_y, sh = g->sb.g_h, vis = g->vis, n = l->n;
    short track = sh - 2 * SBW - 2, t0 = sy + SBW + 1;
    short th, max = n - vis, mx, mb, ks, grab = -1, dir = 0, first = 1;

    if (max <= 0) {
        do graf_mkstate(&mx, &my, &mb, &ks); while (mb & 1);
        return;
    }
    th = track * vis / n;
    if (th < 8) th = 8;
    if (my < sy + SBW) dir = -1;
    else if (my >= sy + sh - SBW) dir = 1;
    else {
        short ty = t0 + (track - th) * l->top / max;
        if (my >= ty && my < ty + th) grab = my - ty;
    }
    for (;;) {
        short old = l->top;
        if (grab >= 0) {
            long pos = my - grab - t0;
            if (track > th) l->top = (short)((pos * max + (track - th) / 2) / (track - th));
        } else if (dir) {
            l->top += dir;
        } else {
            short ty = t0 + (track - th) * l->top / max;
            if (my < ty) l->top -= vis - 1;
            else if (my >= ty + th) l->top += vis - 1;
        }
        if (l->top > max) l->top = max;
        if (l->top < 0) l->top = 0;
        if (l->top != old) redraw_c(w, c);
        evnt_timer(grab >= 0 ? 20 : first ? 300 : dir ? 50 : 120);
        first = 0;
        graf_mkstate(&mx, &my, &mb, &ks);
        if (!(mb & 1)) break;
    }
}

static void list_show(ui_win *w, ui_ctl *c)
{
    ui_list *l = c->list;
    lgeom g;
    list_geom(w, c, &g);
    if (l->sel < l->top) l->top = l->sel;
    if (l->sel >= l->top + g.vis) l->top = l->sel - g.vis + 1;
}

static void click_list(ui_win *w, ui_ctl *c, short mx, short my, short clicks)
{
    ui_list *l = c->list;
    lgeom g;
    short row;
    list_geom(w, c, &g);
    if (mx >= g.sb.g_x) {
        track_sb(w, c, &g, my);
        return;
    }
    if (my < g.rows.g_y) {                        /* a column title */
        short col, x = g.rows.g_x;
        if (!l->sortable || !g.hdr) return;
        for (col = 0; col < l->ncols - 1 && mx >= x + l->colw[col]; col++) x += l->colw[col];
        ui_list_hit(w, c, col, LA_SORT);
        return;
    }
    row = l->top + (my - g.rows.g_y) / g.rh;
    if (row >= l->n || (my - g.rows.g_y) / g.rh >= g.vis) return;
    {
        short x = g.rows.g_x + 4;
        if (l->checks) {
            if (mx < x + CB + 3) { ui_list_hit(w, c, row, LA_CHECK); return; }
            x += CB + 6;
        }
        if (l->tree) {
            short open, d = l->tree(w, row, &open);
            x += d * TREE_IN;
            if (open >= 0 && mx >= x - 2 && mx < x + TREE_IN) {
                ui_list_hit(w, c, row, LA_TWIST);
                return;
            }
        }
    }
    ui_list_hit(w, c, row, clicks >= 2 ? LA_OPEN : LA_SELECT);
}

void ui_press(ui_win *w, ui_ctl *c)
{
    if (c->flags & CF_DISABLED) return;
    switch (c->type) {
    case CT_BUTTON:
        pressed = c;
        redraw_c(w, c);
        evnt_timer(80);
        pressed = NULL;
        redraw_c(w, c);
        break;
    case CT_CHECK:
        if (c->val) *c->val = !*c->val;
        redraw_c(w, c);
        break;
    case CT_RADIO:
    case CT_TAB:
        if (c->val) *c->val = c->ival;
        refresh_radios(w, c->val);
        break;
    default:
        break;
    }
    do_action(w, c->id, 0);
}

static void click(ui_win *w, short mx, short my, short clicks)
{
    short i;
    for (i = w->n; i-- > 0;) {
        ui_ctl *c = &w->c[i];
        GRECT a = absr(w, c);
        if (!inr(mx, my, &a)) continue;
        if (c->flags & CF_DISABLED) return;
        switch (c->type) {
        case CT_BUTTON:
            if (track_button(w, c)) do_action(w, c->id, 0);
            return;
        case CT_TAB:
            if (c->val && *c->val == c->ival) return;
            /* fall through */
        case CT_CHECK:
        case CT_RADIO:
            ui_press(w, c);
            return;
        case CT_FIELD: {
            short old = w->focus, n = (short)strlen(c->buf), k;
            w->focus = i;
            for (k = 0; k < n && a.g_x + 4 + text_w_n(c->buf, k + 1, 0) < mx + 3; k++) ;
            c->cur = k;
            if (old >= 0 && old != i) redraw_c(w, &w->c[old]);
            redraw_c(w, c);
            return;
        }
        case CT_POPUP: {
            short r = ui_popup_menu(c->items, c->nitems, c->val ? *c->val : 0, a.g_x, a.g_y);
            if (r >= 0 && c->val) {
                *c->val = r;
                redraw_c(w, c);
                do_action(w, c->id, 0);
            }
            return;
        }
        case CT_LIST:
            click_list(w, c, mx, my, clicks);
            return;
        default:
            break;                       /* labels: whatever is under them */
        }
    }
}

void ui_type(ui_win *w, const char *text)
{
    ui_ctl *c;
    if (w->focus < 0) return;
    c = &w->c[w->focus];
    for (; *text; text++) {
        short n = (short)strlen(c->buf);
        if (n >= c->len - 1) break;
        memmove(c->buf + c->cur + 1, c->buf + c->cur, (size_t)(n - c->cur + 1));
        c->buf[c->cur++] = *text;
    }
    redraw_c(w, c);
}

static void key(ui_win *w, short ks, short kr)
{
    short scan = (kr >> 8) & 0xff, ch = kr & 0xff, i;
    ui_ctl *f = w->focus >= 0 ? &w->c[w->focus] : NULL;

    if (ch == 13 || scan == 0x72) {               /* Return, Enter */
        for (i = 0; i < w->n; i++)
            if (w->c[i].type == CT_BUTTON && (w->c[i].flags & CF_DEFAULT) &&
                !(w->c[i].flags & CF_DISABLED)) {
                ui_press(w, &w->c[i]);
                return;
            }
        return;
    }
    if (ch == 27) {                               /* Esc */
        for (i = 0; i < w->n; i++)
            if (w->c[i].type == CT_BUTTON && (w->c[i].flags & CF_CANCEL)) {
                ui_press(w, &w->c[i]);
                return;
            }
        if (f && f->buf[0]) { f->buf[0] = 0; f->cur = 0; redraw_c(w, f); }
        return;
    }
    if (ch == 9) {                                /* Tab: the next field */
        short n = w->n, k;
        for (k = 1; k <= n; k++) {
            short j = (short)((w->focus + k + n) % n);
            if (w->c[j].type == CT_FIELD && !(w->c[j].flags & CF_DISABLED)) {
                short old = w->focus;
                w->focus = j;
                w->c[j].cur = (short)strlen(w->c[j].buf);
                if (old >= 0) redraw_c(w, &w->c[old]);
                redraw_c(w, &w->c[j]);
                return;
            }
        }
        return;
    }
    if (f) {
        short n = (short)strlen(f->buf);
        if (ch == 8) {
            if (f->cur > 0) { memmove(f->buf + f->cur - 1, f->buf + f->cur, (size_t)(n - f->cur + 1)); f->cur--; }
        } else if (ch == 127 || scan == 0x53) {
            if (f->cur < n) memmove(f->buf + f->cur, f->buf + f->cur + 1, (size_t)(n - f->cur));
        } else if (scan == 0x4b) {
            if (f->cur > 0) f->cur--;
        } else if (scan == 0x4d) {
            if (f->cur < n) f->cur++;
        } else if (scan == 0x47) {
            f->cur = (ks & 3) ? n : 0;
        } else if ((unsigned char)ch >= 32) {
            char t[2];
            t[0] = (char)ch; t[1] = 0;
            ui_type(w, t);
            return;
        } else {
            return;
        }
        redraw_c(w, f);
        return;
    }
    if (scan == 0x48 || scan == 0x50) {           /* Up, Down: the list */
        for (i = 0; i < w->n; i++)
            if (w->c[i].type == CT_LIST) {
                ui_list *l = w->c[i].list;
                short s = l->sel + (scan == 0x50 ? 1 : -1);
                if (l->n == 0) return;
                if (s < 0) s = 0;
                if (s >= l->n) s = l->n - 1;
                l->sel = s;
                list_show(w, &w->c[i]);
                redraw_c(w, &w->c[i]);
                do_action(w, w->c[i].id, 0);
                return;
            }
    }
}

void ui_redraw_all(void)
{
    short i;
    for (i = 0; i < MAXWIN; i++) if (wins[i]) ui_redraw(wins[i], NULL);
}

/* what a click on a list does: also for test scripts. row is the column for LA_SORT */
void ui_list_hit(ui_win *w, ui_ctl *c, short row, short how)
{
    ui_list *l = c->list;
    if (how == LA_SORT) {
        if (!l->sortable || row < 0 || row >= l->ncols) return;
        if (l->sortcol == row) l->sortdown = !l->sortdown;
        else { l->sortcol = row; l->sortdown = 0; }
        l->hit = row;
        do_action(w, c->id, how);
        redraw_c(w, c);
        return;
    }
    if (row < 0 || row >= l->n) return;
    l->hit = row;
    switch (how) {
    case LA_CHECK:
        if (!l->checks) return;
        l->checks[row] = l->checks[row] == 1 ? 0 : 1;
        break;
    case LA_TWIST:
        break;
    default:
        l->sel = row;
        list_show(w, c);
        break;
    }
    redraw_c(w, c);
    do_action(w, c->id, how);
}

void ui_list_pick(ui_win *w, ui_ctl *c, short row, int check)
{
    ui_list *l = c->list;
    (void)l;
    ui_list_hit(w, c, row, check ? LA_CHECK : LA_SELECT);
}

ui_win *ui_input_win(ui_win *modal)
{
    short top, d;
    if (modal) return modal;
    if (nmodal) return modals[nmodal - 1];
    wind_get(0, WF_TOP, &top, &d, &d, &d);
    return by_handle(top);
}

static short event(long ms, ui_win *modal)
{
    short msg[8], mx, my, mb, ks, kr, clicks, ev;
    ui_win *w;

    ev = evnt_multi(MU_MESAG | MU_BUTTON | MU_KEYBD | MU_TIMER, 0x102, 3, 0,
                    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, ms,
                    &mx, &my, &mb, &ks, &kr, &clicks);
    if (ev & MU_MESAG) {
        w = by_handle(msg[3]);
        switch (msg[0]) {
        case WM_REDRAW:
            if (w) {
                GRECT a;
                a.g_x = msg[4]; a.g_y = msg[5]; a.g_w = msg[6]; a.g_h = msg[7];
                ui_redraw(w, &a);
            }
            break;
        case WM_TOPPED:
            if (modal && w != modal) wind_set(modal->h, WF_TOP, 0, 0, 0, 0);
            else wind_set(msg[3], WF_TOP, 0, 0, 0, 0);
            break;
        case WM_MOVED:
            if (w) {
                wind_set(w->h, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
                wind_get(w->h, WF_WORKXYWH, &w->work.g_x, &w->work.g_y,
                         &w->work.g_w, &w->work.g_h);
            }
            break;
        case WM_CLOSED:
            if (w && (!modal || w == modal)) do_action(w, UI_CLOSE, 0);
            break;
        case AP_TERM:
            ui_quit = 1;
            break;
        }
    }
    if (ev & MU_BUTTON) {
        short top, d;
        w = by_handle(wind_find(mx, my));
        wind_get(0, WF_TOP, &top, &d, &d, &d);
        if (w && (!modal || w == modal)) {
            if (w->h != top) wind_set(w->h, WF_TOP, 0, 0, 0, 0);
            else click(w, mx, my, clicks);
        }
    }
    if (ev & MU_KEYBD) {
        if (!(ui_key_hook && ui_key_hook(ks, kr))) {
            w = ui_input_win(modal);
            if (w) key(w, ks, kr);
        }
    }
    if ((ev & MU_TIMER) && ui_idle_hook) ui_idle_hook();
    return ev;
}

void ui_event(long ms, ui_win *modal)
{
    event(ms, modal);
}

void ui_poll(ui_win *modal)
{
    short k;
    for (k = 0; k < 16; k++)
        if (event(0, modal) == MU_TIMER) break;
}

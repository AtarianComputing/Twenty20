/*
 * Twenty20 user interface: windows made of controls, drawn in one of two
 * looks. The drawing code comes from GoMiNT.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_UI_H
#define T20_UI_H

#include <stddef.h>
#include <gem.h>

/* the looks */
enum { LOOK_GOMINT, LOOK_ATARI };
extern short ui_look;

extern short vh, ap_id, scr_w, scr_h, wchar, hchar, planes;
extern int ui_quit;              /* AP_TERM or Quit: leave the main loop */

/* VDI colours; pen() maps them onto the NVDI palette */
enum {
    C_WHITE = 0, C_BLACK, C_RED, C_GREEN, C_BLUE, C_CYAN, C_YELLOW, C_MAGENTA,
    C_LWHITE, C_LBLACK, C_LRED, C_LGREEN, C_LBLUE, C_LCYAN, C_LYELLOW, C_LMAGENTA
};
#define NVDI_RGB(r, g, b) (15 + 36 * (r) + 6 * (g) + (b))

/* ---- controls ---------------------------------------------------------- */
enum {
    CT_LABEL,       /* one line of text */
    CT_TEXT,        /* a paragraph, wrapped */
    CT_BUTTON,
    CT_TAB,         /* *val == ival: the tab is on */
    CT_CHECK,       /* *val: 0 or 1 */
    CT_RADIO,       /* *val == ival: chosen */
    CT_FIELD,       /* text field: buf, len */
    CT_POPUP,       /* items[*val] */
    CT_LIST,
    CT_PROGRESS,    /* *val: 0..1000 */
    CT_FRAME,       /* a group box with the label as its title */
    CT_LINE         /* a separating line */
};

#define CF_DEFAULT  1       /* button: Return presses it */
#define CF_DISABLED 2
#define CF_SMALL    4       /* small font */
#define CF_RIGHT    8       /* label: right-aligned in its rectangle */
#define CF_CANCEL   16      /* button: Esc presses it */
#define CF_GREY     32      /* label: grey text */
#define CF_SECRET   64      /* field: shows * for each letter */

/* special ids for ui_win.action */
#define UI_CLOSE  (-1)      /* the window's closer */

struct ui_win;

typedef struct {
    short n;                         /* rows */
    short ncols;
    short colw[6];                   /* column widths; the last takes the rest */
    const char *head[6];             /* column titles, or NULL for none */
    void (*cell)(struct ui_win *w, short row, short col, char *buf, size_t n);
    short sel, top;
    char *checks;                    /* a check box per row (0, 1, or 2 for
                                        some), or NULL */
    short vis;                       /* rows visible (set by the layout) */
    /* a tree: the row's depth, and in *open -1 (no triangle), 0 or 1 */
    short (*tree)(struct ui_win *w, short row, short *open);
    short sortable;                  /* clicking a header sorts by it: */
    short sortcol, sortdown;
    short hit;                       /* the row a click was on */
} ui_list;

/* how a list calls the window's action: */
enum { LA_SELECT = 0, LA_OPEN = 1, LA_CHECK = 2, LA_SORT = 3, LA_TWIST = 4 };

typedef struct {
    short type, id, flags;
    GRECT r;                         /* relative to the work area */
    const char *label;
    const char *tag;                 /* name for test scripts */
    int *val;
    short ival;
    char *buf;                       /* field */
    short len, cur;
    const char *const *items;        /* popup */
    short nitems;
    ui_list *list;
} ui_ctl;

#define UI_MAXCTL 48

typedef struct ui_win {
    short h;                         /* AES handle, -1 when closed */
    GRECT work;
    char title[80];
    short ww, wh;                    /* work size wanted */
    ui_ctl c[UI_MAXCTL];
    short n, focus;                  /* focus: a field's index, or -1 */
    void (*build)(struct ui_win *w); /* make the controls */
    /* a control was used (how: 0 click, 1 double click, 2 check box in a
     * list); return nonzero to end a modal window with that id */
    int (*action)(struct ui_win *w, short id, short how);
    void (*extra)(struct ui_win *w); /* draws anything else */
    void *data;
    short result, modal;
} ui_win;

/* ---- setting up ------------------------------------------------------------ */
int ui_init(void);
void ui_exit(void);
void ui_fonts(const char *dir, const char *normal, const char *small);

/* ---- making controls (coordinates relative to the work area) ------------------ */
void ui_clear(ui_win *w);
ui_ctl *ui_add(ui_win *w, short type, short id, short x, short y, short wd, short ht,
               const char *label);
ui_ctl *ui_find(ui_win *w, short id);
ui_ctl *ui_find_tag(ui_win *w, const char *tag);
short ui_line_h(int small);          /* a line of text */
short ui_button_h(void);
short ui_text_w(const char *s, int small);
short ui_list_row_h(void);

/* ---- windows ------------------------------------------------------------------- */
int ui_open(ui_win *w);              /* opens it centred; calls build */
void ui_close(ui_win *w);
void ui_rebuild(ui_win *w);          /* build again and redraw all */
void ui_redraw(ui_win *w, const GRECT *area);   /* NULL: all */
void ui_redraw_ctl(ui_win *w, short id);
short ui_modal(ui_win *w);           /* open, run until action ends it, close */

/* ---- events ---------------------------------------------------------------------- */
/* wait for one event (at most ms); modal: the window that alone takes input */
void ui_event(long ms, ui_win *modal);
/* handle what's waiting, without waiting (while the engine works) */
void ui_poll(ui_win *modal);
ui_win *ui_input_win(ui_win *modal);
extern void (*ui_idle_hook)(void);   /* called about every 100 ms */
extern int (*ui_key_hook)(short kstate, short key);   /* app keys; nonzero: taken */

/* used by test scripts */
void ui_press(ui_win *w, ui_ctl *c);
void ui_type(ui_win *w, const char *text);
void ui_list_hit(ui_win *w, ui_ctl *c, short row, short how);
void ui_list_pick(ui_win *w, ui_ctl *c, short row, int check);
void ui_redraw_all(void);

/* ---- drawing, for extra() ----------------------------------------------------------- */
void ui_fill(short x, short y, short w, short h, short c);
void ui_text(short x, short y, const char *s, short c, int small);
void ui_text_fit(short x, short y, const char *s, short maxw, short c, int small);
short ui_bg(void);
short pen(short c);

/* a menu of items at x, y; returns the chosen one or -1 */
short ui_popup_menu(const char *const *items, short n, short cur, short x, short y);

#endif

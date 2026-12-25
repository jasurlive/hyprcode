// hyprcode - a small, fast, insert-first modal editor. Shared types and API.
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define HC_VERSION "1.0.0"
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(x, lo, hi) ((x) < (lo) ? (lo) : (x) > (hi) ? (hi) : (x))
#define LEN(a) ((int)(sizeof(a) / sizeof *(a)))

// ───────────────────────── util.c ─────────────────────────
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xfmt(const char *f, ...) __attribute__((format(printf, 1, 2)));

// growable array: VEC(int) v = {0}; vpush(v, 3);
#define VEC(T) struct { T *v; int n, cap; }
#define vreserve(a, want) do { if ((want) > (a).cap) { (a).cap = MAX((want), (a).cap * 2 + 8); \
    (a).v = xrealloc((a).v, sizeof *(a).v * (size_t)(a).cap); } } while (0)
#define vpush(a, x) do { vreserve(a, (a).n + 1); (a).v[(a).n++] = (x); } while (0)
#define vfree(a) do { free((a).v); (a).v = NULL; (a).n = (a).cap = 0; } while (0)
#define vdel(a, i) do { memmove((a).v + (i), (a).v + (i) + 1, sizeof *(a).v * (size_t)((a).n - (i) - 1)); (a).n--; } while (0)
#define vins(a, i, x) do { vreserve(a, (a).n + 1); \
    memmove((a).v + (i) + 1, (a).v + (i), sizeof *(a).v * (size_t)((a).n - (i))); (a).v[i] = (x); (a).n++; } while (0)

typedef struct { char *p; size_t n, cap; } Str;   // always NUL terminated once written
void sput(Str *s, const void *d, size_t n);
void sputs(Str *s, const char *z);
void sputch(Str *s, char c);
void sfmt(Str *s, const char *f, ...) __attribute__((format(printf, 2, 3)));
void sclear(Str *s);
void sfree(Str *s);
void sins(Str *s, size_t at, const char *d, size_t n);
void sdel(Str *s, size_t at, size_t n);

int u8dec(const char *s, size_t n, uint32_t *cp);   // bytes used (>=1); invalid bytes give 0xFFFD, 1
int u8enc(uint32_t cp, char *out);
int cpwidth(uint32_t cp);
int cluster(const char *s, size_t n, int *width);   // grapheme cluster length + display width
int strwidth(const char *s, int n);
static inline bool isword(unsigned char c) { return (unsigned)((c | 32) - 'a') < 26 || (unsigned)(c - '0') < 10 || c == '_' || c >= 0x80; }                       // identifier char (any UTF-8 byte counts)

int64_t now_ms(void);
bool read_file(const char *path, Str *out);
bool mkdirs(const char *path);                      // like mkdir -p for the parent directories of path
char *abspath(const char *p);
const char *relpath(const char *p);                 // relative to cwd when inside it, ~ for home
const char *base_name(const char *p);
char *dir_name(const char *p);
char *find_exe(const char *name, const char *root); // PATH, then root/node_modules/.bin and root/.venv/bin
char *config_dir(void);
char *state_dir(void);
bool has_upper(const char *s);

// JSON
typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;
typedef struct J { JType t; int n; const char *key; char *s; double num; struct J *child, *next; const char *raw; int rawn; } J;
typedef struct Arena { struct ABlk *b; } Arena;
void *aalloc(Arena *a, size_t n);
void afree(Arena *a);
J *jparse(Arena *a, const char *s, size_t n);
J *jget(J *j, const char *path);                    // "a.b.c"; NULL-safe
const char *jstr(J *j, const char *path);           // NULL if missing
int jint(J *j, const char *path, int def);
bool jtrue(J *j, const char *path);                 // true, or any object
void jesc(Str *o, const char *s, size_t n);         // writes "escaped"

// ───────────────────────── text.c ─────────────────────────
// Gap buffer plus a gap array of line starts: edits near the last one cost O(moved), lookups O(log n).
typedef struct { char *b; size_t gs, ge, cap; size_t *ln; int lgs, lge, lcap; } Text;
void tx_init(Text *t, char *data, size_t n, size_t cap);   // takes ownership of data (may be NULL)
void tx_free(Text *t);
static inline size_t tx_len(const Text *t) { return t->cap - (t->ge - t->gs); }
static inline int tx_lines(const Text *t) { return t->lcap - (t->lge - t->lgs); }
static inline unsigned char tx_at(const Text *t, size_t p) {
    return p >= tx_len(t) ? 0 : (unsigned char)t->b[p < t->gs ? p : p + (t->ge - t->gs)];
}
static inline size_t tx_bol(const Text *t, int l) {
    if (l < 0) return 0;
    if (l >= tx_lines(t)) return tx_len(t);
    return l < t->lgs ? t->ln[l] : tx_len(t) - t->ln[l + (t->lge - t->lgs)];
}
size_t tx_eol(const Text *t, int l);                // position of the newline (or end of text)
int tx_line(const Text *t, size_t p);
void tx_replace(Text *t, size_t p, size_t del, const char *ins, size_t n);
void tx_copy(const Text *t, size_t p, size_t n, char *dst);
const char *tx_ptr(const Text *t, size_t p, size_t n, Str *scratch); // contiguous view of a range
const char *tx_all(Text *t);                        // whole text contiguous (moves the gap to the end)
size_t tx_next(const Text *t, size_t p);            // next / previous grapheme
size_t tx_prev(const Text *t, size_t p);

// ───────────────────────── syntax.c ─────────────────────────
typedef enum {
    T_NONE, T_COMMENT, T_KEYWORD, T_CONTROL, T_TYPE, T_FUNC, T_STRING, T_ESCAPE, T_NUMBER, T_CONST, T_OPER,
    T_PUNCT, T_VAR, T_FIELD, T_TAG, T_ATTR, T_PREPROC, T_HEAD, T_BOLD, T_ITALIC, T_LINK, T_CODE, T_ADD, T_DEL, T_COUNT
} Tok;
typedef struct { uint64_t in; uint32_t out; } LexState;
typedef struct Lang {
    const char *name, *exts, *files;                // space separated; files = exact names / shebang programs
    int lexer; unsigned flags;
    const char *lc, *bo, *bc;                       // line comment, block comment open / close
    const char *kw, *ctl, *types, *consts;
    int indent;                                     // default width; negative = tabs
    const char *lsp_id, *lsp, *fmt;                 // LSP language id; servers / formatters, '|' separated alternatives
    const char *hint;                               // how to get the server on Arch
    void *kwtab;
} Lang;
extern Lang LANGS[];
extern const int NLANGS;
Lang *lang_for(const char *path, const char *head, size_t n);
Lang *lang_named(const char *name, int n);
LexState lex_line(Lang *l, const char *s, int n, LexState st, uint8_t *out);

// ───────────────────────── term.c ─────────────────────────
enum { MOD_C = 1, MOD_A = 2, MOD_S = 4, MOD_W = 8 };
enum { K_BASE = 0x110000, K_ESC, K_RET, K_TAB, K_BS, K_DEL, K_INS, K_LEFT, K_RIGHT, K_UP, K_DOWN, K_HOME, K_END,
       K_PGUP, K_PGDN, K_F1, K_F12 = K_F1 + 11, K_NONE };
typedef struct { uint32_t k; int m; } Key;
typedef enum { EV_NONE, EV_KEY, EV_MOUSE, EV_PASTE, EV_FOCUS, EV_BLUR } EvType;
enum { MB_LEFT, MB_MID, MB_RIGHT, MB_NONE, MB_UP = 64, MB_DOWN };
typedef struct { EvType t; Key key; Str text; int x, y, btn; bool press, drag; int mods; } Event;
enum { AT_BOLD = 1, AT_ITALIC = 2, AT_UNDER = 4, AT_CURL = 8, AT_REV = 16, AT_STRIKE = 32, AT_DIM = 64 };
typedef struct { uint32_t fg, bg, ul; uint8_t at; } Style;
typedef struct { uint32_t ch, fg, bg, ul; } Cell;     // ch: up to 4 UTF-8 bytes, or 0xFF + index of a longer one; fg and bg carry the attributes and the width on top
extern int ROWS, COLS;
void term_init(bool use_tty);
void term_fini(void);
bool term_console(void);                            // the bare Linux console
void term_start(void);                              // take the screen (again)
void term_resize(void);
int term_fd(void);
void term_feed(void);                               // read what is available
bool term_event(Event *e, bool flush);              // next decoded event; flush = treat a lone ESC as Escape
bool term_pending_esc(void);
void term_flush(void);
void term_redraw(void);                             // forget what is on screen
void term_cursor(int y, int x, int shape);          // shape 2 block, 4 underline, 6 bar; y < 0 hides
void term_write(const char *s, size_t n);
Cell *cell_at(int y, int x);
void put(int y, int x, const char *s, int n, int w, Style st);
int text(int y, int x, int maxw, const char *s, int n, Style st);  // returns columns used
void fill(int y, int x, int h, int w, Style st);
void frame(int y, int x, int h, int w, Style border, Style inner, const char *title);
bool key_parse(const char *s, Key *k);
void key_name(Key k, char *out, size_t n);

// ───────────────────────── config.c ─────────────────────────
typedef struct {
    bool wrap, keybar, relnum, cursorline, trim, final_nl, autosave, guides, hints, eol_diag, bufferline, autopairs, format_on_save,
        normal_ro, mouse, gitignore, hidden, auto_complete, start_insert, copy_line, wrap_indent;
    int scrolloff, complete_delay, tab_width, scroll_lines;
    char *theme;
} Config;
typedef struct {
    uint32_t bg, panel, line, sel, border, fg, strong, muted, faint, accent, on_accent, red, orange, yellow, green, cyan, blue, purple;
    Style tok[T_COUNT];
    char name[32];
} Theme;
extern Config cfg;
extern Theme th;
void config_save_theme(const char *name);
void config_load(void);                             // defaults, then config.toml
void config_write_default(const char *path);
bool config_set(const char *name, const char *value);
bool config_color(const char *name, uint32_t rgb);
bool config_lang_set(const char *lang, const char *key, const char *val);
bool config_changed(void);                          // on disk, since the last config_load
void config_each(void (*fn)(const char *name, const char *val, void *u), void *u);
char *config_path(void);
const char *config_lang(const char *lang, const char *key); // [language.X] overrides, else NULL
bool theme_set(const char *name);                   // "auto" follows hyprminimal
const char *theme_name_at(int i);
char *theme_follow_file(void);
void bind_key(int mode, const char *seq, const char *action);
void binds_reset(void);
// match typed keys: >0 full match (action set), 0 prefix of a longer binding, -1 nothing
int bind_find(int mode, const Key *seq, int n, const char **action);
typedef struct { int mode, n; Key seq[4]; char *act; } Bind;
typedef VEC(Bind) Binds;
extern Binds binds;

// ───────────────────────── editor state ─────────────────────────
enum { INSERT, NORMAL, SELECT };
typedef struct { size_t a, h; int goal; } Sel;      // anchor, head; goal column for vertical moves (-1 none)
typedef VEC(Sel) Sels;
typedef struct { size_t pos; char *del, *ins; size_t dn, in; } EditRec;
typedef struct { VEC(EditRec) e; Sels before, after; int kind; int64_t t; } Undo;
typedef struct { size_t a, b; int sev; char *msg, *src, *raw; } Diag;   // sev 1 error 2 warning 3 info 4 hint
typedef struct { size_t pos; char *s; int n, w; } Hint;
typedef struct { int a, an, b, bn; } Hunk;          // base line/count -> buffer line/count
struct Srv;
typedef struct Buf {
    Text t;
    char *path, *title;
    Lang *lang;
    uint64_t ver;
    bool readonly, root, lua_seen, crlf, tabs, gone, stale, recovered;
    int tabw;
    VEC(Undo) undo;
    int upos, usaved, udepth;
    VEC(LexState) hl;
    int hl_valid, hl_dirty;                         // states known good up to here; last edited line
    VEC(Diag) diags;
    VEC(Hint) hints;
    struct timespec mtime;
    off_t fsize;
    struct Srv *srv;
    int lsp_ver, lsp_nchg;
    bool lsp_open, lsp_full;
    Str lsp_chg;
    int64_t hint_due;
    char *git;                                      // HEAD version, NULL if untracked
    size_t gitn;
    VEC(uint8_t) marks;                             // per line: 1 added 2 changed 4 deleted here
    VEC(Hunk) hunks;
    int64_t git_due;
    Sels last;
    int last_top;
    int64_t used;
    size_t last_edit;
} Buf;
typedef struct View {
    Buf *b;
    Sels s;
    int pri;
    int top, sub, left;                             // first line, first wrapped row of it, horizontal scroll
    int y, x, h, w, gw;                             // text area (without header), gutter width
    bool center;
    Sels expand;                                    // history for shrink selection
} View;
typedef struct Node { struct Node *a, *b, *up; View *v; bool cols; float ratio; int y, x, h, w; } Node;
typedef struct { char *path; size_t pos; } Jump;

typedef struct {
    VEC(Buf *) bufs;
    Node *root;
    View *v;
    int mode, count;
    bool quit, dirty;
    int exitcode;
    bool started;                                   // first frame is out: servers and git may start
    char msg[600];
    int msgk;                                       // 0 info 1 ok 2 warning 3 error
    char *cwd, *gitroot, *branch;
    Key pend[4];
    int npend;
    char *find;                                     // last search pattern
    unsigned findf;
    bool find_hl;
    VEC(Jump) jumps;
    int jpos;
    VEC(char *) closed;
    VEC(char *) recent;
    Str clip;                                       // what we copied last
    VEC(Str) clips;                                 // one piece per cursor
    int64_t due_complete;
    void (*await)(Key k);                           // the next key goes here (f, t, r, m i ...)
} Ed;
extern Ed ed;
void msg(int kind, const char *f, ...) __attribute__((format(printf, 2, 3)));

// ───────────────────────── buffer.c ─────────────────────────
Buf *buf_new(const char *path);                     // loads path if it exists
Buf *buf_find(const char *path);
void buf_free(Buf *b);
bool buf_save(Buf *b, const char *as, bool force);
bool buf_reload(Buf *b);
void buf_edit(Buf *b, size_t p, size_t del, const char *ins, size_t n);     // no undo record
void buf_replace(Buf *b, size_t p, size_t del, const char *ins, size_t n);  // with undo record
enum { U_OTHER, U_TYPE, U_DEL };
void undo_begin(Buf *b, View *v, int kind);
void undo_end(Buf *b, View *v);
bool undo_do(View *v, bool redo);
static inline bool buf_modified(const Buf *b) { return b->upos != b->usaved || b->recovered; }
const char *buf_name(Buf *b);
LexState buf_state(Buf *b, int line);               // lexer state at the start of a line
bool buf_lex_idle(void);                            // true while there is more to do
void buf_check_disk(Buf *b);
void sels_copy(Sels *d, const Sels *s);
void history_load(void);
void history_save(void);
size_t history_pos(const char *path);
void recover_dump(void);
extern View *edit_view;                             // its selections are managed by the running command
extern bool auto_saving;

// ───────────────────────── view.c ─────────────────────────
typedef struct { int i, len, row, col, w; const Hint *hint; } Glyph;
typedef struct { VEC(Glyph) g; int rows, endcol; size_t bol; int n, off; const char *s; Str tmp; } Layout;   // s starts at byte off of the line
void view_locate(View *v, size_t pos, int *row, int *col);
size_t view_at(View *v, int line, int row, int col);
void view_vmove(View *v, size_t *pos, int *goal, int dir);     // one visual row
void view_scroll(View *v, int rows);
void view_fix(View *v);                             // keep the primary cursor visible
bool view_click(View *v, int y, int x, size_t *pos);
void views_layout(void);
View *view_open(Buf *b);                            // show in the focused view
View *view_split(bool cols);
void view_close(View *v);
void view_each(void (*fn)(View *, void *), void *u);
View *view_hit(int y, int x);
void view_focus(int dy, int dx);
void view_next(void);
bool screen_pos(View *v, size_t p, int *y, int *x);
void draw_all(void);
void draw_buf_preview(Buf *b, int line, int hl0, int hl1, int y, int x, int h, int w);
int tab_hit(int x);                                 // buffer index in the tab bar, or -1
static inline Sel *psel(View *v) { return &v->s.v[v->pri]; }
static inline size_t sfrom(const Sel *s) { return MIN(s->a, s->h); }
static inline size_t sto(const Sel *s) { return MAX(s->a, s->h); }
size_t cur_pos(const Buf *b, const Sel *s);         // the character the cursor is on

// ───────────────────────── cmds.c ─────────────────────────
enum { C_EDIT = 1, C_ARG = 2, C_HIDE = 4, C_KEEP = 8 };
typedef struct { const char *name, *desc; void (*fn)(const char *arg); int flags; } Cmd;
extern const Cmd CMDS[];
extern const int NCMDS;
const Cmd *cmd_find(const char *name);
void run_action(const char *act, bool from_key);    // newline separated commands
void run_cmdline(const char *line);
void handle_key(Key k);
void handle_mouse(Event *e);
void insert_text(const char *s, size_t n, bool typed);
void paste_text(const char *s, size_t n);
void sels_norm(View *v);
void sel_single(View *v, size_t a, size_t h);
Buf *open_path(const char *path);                   // open or focus
void open_at(const char *path, int line, int col);  // 0-based line, byte column; pushes the jump list
void goto_pos(size_t a, size_t h);                  // jump and centre if far away
void jump_push(void);
void close_buf(Buf *b, bool force);
size_t word_start(Buf *b, size_t p);
size_t word_end(Buf *b, size_t p);
void clip_set(const char *s, size_t n);
bool clip_get(Str *out);
const char *pkg_hint(const char *arch);              // the install command for this distro
size_t match_bracket(Buf *b, size_t p);             // SIZE_MAX if none
void set_mode(int m);
void try_quit(void);
void format_buf(Buf *b, bool sel_only, bool then_save);

// ───────────────────────── lua.c ─────────────────────────
void lua_start(void);                               // (re)run init.lua
char *lua_path(void);
void lua_write_default(const char *p);
bool lua_event(const char *ev, Buf *b);
bool lua_key(Key k);                                // true if a script took it
void lua_pulse(void);
void lua_tick(int64_t now);
const char *lua_status(void);
void lua_cmd(int i, const char *arg);
void lua_eval(const char *code);
void lua_picked(const char *text, int i);
const char *lua_filetype(const char *base);
int cmd_count(void);                                // built-in and Lua commands
const Cmd *cmd_at(int i);
int lua_cmd_index(const Cmd *c);

// ───────────────────────── search.c ─────────────────────────
enum { SF_REGEX = 1, SF_CASE = 2, SF_WORD = 4 };
typedef struct Re Re;
Re *re_new(const char *pat, unsigned flags, char *err, size_t errn);
void re_free(Re *r);
bool re_exec(Re *r, const char *s, size_t n, size_t from, size_t *a, size_t *b);
bool re_subst(Re *r, const char *s, size_t n, size_t a, const char *rep, bool regex, Str *out);
bool search_next(int dir, bool extend);             // uses ed.find
int search_all(size_t lo, size_t hi, Sels *out, int max);

// ───────────────────────── ui.c (prompt, find bar, picker, popups) ─────────────────────────
typedef struct { Str s; size_t c; bool all; } Line; // one-line editor
int line_draw(Line *l, int y, int x, int w, Style st);  // returns the cursor column
void line_paste(Line *l, const char *s, size_t n);
bool line_key(Line *l, Key k);                      // true if it changed or moved
void line_set(Line *l, const char *z);
typedef void (*PromptFn)(const char *text);
void prompt_open(const char *label, const char *init, PromptFn done, PromptFn change, PromptFn cancel);
void ask(const char *q, const char *keys, void (*fn)(char c));
void cmdline_open(const char *init);
void find_open(bool replace);
bool ui_active(void);                               // something modal has the keyboard
bool ui_key(Key k);                                 // true if consumed
bool ui_mouse(Event *e);
void ui_paste(const char *s, size_t n);
void ui_draw(void);
void popup_show(const char *text, bool markdown, size_t pos);
void popup_close(void);
void whichkey_draw(void);
void sigs_show(const char *label, int a, int b);
void help_open(void);

typedef enum { PK_FILES, PK_BUFFERS, PK_GREP, PK_LOCS, PK_EXPLORE, PK_THEMES, PK_ACTIONS, PK_LUA, PK_COMMANDS, PK_RECENT } PkKind;
typedef struct { char *text, *path, *note; int line, col, ecol, tag, score; bool dir; } PkItem;
void picker_open(PkKind k, const char *title, const char *root);
void picker_add(PkItem it);                         // main thread; takes ownership
void picker_done(void);                             // refilter after adding
void picker_draw(void);
bool picker_key(Key k);
bool picker_mouse(Event *e);
void picker_close(void);
void picker_paste(const char *s, size_t n);
void picker_wake(void);                             // worker results are waiting
bool picker_active(void);
void picker_preset(const char *q);
void picker_grep_regex(const char *re, const char *title, bool jump_single);

// completion
typedef struct { char *label, *ins, *detail, *filter, *raw, *doc; int kind, score; size_t a, b; bool range, lsp, snip; int c0, c1; } CItem;   // snip: select [c0, c1) of ins afterwards
void compl_begin(size_t start);
void compl_take(Arena a);                           // item strings live here until the popup closes
void compl_add(CItem it);
void compl_show(void);
void compl_close(void);
bool compl_active(void);
void compl_trigger(bool manual);
void compl_typed(void);                             // refilter after an edit
void compl_doc(const char *label, const char *detail, const char *doc);

// ───────────────────────── lsp.c ─────────────────────────
void lsp_attach(Buf *b);
void lsp_detach(Buf *b);
void lsp_note_edit(Buf *b, size_t p, size_t del, const char *ins, size_t n); // before the edit is applied
void lsp_flush(Buf *b);
void lsp_saved(Buf *b);
int lsp_poll(void *pfds, int max);                  // struct pollfd
void lsp_ready(int fd, int revents);
void lsp_stop_all(void);
void lsp_restart(void);
typedef enum { L_DEF, L_TYPEDEF, L_IMPL, L_REFS, L_HOVER, L_SIG, L_SYMBOLS, L_WSYMBOLS, L_ACTIONS, L_FORMAT, L_FORMAT_SEL, L_HINTS, L_COMPLETE } LspReq;
bool lsp_request(LspReq r, const char *arg);        // false when no server can do it
bool lsp_rename(const char *name);
bool lsp_can(Buf *b, const char *cap);
bool lsp_trigger(Buf *b, char c, bool sig);
void lsp_run_action(int i);
void lsp_resolve(const char *raw);
void lsp_apply_extra(const char *raw);              // additionalTextEdits of a completion item
const char *lsp_status(Buf *b);
void lsp_health(void);
void lsp_tick(int64_t now);

// ───────────────────────── git.c + jobs ─────────────────────────
typedef void (*JobFn)(int status, Str *out, Str *err, void *u);
void job_run(char *const argv[], const char *cwd, const char *in, size_t inn, JobFn fn, void *u);
int jobs_poll(void *pfds, int max);                 // struct pollfd
void jobs_ready(int fd, int revents);
bool job_sync(char *const argv[], const char *cwd, const char *in, size_t inn, Str *out, int timeout_ms);
void git_refresh(Buf *b);                           // re-read HEAD version and branch
void git_diff(Buf *b);
void git_discover(void);
void git_status(void);                              // re-read which files changed
char git_letter(const char *path, bool dir);        // M A U D R, ! for a conflict, 0 when unchanged
uint32_t git_color(char letter);
bool git_goto_hunk(int dir);
void git_reset_hunk(void);
void git_changed_files(void);
void apply_text(Buf *b, const char *s, size_t n);   // turn the buffer into s, touching only changed lines
pid_t job_feed(char *const argv[], const char *in, size_t n);
int mem_fd(void);                                   // an unnamed file in memory
int run_fg(char *const argv[], int in, bool quiet, const char *title, bool wait);   // gives the terminal to a program; in: fd for stdin or -1
bool buf_alive(const Buf *b);

// ───────────────────────── main.c ─────────────────────────
void wake(void);                                    // from any thread
void watch_buf(Buf *b);
void beat(int64_t due);                             // ask the loop to wake up at this time

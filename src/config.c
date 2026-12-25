// Settings, key bindings and themes. Everything has a default; config.toml only needs what you change.
#include "hc.h"

Config cfg;
Theme th;
Binds binds;

// ── settings ──
enum { S_BOOL, S_INT };
static const struct { const char *name; int t; size_t off; int def; const char *help; } SET[] = {
#define B(n, f, d, h) {n, S_BOOL, offsetof(Config, f), d, h}
#define I(n, f, d, h) {n, S_INT, offsetof(Config, f), d, h}
    B("start-in-insert", start_insert, 0, "start in Insert mode, ready to type"),
    B("normal-readonly", normal_ro, 1, "Normal mode only looks, moves and copies; false = Helix style d/c/p/u/... keys"),
    B("relative-numbers", relnum, 1, "line numbers count from the cursor"),
    B("cursorline", cursorline, 1, "highlight the current line"),
    B("soft-wrap", wrap, 1, "wrap long lines on screen (the file isn't changed)"),
    B("wrap-indent", wrap_indent, 1, "wrapped rows keep the line's indentation"),
    B("key-bar", keybar, 0, "show the main keys at the bottom, like nano (Alt+X)"),
    I("scrolloff", scrolloff, 8, "lines kept visible above and below the cursor"),
    I("scroll-lines", scroll_lines, 3, "lines per mouse wheel step"),
    B("mouse", mouse, 1, "click, drag, scroll (restart to apply)"),
    B("tabs", bufferline, 1, "show open files at the top when there is more than one"),
    B("indent-guides", guides, 1, "thin lines at each indent level"),
    I("tab-width", tab_width, 0, "force this indent width; 0 = detect from the file"),
    B("auto-pairs", autopairs, 1, "close brackets and quotes as you type"),
    B("auto-complete", auto_complete, 1, "suggest while typing"),
    I("complete-delay", complete_delay, 5, "ms before suggestions appear"),
    B("copy-line", copy_line, 1, "Ctrl+C without a selection copies the line"),
    B("trim-whitespace", trim, 1, "strip trailing spaces on save"),
    B("final-newline", final_nl, 1, "end files with a newline on save"),
    B("format-on-save", format_on_save, 0, "run the formatter before every save"),
    B("auto-save", autosave, 1, "save when the window loses focus"),
    B("inlay-hints", hints, 1, "type and parameter hints from the language server"),
    B("inline-diagnostics", eol_diag, 1, "errors and warnings at the end of the line"),
    B("hidden-files", hidden, 1, "show dotfiles in pickers and search"),
    B("gitignore", gitignore, 0, "also skip what .gitignore lists (would hide .env)"),
};
static void *sptr(int i) { return (char *)&cfg + SET[i].off; }
static void set_i(int i, int v) { if (SET[i].t == S_BOOL) *(bool *)sptr(i) = v; else *(int *)sptr(i) = v; }
static int get_i(int i) { return SET[i].t == S_BOOL ? *(bool *)sptr(i) : *(int *)sptr(i); }
bool config_set(const char *name, const char *v) {
    if (!strcmp(name, "theme")) { if (!theme_set(v)) return false; free(cfg.theme); cfg.theme = xstrdup(v); return true; }
    for (int i = 0; i < LEN(SET); i++) if (!strcmp(SET[i].name, name)) {
        if (SET[i].t == S_INT) { if (!isdigit((unsigned char)*v)) return false; set_i(i, CLAMP(atoi(v), 0, 10000)); }
        else if (!strcmp(v, "toggle")) set_i(i, !get_i(i));
        else if (!strcmp(v, "true") || !strcmp(v, "on")) set_i(i, 1);
        else if (!strcmp(v, "false") || !strcmp(v, "off")) set_i(i, 0);
        else return false;
        return true;
    }
    return false;
}
void config_each(void (*fn)(const char *, const char *, void *), void *u) {
    for (int i = 0; i < LEN(SET); i++) { char t[16]; if (SET[i].t == S_BOOL) strcpy(t, get_i(i) ? "true" : "false"); else snprintf(t, sizeof t, "%d", get_i(i)); fn(SET[i].name, t, u); }
}

// ── themes ── ten colours each; every other shade is mixed from them
typedef struct { const char *name; uint32_t bg, fg, accent, red, yellow, green, cyan, blue, purple; } Pal;
static const Pal PALS[] = {
    {"charcoal", 0x181818, 0xd4d4d4, 0xa3a3a3, 0xe06c75, 0xd7b46a, 0x98c379, 0x78b6ad, 0x7aa2c7, 0xb48ead},
    {"hygge", 0x1d2023, 0xd6d0c6, 0xc4a57c, 0xd08a80, 0xd4b483, 0xa3b18a, 0x8fb0a9, 0x8fa9bf, 0xb79bb0},
    {"spruce", 0x1a1f1d, 0xcfd5cd, 0x9db59a, 0xd08a80, 0xd0b984, 0x9fbf8f, 0x86b5a8, 0x8fb0c0, 0xb5a0b8},
    {"fjord", 0x191e24, 0xcdd4dc, 0x93abc2, 0xd08a80, 0xd6bf8c, 0x9dba94, 0x84b4bd, 0x86aed6, 0xb09fca},
    {"tokyo", 0x1f2335, 0xc0caf5, 0x7a88cf, 0xf7768e, 0xe6c384, 0x9cd58a, 0x7fd1d8, 0x82aaff, 0xc099ff},
    {"onedark", 0x282c34, 0xabb2bf, 0x61afef, 0xe06c75, 0xe5c07b, 0x98c379, 0x56b6c2, 0x61afef, 0xc678dd},
    {"catppuccin", 0x1e1e2e, 0xcdd6f4, 0xb4befe, 0xf38ba8, 0xf9e2af, 0xa6e3a1, 0x94e2d5, 0x89b4fa, 0xcba6f7},
    {"gruvbox", 0x282828, 0xebdbb2, 0xd79921, 0xfb4934, 0xfabd2f, 0xb8bb26, 0x8ec07c, 0x83a598, 0xd3869b},
    {"nord", 0x2e3440, 0xd8dee9, 0x88c0d0, 0xbf616a, 0xebcb8b, 0xa3be8c, 0x8fbcbb, 0x81a1c1, 0xb48ead},
    {"rosepine", 0x191724, 0xe0def4, 0xc4a7e7, 0xeb6f92, 0xf6c177, 0x9ccfd8, 0xebbcba, 0x7fb4ca, 0xc4a7e7},
    {"black", 0x000000, 0xd0d0d0, 0x8a8a8a, 0xe06c75, 0xd7b46a, 0x98c379, 0x78b6ad, 0x7aa2c7, 0xb48ead},
    {"light", 0xfafafa, 0x383a42, 0x4078f2, 0xe45649, 0xa86f00, 0x50a14f, 0x0184bc, 0x4078f2, 0xa626a4},
};
static uint32_t mix(uint32_t a, uint32_t b, int pct) {
    uint32_t r = 0;
    for (int s = 0; s <= 16; s += 8) { int x = a >> s & 255, y = b >> s & 255; r |= (uint32_t)(x + (y - x) * pct / 100) << s; }
    return r;
}
static struct { char *k; uint32_t v; } over[32];
static int nover;
static void build(const Pal *p) {
    uint32_t bg = p->bg, fg = p->fg;
    int luma = (int)((bg >> 16 & 255) * 3 + (bg >> 8 & 255) * 6 + (bg & 255)) / 10;
    th.bg = bg; th.fg = fg;
    th.panel = mix(bg, fg, 5); th.line = mix(bg, fg, 6); th.sel = mix(bg, mix(fg, p->accent, 50), luma > 128 ? 18 : 26); th.border = mix(bg, fg, 28);
    th.strong = luma > 128 ? mix(fg, 0, 40) : mix(fg, 0xffffff, 55); th.muted = mix(bg, fg, 62); th.faint = mix(bg, fg, 42);
    th.accent = p->accent; th.on_accent = bg;
    th.red = p->red; th.orange = mix(p->red, p->yellow, 50); th.yellow = p->yellow; th.green = p->green; th.cyan = p->cyan; th.blue = p->blue; th.purple = p->purple;
    struct { const char *n; uint32_t *v; } K[] = {{"bg", &th.bg}, {"panel", &th.panel}, {"line", &th.line}, {"selection", &th.sel}, {"border", &th.border}, {"fg", &th.fg}, {"strong", &th.strong},
        {"muted", &th.muted}, {"faint", &th.faint}, {"accent", &th.accent}, {"on-accent", &th.on_accent}, {"red", &th.red}, {"orange", &th.orange}, {"yellow", &th.yellow}, {"green", &th.green}, {"cyan", &th.cyan}, {"blue", &th.blue}, {"purple", &th.purple}};
    for (int i = 0; i < nover; i++) for (int j = 0; j < LEN(K); j++) if (!strcmp(over[i].k, K[j].n)) *K[j].v = over[i].v;
    const uint32_t c[T_COUNT] = {
        [T_NONE] = th.fg, [T_COMMENT] = mix(th.bg, th.fg, 48), [T_KEYWORD] = th.purple, [T_CONTROL] = th.purple, [T_TYPE] = th.yellow, [T_FUNC] = th.blue, [T_STRING] = th.green,
        [T_ESCAPE] = th.cyan, [T_NUMBER] = th.orange, [T_CONST] = th.orange, [T_OPER] = mix(th.fg, th.cyan, 55), [T_PUNCT] = mix(th.bg, th.fg, 72), [T_VAR] = th.red, [T_FIELD] = mix(th.fg, th.red, 65),
        [T_TAG] = th.red, [T_ATTR] = th.orange, [T_PREPROC] = th.purple, [T_HEAD] = th.blue, [T_BOLD] = th.strong, [T_ITALIC] = th.purple, [T_LINK] = th.cyan, [T_CODE] = th.green, [T_ADD] = th.green, [T_DEL] = th.red};
    for (int i = 0; i < T_COUNT; i++) th.tok[i] = (Style){c[i], th.bg, 0, 0};
    th.tok[T_COMMENT].at = AT_ITALIC; th.tok[T_HEAD].at = AT_BOLD; th.tok[T_BOLD].at = AT_BOLD; th.tok[T_ITALIC].at = AT_ITALIC; th.tok[T_LINK].at = AT_UNDER;
}
char *theme_follow_file(void) {
    const char *h = getenv("HOME"), *o = getenv("HYPRCODE_COLORS");
    return o && *o ? xstrdup(o) : xfmt("%s/.local/share/hyprminimal/.generated/kitty-colors.conf", h ? h : "");
}
static bool from_desktop(Pal *p) {                  // the colours hyprminimal wrote for its current theme
    char *f = theme_follow_file();
    Str s = {0};
    bool ok = read_file(f, &s);
    free(f);
    if (!ok) return false;
    int got = 0;
    for (char *l = s.p, *sv; (l = strtok_r(l, "\n", &sv)); l = NULL) {
        char k[64]; unsigned v;
        if (sscanf(l, " %63s #%6x", k, &v) != 2) continue;
        struct { const char *n; uint32_t *d; } K[] = {{"background", &p->bg}, {"foreground", &p->fg}, {"cursor", &p->accent}, {"color1", &p->red}, {"color2", &p->green}, {"color3", &p->yellow}, {"color4", &p->blue}, {"color5", &p->purple}, {"color6", &p->cyan}};
        for (int i = 0; i < LEN(K); i++) if (!strcmp(k, K[i].n)) { *K[i].d = v; got |= 1 << i; }
    }
    sfree(&s);
    return got == (1 << 9) - 1;
}
const char *theme_name_at(int i) { return i == 0 ? "auto" : i <= LEN(PALS) ? PALS[i - 1].name : NULL; }
bool theme_set(const char *name) {
    Pal p = PALS[0];
    if (!strcmp(name, "auto")) from_desktop(&p);
    else {
        int i = 0;
        while (i < LEN(PALS) && strcmp(PALS[i].name, name)) i++;
        if (i == LEN(PALS)) return false;
        p = PALS[i];
    }
    build(&p);
    snprintf(th.name, sizeof th.name, "%s", name);
    return true;
}

// ── key bindings ── "both" is Insert + Normal + Select
#define ALL 3
static const struct { int mode; const char *k, *a; } DEF[] = {
    // these work in every terminal, however old: Alt+letter, or the Space menu
    {ALL, "A-p", "palette"}, {ALL, "A-f", "grep"}, {INSERT, "A-o", "project-files"}, {INSERT, "A-s", "save-as"}, {ALL, "A-t", "reopen"}, {ALL, "A-l", "select-matches"}, {ALL, "A-c", "comment"}, {ALL, "A-a", "code-action"}, {ALL, "A-r", "replace"}, {ALL, "A-h", "help"}, {ALL, "A-ret", "open-below"},
    // files and tabs
    {ALL, "C-s", "save"}, {ALL, "C-S-s", "save-as"}, {INSERT, "C-x", "cut-or-quit"}, {NORMAL, "C-x", "quit"}, {ALL, "C-q", "close-or-quit"}, {ALL, "C-n", "new"},
    {ALL, "C-p", "files"}, {ALL, "C-S-o", "project-files"}, {ALL, "C-S-p", "palette"}, {ALL, "F1", "help"}, {ALL, "C-S-g", "grep"}, {ALL, "C-e", "explorer"},
    {ALL, "C-o", "buffers"}, {ALL, "C-r", "recent"}, {ALL, "C-,", "config"},
    {ALL, "C-pageup", "prev-tab"}, {ALL, "C-pagedown", "next-tab"}, {ALL, "C-left", "prev-tab"}, {ALL, "C-right", "next-tab"}, {ALL, "C-w", "close"}, {ALL, "C-S-t", "reopen"},
    {ALL, "A-1", "tab 1"}, {ALL, "A-2", "tab 2"}, {ALL, "A-3", "tab 3"}, {ALL, "A-4", "tab 4"}, {ALL, "A-5", "tab 5"}, {ALL, "A-6", "tab 6"}, {ALL, "A-7", "tab 7"}, {ALL, "A-8", "tab 8"}, {ALL, "A-9", "tab 9"},
    {ALL, "C-\\", "vsplit"}, {ALL, "F6", "split-next"},
    // clipboard, undo
    {ALL, "C-a", "select-all"}, {ALL, "C-c", "copy"}, {ALL, "C-v", "paste"}, {ALL, "C-S-v", "paste"}, {ALL, "C-S-c", "copy"}, {ALL, "C-z", "undo"}, {ALL, "C-y", "redo"}, {ALL, "C-S-z", "redo"},
    // nano
    {ALL, "C-k", "cut-line"}, {INSERT, "C-u", "paste"}, {INSERT, "A-u", "undo"}, {INSERT, "A-e", "redo"}, {ALL, "A-g", "goto-prompt"}, {ALL, "A-\\", "top"}, {ALL, "A-/", "bottom"}, {ALL, "A-]", "match-bracket"}, {ALL, "A-x", "set key-bar toggle"},
    {ALL, "F5", "run"}, {ALL, "C-`", "terminal"},
    // find
    {ALL, "C-f", "find"}, {ALL, "C-g", "find"}, {ALL, "C-h", "replace"}, {ALL, "F3", "find-next"}, {ALL, "S-F3", "find-prev"}, {ALL, "C-S-l", "select-matches"}, {ALL, "C-d", "add-next"},
    {ALL, "C-A-up", "add-above"}, {ALL, "C-A-down", "add-below"}, {ALL, "A-S-right", "expand"}, {ALL, "A-S-left", "shrink"},
    // edit
    {ALL, "C-S-f", "format-selection"}, {ALL, "A-S-f", "format"}, {ALL, "C-/", "comment"}, {ALL, "C-]", "indent"}, {ALL, "S-tab", "unindent"}, {INSERT, "tab", "tab"}, {INSERT, "ret", "newline"}, {INSERT, "S-ret", "newline"},
    {ALL, "del", "delete"}, {ALL, "S-del", "cut"}, {ALL, "backspace", "backspace"}, {ALL, "S-backspace", "backspace"}, {ALL, "C-backspace", "delete-word-left"}, {ALL, "A-backspace", "delete-word-left"}, {ALL, "C-del", "delete-word-right"},
    {ALL, "C-S-k", "delete-line"}, {ALL, "C-S-d", "copy-line-down"}, {ALL, "A-up", "move-line-up"}, {ALL, "A-down", "move-line-down"}, {ALL, "A-S-up", "copy-line-up"}, {ALL, "A-S-down", "copy-line-down"},
    {ALL, "C-ret", "open-below"}, {ALL, "C-S-ret", "open-above"},
    // move and select
    {ALL, "left", "left"}, {ALL, "right", "right"}, {ALL, "up", "up"}, {ALL, "down", "down"}, {ALL, "home", "home"}, {ALL, "end", "end"}, {ALL, "pageup", "page-up"}, {ALL, "pagedown", "page-down"},
    {ALL, "S-left", "select left"}, {ALL, "S-right", "select right"}, {ALL, "S-up", "select up"}, {ALL, "S-down", "select down"}, {ALL, "S-home", "select home"}, {ALL, "S-end", "select end"},
    {ALL, "S-pageup", "select page-up"}, {ALL, "S-pagedown", "select page-down"}, {ALL, "C-S-left", "select word-left"}, {ALL, "C-S-right", "select word-right"}, {ALL, "C-S-up", "select para-prev"}, {ALL, "C-S-down", "select para-next"},
    {ALL, "C-S-home", "select top"}, {ALL, "C-S-end", "select bottom"}, {ALL, "C-l", "select-line"},
    {ALL, "A-left", "word-left"}, {ALL, "A-right", "word-right"}, {ALL, "C-up", "para-prev"}, {ALL, "C-down", "para-next"}, {ALL, "C-home", "top"}, {ALL, "C-end", "bottom"}, {ALL, "C-b", "match-bracket"},
    {ALL, "A-,", "jump-back"}, {ALL, "A-.", "jump-forward"},
    // code
    {ALL, "C-space", "complete"}, {ALL, "F2", "rename"}, {ALL, "F12", "definition"}, {ALL, "S-F12", "references"}, {ALL, "C-.", "code-action"}, {ALL, "A-d", "hover"}, {ALL, "C-t", "symbols"},
    {ALL, "F8", "next-diagnostic"}, {ALL, "S-F8", "prev-diagnostic"}, {ALL, "A-j", "next-change"}, {ALL, "A-k", "prev-change"}, {ALL, "A-z", "set soft-wrap toggle"},
    {INSERT, "esc", "escape"},
    // Normal mode (Helix)
    {NORMAL, "esc", "insert-toggle"}, {NORMAL, "i", "insert"}, {NORMAL, "a", "append"}, {NORMAL, "I", "insert-line-start"}, {NORMAL, "A", "insert-line-end"}, {NORMAL, "v", "select-mode"}, {NORMAL, ":", "cmdline"},
    {NORMAL, "ret", "find-next"}, {NORMAL, "S-ret", "find-prev"}, {NORMAL, "n", "find-next"}, {NORMAL, "N", "find-prev"}, {NORMAL, "/", "find"}, {NORMAL, "?", "find"}, {NORMAL, "*", "find-word"},
    {NORMAL, "h", "left"}, {NORMAL, "l", "right"}, {NORMAL, "j", "down"}, {NORMAL, "k", "up"}, {NORMAL, "w", "hx-w"}, {NORMAL, "b", "hx-b"}, {NORMAL, "e", "hx-e"}, {NORMAL, "W", "hx-W"}, {NORMAL, "B", "hx-B"}, {NORMAL, "E", "hx-E"},
    {NORMAL, "f", "find-char"}, {NORMAL, "t", "till-char"}, {NORMAL, "F", "find-char-back"}, {NORMAL, "T", "till-char-back"}, {NORMAL, "G", "goto-line"}, {NORMAL, "C-u", "half-up"}, {NORMAL, "x", "select-line"}, {NORMAL, "X", "line-bounds"},
    {NORMAL, "%", "select-all"}, {NORMAL, "s", "select-regex"}, {NORMAL, "S", "split-regex"}, {NORMAL, "A-s", "split-lines"}, {NORMAL, "C", "add-below"}, {NORMAL, "A-C", "add-above"}, {NORMAL, ",", "keep-primary"}, {NORMAL, ";", "collapse"}, {NORMAL, "A-;", "flip"}, {NORMAL, ")", "next-cursor"}, {NORMAL, "(", "prev-cursor"},
    {NORMAL, "A-o", "expand"}, {NORMAL, "A-i", "shrink"}, {NORMAL, "y", "yank"}, {NORMAL, "C-i", "jump-forward"},
    {NORMAL, "d", "delete"}, {NORMAL, "c", "change"}, {NORMAL, "r", "replace-char"}, {NORMAL, "R", "replace-yank"}, {NORMAL, "p", "paste-after"}, {NORMAL, "P", "paste-before"}, {NORMAL, "o", "open-below"}, {NORMAL, "O", "open-above"}, {NORMAL, "u", "undo"}, {NORMAL, "U", "redo"},
    {NORMAL, "~", "switch-case"}, {NORMAL, "`", "lowercase"}, {NORMAL, "A-`", "uppercase"}, {NORMAL, ">", "indent"}, {NORMAL, "<", "unindent"}, {NORMAL, "=", "format-selection"}, {NORMAL, "J", "join"}, {NORMAL, "|", "pipe-prompt"},
    {NORMAL, "g g", "top"}, {NORMAL, "g e", "bottom"}, {NORMAL, "g h", "line-start"}, {NORMAL, "g l", "end"}, {NORMAL, "g s", "home"}, {NORMAL, "g d", "definition"}, {NORMAL, "g y", "type-definition"}, {NORMAL, "g r", "references"}, {NORMAL, "g i", "implementation"},
    {NORMAL, "g n", "next-tab"}, {NORMAL, "g p", "prev-tab"}, {NORMAL, "g t", "view-top"}, {NORMAL, "g c", "view-middle"}, {NORMAL, "g b", "view-bottom"}, {NORMAL, "g .", "last-edit"}, {NORMAL, "g a", "last-file"},
    {NORMAL, "z z", "center"}, {NORMAL, "z c", "center"}, {NORMAL, "z t", "scroll-top"}, {NORMAL, "z b", "scroll-bottom"},
    {NORMAL, "] d", "next-diagnostic"}, {NORMAL, "[ d", "prev-diagnostic"}, {NORMAL, "] g", "next-change"}, {NORMAL, "[ g", "prev-change"}, {NORMAL, "] p", "para-next"}, {NORMAL, "[ p", "para-prev"},
    {NORMAL, "m m", "match-bracket"}, {NORMAL, "m i", "inside"}, {NORMAL, "m a", "around"}, {NORMAL, "m s", "surround-add"}, {NORMAL, "m r", "surround-replace"}, {NORMAL, "m d", "surround-delete"},
    {NORMAL, "space space", "files"}, {NORMAL, "space f", "files"}, {NORMAL, "space F", "project-files"}, {NORMAL, "space e", "explorer"}, {NORMAL, "space b", "buffers"}, {NORMAL, "space o", "recent"}, {NORMAL, "space /", "grep"}, {NORMAL, "space ?", "palette"},
    {NORMAL, "space s", "symbols"}, {NORMAL, "space S", "workspace-symbols"}, {NORMAL, "space d", "diagnostics"}, {NORMAL, "space k", "hover"}, {NORMAL, "space r", "rename"}, {NORMAL, "space a", "code-action"}, {NORMAL, "space c", "comment"},
    {NORMAL, "space y", "copy"}, {NORMAL, "space p", "paste"}, {NORMAL, "space g", "changed-files"}, {NORMAL, "space t", "themes"}, {NORMAL, "space h", "help"}, {NORMAL, "space u", "reset-change"},
    {NORMAL, "space n", "new"}, {NORMAL, "space x", "close"}, {NORMAL, "space q", "quit"}, {NORMAL, "space .", "last-file"}, {NORMAL, "space v", "vsplit"}, {NORMAL, "space l", "format"}, {NORMAL, "space ,", "config"}, {NORMAL, "space L", "lua-config"}, {NORMAL, "space W", "save-as"}, {NORMAL, "space T", "reopen"}, {NORMAL, "space m", "select-matches"},
    {NORMAL, "space 1", "tab 1"}, {NORMAL, "space 2", "tab 2"}, {NORMAL, "space 3", "tab 3"}, {NORMAL, "space 4", "tab 4"}, {NORMAL, "space 5", "tab 5"}, {NORMAL, "space 6", "tab 6"}, {NORMAL, "space 7", "tab 7"}, {NORMAL, "space 8", "tab 8"}, {NORMAL, "space 9", "tab 9"}, {NORMAL, "space i", "health"}, {NORMAL, "space R", "run"}, {NORMAL, "space ret", "terminal"},
    {NORMAL, "space w v", "vsplit"}, {NORMAL, "space w s", "hsplit"}, {NORMAL, "space w q", "split-close"}, {NORMAL, "space w w", "split-next"}, {NORMAL, "space w h", "focus-left"}, {NORMAL, "space w l", "focus-right"}, {NORMAL, "space w k", "focus-up"}, {NORMAL, "space w j", "focus-down"},
};
void bind_key(int mode, const char *seq, const char *act) {
    if (mode == NORMAL && !strncmp(seq, "space ", 6)) { char *m = xfmt("A-%s", seq); bind_key(INSERT, m, act); bind_key(NORMAL, m, act); free(m); }   // Alt+Space opens the same menu while typing
    Bind b = {.mode = mode};
    char *s = xstrdup(seq);
    for (char *t = s, *sv; b.n < 4 && (t = strtok_r(t, " ", &sv)); t = NULL) if (!key_parse(t, &b.seq[b.n++])) { b.n = 0; break; }
    free(s);
    if (!b.n) return;
    for (int i = 0; i < binds.n; i++) {
        Bind *o = &binds.v[i];
        if (o->mode == mode && o->n == b.n && !memcmp(o->seq, b.seq, sizeof(Key) * (size_t)b.n)) { free(o->act); o->act = xstrdup(act); return; }
    }
    b.act = xstrdup(act);
    vpush(binds, b);
}
void binds_reset(void) {
    for (int i = 0; i < binds.n; i++) free(binds.v[i].act);
    binds.n = 0;
    for (int i = 0; i < LEN(DEF); i++) {
        if (DEF[i].mode == ALL || DEF[i].mode == INSERT) bind_key(INSERT, DEF[i].k, DEF[i].a);
        if (DEF[i].mode == ALL || DEF[i].mode == NORMAL) bind_key(NORMAL, DEF[i].k, DEF[i].a);
    }
}
int bind_find(int mode, const Key *q, int n, const char **act) {
    bool pre = false;
    for (int pass = mode == SELECT ? 0 : 1; pass < 2; pass++) {     // Select mode falls back to Normal
        int m = pass == 0 ? SELECT : mode == SELECT ? NORMAL : mode;
        for (int i = 0; i < binds.n; i++) {
            Bind *b = &binds.v[i];
            if (b->mode != m || b->n < n || memcmp(b->seq, q, sizeof(Key) * (size_t)n)) continue;
            if (b->n == n) { *act = b->act; return 1; }
            pre = true;
        }
    }
    return pre ? 0 : -1;
}

// ── config.toml ──
static struct { char *lang, *key, *val; } lcfg[128];
static int nlcfg;
const char *config_lang(const char *lang, const char *key) {
    for (int i = 0; i < nlcfg; i++) if (!strcmp(lcfg[i].lang, lang) && !strcmp(lcfg[i].key, key)) return lcfg[i].val;
    return NULL;
}
char *config_path(void) { char *d = config_dir(), *p = xfmt("%s/config.toml", d); free(d); return p; }
static const char *ws(const char *s) { while (*s == ' ' || *s == '\t') s++; return s; }
// one quoted or bare token; returns the position after it
static const char *token(const char *s, Str *o) {
    sclear(o); sputs(o, "");
    if (*s == '"' || *s == '\'') {
        char q = *s++;
        while (*s && *s != q) { if (*s == '\\' && q == '"' && s[1]) { s++; sputch(o, *s == 'n' ? '\n' : *s == 't' ? '\t' : *s); s++; } else sputch(o, *s++); }
        return *s ? s + 1 : s;
    }
    while (*s && !strchr(" \t=,]#", *s)) sputch(o, *s++);
    return s;
}
bool config_color(const char *k, uint32_t c) {
    for (int i = 0; i < nover; i++) if (!strcmp(over[i].k, k)) { over[i].v = c; return true; }
    if (nover >= LEN(over)) return false;
    over[nover].k = xstrdup(k); over[nover++].v = c; return true;
}
bool config_lang_set(const char *l, const char *k, const char *v) {
    if (nlcfg >= LEN(lcfg)) return false;
    memmove(lcfg + 1, lcfg, sizeof *lcfg * (size_t)nlcfg++);    // the newest wins
    lcfg[0].lang = xstrdup(l); lcfg[0].key = xstrdup(k); lcfg[0].val = xstrdup(v); return true;
}
static struct timespec stamp[2];
static bool stamps(bool keep) {
    char *p[2] = {config_path(), lua_path()}; bool diff = false;
    for (int i = 0; i < 2; i++) { struct stat st; struct timespec t = {0}; if (!stat(p[i], &st)) t = st.st_mtim; if (t.tv_sec != stamp[i].tv_sec || t.tv_nsec != stamp[i].tv_nsec) diff = true; if (keep) stamp[i] = t; free(p[i]); }
    return diff;
}
bool config_changed(void) { return stamps(false); }
void config_load(void) {
    stamps(true);
    for (int i = 0; i < LEN(SET); i++) set_i(i, SET[i].def);
    for (int i = 0; i < nover; i++) free(over[i].k);
    for (int i = 0; i < nlcfg; i++) { free(lcfg[i].lang); free(lcfg[i].key); free(lcfg[i].val); }
    nover = nlcfg = 0;
    binds_reset();
    free(cfg.theme); cfg.theme = xstrdup("auto");
    char *path = config_path();
    Str f = {0}, k = {0}, v = {0}, item = {0};
    char sec[64] = "editor";
    int ln = 0;
    if (read_file(path, &f) && f.p) for (char *l = f.p, *nx; l; l = nx) {
        nx = strchr(l, '\n'); if (nx) *nx++ = 0;
        ln++;
        const char *s = ws(l);
        if (!*s || *s == '#' || *s == '\r') continue;
        if (*s == '[') { const char *e = strchr(s, ']'); snprintf(sec, sizeof sec, "%.*s", e ? (int)(e - s - 1) : 0, s + 1); continue; }
        s = ws(token(s, &k));
        if (*s != '=') { msg(2, "config.toml:%d: expected key = value", ln); continue; }
        s = ws(s + 1);
        sclear(&v); sputs(&v, "");
        if (*s == '[') { s = ws(s + 1); while (*s && *s != ']') { s = ws(token(s, &item)); if (v.n) sputch(&v, '\n'); sputs(&v, item.p); if (*s == ',') s = ws(s + 1); else if (*s != ']') break; } }
        else token(s, &v);
        bool ok = true;
        if (!strcmp(sec, "editor") || !*sec) {
            if (!strcmp(k.p, "theme")) { free(cfg.theme); cfg.theme = xstrdup(v.p); } else ok = config_set(k.p, v.p);
        } else if (!strcmp(sec, "colors")) {
            unsigned c;
            if ((ok = nover < LEN(over) && sscanf(v.p, "#%6x", &c) == 1)) { over[nover].k = xstrdup(k.p); over[nover++].v = c; }
        } else if (!strncmp(sec, "keys.", 5)) {
            int m = !strcmp(sec + 5, "insert") ? INSERT : !strcmp(sec + 5, "normal") ? NORMAL : !strcmp(sec + 5, "select") ? SELECT : ALL;
            Key t; char first[32]; snprintf(first, sizeof first, "%.*s", (int)strcspn(k.p, " "), k.p);
            ok = key_parse(first, &t);
            if (m == ALL) { bind_key(INSERT, k.p, v.p); bind_key(NORMAL, k.p, v.p); } else bind_key(m, k.p, v.p);
        } else if (!strncmp(sec, "language.", 9)) {
            if ((ok = nlcfg < LEN(lcfg))) { lcfg[nlcfg].lang = xstrdup(sec + 9); lcfg[nlcfg].key = xstrdup(k.p); lcfg[nlcfg++].val = xstrdup(v.p); }
        } else ok = false;
        if (!ok) msg(2, "config.toml:%d: don't understand \"%s\"", ln, k.p);
    }
    if (!theme_set(cfg.theme)) { msg(2, "config.toml: no theme called \"%s\"", cfg.theme); theme_set("auto"); }
    lua_start();
    free(path); sfree(&f); sfree(&k); sfree(&v); sfree(&item);
}
void config_write_default(const char *path) {
    mkdirs(path);
    FILE *f = fopen(path, "wx");
    if (!f) return;
    fputs("# hyprcode settings. Saved changes apply right away. Every line is optional: these are the defaults.\n"
          "# Keys, commands and languages: see the README, or press F1 in the editor.\n\n"
          "[editor]\n"
          "# auto = follow the hyprminimal theme. Or: charcoal hygge spruce fjord tokyo onedark catppuccin gruvbox nord rosepine black light\n"
          "theme = \"auto\"\n", f);
    for (int i = 0; i < LEN(SET); i++) {
        char b[64];
        if (SET[i].t == S_BOOL) snprintf(b, sizeof b, "%s = %s", SET[i].name, SET[i].def ? "true" : "false"); else snprintf(b, sizeof b, "%s = %d", SET[i].name, SET[i].def);
        fprintf(f, "%-30s # %s\n", b, SET[i].help);
    }
    fputs("\n# [colors]                     # change single colours of the theme\n"
          "# bg = \"#181818\"               # bg fg panel line selection border strong muted faint accent red orange yellow green cyan blue purple\n"
          "\n# [keys.all]                   # Insert + Normal; or [keys.insert] / [keys.normal] / [keys.select]\n"
          "# \"C-S-x\" = \"delete-line\"       # C- Ctrl, S- Shift, A- Alt\n"
          "# \"space x\" = [\"save\", \"close\"] # key sequences and lists of commands work too\n"
          "\n# [language.python]\n"
          "# lsp = \"pyright-langserver --stdio\"\n"
          "# formatter = \"ruff format -\"    # reads stdin, writes stdout; % = file name\n"
          "# indent = 4\n", f);
    fclose(f);
}

void config_save_theme(const char *name) {          // rewrite just the theme line, keep the rest as it is
    char *p = config_path();
    if (access(p, F_OK)) config_write_default(p);
    Str s = {0}, o = {0};
    bool done = false;
    if (read_file(p, &s)) {
        for (char *l = s.p; l && *l;) {
            char *e = strchr(l, '\n'); size_t n = e ? (size_t)(e - l) + 1 : strlen(l);
            const char *q = ws(l);
            if (!done && !strncmp(q, "theme", 5) && *ws(q + 5) == '=') { sfmt(&o, "theme = \"%s\"\n", name); done = true; }
            else if (!done && *q == '[' && strncmp(q, "[editor]", 8)) { Str t = {0}; sfmt(&t, "theme = \"%s\"\n\n", name); sins(&o, 0, t.p, t.n); sfree(&t); done = true; sput(&o, l, n); }
            else sput(&o, l, n);
            l += n;
        }
        if (!done) sfmt(&o, "theme = \"%s\"\n", name);
        FILE *f = fopen(p, "w");
        if (f) { fwrite(o.p, 1, o.n, f); fclose(f); }
    }
    sfree(&s); sfree(&o); free(p);
}

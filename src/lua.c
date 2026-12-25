// init.lua: the user's own code. liblua is opened only when that file exists, so nobody else pays for it.
#include "hc.h"
#include <dlfcn.h>
#include <limits.h>

typedef struct lua_State lua_State;
typedef int (*lua_CFunction)(lua_State *);
typedef intptr_t lua_KContext;
#define TNIL 0
#define TBOOL 1
#define TNUM 3
#define TSTR 4
#define TTABLE 5
#define TFUNC 6
// the slice of the Lua 5.4/5.5 API in use; no headers needed to build
#define API(X) \
    X(lua_State *, luaL_newstate, (void)) X(void, lua_close, (lua_State *)) X(int, lua_gettop, (lua_State *)) X(void, lua_settop, (lua_State *, int)) \
    X(int, lua_type, (lua_State *, int)) X(int, lua_toboolean, (lua_State *, int)) X(const char *, lua_tolstring, (lua_State *, int, size_t *)) X(double, lua_tonumberx, (lua_State *, int, int *)) \
    X(void, lua_pushnil, (lua_State *)) X(void, lua_pushinteger, (lua_State *, long long)) X(const char *, lua_pushlstring, (lua_State *, const char *, size_t)) X(const char *, lua_pushstring, (lua_State *, const char *)) \
    X(void, lua_pushboolean, (lua_State *, int)) X(void, lua_pushcclosure, (lua_State *, lua_CFunction, int)) X(void, lua_pushvalue, (lua_State *, int)) \
    X(void, lua_createtable, (lua_State *, int, int)) X(void, lua_setfield, (lua_State *, int, const char *)) X(int, lua_getfield, (lua_State *, int, const char *)) X(void, lua_setglobal, (lua_State *, const char *)) X(int, lua_getglobal, (lua_State *, const char *)) \
    X(void, lua_rawseti, (lua_State *, int, long long)) X(int, lua_rawgeti, (lua_State *, int, long long)) X(int, lua_next, (lua_State *, int)) X(int, lua_setmetatable, (lua_State *, int)) \
    X(int, lua_pcallk, (lua_State *, int, int, int, lua_KContext, void *)) X(int, luaL_loadfilex, (lua_State *, const char *, const char *)) X(int, luaL_loadbufferx, (lua_State *, const char *, size_t, const char *, const char *)) \
    X(int, luaL_ref, (lua_State *, int)) X(void, luaL_unref, (lua_State *, int, int)) X(int, luaL_error, (lua_State *, const char *, ...)) X(const char *, luaL_checklstring, (lua_State *, int, size_t *)) \
    X(const char *, luaL_optlstring, (lua_State *, int, const char *, size_t *)) X(long long, luaL_checkinteger, (lua_State *, int)) X(long long, luaL_optinteger, (lua_State *, int, long long)) X(void, luaL_checktype, (lua_State *, int, int)) \
    X(const char *, luaL_tolstring, (lua_State *, int, size_t *)) X(void, lua_sethook, (lua_State *, void (*)(lua_State *, void *), int, int))
#define DECL(r, n, a) static r (*n) a;
API(DECL)
#define str(L, i) luaL_checklstring(L, i, NULL)
#define pop(L, n) lua_settop(L, -(n) - 1)

static void (*openlibs)(lua_State *, int, int), (*openlibs54)(lua_State *);
static lua_State *L;
static int REG, depth, gen, fuel;
static bool want_reload;
static Buf *ctx, *undo_b;                           // buffer being saved; buffer with an open undo step
typedef struct { char ev[12]; int ref; } Hook;
typedef struct { int64_t at; int ref; } Timer;
typedef struct { char *k, *v; } Pair;
static VEC(Hook) hooks;
static VEC(Timer) timers;
static VEC(Cmd) cmds;
static VEC(int) cref;                               // the function behind each command
static VEC(Pair) ftypes;
static int statref, inref, askref, pickref;

static Buf *cur(void) { if (ctx) return ctx; if (!ed.v) luaL_error(L, "no file is open yet; put this in hc.on(\"start\", function() ... end)"); return ed.v->b; }
static void edit(Buf *b, size_t p, size_t del, const char *s, size_t n) {
    if (b->readonly) luaL_error(L, "this file is read-only");
    if (undo_b != b) { if (undo_b && buf_alive(undo_b)) undo_end(undo_b, NULL); undo_begin(b, NULL, U_OTHER); undo_b = b; }
    buf_replace(b, p, del, s, n);
}
static void limit(lua_State *l, void *ar) { (void)ar; if (--fuel < 0) luaL_error(l, "stopped: it ran for too long"); }
// calls the function under its n arguments; false on error
static bool call(int n, int res) {
    if (!depth++) { fuel = 200; undo_b = NULL; }
    bool ok = !lua_pcallk(L, n, res, 0, 0, NULL);
    if (!ok) { const char *e = lua_tolstring(L, -1, NULL), *s = e ? strstr(e, "init.lua:") : NULL; msg(3, "%s", s ? s : e ? e : "Lua error"); pop(L, 1); }
    if (!--depth && undo_b) { if (buf_alive(undo_b)) undo_end(undo_b, NULL); undo_b = NULL; if (ed.v) { sels_norm(ed.v); view_fix(ed.v); } }
    ed.dirty = true;
    return ok;
}
static void unref(int *r) { if (*r) luaL_unref(L, REG, *r); *r = 0; }
static int ref(int i) { luaL_checktype(L, i, TFUNC); lua_pushvalue(L, i); return luaL_ref(L, REG); }
static void field(const char *k, char *o, size_t n) { size_t i = 0; for (; k[i] && i + 1 < n; i++) o[i] = k[i] == '_' ? '-' : k[i]; o[i] = 0; }

// ── settings, keys, commands ──
static int set_kv(lua_State *l, int ki, int vi) {
    char k[64], t[32]; field(str(l, ki), k, sizeof k); const char *v;
    if (lua_type(l, vi) == TBOOL) v = lua_toboolean(l, vi) ? "true" : "false";
    else if (lua_type(l, vi) == TNUM) { snprintf(t, sizeof t, "%.0f", lua_tonumberx(l, vi, NULL)); v = t; }
    else v = str(l, vi);
    if (!config_set(k, v)) luaL_error(l, "can't set %s to %s", k, v);
    return 0;
}
static int l_set(lua_State *l) { return set_kv(l, 1, 2); }
static int l_optset(lua_State *l) { return set_kv(l, 2, 3); }
typedef struct { const char *k; char v[32]; bool ok; } Want;
static void got(const char *n, const char *v, void *u) { Want *w = u; if (!strcmp(n, w->k)) { snprintf(w->v, sizeof w->v, "%s", v); w->ok = true; } }
static int l_optget(lua_State *l) {
    char k[64]; field(str(l, 2), k, sizeof k); Want w = {.k = k}; config_each(got, &w);
    if (!strcmp(k, "theme")) lua_pushstring(l, cfg.theme); else if (!w.ok) luaL_error(l, "no setting called %s", k);
    else if (isdigit((unsigned char)*w.v)) lua_pushinteger(l, atoi(w.v)); else lua_pushboolean(l, !strcmp(w.v, "true"));
    return 1;
}
static void add_cmd(const char *name, const char *desc, int r, int flags) {
    for (int i = 0; i < cmds.n; i++) if (!strcmp(cmds.v[i].name, name)) { free((char *)cmds.v[i].desc); cmds.v[i].desc = xstrdup(desc); unref(&cref.v[i]); cref.v[i] = r; return; }
    Cmd c = {xstrdup(name), xstrdup(desc), NULL, flags}; vpush(cmds, c); vpush(cref, r);
}
static int l_command(lua_State *l) {                // hc.command("name", fn, "what it does")
    const char *n = str(l, 1); if (!*n || strpbrk(n, " \n")) luaL_error(l, "a command name is one word");
    add_cmd(n, luaL_optlstring(l, 3, "", NULL), ref(2), 0); return 0;
}
static int l_map(lua_State *l) {                    // hc.map("normal", "space x", "save" or fn, "what it does")
    static int n; const char *m = str(l, 1), *k = str(l, 2), *a; char nm[24], one[32]; Key t;
    for (const char *s = k; *s;) { size_t z = strcspn(s, " "); snprintf(one, sizeof one, "%.*s", (int)z, s); if (!key_parse(one, &t)) luaL_error(l, "no key called %s", one); s += z; while (*s == ' ') s++; }
    if (lua_type(l, 3) == TFUNC) { snprintf(nm, sizeof nm, "lua:%d", ++n); add_cmd(nm, luaL_optlstring(l, 4, "Lua", NULL), ref(3), C_HIDE); a = nm; } else a = str(l, 3);
    bool all = !strcmp(m, "all"); int mode = !strcmp(m, "insert") ? INSERT : !strcmp(m, "normal") ? NORMAL : !strcmp(m, "select") ? SELECT : -1;
    if (all) { bind_key(INSERT, k, a); bind_key(NORMAL, k, a); } else if (mode < 0) luaL_error(l, "mode is all, insert, normal or select"); else bind_key(mode, k, a);
    return 0;
}
static int l_run(lua_State *l) { const char *s = str(l, 1); cur(); run_cmdline(s); return 0; }
static int l_on(lua_State *l) {
    static const char *E[] = {"start", "open", "save", "saved", "change", "mode", "key", "quit", "focus", "blur"};
    const char *e = str(l, 1); bool ok = false; for (int i = 0; i < LEN(E); i++) ok |= !strcmp(e, E[i]);
    if (!ok) luaL_error(l, "no event called %s", e);
    Hook h = {.ref = ref(2)}; snprintf(h.ev, sizeof h.ev, "%s", e); vpush(hooks, h); return 0;
}
static int l_theme(lua_State *l) { const char *n = str(l, 1); if (!config_set("theme", n)) luaL_error(l, "no theme called %s", n); return 0; }
static int l_color(lua_State *l) {                  // hc.color{ accent = "#d7729f" }
    luaL_checktype(l, 1, TTABLE);
    for (lua_pushnil(l); lua_next(l, 1); pop(l, 1)) { const char *v = lua_type(l, -2) == TSTR ? lua_tolstring(l, -1, NULL) : NULL; unsigned c; if (!v || sscanf(v, "#%6x", &c) != 1 || !config_color(lua_tolstring(l, -2, NULL), c)) luaL_error(l, "colors look like accent = \"#d7729f\""); }
    theme_set(cfg.theme); return 0;
}
static int l_lang(lua_State *l) {                   // hc.lang("python", { lsp = "ruff server", formatter = "ruff format -", files = "py SConstruct" })
    const char *n = str(l, 1); luaL_checktype(l, 2, TTABLE);
    for (lua_pushnil(l); lua_next(l, 2); pop(l, 1)) {
        if (lua_type(l, -2) != TSTR) continue;
        lua_pushvalue(l, -1); const char *k = lua_tolstring(l, -3, NULL), *v = lua_type(l, -1) == TBOOL ? "none" : lua_tolstring(l, -1, NULL);
        if (v && !strcmp(k, "files")) { Pair p = {xstrdup(v), xstrdup(n)}; vpush(ftypes, p); } else if (!v || !config_lang_set(n, k, v)) luaL_error(l, "bad value for %s", k);
        pop(l, 1);
    }
    return 0;
}

// ── text ── lines and columns count from 1, like the status line
static size_t at(Buf *b, long long line, long long col) {
    int n = tx_lines(&b->t), i = (int)CLAMP(line < 0 ? n + 1 + line : line, 1, n) - 1;
    size_t p = tx_bol(&b->t, i), e = tx_eol(&b->t, i); while (col-- > 1 && p < e) p = tx_next(&b->t, p);
    return p;
}
static void push(lua_State *l, Buf *b, size_t a, size_t z) { Str w = {0}; lua_pushlstring(l, tx_ptr(&b->t, a, z - a, &w), z - a); sfree(&w); }
static View *view(void) { cur(); return ed.v; }
static int l_text(lua_State *l) { Buf *b = cur(); push(l, b, 0, tx_len(&b->t)); return 1; }
static int l_settext(lua_State *l) {                // only what differs is touched, so cursors stay put
    size_t n; const char *s = luaL_checklstring(l, 1, &n); Buf *b = cur(); size_t len = tx_len(&b->t), a = 0, z = 0;
    while (a < n && a < len && s[a] == tx_at(&b->t, a)) a++;
    while (a && (s[a] & 0xC0) == 0x80) a--;
    while (z < n - a && z < len - a && s[n - 1 - z] == tx_at(&b->t, len - 1 - z)) z++;
    while (z && (s[n - z] & 0xC0) == 0x80) z--;
    if (a + z < n || a + z < len) edit(b, a, len - a - z, s + a, n - a - z);
    return 0;
}
static int lineno(lua_State *l, int i, Buf *b) { long long d = ed.v && ed.v->b == b ? tx_line(&b->t, cur_pos(b, psel(ed.v))) + 1 : 1, k = luaL_optinteger(l, i, d); int n = tx_lines(&b->t); return (int)(k < 0 ? n + k : k - 1); }
static int l_line(lua_State *l) { Buf *b = cur(); int i = lineno(l, 1, b); if (i < 0 || i >= tx_lines(&b->t)) return 0; push(l, b, tx_bol(&b->t, i), tx_eol(&b->t, i)); return 1; }
static int l_setline(lua_State *l) { size_t n; Buf *b = cur(); int i = lineno(l, 1, b); const char *s = luaL_checklstring(l, 2, &n); if (i < 0 || i >= tx_lines(&b->t)) luaL_error(l, "no line %d", i + 1); size_t a = tx_bol(&b->t, i); edit(b, a, tx_eol(&b->t, i) - a, s, n); return 0; }
static int l_lines(lua_State *l) { lua_pushinteger(l, tx_lines(&cur()->t)); return 1; }
static int l_selection(lua_State *l) { View *v = view(); Sel *s = psel(v); push(l, v->b, sfrom(s), sto(s)); return 1; }
static int l_insert(lua_State *l) {                 // replaces every selection, or types at every cursor
    size_t n; const char *s = luaL_checklstring(l, 1, &n); View *v = view(); sels_norm(v);
    for (int i = v->s.n - 1; i >= 0; i--) { size_t a = sfrom(&v->s.v[i]), d = sto(&v->s.v[i]) - a; edit(v->b, a, d, s, n); v->s.v[i].a = v->s.v[i].h = a + n; }
    return 0;
}
static int l_cursor(lua_State *l) {
    View *v = view(); size_t p = cur_pos(v->b, psel(v)); int i = tx_line(&v->b->t, p), c = 1;
    for (size_t q = tx_bol(&v->b->t, i); q < p; q = tx_next(&v->b->t, q)) c++;
    lua_pushinteger(l, i + 1); lua_pushinteger(l, c); return 2;
}
static int l_go(lua_State *l) { View *v = view(); size_t p = at(v->b, luaL_checkinteger(l, 1), luaL_optinteger(l, 2, 1)); goto_pos(p, p); return 0; }
static int l_select(lua_State *l) { View *v = view(); sel_single(v, at(v->b, luaL_checkinteger(l, 1), luaL_checkinteger(l, 2)), at(v->b, luaL_checkinteger(l, 3), luaL_checkinteger(l, 4))); return 0; }
static int l_word(lua_State *l) { View *v = view(); size_t p = cur_pos(v->b, psel(v)); push(l, v->b, word_start(v->b, p), word_end(v->b, p)); return 1; }
static int l_path(lua_State *l) { Buf *b = cur(); if (!b->path) return 0; lua_pushstring(l, b->path); return 1; }
static int l_language(lua_State *l) { lua_pushstring(l, cur()->lang->name); return 1; }
static int l_modified(lua_State *l) { lua_pushboolean(l, buf_modified(cur())); return 1; }
static int l_files(lua_State *l) { lua_createtable(l, 0, 0); int n = 0; for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i]->path) { lua_pushstring(l, ed.bufs.v[i]->path); lua_rawseti(l, -2, ++n); } return 1; }
static int l_open(lua_State *l) { cur(); const char *p = str(l, 1); long long n = luaL_optinteger(l, 2, 0); char *f = abspath(p); if (n > 0) open_at(f, (int)n - 1, 0); else open_path(f); free(f); return 0; }
static int l_mode(lua_State *l) {
    static const char *M[] = {"insert", "normal", "select"};
    if (lua_gettop(l)) { const char *m = str(l, 1); view(); for (int i = 0; i < 3; i++) if (!strcmp(m, M[i])) set_mode(i == 0 ? INSERT : i == 1 ? NORMAL : SELECT); }
    lua_pushstring(l, M[ed.mode == INSERT ? 0 : ed.mode == NORMAL ? 1 : 2]); return 1;
}

// ── screen ──
static int l_msg(lua_State *l) { static const char *K[] = {"info", "ok", "warn", "error"}; const char *k = luaL_optlstring(l, 2, "info", NULL); int n = 0; for (int i = 0; i < 4; i++) if (!strcmp(k, K[i])) n = i; msg(n, "%s", luaL_tolstring(l, 1, NULL)); return 0; }
static int l_popup(lua_State *l) { View *v = view(); popup_show(str(l, 1), true, cur_pos(v->b, psel(v))); return 0; }
static int l_status(lua_State *l) { unref(&statref); if (lua_type(l, 1) == TFUNC) statref = ref(1); return 0; }
static void take(int *r) { lua_rawgeti(L, REG, *r); unref(r); }
static void in_done(const char *z) { if (!L || !inref) return; take(&inref); lua_pushstring(L, z); call(1, 0); }
static int l_input(lua_State *l) { cur(); int r = ref(3); unref(&inref); inref = r; prompt_open(str(l, 1), luaL_optlstring(l, 2, "", NULL), in_done, NULL, NULL); return 0; }
static void ask_done(char c) { if (!L || !askref) return; take(&askref); lua_pushboolean(L, c == 'y'); call(1, 0); }
static int l_ask(lua_State *l) { static char q[300]; cur(); int r = ref(2); unref(&askref); askref = r; snprintf(q, sizeof q, "%.250s  y yes  n no", str(l, 1)); ask(q, "yn", ask_done); return 0; }
void lua_picked(const char *text, int i) { if (!L || !pickref) return; take(&pickref); lua_pushstring(L, text); lua_pushinteger(L, i); call(2, 0); }
static int l_pick(lua_State *l) {                   // hc.pick("title", {"a", "b"}, function(item, index) end)
    cur(); luaL_checktype(l, 2, TTABLE); int r = ref(3); unref(&pickref); pickref = r;
    picker_open(PK_LUA, str(l, 1), ed.cwd);
    for (int i = 1; lua_rawgeti(l, 2, i) != TNIL; i++) { const char *s = lua_tolstring(l, -1, NULL); PkItem it = {.text = xstrdup(s ? s : "?"), .line = -1, .tag = i}; picker_add(it); pop(l, 1); }
    picker_done(); return 0;
}

// ── system ──
typedef struct { int ref, gen; } ShJob;
static void sh_done(int st, Str *o, Str *e, void *u) {
    ShJob *j = u; if (L && j->gen == gen && j->ref) { lua_rawgeti(L, REG, j->ref); luaL_unref(L, REG, j->ref); lua_pushlstring(L, o->p ? o->p : "", o->n); lua_pushinteger(L, st); lua_pushlstring(L, e->p ? e->p : "", e->n); call(3, 0); }
    free(j);
}
static int l_sh(lua_State *l) {                     // with a function: runs beside you. Without: waits and returns the output
    const char *c = str(l, 1); char *av[] = {"sh", "-c", (char *)c, NULL};
    if (lua_type(l, 2) == TFUNC) { ShJob *j = xmalloc(sizeof *j); *j = (ShJob){ref(2), gen}; job_run(av, ed.cwd, NULL, 0, sh_done, j); return 0; }
    size_t n; const char *in = luaL_optlstring(l, 2, "", &n); Str o = {0}; bool ok = job_sync(av, ed.cwd, in, n, &o, 10000);
    lua_pushlstring(l, o.p ? o.p : "", o.n); lua_pushboolean(l, ok); sfree(&o); return 2;
}
static int l_term(lua_State *l) { cur(); char *av[] = {"sh", "-c", (char *)str(l, 1), NULL}; lua_pushinteger(l, run_fg(av, -1, false, NULL, true)); return 1; }
static int l_clipboard(lua_State *l) { size_t n; const char *s = luaL_checklstring(l, 1, &n); clip_set(s, n); return 0; }
static int l_after(lua_State *l) { long long ms = luaL_checkinteger(l, 1); Timer t = {now_ms() + CLAMP(ms, 1, 86400000), ref(2)}; vpush(timers, t); beat(t.at); return 0; }
static int l_cwd(lua_State *l) { lua_pushstring(l, ed.cwd); return 1; }

static const struct { const char *n; lua_CFunction f; } FN[] = {
    {"set", l_set}, {"map", l_map}, {"command", l_command}, {"run", l_run}, {"on", l_on}, {"theme", l_theme}, {"color", l_color}, {"lang", l_lang},
    {"text", l_text}, {"set_text", l_settext}, {"line", l_line}, {"set_line", l_setline}, {"lines", l_lines}, {"selection", l_selection}, {"insert", l_insert}, {"cursor", l_cursor}, {"go", l_go}, {"select", l_select}, {"word", l_word},
    {"path", l_path}, {"language", l_language}, {"modified", l_modified}, {"files", l_files}, {"open", l_open}, {"mode", l_mode}, {"cwd", l_cwd},
    {"msg", l_msg}, {"popup", l_popup}, {"status", l_status}, {"input", l_input}, {"ask", l_ask}, {"pick", l_pick},
    {"sh", l_sh}, {"term", l_term}, {"clipboard", l_clipboard}, {"after", l_after},
};

// ── life ──
char *lua_path(void) { char *d = config_dir(), *p = xfmt("%s/init.lua", d); free(d); return p; }
static bool lib(void) {
    static int st; if (st) return st > 0;
    st = -1; void *h = NULL; static const char *N[] = {"liblua.so.5.5", "liblua.so.5.4", "liblua5.4.so.0", "liblua5.4.so"};
    for (int i = 0; i < LEN(N) && !h; i++) h = dlopen(N[i], RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
#define LOAD(r, n, a) if (!(*(void **)&n = dlsym(h, #n))) return false;
    API(LOAD)
    REG = dlsym(h, "luaL_openselectedlibs") ? -(INT_MAX / 2 + 1000) : -1001000;
    *(void **)&openlibs = dlsym(h, "luaL_openselectedlibs"); *(void **)&openlibs54 = dlsym(h, "luaL_openlibs");
    if (!openlibs && !openlibs54) return false;
    st = 1; return true;
}
void lua_stop(void) {
    if (!L) return;
    lua_close(L); L = NULL; gen++;
    for (int i = 0; i < cmds.n; i++) { free((char *)cmds.v[i].name); free((char *)cmds.v[i].desc); }
    for (int i = 0; i < ftypes.n; i++) { free(ftypes.v[i].k); free(ftypes.v[i].v); }
    cmds.n = cref.n = hooks.n = timers.n = ftypes.n = 0; statref = inref = askref = pickref = 0;
}
void lua_start(void) {                              // called at the end of config_load
    if (depth) { want_reload = true; return; }      // a running script changed the settings: finish it first
    lua_stop();
    char *p = lua_path();
    if (access(p, R_OK)) { free(p); return; }
    if (!lib()) { msg(2, "init.lua needs Lua: sudo pacman -S lua"); free(p); return; }
    L = luaL_newstate(); if (!L) { free(p); return; }
    if (openlibs) openlibs(L, ~0, 0); else openlibs54(L);
    lua_sethook(L, limit, 8, 1000000);
    lua_createtable(L, 0, LEN(FN));
    for (int i = 0; i < LEN(FN); i++) { lua_pushcclosure(L, FN[i].f, 0); lua_setfield(L, -2, FN[i].n); }
    lua_createtable(L, 0, 0); lua_createtable(L, 0, 2);
    lua_pushcclosure(L, l_optset, 0); lua_setfield(L, -2, "__newindex"); lua_pushcclosure(L, l_optget, 0); lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2); lua_setfield(L, -2, "opt");
    lua_setglobal(L, "hc");
    // require("x") finds ~/.config/hyprcode/lua/x.lua; print shows a message
    char *d = config_dir(), *boot = xfmt("package.path='%s/lua/?.lua;'..package.path; print=function(...) local t={...} for i=1,select('#',...) do t[i]=tostring(t[i]) end hc.msg(table.concat(t,'  ')) end", d);
    if (luaL_loadbufferx(L, boot, strlen(boot), "=boot", NULL)) pop(L, 1); else call(0, 0);
    free(d); free(boot);
    if (luaL_loadfilex(L, p, NULL)) { const char *e = lua_tolstring(L, -1, NULL), *s = e ? strstr(e, "init.lua:") : NULL; msg(3, "%s", s ? s : e ? e : "init.lua has an error"); pop(L, 1); } else call(0, 0);
    free(p);
}
// runs the hooks for an event; true if one of them returned true
static bool fire(const char *ev, const char *a) {
    bool r = false; int top = L ? lua_gettop(L) : 0;
    for (int i = 0; L && i < hooks.n; i++) if (!strcmp(hooks.v[i].ev, ev)) { lua_rawgeti(L, REG, hooks.v[i].ref); if (a) lua_pushstring(L, a); if (call(a != NULL, 1)) r |= lua_toboolean(L, -1); lua_settop(L, top); }
    return r;
}
bool lua_event(const char *ev, Buf *b) {
    if (!L || !hooks.n) return false;
    Buf *old = ctx; ctx = b; bool r = fire(ev, b ? b->path : NULL); ctx = old; return r;
}
bool lua_key(Key k) {
    if (!L || depth) return false;
    bool any = false; for (int i = 0; i < hooks.n; i++) any |= !strcmp(hooks.v[i].ev, "key");
    if (!any) return false;
    char n[40], o[48]; key_name(k, n, sizeof n); snprintf(o, sizeof o, "%s", n);
    return fire("key", o);
}
void lua_pulse(void) {                              // before each frame: what changed since the last one?
    if (want_reload && !depth) { want_reload = false; config_load(); }
    if (!L || !hooks.n || depth || !ed.v) return;
    static int mode = -1; static Buf *lb; static uint64_t lv; Buf *b = ed.v->b;
    if (!b->lua_seen) { b->lua_seen = true; if (b->path) fire("open", b->path); }
    if (!ed.v) return;
    b = ed.v->b;
    if (b == lb && b->ver != lv) fire("change", b->path);
    lb = b = ed.v->b; lv = b->ver;
    if (mode != (int)ed.mode) { bool first = mode < 0; mode = (int)ed.mode; if (!first) fire("mode", ed.mode == INSERT ? "insert" : ed.mode == NORMAL ? "normal" : "select"); }
}
void lua_tick(int64_t now) {
    int g = gen;
    for (int i = 0; L && g == gen && i < timers.n;) { Timer t = timers.v[i]; if (t.at > now) { beat(t.at); i++; continue; } vdel(timers, i); lua_rawgeti(L, REG, t.ref); luaL_unref(L, REG, t.ref); call(0, 0); i = 0; }
}
const char *lua_status(void) {
    static char s[80]; if (!L || !statref || depth) return NULL;
    lua_rawgeti(L, REG, statref); bool d = ed.dirty;
    if (!call(0, 1)) { unref(&statref); return NULL; }
    ed.dirty = d; const char *z = lua_tolstring(L, -1, NULL); snprintf(s, sizeof s, "%s", z ? z : ""); pop(L, 1); return s;
}
void lua_cmd(int i, const char *arg) { if (!L || i < 0 || i >= cmds.n) return; lua_rawgeti(L, REG, cref.v[i]); lua_pushstring(L, arg); call(1, 0); }
void lua_eval(const char *code) {                   // :lua 1 + 1
    if (!L) { msg(2, "Make an init.lua first (:lua-config)"); return; }
    char *e = xfmt("return %s", code); int r = luaL_loadbufferx(L, e, strlen(e), "=lua", NULL); free(e);
    if (r) { pop(L, 1); r = luaL_loadbufferx(L, code, strlen(code), "=lua", NULL); }
    if (r) { msg(3, "%s", lua_tolstring(L, -1, NULL)); pop(L, 1); return; }
    if (call(0, 1)) { if (lua_type(L, -1) != TNIL) { msg(0, "%s", luaL_tolstring(L, -1, NULL)); pop(L, 1); } pop(L, 1); }
}
int cmd_count(void) { return NCMDS + cmds.n; }
const Cmd *cmd_at(int i) { return i < NCMDS ? &CMDS[i] : &cmds.v[i - NCMDS]; }
int lua_cmd_index(const Cmd *c) { return c >= cmds.v && c < cmds.v + cmds.n ? (int)(c - cmds.v) : -1; }
const char *lua_filetype(const char *base) {
    const char *dot = strrchr(base, '.');
    for (int i = ftypes.n - 1; i >= 0; i--) { size_t n; for (const char *s = ftypes.v[i].k; *s; s += n) { while (*s == ' ') s++; n = strcspn(s, " "); if (n && ((strlen(base) == n && !strncmp(s, base, n)) || (dot && strlen(dot + 1) == n && !strncmp(s, dot + 1, n)))) return ftypes.v[i].v; } }
    return NULL;
}
void lua_write_default(const char *p) {
    static const char T[] =
        "-- Your code. Runs when hyprcode starts and again each time you save it.\n"
        "-- Everything it can do: LUA.md in the hyprcode folder.\n\n"
        "-- hc.opt.relative_numbers = false\n"
        "-- hc.color{ accent = \"#d7729f\" }\n\n"
        "-- A key that runs a command, and one that runs your function:\n"
        "-- hc.map(\"all\", \"C-j\", \"join\")\n"
        "-- hc.map(\"normal\", \"space j\", function() hc.msg(\"line \" .. hc.cursor()) end, \"Where am I\")\n\n"
        "-- Your own command, in the palette and after \":\"\n"
        "-- hc.command(\"date\", function() hc.insert(os.date(\"%Y-%m-%d\")) end, \"Insert the date\")\n\n"
        "-- Something that happens by itself:\n"
        "-- hc.on(\"saved\", function(path) if path:match(\"waybar\") then hc.sh(\"pkill -SIGUSR2 waybar\", function() end) end end)\n";
    if (mkdirs(p) && access(p, F_OK)) { FILE *f = fopen(p, "we"); if (f) { fputs(T, f); fclose(f); } }
}

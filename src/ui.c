// Prompt, find bar, questions, popups, completion, key hints.
#include "hc.h"

static enum { O_NONE, O_PROMPT, O_ASK, O_FIND, O_HELP } ov;

// ── one-line editor ──
void line_set(Line *l, const char *z) { sclear(&l->s); sputs(&l->s, z); l->c = l->s.n; l->all = l->s.n > 0; }
void line_paste(Line *l, const char *s, size_t n) {
    if (l->all) { sclear(&l->s); l->c = 0; l->all = false; }
    Str t = {0}; for (size_t i = 0; i < n && s[i] != '\n'; i++) if ((unsigned char)s[i] >= 32) sputch(&t, s[i]);
    if (t.n) { if (!l->s.p) sputs(&l->s, ""); sins(&l->s, l->c, t.p, t.n); l->c += t.n; }
    sfree(&t);
}
static size_t lprev(Line *l, size_t p) { if (p) do p--; while (p && ((unsigned char)l->s.p[p] & 0xC0) == 0x80); return p; }
static size_t lnext(Line *l, size_t p) { if (p < l->s.n) do p++; while (p < l->s.n && ((unsigned char)l->s.p[p] & 0xC0) == 0x80); return p; }
static size_t lword(Line *l, size_t p) { while (p && !isword((unsigned char)l->s.p[p - 1])) p--; while (p && isword((unsigned char)l->s.p[p - 1])) p--; return p; }
bool line_key(Line *l, Key k) {
    if (!l->s.p) sputs(&l->s, "");
    bool all = l->all; l->all = false;
    if (k.k < K_BASE && k.k >= 32 && !(k.m & ~MOD_S)) { char z[4]; int n = u8enc(k.k, z); l->all = all; line_paste(l, z, (size_t)n); return true; }
    if (k.k == K_BS || k.k == K_DEL) {
        if (all) { sclear(&l->s); l->c = 0; return true; }
        if (k.k == K_DEL) { sdel(&l->s, l->c, lnext(l, l->c) - l->c); return true; }
        size_t p = k.m & (MOD_C | MOD_A) ? lword(l, l->c) : lprev(l, l->c); sdel(&l->s, p, l->c - p); l->c = p; return true;
    }
    if (k.k == K_LEFT) { l->c = k.m & (MOD_C | MOD_A) ? lword(l, l->c) : lprev(l, l->c); return true; }
    if (k.k == K_RIGHT) { l->c = lnext(l, l->c); return true; }
    if (k.k == K_HOME) { l->c = 0; return true; }
    if (k.k == K_END) { l->c = l->s.n; return true; }
    if (k.m == MOD_C && k.k == 'a') { l->all = l->s.n > 0; return true; }
    if (k.m == MOD_C && k.k == 'u') { sdel(&l->s, 0, l->c); l->c = 0; return true; }
    if (k.m == MOD_C && k.k == 'v') {
        Str o = {0}; l->all = all;
        if (clip_get(&o)) line_paste(l, o.p, o.n);
        else if (ed.clip.n) line_paste(l, ed.clip.p, ed.clip.n);
        sfree(&o); return true;
    }
    l->all = all;
    return false;
}
int line_draw(Line *l, int y, int x, int w, Style st) {
    int c = strwidth(l->s.p ? l->s.p : "", (int)l->c), skip = 0; size_t i = 0;
    while (c - skip >= w - 1 && i < l->s.n) { int k; i += (size_t)cluster(l->s.p + i, l->s.n - i, &k); skip += k; }
    fill(y, x, 1, w, st);
    if (l->all) st.bg = th.sel;
    text(y, x, w, l->s.p ? l->s.p + i : "", (int)(l->s.n - i), st);
    return x + c - skip;
}

// ── prompt and command line ──
static Line pr;
static char prl[64];
static PromptFn pdone, pchange, pcancel;
static bool iscmd;
static VEC(char *) sug;
static int sugi, sugat;                             // selected suggestion; where it goes in the line
static VEC(char *) chist; static int chi;
static void prompt_set(const char *label, const char *init, PromptFn d, PromptFn c, PromptFn x) {
    ov = O_PROMPT; snprintf(prl, sizeof prl, "%s", label); line_set(&pr, init); pdone = d; pchange = c; pcancel = x; iscmd = false; ed.dirty = true;
}
void prompt_open(const char *label, const char *init, PromptFn d, PromptFn c, PromptFn x) { prompt_set(label, init, d, c, x); }
static void sug_add(const char *s, const char *pre, size_t n, bool sub) { if (sug.n < 200 && (!strncasecmp(s, pre, n) || (sub && n && strcasestr(s, pre)))) vpush(sug, xstrdup(s)); }
static void set_name(const char *n, const char *v, void *u) { (void)v; sug_add(n, u, strlen(u), true); }
static int strcmpp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
#include <dirent.h>
static void suggest(void) {
    for (int i = 0; i < sug.n; i++) free(sug.v[i]);
    sug.n = 0; sugi = -1; sugat = 0;
    if (!iscmd) return;
    char *s = pr.s.p, *sp = strchr(s, ' ');
    if (!sp) {
        size_t n = strlen(s);
        for (int p = 0; p < 2; p++) for (int i = 0; i < cmd_count(); i++) if (!(cmd_at(i)->flags & C_HIDE) && *cmd_at(i)->desc) { bool pre = !strncmp(cmd_at(i)->name, s, n); if (p == 0 ? pre : !pre && n && strstr(cmd_at(i)->name, s)) sug_add(cmd_at(i)->name, "", 0, false); }
        return;
    }
    char cmd[32]; snprintf(cmd, sizeof cmd, "%.*s", (int)(sp - s), s);
    const Cmd *c = cmd_find(cmd); const char *arg = sp + 1; sugat = (int)(arg - s);
    if (!c) return;
    if (!strcmp(c->name, "theme")) { const char *t; for (int i = 0; (t = theme_name_at(i)); i++) sug_add(t, arg, strlen(arg), true); }
    else if (!strcmp(c->name, "set")) config_each(set_name, (void *)arg);
    else if (!strcmp(c->name, "language")) { for (int i = 0; i < NLANGS; i++) sug_add(LANGS[i].name, arg, strlen(arg), true); }
    else if (!strcmp(c->name, "open") || !strcmp(c->name, "new") || !strcmp(c->name, "save-as") || !strcmp(c->name, "cd") || !strcmp(c->name, "vsplit") || !strcmp(c->name, "hsplit") || !strcmp(c->name, "explorer") || !strcmp(c->name, "save")) {
        const char *sl = strrchr(arg, '/'); char *d = sl ? xstrndup(arg, (size_t)(sl - arg) + 1) : xstrdup(""), *full = abspath(*d ? d : ".");
        const char *b = sl ? sl + 1 : arg; DIR *dp = opendir(full); struct dirent *e;
        while (dp && (e = readdir(dp)) && sug.n < 200) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && (*b == '.' || e->d_name[0] != '.') && !strncasecmp(e->d_name, b, strlen(b))) vpush(sug, xfmt("%s%s%s", d, e->d_name, e->d_type == DT_DIR ? "/" : ""));
        if (dp) closedir(dp);
        if (sug.n) qsort(sug.v, (size_t)sug.n, sizeof *sug.v, strcmpp);
        free(d); free(full);
    }
}
static void cmd_done(const char *z) {
    if (!*z) return;
    if (!chist.n || strcmp(chist.v[chist.n - 1], z)) vpush(chist, xstrdup(z));
    run_cmdline(z);
}
void cmdline_open(const char *init) { prompt_set(":", init, cmd_done, NULL, NULL); pr.all = false; iscmd = true; chi = chist.n; suggest(); }
static void prompt_key(Key k) {
    if (k.k == K_ESC || (k.m == MOD_C && k.k == 'c')) { ov = O_NONE; if (pcancel) pcancel(""); return; }
    if (k.k == K_RET) { ov = O_NONE; char *z = xstrdup(pr.s.p); PromptFn f = pdone; f(z); free(z); return; }
    if (iscmd && sug.n && (k.k == K_TAB || (sugi >= 0 && (k.k == K_UP || k.k == K_DOWN)))) {
        sugi = k.k == K_UP || (k.m & MOD_S) ? (sugi <= 0 ? sug.n - 1 : sugi - 1) : (sugi + 1) % sug.n;
        sdel(&pr.s, (size_t)sugat, pr.s.n); sputs(&pr.s, sug.v[sugi]); pr.c = pr.s.n; pr.all = false;
        if (sug.n == 1) { if (!sugat) { sputch(&pr.s, ' '); pr.c++; } suggest(); }
        return;
    }
    if (iscmd && (k.k == K_UP || k.k == K_DOWN)) { int n = chi + (k.k == K_UP ? -1 : 1); if (n >= 0 && n <= chist.n) { chi = n; line_set(&pr, n < chist.n ? chist.v[n] : ""); pr.all = false; suggest(); } return; }
    if (iscmd && k.k == K_BS && !pr.s.n) { ov = O_NONE; return; }
    if (line_key(&pr, k)) { suggest(); if (pchange) pchange(pr.s.p); }
}

// ── question ──
static const char *askq, *askk; static void (*askf)(char);
void ask(const char *q, const char *keys, void (*fn)(char)) { ov = O_ASK; askq = q; askk = keys; askf = fn; ed.dirty = true; }

// ── find and replace ──
static Line ff, fr;
static bool repl, infr;
static size_t forig, forig_a; static int fcount, fcur; static bool fmore;
static void find_apply(bool jump) {
    free(ed.find); ed.find = xstrdup(ff.s.p ? ff.s.p : ""); ed.find_hl = true;
    fcount = fcur = 0; fmore = false; *ed.msg = 0;
    if (!*ed.find) { sel_single(ed.v, forig_a, forig); sels_norm(ed.v); return; }
    char err[120] = ""; Re *r = re_new(ed.find, ed.findf, err, sizeof err);
    if (!r) { msg(3, "%s", err); return; }
    re_free(r);
    static Sels m;
    if (tx_len(&ed.v->b->t) < (size_t)64 << 20) { search_all(0, tx_len(&ed.v->b->t), &m, 100000); fmore = m.n == 100000; }
    else m.n = 0, fmore = true;
    fcount = m.n;
    size_t from = jump ? MIN(forig_a, forig) : sfrom(psel(ed.v)); int hit = -1;
    int lo = 0, hi = m.n; while (lo < hi) { int k = (lo + hi) / 2; if (m.v[k].a < from) lo = k + 1; else hi = k; }
    if (m.n) hit = lo < m.n ? lo : 0;
    if (hit >= 0 && jump) { sel_single(ed.v, m.v[hit].a, m.v[hit].h); fcur = hit + 1; }
    else if (hit >= 0 && m.v[hit].a == from) fcur = hit + 1;
    else if (jump && !fmore) { sel_single(ed.v, forig_a, forig); sels_norm(ed.v); }
}
void find_open(bool r) {
    View *v = ed.v; Sel *s = psel(v);
    if (ov != O_FIND) { forig = s->h; forig_a = s->a; }
    size_t n = sto(s) - sfrom(s); Text *t = &v->b->t;
    if (ov != O_FIND) {
        if (n > (ed.mode == INSERT ? 0u : 1u) && n < 500 && tx_line(t, sfrom(s)) == tx_line(t, sto(s))) { char z[512]; tx_copy(t, sfrom(s), n, z); z[n] = 0; line_set(&ff, z); ed.findf &= ~(unsigned)SF_REGEX; }
        else if (ff.s.n) ff.all = true;
        ed.findf &= ~(unsigned)SF_WORD;
    }
    if (r && !repl && ov == O_FIND) infr = true; else infr = false;
    ov = O_FIND; repl = r;
    if (v->s.n > 1) sel_single(v, s->a, s->h);
    if (ff.s.n) find_apply(true); else fcount = 0;
    ed.dirty = true;
}
static void replace_one(void) {
    View *v = ed.v; Re *r = re_new(ed.find ? ed.find : "", ed.findf, NULL, 0);
    if (!r) return;
    Text *t = &v->b->t; const char *s = tx_all(t); size_t a, b, at = sfrom(psel(v));
    if (re_exec(r, s, tx_len(t), at, &a, &b) && a == at && b == sto(psel(v)) && b > a) {
        Str o = {0}; re_subst(r, s, tx_len(t), a, fr.s.p ? fr.s.p : "", ed.findf & SF_REGEX, &o);
        undo_begin(v->b, v, U_OTHER); edit_view = v; buf_replace(v->b, a, b - a, o.n ? o.p : "", o.n); edit_view = NULL;
        sel_single(v, a + o.n, a + o.n); undo_end(v->b, v); sfree(&o);
        forig = forig_a = psel(v)->h;
    }
    re_free(r);
    search_next(1, false); find_apply(false);
}
static void replace_all(void) {
    View *v = ed.v; Text *t = &v->b->t; Re *r = re_new(ed.find ? ed.find : "", ed.findf, NULL, 0);
    if (!r) return;
    size_t n = tx_len(t), p = 0, a, b; char *s = xstrndup(tx_all(t), n); Sels m = {0};
    while (re_exec(r, s, n, p, &a, &b)) { if (b > a) { Sel x = {a, b, -1}; vpush(m, x); p = b; } else p = b + 1; }
    undo_begin(v->b, v, U_OTHER); Str o = {0};
    for (int i = m.n - 1; i >= 0; i--) { sclear(&o); if (!re_subst(r, s, n, m.v[i].a, fr.s.p ? fr.s.p : "", ed.findf & SF_REGEX, &o)) { msg(3, "Replacement isn't valid"); break; } buf_replace(v->b, m.v[i].a, m.v[i].h - m.v[i].a, o.n ? o.p : "", o.n); }
    sels_norm(v); undo_end(v->b, v);
    int k = m.n; free(s); sfree(&o); vfree(m); re_free(r);
    forig = forig_a = psel(v)->h; find_apply(false);
    if (ed.msgk != 3 || !*ed.msg) msg(1, "Replaced %d", k);
}
static void find_key(Key k) {
    if (k.k == K_ESC || (k.m == MOD_C && k.k == 'c')) { ov = O_NONE; *ed.msg = 0; if (ed.mode == INSERT && !ff.s.n) ed.find_hl = false; return; }
    if (k.m == MOD_A && (k.k == 'c' || k.k == 'r' || k.k == 'w')) { ed.findf ^= k.k == 'c' ? SF_CASE : k.k == 'r' ? SF_REGEX : SF_WORD; find_apply(true); return; }
    if ((k.m == (MOD_C | MOD_S) && k.k == 'l') || (k.k == K_RET && k.m == MOD_A)) { ov = O_NONE; run_action("select-matches", false); return; }
    if (repl && ((k.k == K_RET && k.m == MOD_C) || (k.m == MOD_A && k.k == 'a'))) { replace_all(); return; }
    if (k.k == K_TAB) { if (repl) infr = !infr; else if (!cfg.normal_ro || ed.mode == INSERT) repl = infr = true; return; }
    if (k.m == MOD_C && (k.k == 'h' || k.k == 'f' || k.k == 'g')) { repl = k.k == 'h' ? !repl : repl; infr = repl && k.k == 'h'; if (k.k != 'h') ff.all = true; return; }
    if (k.k == K_RET && infr) { replace_one(); return; }
    int d = k.k == K_RET || k.k == K_F1 + 2 ? (k.m & MOD_S ? -1 : 1) : k.k == K_DOWN ? 1 : k.k == K_UP ? -1 : 0;
    if (d) { ff.all = false; if (ed.find && *ed.find) { search_next(d, false); size_t p = psel(ed.v)->h; Sel q = *psel(ed.v); find_apply(false); sel_single(ed.v, q.a, q.h); (void)p; forig = forig_a = sfrom(&q); } return; }
    if (line_key(infr ? &fr : &ff, k) && !infr) find_apply(true);
}
static void find_draw(void) {
    int y = ROWS - 1 - repl; Style b = {th.muted, th.panel, 0, 0}, in = {th.strong, th.line, 0, 0}, on = {th.accent, th.panel, 0, AT_BOLD}, lb = {th.on_accent, th.accent, 0, AT_BOLD};
    fill(y, 0, 1 + repl, COLS, b);
    text(y, 0, 9, repl ? " find    " : " find ", -1, lb);
    int x = repl ? 10 : 7, w = CLAMP(COLS / 2, 10, 60), cx = line_draw(&ff, y, x, w, in), cy = y; char c[40] = "";
    if (ff.s.n) { if (!fcount && !fmore) snprintf(c, sizeof c, "no match"); else if (fcur) snprintf(c, sizeof c, "%d/%d%s", fcur, fcount, fmore ? "+" : ""); else snprintf(c, sizeof c, "%d%s", fcount, fmore ? "+" : ""); }
    int q = x + w + 2;
    q += text(y, q, COLS - q, c, -1, (Style){!fcount && !fmore ? th.red : th.fg, th.panel, 0, 0}) + 2;
    static const struct { const char *l; unsigned f; } O[] = {{"Alt+C case", SF_CASE}, {"Alt+W word", SF_WORD}, {"Alt+R regex", SF_REGEX}};
    for (int i = 0; i < 3; i++) if (q + 12 < COLS) q += text(y, q, COLS - q, O[i].l, -1, ed.findf & O[i].f ? on : b) + 2;
    if (ed.msgk == 3 && *ed.msg) text(y, q, COLS - q, ed.msg, -1, (Style){th.red, th.panel, 0, 0});
    if (repl) { text(y + 1, 0, 9, " replace ", -1, lb); int rx = line_draw(&fr, y + 1, x, w, in); if (infr) { cx = rx; cy = y + 1; } text(y + 1, x + w + 2, COLS - x - w - 2, ed.msgk == 1 ? ed.msg : "Enter one  Alt+A all  Tab switch", -1, ed.msgk == 1 ? on : b); }
    else if (q + 24 < COLS) text(y, q, COLS - q, "Tab replace", -1, b);
    term_cursor(cy, cx, 6);
}

// ── hover popup and signature ──
static Str pop; static size_t popat; static bool popmd, popon; static int popscroll;
static Str sg; static int sga, sgb; static bool sgon; static int sgline;
void popup_show(const char *t, bool md, size_t p) { sclear(&pop); sputs(&pop, t); popmd = md; popat = p; popon = true; popscroll = 0; ed.dirty = true; }
void popup_close(void) { popon = false; }
void sigs_show(const char *l, int a, int b) { sgon = l != NULL; if (!l) return; sclear(&sg); sputs(&sg, l); sga = a; sgb = b; sgline = tx_line(&ed.v->b->t, psel(ed.v)->h); ed.dirty = true; }
static void sig_draw(void) {
    int y, x; Text *t = &ed.v->b->t; size_t p = psel(ed.v)->h;
    if (ed.mode != INSERT || tx_line(t, p) != sgline) { sgon = false; return; }
    if (!screen_pos(ed.v, p, &y, &x)) return;
    int n = (int)strcspn(sg.p, "\n"), w = MIN(strwidth(sg.p, n) + 2, COLS); y = y > 1 ? y - 1 : y + 1; x = MIN(x, COLS - w);
    Style s = {th.muted, th.panel, 0, 0}; fill(y, x, 1, w, s);
    int k = text(y, x + 1, w - 1, sg.p, MIN(sga, n), s);
    if (sgb > sga && sgb <= n) { k += text(y, x + 1 + k, w - 1 - k, sg.p + sga, sgb - sga, (Style){th.accent, th.panel, 0, AT_BOLD}); text(y, x + 1 + k, w - 1 - k, sg.p + sgb, n - sgb, s); }
}
static void pop_draw(void) {
    int y, x; if (!screen_pos(ed.v, popat, &y, &x)) return;
    static uint8_t tk[4096]; static Lang *md; if (!md) md = lang_named("markdown", 8);
    int W = MIN(COLS - 4, 84), rows = 0, wide = 0, maxh = MAX(3, ROWS / 2); LexState st = {0, 0};
    for (int pass = 0, by = 0, bx = 0, h = 0; pass < 2; pass++) {
        st = (LexState){0, 0};
        if (pass) {
            wide = MIN(wide, W); popscroll = CLAMP(popscroll, 0, MAX(0, rows - maxh)); h = MIN(rows, maxh) + 2; bx = MIN(x, COLS - wide - 4); by = y + 1 + h <= ROWS - 1 ? y + 1 : MAX(0, y - h);
            frame(by, bx, h, wide + 4, (Style){th.border, th.panel, 0, 0}, (Style){th.fg, th.panel, 0, 0}, NULL);
        }
        int r = 0; bool was = false;
        for (const char *l = pop.p; *l;) {
            const char *e = strchrnul(l, '\n'); int n = (int)MIN(e - l, 4000);
            bool fence = popmd && (!strncmp(l, "```", 3) || !strncmp(l, "---", 3));
            if (popmd) st = lex_line(md, l, n, st, tk); else memset(tk, 0, (size_t)n);
            if (!fence && !(n == 0 && (was || !r))) {
                int col = 0, i = 0, brk = -1, start = 0;
                do {                                // word wrap
                    int cw = 0, g = 0; col = 0; brk = -1; start = i;
                    while (i < n) { g = cluster(l + i, (size_t)(n - i), &cw); if (col + cw > W) break; col += cw; i += g; if (l[i - 1] == ' ') brk = i; }
                    if (i < n && brk > start) i = brk;
                    if (!pass) wide = MAX(wide, strwidth(l + start, i - start));
                    else if (r >= popscroll && r - popscroll < h - 2) { int c = 0; for (int q = start; q < i;) { int z = cluster(l + q, (size_t)(n - q), &cw); Style s = th.tok[tk[q]]; s.bg = th.panel; put(by + 1 + r - popscroll, bx + 2 + c, (unsigned char)l[q] < 32 ? " " : l + q, (unsigned char)l[q] < 32 ? 1 : z, cw, s); c += cw; q += z; } }
                    r++;
                } while (i < n);
                was = n == 0;
            }
            l = *e ? e + 1 : e;
        }
        rows = r;
    }
}

// ── completion ──
static VEC(CItem) ci; static VEC(int) cx; static VEC(Arena) carena; static Arena cwords;
static size_t cstart, creq; static int csel, ctop; static bool con, cmoved, cman, chave;
static char cdoc[1200];
static void cclear(void) { ci.n = 0; cx.n = 0; for (int i = 0; i < carena.n; i++) afree(&carena.v[i]); carena.n = 0; afree(&cwords); cdoc[0] = 0; }
bool compl_active(void) { return con; }
void compl_close(void) { con = false; chave = false; ed.due_complete = 0; cclear(); }
void compl_take(Arena a) { vpush(carena, a); }
void compl_begin(size_t s) { cclear(); cstart = s; creq = psel(ed.v)->h; csel = ctop = 0; cmoved = false; chave = true; }
void compl_add(CItem it) { vpush(ci, it); }
static int fuzzy(const char *s, const char *q, int n) { // higher is better, -1 no match
    if (!n) return 0;
    if (!strncmp(s, q, (size_t)n)) return 3000 - (int)MIN(strlen(s), 500);
    if (!strncasecmp(s, q, (size_t)n)) return 2000 - (int)MIN(strlen(s), 500);
    int k = 0, sc = 1000, last = -1;
    if (tolower((unsigned char)s[0]) != tolower((unsigned char)q[0]) && *s != '_' && *s != '.') sc -= 200;
    for (int i = 0; s[i] && k < n; i++) if (tolower((unsigned char)s[i]) == tolower((unsigned char)q[k])) { bool edge = i == 0 || !isalnum((unsigned char)s[i - 1]) || (isupper((unsigned char)s[i]) && islower((unsigned char)s[i - 1])); if (last != i - 1 && !edge) sc -= 60; sc -= i - last - 1; last = i; k++; }
    return k == n && sc > 500 ? sc : -1;
}
static int ccmp(const void *a, const void *b) { const CItem *x = &ci.v[*(const int *)a], *y = &ci.v[*(const int *)b]; if (x->lsp != y->lsp) return y->lsp - x->lsp; return x->score != y->score ? y->score - x->score : *(const int *)a - *(const int *)b; }
static void cask_doc(void) { cdoc[0] = 0; if (con && cx.n && ci.v[cx.v[csel]].lsp && ci.v[cx.v[csel]].raw) lsp_resolve(ci.v[cx.v[csel]].raw); }
void compl_show(void) {
    View *v = ed.v; size_t p = psel(v)->h; cx.n = 0;
    if (ed.mode != INSERT || p < cstart || p - cstart > 100) { compl_close(); return; }
    char q[128]; int n = (int)(p - cstart); tx_copy(&v->b->t, cstart, (size_t)n, q); q[n] = 0;
    for (int i = 0; i < ci.n; i++) { ci.v[i].score = fuzzy(ci.v[i].filter, q, n); if (ci.v[i].score >= 0) vpush(cx, i); }
    if (cx.n) qsort(cx.v, (size_t)cx.n, sizeof(int), ccmp);
    if (!cx.n || (cx.n == 1 && !cman && !strcmp(ci.v[cx.v[0]].ins, q))) { con = false; if (cman && !cx.n) msg(0, "No suggestions"); cman = false; ed.dirty = true; return; }
    con = true; csel = ctop = 0; cmoved = false; ed.dirty = true;
    cask_doc();
}
void compl_doc(const char *label, const char *detail, const char *doc) { if (con && cx.n && !strcmp(ci.v[cx.v[csel]].label, label)) { snprintf(cdoc, sizeof cdoc, "%s%s%s", detail ? detail : "", detail && doc ? "\n\n" : "", doc ? doc : ""); ed.dirty = true; } }

static unsigned *wset; static int wcap, wn;
static void words_from(Buf *b, size_t lo, size_t hi, const char *q, int qn, size_t skip) {
    static Str tmp; const char *s = tx_ptr(&b->t, lo, hi - lo, &tmp); size_t n = hi - lo;
    char c0 = (char)tolower((unsigned char)q[0]);
    for (size_t i = 0; i < n && wn < 3000;) {
        if (!isword((unsigned char)s[i])) { i++; continue; }
        size_t a = i; while (i < n && isword((unsigned char)s[i])) i++;
        size_t k = i - a;
        if (k < 3 || (int)k <= qn || k > 80 || isdigit((unsigned char)s[a]) || lo + a == skip || (qn && tolower((unsigned char)s[a]) != c0)) continue;
        unsigned h = 2166136261u; for (size_t j = a; j < i; j++) h = (h ^ (unsigned char)s[j]) * 16777619u;
        if (!h) h = 1;
        unsigned x = h & (unsigned)(wcap - 1); while (wset[x] && wset[x] != h) x = (x + 1) & (unsigned)(wcap - 1);
        if (wset[x]) continue;
        wset[x] = h; wn++;
        char *z = aalloc(&cwords, k + 1); memcpy(z, s + a, k); z[k] = 0;
        CItem it = {.label = z, .ins = z, .filter = z, .detail = ""}; vpush(ci, it);
    }
}
static void add_words(void) {
    View *v = ed.v; Buf *b = v->b; size_t p = psel(v)->h, n = tx_len(&b->t); char q[128]; int qn = (int)MIN(p - cstart, 127);
    tx_copy(&b->t, cstart, (size_t)qn, q); q[qn] = 0;
    wcap = 8192; wn = 0; wset = xcalloc((size_t)wcap, sizeof *wset);
    words_from(b, p > 200000 ? p - 200000 : 0, MIN(n, p + 200000), q, qn, cstart);
    for (int i = 0; i < ed.bufs.n && i < 20; i++) if (ed.bufs.v[i] != b && ed.bufs.v[i]->lang == b->lang) words_from(ed.bufs.v[i], 0, MIN(tx_len(&ed.bufs.v[i]->t), 100000), q, qn, SIZE_MAX);
    const char *L[] = {b->lang->kw, b->lang->ctl, b->lang->types, b->lang->consts};
    Buf fake = {0};
    for (int i = 0; i < 4; i++) if (L[i]) { size_t k = strlen(L[i]); tx_init(&fake.t, xstrdup(L[i]), k, k + 1); words_from(&fake, 0, k, q, qn, SIZE_MAX); tx_free(&fake.t); }
    free(wset); wset = NULL;
}
void compl_trigger(bool manual) {
    ed.due_complete = 0; cman = manual;
    if (ed.mode != INSERT || !ed.v) return;
    size_t p = psel(ed.v)->h, s = word_start(ed.v->b, p);
    compl_begin(s);
    if (lsp_request(L_COMPLETE, "")) return;        // its answer shows the popup
    if (p == s && !manual) { compl_close(); return; }
    add_words(); compl_show();
}
void compl_typed(void) {
    Buf *b = ed.v->b; size_t p = psel(ed.v)->h; char c = p ? (char)tx_at(&b->t, p - 1) : 0;
    if (sgon && (c == ')' || c == ';')) sgon = false;
    if (lsp_trigger(b, c, true)) lsp_request(L_SIG, "");
    if (con || chave) {
        if (p >= cstart && word_start(b, p) <= cstart && p - cstart > 0 && ci.n) { compl_show(); if (con) return; }
        else compl_close();
    }
    if (!cfg.auto_complete || !c) return;
    bool trig = lsp_trigger(b, c, false), prose = !strcmp(b->lang->name, "text") || !strcmp(b->lang->name, "markdown") || !strcmp(b->lang->name, "diff");
    size_t s = word_start(b, p);
    if (trig || (!prose && isword((unsigned char)c) && !isdigit(tx_at(&b->t, s)) && p - s >= (b->srv ? 1u : 2u))) beat(ed.due_complete = now_ms() + cfg.complete_delay);
}
typedef struct { size_t back, fwd; const char *s; size_t n; bool snip; int c0, c1; } Acc;
static void acc_fn(Buf *b, Sel *s, int i, const void *c) { (void)i; const Acc *a = c; size_t lo = s->h - MIN(a->back, s->h); buf_replace(b, lo, a->back + a->fwd, a->s, a->n); s->a = s->h = lo + a->n; if (a->snip) { s->a = lo + (size_t)a->c0; s->h = lo + (size_t)a->c1; } }
static void compl_accept(void) {
    CItem it = ci.v[cx.v[csel]]; View *v = ed.v; size_t p = psel(v)->h, st = it.range ? it.a : cstart; char *raw = it.lsp && it.raw ? xstrdup(it.raw) : NULL;
    Acc a = {p > st ? p - st : 0, it.range && it.b > creq ? it.b - creq : 0, it.ins, strlen(it.ins), it.snip, it.c0, it.c1};
    undo_begin(v->b, v, U_OTHER); edit_view = v; ptrdiff_t d = 0;
    for (int i = 0; i < v->s.n; i++) { Sel s = v->s.v[i]; s.h = (size_t)((ptrdiff_t)s.h + d); size_t n = tx_len(&v->b->t); acc_fn(v->b, &s, i, &a); d += (ptrdiff_t)tx_len(&v->b->t) - (ptrdiff_t)n; s.goal = -1; v->s.v[i] = s; }
    edit_view = NULL; sels_norm(v); undo_end(v->b, v);
    compl_close();
    if (raw) { lsp_apply_extra(raw); free(raw); }
    view_fix(v);
}
static bool compl_key(Key k) {
    if (k.k == K_ESC) { compl_close(); return true; }
    if ((k.k == K_DOWN || k.k == K_UP || k.k == K_PGDN || k.k == K_PGUP) && !k.m) { int d = k.k == K_DOWN ? 1 : k.k == K_UP ? -1 : k.k == K_PGDN ? 8 : -8; csel = abs(d) == 1 ? (csel + d + cx.n) % cx.n : CLAMP(csel + d, 0, cx.n - 1); cmoved = true; cask_doc(); return true; }
    if (k.k == K_TAB && !k.m) { compl_accept(); return true; }
    if (k.k == K_RET && !k.m && (cmoved || ci.v[cx.v[csel]].lsp)) { compl_accept(); return true; }
    return false;
}
static void compl_draw(void) {
    int y, x; if (!screen_pos(ed.v, cstart, &y, &x)) return;
    int h = MIN(cx.n, 9), w = 12, dw = 0;
    if (csel < ctop) ctop = csel;
    if (csel >= ctop + h) ctop = csel - h + 1;
    for (int i = ctop; i < ctop + h; i++) { CItem *c = &ci.v[cx.v[i]]; w = MAX(w, strwidth(c->label, (int)strlen(c->label))); dw = MAX(dw, (int)MIN(strlen(c->detail ? c->detail : ""), 30)); }
    w = MIN(w, 50); w += dw ? dw + 4 : 2;
    int ty = y + 1 + h <= ROWS - 1 ? y + 1 : y - h; x = CLAMP(x - 1, 0, MAX(0, COLS - w));
    static const char *K = " tmfcFvcIMPuve ksfrFEcsEoT";
    for (int i = 0; i < h; i++) {
        CItem *c = &ci.v[cx.v[ctop + i]]; bool on = ctop + i == csel; Style s = {on ? th.strong : th.fg, on ? th.sel : th.panel, 0, 0};
        fill(ty + i, x, 1, w, s);
        int k = text(ty + i, x + 1, w - 2, c->label, -1, s);
        s.fg = on ? th.fg : th.faint;
        if (dw && c->detail) { int l = (int)MIN(strlen(c->detail), 30); if (k + l + 3 < w) text(ty + i, x + w - l - 1, l, c->detail, l, s); }
        (void)K;
    }
    const char *doc = cdoc[0] ? cdoc : ci.v[cx.v[csel]].doc;
    if (doc && *doc) {
        int dx = x + w, pw = MIN(COLS - dx, 60), r = 0;
        if (pw < 24) { pw = MIN(x, 60); dx = x - pw; }
        if (pw >= 24) for (const char *l = doc; *l && r < 12 && ty + r < ROWS - 1;) {
            int n = (int)strcspn(l, "\n"), i = 0;
            if (strncmp(l, "```", 3) && (n || r)) do { int cw, g, c = 0, st = i, br = -1; while (i < n) { g = cluster(l + i, (size_t)(n - i), &cw); if (c + cw > pw - 2) break; c += cw; i += g; if (l[i - 1] == ' ') br = i; } if (i < n && br > st) i = br; if (ty + r >= ROWS - 1) break; fill(ty + r, dx, 1, pw, (Style){th.muted, th.line, 0, 0}); text(ty + r, dx + 1, pw - 1, l + st, i - st, (Style){th.muted, th.line, 0, 0}); r++; } while (i < n && r < 12);
            l += n; if (*l) l++;
        }
    }
}

// ── key hints after a prefix key ──
static const char *act_desc(const char *a) {
    static char t[96]; char nm[64]; size_t n = strcspn(a, " \n"); snprintf(nm, sizeof nm, "%.*s", (int)n, a);
    const Cmd *c = cmd_find(nm); snprintf(t, sizeof t, "%s", c && *c->desc ? c->desc : a);
    char *p = strchr(t, '('); if (p && p > t) p[-1] = 0;
    return t;
}
void whichkey_draw(void) {
    if (!ed.npend) return;
    int m = ed.mode == SELECT ? NORMAL : ed.mode; struct { char k[24]; char d[60]; } it[64]; int n = 0, w = 0, kw = 0;
    for (int i = 0; i < binds.n && n < 64; i++) {
        Bind *b = &binds.v[i];
        if (b->mode != m || b->n <= ed.npend || memcmp(b->seq, ed.pend, sizeof(Key) * (size_t)ed.npend)) continue;
        const Cmd *c = NULL; char nm[64]; snprintf(nm, sizeof nm, "%.*s", (int)strcspn(b->act, " \n"), b->act); c = cmd_find(nm);
        if (c && (c->flags & C_EDIT) && cfg.normal_ro && ed.mode != INSERT) continue;
        uint32_t kk = b->seq[ed.npend].k; bool tab1 = !strcmp(b->act, "tab 1");
        if ((!strncmp(b->act, "tab ", 4) && !tab1) || (kk == ' ' && !strcmp(b->act, "files"))) continue;     // said once is enough
        key_name(b->seq[ed.npend], it[n].k, sizeof it[n].k); if (tab1) strcpy(it[n].k, "1-9");
        if (b->n > ed.npend + 1) { bool dup = false; for (int j = 0; j < n; j++) if (!strcmp(it[j].k, it[n].k)) dup = true; if (dup) continue; snprintf(it[n].d, 60, kk == 'w' ? "Splits..." : "More..."); } else snprintf(it[n].d, 60, "%.59s", tab1 ? "Go to tab" : act_desc(b->act));
        kw = MAX(kw, strwidth(it[n].k, (int)strlen(it[n].k))); w = MAX(w, (int)strlen(it[n].d)); n++;
    }
    if (!n) return;
    int cw = kw + w + 4, rows = MIN(n > 12 && COLS > 2 * cw + 6 ? (n + 1) / 2 : n, MAX(3, ROWS - 6)), cols = MIN((n + rows - 1) / rows, MAX(1, (COLS - 4) / cw)); w = cols * cw + 2; int y = MAX(0, (ROWS - 3 - rows) / 2), x = MAX(0, (COLS - w) / 2);   // centred above the status line
    frame(y, x, rows + 2, w, (Style){th.border, th.panel, 0, 0}, (Style){th.fg, th.panel, 0, 0}, NULL);
    for (int i = 0; i < n && i / rows < cols; i++) { int cy = y + 1 + i % rows, bx = x + 2 + i / rows * cw; text(cy, bx, kw, it[i].k, -1, (Style){th.accent, th.panel, 0, AT_BOLD}); text(cy, bx + kw + 2, w, it[i].d, -1, (Style){th.fg, th.panel, 0, 0}); }
    term_cursor(-1, 0, 2);                          // the text cursor would shine through the menu
}

// ── help ──
void help_open(void) { ov = O_HELP; ed.dirty = true; }
static void help_draw(void) {
    static const char *H[] = {
        "#Files", "Ctrl+S|save", "Ctrl+P|find file", "Alt+F|search in all files", "Ctrl+E|explorer", "Ctrl+O|open files", "Ctrl+R|recent files", "Ctrl+Left/Right|previous / next tab", "Ctrl+Q|close tab, quit on the last", "Ctrl+X|cut, or quit", "Alt+P|every command", "Alt+T|reopen closed tab",
        "#Edit", "Ctrl+C / V|copy / paste", "Ctrl+Z / Y|undo / redo", "Alt+C or Ctrl+/|comment", "Alt+Up/Down|move line", "Alt+Shift+Down|copy line down", "Alt+Enter|new line below", "Alt+Shift+F|format",
        "#Select", "Shift+arrows|select", "Ctrl+L|line", "Ctrl+D|next match, new cursor", "Alt+L|all matches", "Ctrl+Alt+Up/Down|cursor above / below", "Alt+Click|add cursor", "Alt+Shift+Right|grow selection",
        "#Move", "Alt+Left/Right|word", "Ctrl+Up/Down|block or git change", "Ctrl+Home/End|file start / end", "Ctrl+B|matching bracket", "Alt+, / .|jump back / forward", "Alt+J / K|next / previous git change",
        "#Find", "Ctrl+F|find", "Enter / Shift+Enter|next / previous", "Alt+R|replace", "F3|next match",
        "#nano", "Ctrl+K|cut line, again for more", "Ctrl+U|paste", "Alt+G|go to line", "Alt+X|key bar", "F5|run", "Esc Space Enter|terminal", "#Code", "Ctrl+Space|suggestions", "Alt+D|documentation", "F12|definition", "Shift+F12|usages", "F2|rename", "Alt+A|quick fix", "F8|next problem", "Ctrl+T|symbols",
        "#Modes", "Esc|Normal mode and back", "Esc Space|menu", ":|command line (Normal)", "Ctrl+\\|split, F6 next split"};
    int n = LEN(H), cw = 42, cols = MIN(3, MAX(1, (COLS - 4) / cw)), w = cols * cw + 2, h = MIN(ROWS - 1, (n + cols - 1) / cols + 4), y = (ROWS - h) / 2, x = MAX(0, (COLS - w) / 2);
    frame(y, x, h, MIN(w, COLS), (Style){th.border, th.panel, 0, 0}, (Style){th.fg, th.panel, 0, 0}, "hyprcode " HC_VERSION "  any key closes");
    int per = h - 2, r = 0, c = 0;
    for (int i = 0; i < n; i++) {
        if (r >= per || (*H[i] == '#' && r >= per - 2)) { r = 0; if (++c >= cols) break; }
        int cx2 = x + 2 + c * cw;
        if (*H[i] == '#') { if (r) r++; text(y + 1 + r, cx2, cw - 2, H[i] + 1, -1, (Style){th.accent, th.panel, 0, AT_BOLD}); r++; continue; }
        const char *p = strrchr(H[i], '|'); text(y + 1 + r, cx2, 20, H[i], (int)(p - H[i]), (Style){th.strong, th.panel, 0, 0}); text(y + 1 + r, cx2 + 20, cw - 21, p + 1, -1, (Style){th.muted, th.panel, 0, 0}); r++;
    }
    term_cursor(-1, 0, 2);
}

// ── glue ──
bool ui_active(void) { return ov != O_NONE || picker_active(); }
bool ui_key(Key k) {
    if (ov == O_ASK) {
        if (k.k == K_ESC || (k.m == MOD_C && k.k == 'c')) { ov = O_NONE; askf(27); }
        else if (k.k < 128 && !k.m && strchr(askk, tolower((int)k.k))) { ov = O_NONE; askf((char)tolower((int)k.k)); }
        return true;
    }
    if (picker_active()) return picker_key(k);
    if (ov == O_HELP) { ov = O_NONE; return true; }
    if (ov == O_PROMPT) { prompt_key(k); return true; }
    if (ov == O_FIND) { find_key(k); return true; }
    if (popon && pop.p && (k.k == K_PGDN || k.k == K_PGUP)) { popscroll += k.k == K_PGDN ? 5 : -5; return true; }
    if (popon && k.k == K_ESC) { popon = false; return true; }
    if (sgon && k.k == K_ESC) { sgon = false; if (!con) return true; }
    if (con) return compl_key(k);
    return false;
}
bool ui_mouse(Event *e) {
    if (picker_active()) return picker_mouse(e);
    if (ov == O_HELP && e->press && !e->drag) { ov = O_NONE; return true; }
    if (ov == O_FIND) { if (e->btn >= MB_UP) return false; if (e->press && !e->drag) ov = O_NONE; return false; }
    return ov != O_NONE;
}
void ui_paste(const char *s, size_t n) {
    if (picker_active()) picker_paste(s, n);
    else if (ov == O_PROMPT) { line_paste(&pr, s, n); suggest(); if (pchange) pchange(pr.s.p); }
    else if (ov == O_FIND) { line_paste(infr ? &fr : &ff, s, n); if (!infr) find_apply(true); }
}
void ui_draw(void) {
    int y = ROWS - 1; Style b = {th.fg, th.panel, 0, 0};
    if (sgon && !con) sig_draw();
    if (popon) pop_draw();
    if (con) compl_draw();
    whichkey_draw();
    if (ov == O_FIND) find_draw();
    if (ov == O_HELP) help_draw();
    if (picker_active()) picker_draw();
    if (ov == O_PROMPT) {
        fill(y, 0, 1, COLS, b);
        int x = iscmd ? text(y, 0, COLS, ":", -1, (Style){th.accent, th.panel, 0, AT_BOLD}) : 1 + text(y, 0, COLS / 2, " ", 1, (Style){th.on_accent, th.accent, 0, 0}) - 1;
        if (!iscmd) { x += text(y, x, COLS / 2, prl, -1, (Style){th.on_accent, th.accent, 0, AT_BOLD}); x += text(y, x, 1, " ", 1, (Style){th.on_accent, th.accent, 0, 0}) + 1; }
        int cxx = line_draw(&pr, y, x, COLS - x, (Style){th.strong, th.panel, 0, 0});
        if (iscmd && sug.n) {
            int h = MIN(sug.n, 10), t = MAX(0, MIN(sugi - h / 2, sug.n - h)), w = MIN(COLS, 78);
            for (int i = 0; i < h; i++) {
                bool on = t + i == sugi; Style s = {on ? th.strong : th.fg, on ? th.sel : th.panel, 0, 0}; fill(y - h + i, 0, 1, w, s); text(y - h + i, 1, w - 2, sug.v[t + i], -1, s);
                const Cmd *c = sugat ? NULL : cmd_find(sug.v[t + i]); s.fg = on ? th.fg : th.muted; if (c) text(y - h + i, 22, w - 23, c->desc, -1, s);
            }
        }
        term_cursor(y, cxx, 6);
    }
    if (ov == O_ASK) {                              // the answers get their own line when both don't fit
        Style s = {th.yellow, th.panel, 0, AT_BOLD}; const char *k = strwidth(askq, (int)strlen(askq)) > COLS - 2 && y > 0 ? strstr(askq, "?  ") : NULL;
        fill(y - !!k, 0, 1 + !!k, COLS, b);
        if (k) { text(y - 1, 1, COLS - 2, askq, (int)(k + 1 - askq), s); text(y, 1, COLS - 2, k + 3, -1, s); } else text(y, 1, COLS - 2, askq, -1, s);
        term_cursor(-1, 0, 2);
    }
}

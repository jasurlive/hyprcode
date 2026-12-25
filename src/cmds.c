// Every command, plus key and mouse handling.
#include "hc.h"
#include <signal.h>
#include <sys/wait.h>

#define V (ed.v)
#define B_ (ed.v->b)
#define TX (&ed.v->b->t)
static bool ext;                                    // the running motion extends the selection
static int cnt(void) { int c = ed.count ? ed.count : 1; ed.count = 0; return MIN(c, 100000); }

// ── selections ──
static int selcmp(const void *x, const void *y) { size_t a = sfrom(x), b = sfrom(y); return a < b ? -1 : a > b ? 1 : 0; }
void sels_norm(View *v) {
    size_t len = tx_len(&v->b->t);
    if (!v->s.n) { Sel z = {0, 0, -1}; vpush(v->s, z); v->pri = 0; }
    v->pri = CLAMP(v->pri, 0, v->s.n - 1);
    bool sorted = true;
    for (int i = 0; i < v->s.n; i++) { Sel *s = &v->s.v[i]; s->a = MIN(s->a, len); s->h = MIN(s->h, len); if (i && sfrom(s) < sfrom(s - 1)) sorted = false; }
    if (v->s.n == 1) return;
    size_t ph = v->s.v[v->pri].h;
    if (!sorted) qsort(v->s.v, (size_t)v->s.n, sizeof(Sel), selcmp);
    int w = 0;
    for (int i = 1; i < v->s.n; i++) {
        Sel *p = &v->s.v[w], s = v->s.v[i];
        if (sfrom(&s) < sto(p) || (sfrom(&s) == sto(p) && (sfrom(&s) == sto(&s) || sfrom(p) == sto(p)))) {
            size_t lo = MIN(sfrom(p), sfrom(&s)), hi = MAX(sto(p), sto(&s));
            bool back = p->h < p->a || (p->a == p->h && s.h < s.a);
            p->a = back ? hi : lo; p->h = back ? lo : hi;
        } else v->s.v[++w] = s;
    }
    v->s.n = w + 1;
    v->pri = 0;
    for (int i = 0; i < v->s.n; i++) if (ph >= sfrom(&v->s.v[i]) && ph <= sto(&v->s.v[i])) v->pri = i;
}
void sel_single(View *v, size_t a, size_t h) { v->s.n = 0; Sel s = {a, h, -1}; vpush(v->s, s); v->pri = 0; }
static void put_cursor(Sel *s, size_t p, bool e) {
    Text *t = TX;
    if (!e) { s->a = s->h = p; return; }
    if (ed.mode == INSERT) { s->h = p; return; }
    if (s->h >= s->a && p < s->a) { s->a = s->a == s->h ? tx_next(t, s->a) : s->a; s->h = p; }   // block cursor: keep the anchor character
    else if (s->h < s->a && p >= s->a) { s->a = tx_prev(t, s->a); s->h = tx_next(t, p); }
    else s->h = p >= s->a ? tx_next(t, p) : p;
}
static bool extending(void) { return ext || ed.mode == SELECT; }
typedef size_t (*Mot)(Buf *, size_t);
static void move(Mot f) {
    bool e = extending();
    int n = cnt();
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; size_t p = cur_pos(B_, s);
        for (int k = 0; k < n; k++) p = f(B_, p);
        put_cursor(s, p, e); s->goal = -1;
    }
}
static int cls(unsigned char c) { return c == '\n' ? 3 : isspace(c) || !c ? 0 : isword(c) ? 1 : 2; }
static size_t m_left(Buf *b, size_t p) { return tx_prev(&b->t, p); }
static size_t m_right(Buf *b, size_t p) { return tx_next(&b->t, p); }
static size_t m_wleft(Buf *b, size_t p) {
    if (!p) return 0;
    if (tx_at(&b->t, p - 1) == '\n') return p - 1;
    while (p && cls(tx_at(&b->t, p - 1)) == 0) p--;
    if (!p || tx_at(&b->t, p - 1) == '\n') return p;
    int c = cls(tx_at(&b->t, p - 1));
    while (p && cls(tx_at(&b->t, p - 1)) == c) p--;
    return p;
}
static size_t m_wright(Buf *b, size_t p) {
    size_t n = tx_len(&b->t);
    if (p < n && tx_at(&b->t, p) == '\n') return p + 1;
    while (p < n && cls(tx_at(&b->t, p)) == 0) p++;
    if (p >= n || tx_at(&b->t, p) == '\n') return p;
    int c = cls(tx_at(&b->t, p));
    while (p < n && cls(tx_at(&b->t, p)) == c) p++;
    return p;
}
size_t word_start(Buf *b, size_t p) { while (p && isword(tx_at(&b->t, p - 1))) p--; return p; }
size_t word_end(Buf *b, size_t p) { size_t n = tx_len(&b->t); while (p < n && isword(tx_at(&b->t, p))) p++; return p; }
static size_t first_nb(Buf *b, int l) { size_t p = tx_bol(&b->t, l), e = tx_eol(&b->t, l); while (p < e && (tx_at(&b->t, p) == ' ' || tx_at(&b->t, p) == '\t')) p++; return p; }
static size_t m_home(Buf *b, size_t p) { int l = tx_line(&b->t, p); size_t f = first_nb(b, l); return p == f ? tx_bol(&b->t, l) : f; }
static size_t m_bol(Buf *b, size_t p) { return tx_bol(&b->t, tx_line(&b->t, p)); }
static size_t m_eol(Buf *b, size_t p) { return tx_eol(&b->t, tx_line(&b->t, p)); }
static size_t m_eol_n(Buf *b, size_t p) { size_t e = m_eol(b, p), s = m_bol(b, p); return e > s ? tx_prev(&b->t, e) : e; }
static bool blank(Buf *b, int l) { return first_nb(b, l) == tx_eol(&b->t, l); }
static size_t m_pnext(Buf *b, size_t p) { int l = tx_line(&b->t, p), n = tx_lines(&b->t); while (l < n && !blank(b, l)) l++; while (l < n && blank(b, l)) l++; return l >= n ? tx_len(&b->t) : tx_bol(&b->t, l); }
static size_t m_pprev(Buf *b, size_t p) { int l = tx_line(&b->t, p); if (p == tx_bol(&b->t, l)) l--; while (l > 0 && blank(b, l)) l--; while (l > 0 && !blank(b, l - 1)) l--; return tx_bol(&b->t, MAX(l, 0)); }

static void step(Mot f, bool left) {                // arrow keys collapse a selection first
    if (!extending() && ed.mode == INSERT) {
        int c = 0;
        for (int i = 0; i < V->s.n; i++) { Sel *s = &V->s.v[i]; if (s->a != s->h) { s->a = s->h = left ? sfrom(s) : sto(s); s->goal = -1; c++; } }
        if (c) { ed.count = 0; return; }
    }
    move(f);
}
static void c_left(const char *a) { (void)a; step(m_left, true); }
static void c_right(const char *a) { (void)a; step(m_right, false); }
static void vert(int n) {
    bool e = extending();
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; size_t p = cur_pos(B_, s); int g = s->goal;
        for (int k = 0; k < abs(n); k++) view_vmove(V, &p, &g, n);
        put_cursor(s, p, e); s->goal = g;
    }
}
static void c_up(const char *a) { (void)a; vert(-cnt()); }
static void c_down(const char *a) { (void)a; vert(cnt()); }
static void c_pgup(const char *a) { (void)a; int k = MAX(1, V->h - 2); view_scroll(V, -k); vert(-k); }
static void c_pgdn(const char *a) { (void)a; int k = MAX(1, V->h - 2); view_scroll(V, k); vert(k); }
static void c_hup(const char *a) { (void)a; int k = MAX(1, V->h / 2); view_scroll(V, -k); vert(-k); }
static void c_hdown(const char *a) { (void)a; int k = MAX(1, V->h / 2); view_scroll(V, k); vert(k); }
static void c_wleft(const char *a) { (void)a; move(m_wleft); }
static void c_wright(const char *a) { (void)a; move(m_wright); }
static void c_home(const char *a) { (void)a; move(m_home); }
static void c_bol(const char *a) { (void)a; move(m_bol); }
static void c_end(const char *a) { (void)a; move(ed.mode == INSERT ? m_eol : m_eol_n); }
// blocks, and the git changes on the way
static size_t change_stop(Buf *b, size_t p, size_t q) {      // the first change between p and q, or q
    int l = tx_line(&b->t, p), last = tx_lines(&b->t) - 1; bool down = q > p;
    for (int i = 0; i < b->hunks.n; i++) {
        int h = MIN(b->hunks.v[i].b, last); size_t s = tx_bol(&b->t, h);
        if (down ? h > l && s < q : h < l && s > q) q = s;
    }
    return q;
}
static size_t m_bnext(Buf *b, size_t p) { return change_stop(b, p, m_pnext(b, p)); }
static size_t m_bprev(Buf *b, size_t p) { return change_stop(b, p, m_pprev(b, p)); }
static void c_pnext(const char *a) { (void)a; if (B_->git_due) git_diff(B_); move(m_bnext); }
static void c_pprev(const char *a) { (void)a; if (B_->git_due) git_diff(B_); move(m_bprev); }
static void to_pos(size_t p) { bool e = extending(); if (e) { put_cursor(psel(V), p, true); psel(V)->goal = -1; } else goto_pos(p, p); }
static void c_top(const char *a) { (void)a; int l = ed.count; ed.count = 0; to_pos(l ? tx_bol(TX, MIN(l, tx_lines(TX)) - 1) : 0); }
static void c_bottom(const char *a) { (void)a; to_pos(ed.mode == INSERT ? tx_len(TX) : tx_bol(TX, MAX(0, tx_lines(TX) - 1 - (tx_len(TX) && tx_at(TX, tx_len(TX) - 1) == '\n')))); }
static void c_goto(const char *a) { int l = *a ? atoi(a) : ed.count ? ed.count : tx_lines(TX); ed.count = 0; to_pos(tx_bol(TX, CLAMP(l, 1, tx_lines(TX)) - 1)); }
static void vtmb(int r) { size_t p; view_click(V, V->y + r, V->x, &p); to_pos(p); }
static void c_vtop(const char *a) { (void)a; vtmb(MIN(cfg.scrolloff, V->h / 2)); }
static void c_vmid(const char *a) { (void)a; vtmb(V->h / 2); }
static void c_vbot(const char *a) { (void)a; vtmb(V->h - 1 - MIN(cfg.scrolloff, V->h / 2)); }
static void c_center(const char *a) { (void)a; V->center = true; }
static void c_ztop(const char *a) { (void)a; V->top = tx_line(TX, psel(V)->h); V->sub = 0; }
static void c_zbot(const char *a) { (void)a; V->top = tx_line(TX, psel(V)->h); V->sub = 0; view_scroll(V, -(V->h - 1)); }

// Helix word motions select what they travel over
static int cls2(unsigned char c, bool big) { int k = cls(c); return big && k == 2 ? 1 : k; }
static void hx_word(int kind, bool big) {
    Text *t = TX; size_t len = tx_len(t); int n = cnt();
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; size_t p = cur_pos(B_, s), a = p;
        for (int k = 0; k < n; k++) {
            #define CL(q) cls2(tx_at(t, q), big)
            if (kind == 'b') {
                a = p;
                if (p && CL(p) != CL(p - 1)) a = p;              // starting on a boundary: leave this char out
                else if (p) a = p + 1;
                while (p && (CL(p - 1) == 0 || CL(p - 1) == 3)) p--;
                if (p) { int c = CL(p - 1); while (p && CL(p - 1) == c) p--; }
            } else {
                if (p < len && k) p = MIN(p + 1, len);
                a = p;
                if (p + 1 < len && CL(p) != CL(p + 1) && (kind == 'e' || CL(p + 1) != 0) ) a = ++p;
                while (p < len && CL(p) == 3) a = ++p;
                if (kind == 'w') { int c = CL(p); while (p < len && CL(p) == c && c) p++; while (p < len && CL(p) == 0) p++; }
                else { while (p < len && (CL(p) == 0 || CL(p) == 3)) p++; int c = CL(p); while (p < len && CL(p) == c) p++; }
                p = p > a ? p - 1 : p;
            }
        }
        while (p && p < len && (tx_at(t, p) & 0xC0) == 0x80) p--;
        if (ed.mode == SELECT) put_cursor(s, p, true);
        else if (kind == 'b') { s->a = MIN(a, len); s->h = p; }
        else { s->a = a; s->h = tx_next(t, p); }
        s->goal = -1;
    }
}
static void c_hw(const char *a) { (void)a; hx_word('w', false); }
static void c_hb(const char *a) { (void)a; hx_word('b', false); }
static void c_he(const char *a) { (void)a; hx_word('e', false); }
static void c_hW(const char *a) { (void)a; hx_word('w', true); }
static void c_hB(const char *a) { (void)a; hx_word('b', true); }
static void c_hE(const char *a) { (void)a; hx_word('e', true); }
static int fdir; static bool ftill;
static void fchar(Key k) {
    char z[5] = {0};
    if (k.k == K_RET) z[0] = '\n'; else if (k.k == K_TAB) z[0] = '\t'; else if (k.k < K_BASE) u8enc(k.k, z); else return;
    Text *t = TX; size_t len = tx_len(t), zn = strlen(z);
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; size_t p = cur_pos(B_, s), q = p; bool ok = false;
        #define HIT(x) (tx_at(t, x) == (unsigned char)z[0] && (zn == 1 || (tx_at(t, (x) + 1) == (unsigned char)z[1] && (zn < 3 || tx_at(t, (x) + 2) == (unsigned char)z[2]))))
        if (fdir > 0) { for (q = p + 1 + ftill; q < len; q++) if (HIT(q)) { ok = true; break; } if (ok && ftill) q = tx_prev(t, q); }
        else { for (q = p - MIN(p, (size_t)ftill); q-- > 0;) if (HIT(q)) { ok = true; break; } if (ok && ftill) q = tx_next(t, q); }
        if (!ok) continue;
        if (ed.mode == NORMAL) { if (fdir > 0) { s->a = p; s->h = tx_next(t, q); } else { s->a = tx_next(t, p); s->h = q; } } else put_cursor(s, q, true);
        s->goal = -1;
    }
}
static void fset(int d, bool t) { fdir = d; ftill = t; ed.await = fchar; msg(0, "Character?"); }
static void c_f(const char *a) { (void)a; fset(1, false); }
static void c_t(const char *a) { (void)a; fset(1, true); }
static void c_F(const char *a) { (void)a; fset(-1, false); }
static void c_T(const char *a) { (void)a; fset(-1, true); }

// ── jumps ──
static void jump_here(void) {
    if (!B_->path) return;
    Jump j = {xstrdup(B_->path), psel(V)->h};
    vpush(ed.jumps, j);
    if (ed.jumps.n > 100) { free(ed.jumps.v[0].path); vdel(ed.jumps, 0); }
}
void jump_push(void) {
    if (!V || !B_->path) return;
    while (ed.jumps.n > ed.jpos) free(ed.jumps.v[--ed.jumps.n].path);
    if (ed.jumps.n && !strcmp(ed.jumps.v[ed.jumps.n - 1].path, B_->path) && ed.jumps.v[ed.jumps.n - 1].pos == psel(V)->h) return;
    jump_here();
    ed.jpos = ed.jumps.n;
}
static void jump_go(int d) {
    if (d < 0 && ed.jpos == ed.jumps.n) { int n = ed.jumps.n; jump_here(); if (ed.jumps.n > n) ed.jpos = ed.jumps.n - 1; }
    int k = ed.jpos + d;
    if (k < 0 || k >= ed.jumps.n) { msg(0, d < 0 ? "Start of the jump list" : "End of the jump list"); return; }
    ed.jpos = k;
    Jump j = ed.jumps.v[k];
    if (open_path(j.path)) { sel_single(V, j.pos, j.pos); sels_norm(V); }
}
static void c_jback(const char *a) { (void)a; jump_go(-1); }
static void c_jfwd(const char *a) { (void)a; jump_go(1); }
void goto_pos(size_t a, size_t h) {
    int d = abs(tx_line(TX, h) - tx_line(TX, psel(V)->h));
    if (d > 5) jump_push();
    sel_single(V, a, h); sels_norm(V);
}
static void c_lastedit(const char *a) { (void)a; goto_pos(B_->last_edit, B_->last_edit); }

// ── brackets and text objects ──
size_t match_bracket(Buf *b, size_t p) {
    static const char o[] = "([{", c[] = ")]}";
    Text *t = &b->t; char ch = (char)tx_at(t, p); const char *q; size_t len = tx_len(t);
    if (!ch) return SIZE_MAX;
    int d = 0;
    if ((q = strchr(o, ch))) { char m = c[q - o]; for (size_t i = p; i < len && i < p + 200000; i++) { char x = (char)tx_at(t, i); if (x == ch) d++; else if (x == m && !--d) return i; } }
    else if ((q = strchr(c, ch))) { char m = o[q - c]; for (size_t i = p + 1; i-- > 0 && p - i < 200000;) { char x = (char)tx_at(t, i); if (x == ch) d++; else if (x == m && !--d) return i; } }
    return SIZE_MAX;
}
// innermost pair strictly around [lo, hi); want = 0 for any bracket
static bool enclosing(Buf *b, size_t lo, size_t hi, char want, size_t *x, size_t *y) {
    int d[3] = {0}; Text *t = &b->t;
    for (size_t i = lo; i-- > 0 && lo - i < 200000;) {
        char c = (char)tx_at(t, i); const char *q;
        if (!c) continue;
        if ((q = strchr(")]}", c))) d[q - ")]}"]++;
        else if ((q = strchr("([{", c))) {
            int k = (int)(q - "([{");
            if (d[k]) { d[k]--; continue; }
            if (want && want != c) continue;
            size_t m = match_bracket(b, i);
            if (m != SIZE_MAX && m >= hi) { *x = i; *y = m; return true; }
        }
    }
    return false;
}
static bool quoted(Buf *b, size_t lo, size_t hi, char want, size_t *x, size_t *y) {
    int l = tx_line(&b->t, lo); size_t s = tx_bol(&b->t, l), e = tx_eol(&b->t, l), open = SIZE_MAX; char q = 0;
    for (size_t i = s; i < e; i++) {
        char c = (char)tx_at(&b->t, i);
        if (c == '\\') { i++; continue; }
        if (!q && (want ? c == want : c == '"' || c == '\'' || c == '`')) { q = c; open = i; }
        else if (q && c == q) { if (open < lo + (want != 0) && i >= hi && i >= lo) { *x = open; *y = i; return true; } q = 0; }
    }
    return false;
}
static void c_expand(const char *a) {
    (void)a;
    Sel *s = psel(V); size_t lo = sfrom(s), hi = sto(s), x, y, bl = 0, bh = tx_len(TX);
    #define TRY(p, q) do { size_t P = (p), Q = (q); if (P <= lo && Q >= hi && Q - P > hi - lo && Q - P < bh - bl) { bl = P; bh = Q; } } while (0)
    TRY(word_start(B_, lo), word_end(B_, hi));
    if (quoted(B_, lo, hi, 0, &x, &y)) { TRY(x + 1, y); TRY(x, y + 1); }
    if (enclosing(B_, lo, hi, 0, &x, &y)) { TRY(x + 1, y); TRY(x, y + 1); }
    int l0 = tx_line(TX, lo), l1 = tx_line(TX, hi);
    TRY(first_nb(B_, l0), tx_eol(TX, l1));
    if (bl == lo && bh == hi) return;
    vpush(V->expand, *s);
    sel_single(V, bl, bh);
}
static void c_shrink(const char *a) { (void)a; if (!V->expand.n) return; Sel s = V->expand.v[--V->expand.n]; if (sfrom(&s) >= sfrom(psel(V)) && sto(&s) <= sto(psel(V))) sel_single(V, s.a, s.h); else V->expand.n = 0; sels_norm(V); }
static void c_match(const char *a) {
    (void)a; size_t p = cur_pos(B_, psel(V)), m = match_bracket(B_, p), x, y;
    if (m == SIZE_MAX && p && ed.mode == INSERT) m = match_bracket(B_, p - 1);
    if (m == SIZE_MAX && enclosing(B_, p, p, 0, &x, &y)) m = y;
    if (m != SIZE_MAX) to_pos(m);
}
static bool around;
static bool textobj(size_t p, char c, bool ar, size_t *x, size_t *y) {
    static const char *pairs = "()[]{}<>"; const char *q = strchr(pairs, c); Text *t = TX;
    if (c == 'w' || c == 'W') {
        size_t len = tx_len(t); int k = cls2(tx_at(t, p), c == 'W'); *x = p; *y = p;
        while (*x && cls2(tx_at(t, *x - 1), c == 'W') == k) --*x;
        while (*y < len && cls2(tx_at(t, *y), c == 'W') == k) ++*y;
        if (ar) while (*y < len && cls(tx_at(t, *y)) == 0) ++*y;
        return true;
    }
    if (c == 'p') { int l = tx_line(t, p), e = l; while (l > 0 && !blank(B_, l - 1)) l--; while (e < tx_lines(t) && !blank(B_, e)) e++; if (ar) while (e < tx_lines(t) && blank(B_, e)) e++; *x = tx_bol(t, l); *y = tx_bol(t, e); return true; }
    bool ok;
    if (c == 'm') { ok = enclosing(B_, p, p + 1, 0, x, y); }
    else if (q && c != '<' && c != '>') { char o = pairs[(q - pairs) & ~1]; size_t m; if (tx_at(t, p) == (unsigned char)o && (m = match_bracket(B_, p)) != SIZE_MAX) { *x = p; *y = m; ok = true; } else ok = enclosing(B_, p, p, o, x, y); }
    else ok = quoted(B_, p, p, c, x, y);
    if (!ok) return false;
    if (ar) ++*y; else ++*x;
    return true;
}
static void tobj(Key k) {
    if (k.k >= K_BASE) return;
    for (int i = 0; i < V->s.n; i++) { Sel *s = &V->s.v[i]; size_t x, y; if (textobj(cur_pos(B_, s), (char)k.k, around, &x, &y)) { s->a = x; s->h = y; s->goal = -1; } }
}
static void c_inside(const char *a) { (void)a; around = false; ed.await = tobj; msg(0, "Inside: w word  p paragraph  ( [ { \" ' ` pair  m nearest"); }
static void c_around(const char *a) { (void)a; around = true; ed.await = tobj; msg(0, "Around: w word  p paragraph  ( [ { \" ' ` pair  m nearest"); }

// ── editing ──
typedef void (*EditFn)(Buf *, Sel *, int i, const void *ctx);
static void edit_each(int kind, EditFn f, const void *ctx) {
    View *v = V; Buf *b = v->b;
    if (b->readonly) { msg(2, "Read-only file"); return; }
    undo_begin(b, v, kind);
    edit_view = v;
    ptrdiff_t d = 0;
    for (int i = 0; i < v->s.n; i++) {
        Sel s = v->s.v[i];
        s.a = (size_t)((ptrdiff_t)s.a + d); s.h = (size_t)((ptrdiff_t)s.h + d); s.goal = -1;
        size_t before = tx_len(&b->t);
        f(b, &s, i, ctx);
        d += (ptrdiff_t)tx_len(&b->t) - (ptrdiff_t)before;
        v->s.v[i] = s;
    }
    edit_view = NULL;
    sels_norm(v);
    undo_end(b, v);
}
static void point(Sel *s, size_t p) { s->a = s->h = p; }
typedef struct { const char *s; size_t n; bool typed; } Ins;
static bool taglang(Buf *b) { const char *n = b->lang->name; return !strcmp(n, "html") || !strcmp(n, "php") || !strcmp(n, "tsx") || !strcmp(n, "javascript") || !strcmp(n, "vue") || !strcmp(n, "svelte") || !strcmp(n, "xml"); }
static int close_tag(Buf *b, size_t p, char *out, size_t on) {  // "</name>" for the tag that ends at p
    size_t s = tx_bol(&b->t, tx_line(&b->t, p)), q = p;
    while (q > s && tx_at(&b->t, q - 1) != '<' && tx_at(&b->t, q - 1) != '>') q--;
    if (q == s || tx_at(&b->t, q - 1) != '<' || !isalpha(tx_at(&b->t, q)) || (q > 1 && isword(tx_at(&b->t, q - 2)))) return 0;
    if (tx_at(&b->t, p - 1) == '/' || tx_at(&b->t, p - 1) == '=') return 0;
    char nm[48]; int n = 0;
    while (n < 47 && (isalnum(tx_at(&b->t, q)) || strchr("-.:_", tx_at(&b->t, q))) && q < p) nm[n++] = (char)tx_at(&b->t, q++);
    nm[n] = 0;
    static const char *vd[] = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"};
    for (int i = 0; i < LEN(vd); i++) if (!strcasecmp(nm, vd[i])) return 0;
    return snprintf(out, on, "</%s>", nm);
}
static void ins_fn(Buf *b, Sel *s, int i, const void *c) {
    const Ins *in = c; (void)i;
    size_t lo = sfrom(s), hi = sto(s);
    Text *t = &b->t;
    if (in->typed && in->n == 1 && cfg.autopairs) {
        static const char *op = "([{\"'`", *cl = ")]}\"'`";
        char ch = in->s[0]; const char *o = strchr(op, ch), *k = strchr(cl, ch);
        char next = (char)tx_at(t, hi), prev = lo ? (char)tx_at(t, lo - 1) : 0;
        if (o && hi > lo) {                         // wrap the selection
            char e = cl[o - op]; bool back = s->h < s->a;
            buf_replace(b, hi, 0, &e, 1); buf_replace(b, lo, 0, &ch, 1);
            s->a = back ? hi + 1 : lo + 1; s->h = back ? lo + 1 : hi + 1; return;
        }
        if (k && lo == hi && next == ch && !(o && prev == '\\')) {
            bool skip = true;
            if (!o) {                               // skip only if the line is balanced; otherwise the bracket is wanted
                int d = 0, l = tx_line(t, lo); char m = op[k - cl];
                for (size_t q = tx_bol(t, l), e = tx_eol(t, l); q < e; q++) { char x = (char)tx_at(t, q); if (x == m) d++; else if (x == ch) d--; }
                skip = d <= 0;
            }
            if (skip) { point(s, lo + 1); return; }
        }
        if (o && lo == hi) {
            bool q = ch == '"' || ch == '\'' || ch == '`';
            bool fit = !next || isspace((unsigned char)next) || strchr(")]},;:>", next);
            if (q && (isword((unsigned char)prev) || prev == ch || prev == '\\' || (ch == '\'' && !strcmp(b->lang->name, "rust")) || b->lang->lexer == 0 || (ch == '\'' && !strcmp(b->lang->name, "markdown")))) fit = false;
            if (fit) { char two[2] = {ch, cl[o - op]}; buf_replace(b, lo, 0, two, 2); point(s, lo + 1); return; }
        }
        if ((ch == '}' || ch == ')' || ch == ']') && lo == hi) {  // closing bracket on a blank line lines up with its opener
            int l = tx_line(t, lo);
            size_t bol = tx_bol(t, l), x, y = lo;
            while (y > bol && isspace(tx_at(t, y - 1))) y--;
            if (y == bol && lo > bol) {
                buf_replace(b, lo, 0, &ch, 1);
                if ((x = match_bracket(b, lo)) != SIZE_MAX) {
                    int ol = tx_line(t, x); size_t os = tx_bol(t, ol), n = first_nb(b, ol) - os;
                    Str w = {0}; const char *z = tx_ptr(t, os, n, &w); char *dup = xstrndup(z, n);
                    buf_replace(b, bol, lo - bol, dup, n); free(dup); sfree(&w);
                    point(s, bol + n + 1);
                } else point(s, lo + 1);
                return;
            }
        }
        if (ch == '>' && lo == hi && taglang(b)) {
            char ct[64]; int n = close_tag(b, lo, ct + 1, sizeof ct - 1);
            if (n) { ct[0] = '>'; buf_replace(b, lo, 0, ct, (size_t)n + 1); point(s, lo + 1); return; }
        }
    }
    buf_replace(b, lo, hi - lo, in->s, in->n);
    point(s, lo + in->n);
}
void insert_text(const char *s, size_t n, bool typed) { Ins i = {s, n, typed}; edit_each(typed ? U_TYPE : U_OTHER, ins_fn, &i); }

static void unit(Buf *b, Str *o) { if (b->tabs) sputch(o, '\t'); else for (int i = 0; i < b->tabw; i++) sputch(o, ' '); }
static void nl_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; (void)c;
    Text *t = &b->t; size_t lo = sfrom(s), hi = sto(s);
    int l = tx_line(t, lo); size_t bol = tx_bol(t, l), nb = MIN(first_nb(b, l), lo);
    Str o = {0}, w = {0};
    sputch(&o, '\n');
    sput(&o, tx_ptr(t, bol, nb - bol, &w), nb - bol);
    size_t base = o.n, q = lo;
    while (q > nb && (tx_at(t, q - 1) == ' ' || tx_at(t, q - 1) == '\t')) q--;
    char p = q > nb ? (char)tx_at(t, q - 1) : 0, n = (char)tx_at(t, hi);
    bool py = !strcmp(b->lang->name, "python") || !strcmp(b->lang->name, "yaml");
    bool deeper = p == '{' || p == '(' || p == '[' || (p == ':' && py), split = false;
    if (deeper && ((p == '{' && n == '}') || (p == '(' && n == ')') || (p == '[' && n == ']'))) split = true;
    if (p == '>' && n == '<' && tx_at(t, hi + 1) == '/' && taglang(b)) deeper = split = true;
    // continue comments and lists
    const char *cont = NULL; char num[24];
    if (b->lang->lc && !deeper && q > nb) {
        size_t k = strlen(b->lang->lc);
        char h[40]; size_t m = MIN(q - nb, sizeof h - 1); tx_copy(t, nb, m, h); h[m] = 0;
        if (!strncmp(h, "/**", 3) || (!strncmp(h, "* ", 2) && strcmp(b->lang->name, "python"))) cont = strstr(h, "*/") ? NULL : h[0] == '/' ? " * " : "* ";
        else if (!strncmp(h, b->lang->lc, k) && h[k] == ' ' && q - nb > k + 1) { snprintf(num, sizeof num, "%s ", b->lang->lc); cont = num; }
    }
    if (!strcmp(b->lang->name, "markdown") && q > nb + 1) {
        char h[24]; size_t m = MIN(q - nb, sizeof h - 1); tx_copy(t, nb, m, h); h[m] = 0; int v, k = 0;
        if ((h[0] == '-' || h[0] == '*') && h[1] == ' ') { snprintf(num, sizeof num, !strncmp(h + 2, "[ ]", 3) || !strncmp(h + 2, "[x]", 3) ? "%c [ ] " : "%c ", h[0]); cont = num; }
        else if (sscanf(h, "%d. %n", &v, &k) == 1 && k) { snprintf(num, sizeof num, "%d. ", v + 1); cont = num; }
    }
    if (cont) sputs(&o, cont);
    if (deeper) unit(b, &o);
    size_t at = o.n;
    if (split) sput(&o, o.p, base);
    size_t from = q > nb || lo == hi ? (q > nb ? q : lo) : lo;
    if (q == nb && lo > nb) from = lo;
    if (nb == lo && lo > bol && hi == tx_eol(t, l)) { from = bol; }          // don't leave a whitespace-only line behind
    buf_replace(b, from, hi - from, o.p, o.n);
    point(s, from + at);
    sfree(&o); sfree(&w);
}
static void c_newline(const char *a) { (void)a; edit_each(U_OTHER, nl_fn, NULL); }

static void del_sel(Buf *b, Sel *s) { size_t lo = sfrom(s); buf_replace(b, lo, sto(s) - lo, "", 0); point(s, lo); }
static void bs_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; (void)c; Text *t = &b->t;
    if (s->a != s->h) { del_sel(b, s); return; }
    size_t p = s->h, q = tx_prev(t, p);
    if (!p) return;
    size_t bol = m_bol(b, p);
    if (!b->tabs && p > bol && first_nb(b, tx_line(t, p)) >= p && tx_at(t, p - 1) == ' ') { size_t col = p - bol, k = (col - 1) % (size_t)b->tabw + 1; q = p; while (k-- && q > bol && tx_at(t, q - 1) == ' ') q--; }
    char x = (char)tx_at(t, p - 1), y = (char)tx_at(t, p); const char *o;
    size_t e = p;
    if (cfg.autopairs && x && y && (o = strchr("([{\"'`", x)) && y == ")]}\"'`"[o - "([{\"'`"]) e = p + 1;
    buf_replace(b, q, e - q, "", 0); point(s, q);
}
static void c_backspace(const char *a) { (void)a; edit_each(U_DEL, bs_fn, NULL); }
static void del_fn(Buf *b, Sel *s, int i, const void *c) { (void)i; (void)c; if (s->a == s->h) s->h = tx_next(&b->t, s->h); del_sel(b, s); }
static void yank(bool sys);
static void c_delete(const char *a) { (void)a; if (ed.mode != INSERT) { yank(false); set_mode(NORMAL); } edit_each(ed.mode == INSERT ? U_DEL : U_OTHER, del_fn, NULL); }
static void c_change(const char *a) { c_delete(a); set_mode(INSERT); }
static void dwl_fn(Buf *b, Sel *s, int i, const void *c) { (void)i; (void)c; if (s->a == s->h) s->a = m_wleft(b, s->h); del_sel(b, s); }
static void dwr_fn(Buf *b, Sel *s, int i, const void *c) { (void)i; (void)c; if (s->a == s->h) s->a = m_wright(b, s->h); del_sel(b, s); }
static void c_dwl(const char *a) { (void)a; edit_each(U_OTHER, dwl_fn, NULL); }
static void c_dwr(const char *a) { (void)a; edit_each(U_OTHER, dwr_fn, NULL); }
static void openb_fn(Buf *b, Sel *s, int i, const void *c) { point(s, m_eol(b, s->h)); nl_fn(b, s, i, c); }
static void c_openb(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) point(&V->s.v[i], cur_pos(B_, &V->s.v[i])); edit_each(U_OTHER, openb_fn, NULL); set_mode(INSERT); }
static void opena_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; (void)c; int l = tx_line(&b->t, s->h); size_t bol = tx_bol(&b->t, l), n = first_nb(b, l) - bol;
    Str o = {0}, w = {0}; sput(&o, tx_ptr(&b->t, bol, n, &w), n); sputch(&o, '\n');
    buf_replace(b, bol, 0, o.p, o.n); point(s, bol + n); sfree(&o); sfree(&w);
}
static void c_opena(const char *a) { (void)a; edit_each(U_OTHER, opena_fn, NULL); set_mode(INSERT); }

// line operations: ranges of lines touched by the selections, merged
typedef struct { int a, b; } LR;
static VEC(LR) lr;
static void line_ranges(void) {
    lr.n = 0;
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; LR r = {tx_line(TX, sfrom(s)), tx_line(TX, sto(s))};
        if (r.b > r.a && tx_bol(TX, r.b) == sto(s)) r.b--;
        if (lr.n && r.a <= lr.v[lr.n - 1].b) lr.v[lr.n - 1].b = MAX(lr.v[lr.n - 1].b, r.b); else vpush(lr, r);
    }
}
static bool ro(void) { if (B_->readonly) { msg(2, "Read-only file"); return true; } return false; }
static void indent_lines(int dir) {
    if (ro()) return;
    Buf *b = B_; line_ranges(); undo_begin(b, V, U_OTHER);
    Str u = {0}; unit(b, &u);
    for (int i = lr.n - 1; i >= 0; i--) for (int l = lr.v[i].b; l >= lr.v[i].a; l--) {
        size_t s = tx_bol(TX, l);
        if (dir > 0) { if (!blank(b, l) || lr.v[i].a == lr.v[i].b) buf_replace(b, s, 0, u.p, u.n); }
        else { size_t k = 0; if (tx_at(TX, s) == '\t') k = 1; else while (k < (size_t)b->tabw && tx_at(TX, s + k) == ' ') k++; if (k) buf_replace(b, s, k, "", 0); }
    }
    sfree(&u); sels_norm(V); undo_end(b, V);
}
static void c_indent(const char *a) { (void)a; indent_lines(1); }
static void c_unindent(const char *a) { (void)a; indent_lines(-1); }
static void tab_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; (void)c; size_t p = s->h;
    if (b->tabs) { buf_replace(b, p, 0, "\t", 1); point(s, p + 1); return; }
    int col = 0; for (size_t q = m_bol(b, p); q < p; q = tx_next(&b->t, q)) col++;
    int n = b->tabw - col % b->tabw; char sp[32]; memset(sp, ' ', sizeof sp); buf_replace(b, p, 0, sp, (size_t)n); point(s, p + (size_t)n);
}
static void c_tab(const char *a) {
    (void)a; bool sel = false;
    for (int i = 0; i < V->s.n; i++) if (V->s.v[i].a != V->s.v[i].h) sel = true;
    if (sel) indent_lines(1); else edit_each(U_OTHER, tab_fn, NULL);
}
static bool at_str(Buf *b, size_t p, const char *z) { for (; *z; z++, p++) if (tx_at(&b->t, p) != (unsigned char)*z) return false; return true; }
static void c_comment(const char *a) {
    (void)a; Buf *b = B_; Lang *l = b->lang;
    if (ro()) return;
    const char *o = l->lc ? l->lc : l->bo, *c = l->lc ? NULL : l->bc;
    if (!o) { msg(2, "No comment style for %s files", l->name); return; }
    line_ranges(); undo_begin(b, V, U_OTHER);
    for (int i = lr.n - 1; i >= 0; i--) {
        bool all = true, any = false; size_t mincol = SIZE_MAX;
        for (int k = lr.v[i].a; k <= lr.v[i].b; k++) { if (blank(b, k)) continue; any = true; size_t p = first_nb(b, k); if (!at_str(b, p, o)) all = false; mincol = MIN(mincol, p - tx_bol(TX, k)); }
        if (!any) mincol = 0, all = false;
        for (int k = lr.v[i].b; k >= lr.v[i].a; k--) {
            if (any && blank(b, k)) continue;
            size_t p = first_nb(b, k), ol = strlen(o);
            if (all) {
                if (c) { size_t e = tx_eol(TX, k), cl = strlen(c); while (e > p && isspace(tx_at(TX, e - 1))) e--; if (e >= p + ol + cl && at_str(b, e - cl, c)) { size_t x = e - cl; if (tx_at(TX, x - 1) == ' ' && x - 1 > p + ol) x--; buf_replace(b, x, e - x, "", 0); } }
                buf_replace(b, p, ol + (tx_at(TX, p + ol) == ' '), "", 0);
            } else {
                if (c) { char t[16]; int n = snprintf(t, sizeof t, " %s", c); buf_replace(b, tx_eol(TX, k), 0, t, (size_t)n); }
                char t[16]; int n = snprintf(t, sizeof t, "%s ", o); buf_replace(b, tx_bol(TX, k) + mincol, 0, t, (size_t)n);
            }
        }
    }
    sels_norm(V); undo_end(b, V);
}
static void c_delline(const char *a) {
    (void)a; if (ro()) return;
    Buf *b = B_; line_ranges(); undo_begin(b, V, U_OTHER);
    for (int i = lr.n - 1; i >= 0; i--) {
        size_t s = tx_bol(TX, lr.v[i].a), e = lr.v[i].b + 1 < tx_lines(TX) ? tx_bol(TX, lr.v[i].b + 1) : tx_len(TX);
        if (e == tx_len(TX) && s && (lr.v[i].b + 1 >= tx_lines(TX))) s--;
        buf_replace(b, s, e - s, "", 0);
    }
    for (int i = 0; i < V->s.n; i++) V->s.v[i].a = V->s.v[i].h;
    sels_norm(V); undo_end(b, V);
}
static void move_lines(int dir) {
    if (ro()) return;
    Buf *b = B_; line_ranges();
    int last = tx_lines(TX) - 1;
    if (last > 0 && tx_bol(TX, last) == tx_len(TX)) last--;     // the empty line after a final newline isn't a real one
    if (dir < 0 ? lr.v[0].a == 0 : lr.v[lr.n - 1].b >= last) return;
    undo_begin(b, V, U_OTHER); edit_view = V;
    for (int j = 0; j < lr.n; j++) {
        int i = dir < 0 ? j : lr.n - 1 - j; LR r = lr.v[i];
        int nb = dir < 0 ? r.a - 1 : r.b + 1;
        size_t ns = tx_bol(TX, nb), nl = tx_eol(TX, nb) - ns, rs = tx_bol(TX, r.a), re = tx_eol(TX, r.b);
        Str t = {0}; char *line = xmalloc(nl + 2); tx_copy(TX, ns, nl, line);
        for (int k = 0; k < V->s.n; k++) { Sel *s = &V->s.v[k]; if (sfrom(s) >= rs && sfrom(s) <= re) { if (dir < 0) { s->a -= nl + 1; s->h -= nl + 1; } else { s->a += nl + 1; s->h += nl + 1; } } }
        if (dir < 0) { buf_replace(b, ns, nl + 1, "", 0); sputch(&t, '\n'); sput(&t, line, nl); buf_replace(b, re - nl - 1, 0, t.p, t.n); }
        else { buf_replace(b, re, nl + 1, "", 0); sput(&t, line, nl); sputch(&t, '\n'); buf_replace(b, rs, 0, t.p, t.n); }
        free(line); sfree(&t);
    }
    edit_view = NULL; sels_norm(V); undo_end(b, V);
}
static void c_mlup(const char *a) { (void)a; move_lines(-1); }
static void c_mldown(const char *a) { (void)a; move_lines(1); }
static void copy_lines(bool down) {
    if (ro()) return;
    Buf *b = B_; line_ranges(); undo_begin(b, V, U_OTHER); edit_view = V;
    for (int i = lr.n - 1; i >= 0; i--) {
        size_t s = tx_bol(TX, lr.v[i].a), n = tx_eol(TX, lr.v[i].b) - s;
        char *t = xmalloc(n + 1); tx_copy(TX, s, n, t); t[n] = '\n';
        buf_replace(b, s, 0, t, n + 1); free(t);
        for (int k = 0; k < V->s.n; k++) { Sel *q = &V->s.v[k]; if (sfrom(q) > s + n || (down && sfrom(q) >= s)) { q->a += n + 1; q->h += n + 1; } }
    }
    edit_view = NULL; sels_norm(V); undo_end(b, V);
}
static void c_cldown(const char *a) { (void)a; copy_lines(true); }
static void c_clup(const char *a) { (void)a; copy_lines(false); }
static void c_join(const char *a) {
    (void)a; if (ro()) return;
    Buf *b = B_; line_ranges(); undo_begin(b, V, U_OTHER);
    for (int i = lr.n - 1; i >= 0; i--) for (int l = MAX(lr.v[i].b - 1, lr.v[i].a); l >= lr.v[i].a; l--) {
        if (l + 1 >= tx_lines(TX)) continue;
        size_t e = tx_eol(TX, l), n = first_nb(b, l + 1); bool sp = n < tx_eol(TX, l + 1) && e > tx_bol(TX, l);
        while (e > tx_bol(TX, l) && isspace(tx_at(TX, e - 1))) e--;
        buf_replace(b, e, n - e, " ", sp);
    }
    sels_norm(V); undo_end(b, V);
}
static int linecmp(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }
static void c_sort(const char *a) {
    (void)a; if (ro()) return;
    Buf *b = B_; line_ranges(); undo_begin(b, V, U_OTHER);
    for (int i = lr.n - 1; i >= 0; i--) {
        if (lr.v[i].a == lr.v[i].b) { if (lr.n > 1) continue; msg(2, "Select the lines to sort"); continue; }
        VEC(char *) ls = {0}; Str o = {0}; size_t s = tx_bol(TX, lr.v[i].a), e = tx_eol(TX, lr.v[i].b);
        for (int l = lr.v[i].a; l <= lr.v[i].b; l++) { size_t p = tx_bol(TX, l), n = tx_eol(TX, l) - p; char *z = xmalloc(n + 1); tx_copy(TX, p, n, z); z[n] = 0; vpush(ls, z); }
        qsort(ls.v, (size_t)ls.n, sizeof *ls.v, linecmp);
        for (int l = 0; l < ls.n; l++) { if (l) sputch(&o, '\n'); sputs(&o, ls.v[l]); free(ls.v[l]); }
        buf_replace(b, s, e - s, o.p, o.n); vfree(ls); sfree(&o);
    }
    sels_norm(V); undo_end(b, V);
}
static void case_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; size_t lo = sfrom(s), hi = sto(s); bool pt = lo == hi;
    if (pt) hi = tx_next(&b->t, lo);
    if (hi == lo) return;
    char *t = xmalloc(hi - lo + 1); tx_copy(&b->t, lo, hi - lo, t); int m = *(const int *)c;
    for (size_t k = 0; k < hi - lo; k++) { unsigned char x = (unsigned char)t[k]; if (x < 0x80) t[k] = (char)(m == 0 ? tolower(x) : m == 1 ? toupper(x) : isupper(x) ? tolower(x) : toupper(x)); }
    Sel k = *s; buf_replace(b, lo, hi - lo, t, hi - lo); free(t); *s = k;
}
static void c_lower(const char *a) { (void)a; int m = 0; edit_each(U_OTHER, case_fn, &m); }
static void c_upper(const char *a) { (void)a; int m = 1; edit_each(U_OTHER, case_fn, &m); }
static void c_swapcase(const char *a) { (void)a; int m = 2; edit_each(U_OTHER, case_fn, &m); }
static void rch_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; size_t lo = sfrom(s), hi = sto(s); if (lo == hi) hi = tx_next(&b->t, lo);
    Str o = {0}; for (size_t p = lo; p < hi; p = tx_next(&b->t, p)) { if (tx_at(&b->t, p) == '\n') sputch(&o, '\n'); else sputs(&o, c); }
    if (o.n) buf_replace(b, lo, hi - lo, o.p, o.n);
    s->a = lo; s->h = s->a == s->h ? lo : lo + o.n; sfree(&o);
}
static void rch(Key k) { char z[5] = {0}; if (k.k == K_RET) z[0] = '\n'; else if (k.k < K_BASE) u8enc(k.k, z); else return; edit_each(U_OTHER, rch_fn, z); set_mode(NORMAL); }
static void c_rchar(const char *a) { (void)a; ed.await = rch; msg(0, "Replace with?"); }

// surround
static void pair_of(char c, char *o, char *e) { static const char *p = "()[]{}<>"; const char *q = c ? strchr(p, c) : NULL; if (q) { *o = p[(q - p) & ~1]; *e = p[(q - p) | 1]; } else *o = *e = c; }
static void sadd_fn(Buf *b, Sel *s, int i, const void *c) { (void)i; char o, e; pair_of(*(const char *)c, &o, &e); size_t lo = sfrom(s), hi = sto(s); if (lo == hi) hi = tx_next(&b->t, lo); buf_replace(b, hi, 0, &e, 1); buf_replace(b, lo, 0, &o, 1); s->a = lo; s->h = hi + 2; }
static void sadd(Key k) { if (k.k < 128) { char c = (char)k.k; edit_each(U_OTHER, sadd_fn, &c); } }
static char sfromc;
static void srep_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; size_t x, y; size_t p = cur_pos(b, s);
    if (!textobj(p, sfromc, true, &x, &y)) return;
    if (c) { char o, e; pair_of(*(const char *)c, &o, &e); buf_replace(b, y - 1, 1, &e, 1); buf_replace(b, x, 1, &o, 1); }
    else { buf_replace(b, y - 1, 1, "", 0); buf_replace(b, x, 1, "", 0); point(s, p > x ? p - 1 : p); }
}
static void srep2(Key k) { if (k.k < 128) { char c = (char)k.k; edit_each(U_OTHER, srep_fn, &c); } }
static void srep1(Key k) { if (k.k < 128) { sfromc = (char)k.k; ed.await = srep2; msg(0, "Replace it with?"); } }
static void sdel1(Key k) { if (k.k < 128) { sfromc = (char)k.k; edit_each(U_OTHER, srep_fn, NULL); } }
static void c_sadd(const char *a) { (void)a; ed.await = sadd; msg(0, "Surround with?"); }
static void c_srep(const char *a) { (void)a; ed.await = srep1; msg(0, "Replace which pair?"); }
static void c_sdel(const char *a) { (void)a; ed.await = sdel1; msg(0, "Delete which pair?"); }

// ── clipboard ──
static bool clip_lines;
static pid_t clip_pid = -1;                         // a wl-copy that hasn't taken over the clipboard yet
static bool clip_busy(void) { if (clip_pid <= 0) return false; if (!waitpid(clip_pid, NULL, WNOHANG)) return true; clip_pid = -1; return false; }
static void clip_start(char *const av[], const char *s, size_t n) { if (clip_busy()) { kill(clip_pid, SIGKILL); waitpid(clip_pid, NULL, 0); } clip_pid = job_feed(av, s, n); }
static bool has(const char *t) { char *e = find_exe(t, NULL); bool r = e != NULL; free(e); return r; }
static const char *xtool(void) { return has("xclip") ? "xclip" : has("xsel") ? "xsel" : NULL; }
bool clip_get(Str *o) {
    char *wl[] = {"wl-paste", "--no-newline", NULL}, *xc[] = {"xclip", "-selection", "clipboard", "-o", NULL}, *xs[] = {"xsel", "-bo", NULL};
    const char *x = getenv("DISPLAY") ? xtool() : NULL; char *const *av = getenv("WAYLAND_DISPLAY") && has("wl-paste") ? wl : x ? (strcmp(x, "xsel") ? xc : xs) : NULL;
    return av && !(clip_busy() && ed.clip.n) && job_sync(av, NULL, NULL, 0, o, 1500) && o->n;
}
void clip_set(const char *s, size_t n) {
    const char *x = getenv("DISPLAY") ? xtool() : NULL;
    if (getenv("WAYLAND_DISPLAY") && has("wl-copy")) { char *av[] = {"wl-copy", "--type", "text/plain;charset=utf-8", NULL}; clip_start(av, s, n); }
    else if (x) { char *xc[] = {"xclip", "-selection", "clipboard", NULL}, *xs[] = {"xsel", "-bi", NULL}; clip_start(strcmp(x, "xsel") ? xc : xs, s, n); }
    else if (n < 75000 && !term_console()) {        // over ssh, or no tool: let the terminal do it
        static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        Str o = {0}; sputs(&o, "\x1b]52;c;");
        for (size_t i = 0; i < n; i += 3) { uint32_t v = (uint32_t)(unsigned char)s[i] << 16 | (i + 1 < n ? (uint32_t)(unsigned char)s[i + 1] << 8 : 0) | (i + 2 < n ? (unsigned char)s[i + 2] : 0); char q[4] = {t[v >> 18], t[v >> 12 & 63], i + 1 < n ? t[v >> 6 & 63] : '=', i + 2 < n ? t[v & 63] : '='}; sput(&o, q, 4); }
        sputch(&o, 7); term_write(o.p, o.n); sfree(&o);
    }
}
static void yank(bool sys) {
    for (int i = 0; i < ed.clips.n; i++) sfree(&ed.clips.v[i]);
    ed.clips.n = 0; sclear(&ed.clip); clip_lines = false;
    bool empty = true; int last = -1;
    for (int i = 0; i < V->s.n; i++) if (V->s.v[i].a != V->s.v[i].h) empty = false;
    if (empty && ed.mode == INSERT) { if (!cfg.copy_line) return; clip_lines = true; }
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; size_t lo = sfrom(s), hi = sto(s); Str p = {0}, w = {0};
        if (clip_lines) { int l = tx_line(TX, lo); if (l == last) continue; last = l; lo = tx_bol(TX, l); hi = tx_eol(TX, l); }
        else if (empty) hi = tx_next(TX, lo);
        sput(&p, tx_ptr(TX, lo, hi - lo, &w), hi - lo); sfree(&w);
        if (clip_lines) sputch(&p, '\n'); else if (i) sputch(&ed.clip, '\n');
        sput(&ed.clip, p.p, p.n); vpush(ed.clips, p);
    }
    if (sys && ed.clip.n) clip_set(ed.clip.p, ed.clip.n);
}
static void c_copy(const char *a) {
    (void)a; yank(true);
    if (!ed.clip.n) return;
    int nl = 0; for (size_t i = 0; i < ed.clip.n; i++) nl += ed.clip.p[i] == '\n';
    if (clip_lines) msg(0, "Copied line"); else if (nl) msg(0, "Copied %d lines", nl + (ed.clip.p[ed.clip.n - 1] != '\n')); else msg(0, "Copied");
}
static void c_yank(const char *a) { (void)a; yank(false); set_mode(NORMAL); msg(0, "Yanked"); }
static void c_cut(const char *a) {
    if (ro()) return;
    yank(true);
    if (clip_lines) c_delline(a); else edit_each(U_OTHER, del_fn, NULL);
}
static void c_cutline(const char *a) {               // nano's ^K: press again and the lines pile up
    static Buf *b; static size_t at; static int up;
    if (ro()) return;
    if (V->s.n > 1 || psel(V)->a != psel(V)->h) { c_cut(a); return; }
    int l = tx_line(TX, psel(V)->h); size_t lo = tx_bol(TX, l), hi = tx_eol(TX, l); Str w = {0};
    if (lo == tx_len(TX)) { msg(0, "Nothing left to cut"); return; }
    if (!(b == B_ && at == psel(V)->h && up == B_->upos && clip_lines)) sclear(&ed.clip);
    sput(&ed.clip, tx_ptr(TX, lo, hi - lo, &w), hi - lo); sputch(&ed.clip, '\n'); sfree(&w);
    for (int i = 0; i < ed.clips.n; i++) sfree(&ed.clips.v[i]);
    ed.clips.n = 0; clip_lines = true;
    clip_set(ed.clip.p, ed.clip.n);
    c_delline(a);
    sels_norm(V); b = B_; at = psel(V)->h; up = B_->upos;
    int n = 0; for (size_t i = 0; i < ed.clip.n; i++) n += ed.clip.p[i] == '\n';
    if (n > 1) msg(0, "Cut %d lines", n); else msg(0, "Cut line");
}
static void c_cutquit(const char *a) { for (int i = 0; i < V->s.n; i++) if (V->s.v[i].a != V->s.v[i].h) { c_cut(a); return; } try_quit(); }
static void pmulti_fn(Buf *b, Sel *s, int i, const void *c) { (void)c; Str *p = &ed.clips.v[i]; Ins in = {p->p, p->n, false}; ins_fn(b, s, i, &in); }
static void pline_fn(Buf *b, Sel *s, int i, const void *c) { (void)i; const Str *p = c; size_t bol = m_bol(b, s->h), at = s->h; buf_replace(b, bol, 0, p->p, p->n); point(s, at + p->n); }
void paste_text(const char *s, size_t n) {
    Str t = {0};
    for (size_t i = 0; i < n; i++) if (s[i] == '\r') { sputch(&t, '\n'); if (i + 1 < n && s[i + 1] == '\n') i++; } else sputch(&t, s[i]);
    if (!t.n) return;
    bool own = ed.clip.n == t.n && !memcmp(ed.clip.p, t.p, t.n);
    if (own && ed.clips.n > 1 && ed.clips.n == V->s.n && !clip_lines) edit_each(U_OTHER, pmulti_fn, NULL);
    else if (own && clip_lines && psel(V)->a == psel(V)->h) edit_each(U_OTHER, pline_fn, &t);
    else insert_text(t.p, t.n, false);
    sfree(&t);
}
static void c_paste(const char *a) {
    (void)a; Str o = {0};
    if (clip_get(&o)) paste_text(o.p, o.n);
    else if (ed.clip.n) { char *z = xstrndup(ed.clip.p, ed.clip.n); paste_text(z, ed.clip.n); free(z); }
    else msg(0, "Clipboard is empty");
    sfree(&o);
}
static void pyank_fn(Buf *b, Sel *s, int i, const void *c) {
    int m = *(const int *)c; Str *p = &ed.clips.v[i % ed.clips.n]; bool ln = p->n && p->p[p->n - 1] == '\n'; size_t at;
    if (m == 2) { size_t lo = sfrom(s), hi = sto(s); if (lo == hi) hi = tx_next(&b->t, lo); buf_replace(b, lo, hi - lo, p->p, p->n); at = lo; }
    else {
        at = m == 0 ? (sto(s) == sfrom(s) ? tx_next(&b->t, sto(s)) : sto(s)) : sfrom(s);
        if (ln) { int l = tx_line(&b->t, m == 0 ? cur_pos(b, s) : sfrom(s)); at = tx_bol(&b->t, l + (m == 0)); if (at && at == tx_len(&b->t) && tx_at(&b->t, at - 1) != '\n') { buf_replace(b, at, 0, "\n", 1); at++; } }
        buf_replace(b, at, 0, p->p, p->n);
    }
    s->a = at; s->h = at + p->n;
}
static void c_pafter(const char *a) { (void)a; int m = 0; if (ed.clips.n) edit_each(U_OTHER, pyank_fn, &m); }
static void c_pbefore(const char *a) { (void)a; int m = 1; if (ed.clips.n) edit_each(U_OTHER, pyank_fn, &m); }
static void c_ryank(const char *a) { (void)a; int m = 2; if (ed.clips.n) edit_each(U_OTHER, pyank_fn, &m); }
static void c_undo(const char *a) { (void)a; if (ro()) return; jump_push(); if (!undo_do(V, false)) msg(0, "Nothing to undo"); if (ed.mode != INSERT) for (int i = 0; i < V->s.n; i++) V->s.v[i].a = V->s.v[i].h; }
static void c_redo(const char *a) { (void)a; if (ro()) return; if (!undo_do(V, true)) msg(0, "Nothing to redo"); }

// ── selecting, multiple cursors ──
static void c_selall(const char *a) { (void)a; sel_single(V, 0, tx_len(TX)); }
static void c_selline(const char *a) {
    (void)a; int n = cnt();
    for (int i = 0; i < V->s.n; i++) {
        Sel *s = &V->s.v[i]; int l0 = tx_line(TX, sfrom(s)), l1 = tx_line(TX, sto(s)); size_t bol = tx_bol(TX, l0);
        bool full = sfrom(s) == bol && sto(s) > bol && sto(s) == tx_bol(TX, l1);
        s->a = bol; s->h = full ? tx_bol(TX, l1 + n) : tx_bol(TX, l1 + n);
        s->goal = -1;
    }
}
static void c_linebounds(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) { Sel *s = &V->s.v[i]; int l0 = tx_line(TX, sfrom(s)), l1 = tx_line(TX, sto(s)); if (l1 > l0 && tx_bol(TX, l1) == sto(s)) l1--; s->a = tx_bol(TX, l0); s->h = tx_bol(TX, l1 + 1); } }
static void c_keep(const char *a) { (void)a; Sel s = *psel(V); sel_single(V, s.a, s.h); }
static void c_collapse(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) { Sel *s = &V->s.v[i]; point(s, cur_pos(B_, s)); } }
static void c_flip(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) { Sel *s = &V->s.v[i]; size_t t = s->a; s->a = s->h; s->h = t; } }
static void c_nextcur(const char *a) { (void)a; V->pri = (V->pri + 1) % V->s.n; }
static void c_prevcur(const char *a) { (void)a; V->pri = (V->pri + V->s.n - 1) % V->s.n; }
static void add_vert(int d) {
    size_t p = cur_pos(B_, &V->s.v[d < 0 ? 0 : V->s.n - 1]), q = p; int g = V->s.v[d < 0 ? 0 : V->s.n - 1].goal;
    view_vmove(V, &q, &g, d);
    if (q == p) return;
    Sel s = {q, q, g}; vpush(V->s, s); V->pri = V->s.n - 1; sels_norm(V);
}
static void c_addabove(const char *a) { (void)a; add_vert(-1); }
static void c_addbelow(const char *a) { (void)a; add_vert(1); }
static void c_splitlines(const char *a) {
    (void)a; Sels o = {0};
    for (int i = 0; i < V->s.n; i++) { size_t lo = sfrom(&V->s.v[i]), hi = sto(&V->s.v[i]); for (int l = tx_line(TX, lo); l < tx_lines(TX) && tx_bol(TX, l) <= hi; l++) { size_t x = MAX(lo, tx_bol(TX, l)), y = MIN(hi, tx_eol(TX, l)); if (x == hi && x > lo) break; Sel s = {x, y, -1}; vpush(o, s); } }
    if (o.n) { sels_copy(&V->s, &o); V->pri = o.n - 1; } vfree(o); sels_norm(V);
}
static void set_find(const char *z, unsigned f) { char *n = xstrdup(z); free(ed.find); ed.find = n; ed.findf = f; ed.find_hl = true; }
static bool sel_to_find(bool word) {                // search pattern from the selection or the word under the cursor
    Sel *s = psel(V); size_t lo = sfrom(s), hi = sto(s); bool w = false;
    if (lo == hi || (word && ed.mode != INSERT && hi - lo == 1)) { size_t p = cur_pos(B_, s); lo = word_start(B_, p); hi = word_end(B_, p); w = true; }
    if (hi == lo || hi - lo > 2000) return false;
    char *z = xmalloc(hi - lo + 1); tx_copy(TX, lo, hi - lo, z); z[hi - lo] = 0;
    set_find(z, SF_CASE | (w && isword((unsigned char)z[0]) ? SF_WORD : 0)); free(z);
    if (w) { s->a = lo; s->h = hi; }
    return true;
}
static void c_addnext(const char *a) {
    (void)a; Sel *s = psel(V);
    if (s->a == s->h) { if (!sel_to_find(true)) msg(2, "No word under the cursor"); return; }
    size_t n = sto(s) - sfrom(s); char *z = xmalloc(n + 1); tx_copy(TX, sfrom(s), n, z); z[n] = 0;
    if (!ed.find || strcmp(z, ed.find)) set_find(z, SF_CASE);
    free(z);
    int k = V->s.n;
    if (search_next(1, true) && V->s.n == k) msg(0, "All matches are selected"); else msg(0, "%d cursors", V->s.n);
}
static void c_selmatches(const char *a) {
    (void)a; Sels o = {0};
    if (!ed.find || !*ed.find || (psel(V)->a != psel(V)->h && !ed.find_hl)) if (!sel_to_find(true)) { msg(2, "Search for something first: Ctrl+F"); return; }
    size_t p = psel(V)->h;
    if (!search_all(0, tx_len(TX), &o, 200000)) { msg(2, "No match for \"%s\"", ed.find); return; }
    sels_copy(&V->s, &o); V->pri = 0;
    for (int i = 0; i < o.n; i++) if (o.v[i].a <= p) V->pri = i;
    msg(1, "%d matches selected", o.n); vfree(o);
}
static void c_findword(const char *a) { (void)a; if (sel_to_find(true)) msg(0, "Searching for \"%s\"", ed.find); }
static void c_fnext(const char *a) { (void)a; search_next(1, ed.mode == SELECT); }
static void c_fprev(const char *a) { (void)a; search_next(-1, ed.mode == SELECT); }
static Sels held;
static bool re_split;
static void selre_apply(const char *z) {
    sels_copy(&V->s, &held); V->pri = held.n - 1;
    char err[128]; Re *r = re_new(z, SF_REGEX, err, sizeof err);
    if (!r) return;
    Sels o = {0}; const char *t = tx_all(TX);
    for (int i = 0; i < held.n; i++) {
        size_t lo = sfrom(&held.v[i]), hi = sto(&held.v[i]), p = lo, x, y, prev = lo;
        while (p <= hi && re_exec(r, t, hi, p, &x, &y)) { if (y > x) { Sel s = {re_split ? prev : x, re_split ? x : y, -1}; vpush(o, s); prev = y; p = y; } else p = y + 1; }
        if (re_split) { Sel s = {prev, hi, -1}; vpush(o, s); }
    }
    re_free(r);
    if (o.n) { sels_copy(&V->s, &o); V->pri = o.n - 1; sels_norm(V); }
    vfree(o);
}
static void selre_cancel(const char *z) { (void)z; sels_copy(&V->s, &held); sels_norm(V); }
static void c_selre(const char *a) { sels_copy(&held, &V->s); re_split = false; if (*a) selre_apply(a); else prompt_open("select (regex)", "", selre_apply, selre_apply, selre_cancel); }
static void c_splitre(const char *a) { sels_copy(&held, &V->s); re_split = true; if (*a) selre_apply(a); else prompt_open("split (regex)", "", selre_apply, selre_apply, selre_cancel); }

// ── modes ──
void set_mode(int m) {
    if (m == ed.mode) return;
    if (ed.mode == INSERT) compl_close();
    if (m == INSERT) for (int i = 0; i < V->s.n; i++) V->s.v[i].goal = -1;
    ed.mode = m;
}
static void c_insert(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) point(&V->s.v[i], sfrom(&V->s.v[i])); set_mode(INSERT); }
static void c_append(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) { Sel *s = &V->s.v[i]; point(s, s->a == s->h ? MIN(tx_next(TX, s->h), tx_at(TX, s->h) == '\n' ? s->h : SIZE_MAX) : sto(s)); } set_mode(INSERT); }
static void c_instog(const char *a) { (void)a; if (ed.mode == SELECT) { set_mode(NORMAL); return; } c_keep(a); ed.find_hl = false; size_t p = cur_pos(B_, psel(V)); if (psel(V)->a == psel(V)->h) sel_single(V, p, p); set_mode(INSERT); }
static void c_insI(const char *a) { set_mode(INSERT); (void)a; for (int i = 0; i < V->s.n; i++) point(&V->s.v[i], first_nb(B_, tx_line(TX, V->s.v[i].h))); }
static void c_insA(const char *a) { (void)a; for (int i = 0; i < V->s.n; i++) point(&V->s.v[i], m_eol(B_, cur_pos(B_, &V->s.v[i]))); set_mode(INSERT); }
static void c_normal(const char *a) { (void)a; set_mode(NORMAL); }
static void c_selmode(const char *a) { (void)a; set_mode(ed.mode == SELECT ? NORMAL : SELECT); }
static void c_escape(const char *a) { if (V->s.n > 1) { c_keep(a); point(psel(V), psel(V)->h); return; } set_mode(NORMAL); }
static void c_cmdline(const char *a) { cmdline_open(a); }

// ── files ──
Buf *open_path(const char *p) {
    char *full = abspath(p);
    struct stat st;
    if (!stat(full, &st) && S_ISDIR(st.st_mode)) { picker_open(PK_EXPLORE, NULL, full); free(full); return NULL; }
    Buf *b = buf_find(full), *old = V ? B_ : NULL;
    if (!b) b = buf_new(full);
    free(full);
    if (!b) return NULL;
    view_open(b);
    if (old && old != b && !old->path && !old->title && !tx_len(&old->t) && !buf_modified(old)) { for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] == old) { close_buf(old, true); break; } }
    if (cfg.start_insert && !ed.pend[0].k) ed.mode = ed.mode == SELECT ? NORMAL : ed.mode;
    buf_check_disk(b);
    return b;
}
void open_at(const char *p, int line, int col) {
    jump_push();
    if (!open_path(p)) return;
    if (line >= 0) { size_t s = tx_bol(TX, MIN(line, tx_lines(TX) - 1)); s = MIN(s + (size_t)MAX(col, 0), tx_eol(TX, tx_line(TX, s))); sel_single(V, s, s); V->center = true; }
}
static Buf *fresh(void) { Buf *b = buf_new(NULL); view_open(b); return b; }
static Buf *closing;
static void swap_view(View *v, void *u) {
    if (v->b != u) return;
    Buf *n = NULL;
    for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] != u && (!n || ed.bufs.v[i]->used > n->used)) n = ed.bufs.v[i];
    View *keep = ed.v; ed.v = v;
    if (!n) n = buf_new(NULL);
    view_open(n); view_fix(v);
    ed.v = keep;
}
bool buf_alive(const Buf *b) { for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] == b) return true; return false; }
static void close_named(const char *z) { if (*z && closing && buf_alive(closing) && buf_save(closing, z, false)) close_buf(closing, true); }
static void close_ans(char c) {
    if (c == 27 || !closing || !buf_alive(closing)) return;
    if (c == 'y') {
        if (!closing->path) { view_open(closing); prompt_open("save as", "", close_named, NULL, NULL); return; }
        if (!buf_save(closing, NULL, false)) return;
    }
    close_buf(closing, true);
}
void close_buf(Buf *b, bool force) {
    if (!force && buf_modified(b) && !b->title) { static char q[300]; closing = b; snprintf(q, sizeof q, "Save changes to %.200s?  y save  n discard  Esc cancel", buf_name(b)); ask(q, "yn", close_ans); return; }
    if (b->path) { vpush(ed.closed, xstrdup(b->path)); }
    if (buf_modified(b)) b->usaved = b->upos;
    view_each(swap_view, b);
    buf_free(b);
}
static bool saveas_force;
static void saveas_done(const char *z) { if (*z && buf_save(B_, z, saveas_force)) set_mode(NORMAL); }
static void c_saveas(const char *a) { saveas_force = false; if (*a) saveas_done(a); else prompt_open("save as", B_->path ? relpath(B_->path) : "", saveas_done, NULL, NULL); }
static void c_saveasf(const char *a) { saveas_force = true; if (*a) saveas_done(a); else prompt_open("save as (replace)", B_->path ? relpath(B_->path) : "", saveas_done, NULL, NULL); }
static void c_save(const char *a) {
    if (*a) { c_saveas(a); return; }
    if (B_->title) { msg(2, "Nothing to save here"); return; }
    if (!B_->path) { c_saveas(""); return; }
    // a slow formatter saves later: the mode changes now, not in the middle of what is typed next
    if (cfg.format_on_save) { format_buf(B_, false, true); if (ed.msgk != 3 && !ui_active()) set_mode(NORMAL); }
    else if (buf_save(B_, NULL, false)) set_mode(NORMAL);
}
static void c_savef(const char *a) { (void)a; if (B_->path && buf_save(B_, NULL, true)) set_mode(NORMAL); }
static void c_saveall(const char *a) { (void)a; int n = 0; for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (b->path && buf_modified(b) && buf_save(b, NULL, false)) n++; } if (ed.msgk < 3) { msg(1, "Saved %d file%s", n, n == 1 ? "" : "s"); set_mode(NORMAL); } }
static int dirty_n(void) { int n = 0; for (int i = 0; i < ed.bufs.n; i++) if (buf_modified(ed.bufs.v[i]) && !ed.bufs.v[i]->title) n++; return n; }
static void quit_ans(char c);
static void quit_named(const char *z) { if (*z && closing && buf_alive(closing) && buf_save(closing, z, false)) quit_ans('y'); }
static void quit_ans(char c) {
    if (c == 'y') { for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (!buf_modified(b) || b->title) continue; if (!b->path) { view_open(b); closing = b; prompt_open("save as", "", quit_named, NULL, NULL); return; } if (!buf_save(b, NULL, false)) { view_open(b); return; } } ed.quit = true; }
    else if (c == 'n') { for (int i = 0; i < ed.bufs.n; i++) { ed.bufs.v[i]->usaved = ed.bufs.v[i]->upos; ed.bufs.v[i]->recovered = false; } ed.quit = true; }
}
void try_quit(void) {
    int n = dirty_n();
    if (!n) { ed.quit = true; return; }
    static char q[128]; if (n == 1) snprintf(q, sizeof q, "Save changes before quitting?  y save  n discard  Esc cancel"); else snprintf(q, sizeof q, "Save changes to %d files before quitting?  y save  n discard  Esc cancel", n);
    ask(q, "yn", quit_ans);
}
static void c_quit(const char *a) { (void)a; if (ed.root && !ed.root->v) { view_close(V); return; } try_quit(); }
static void c_quitf(const char *a) { (void)a; quit_ans('n'); }
static void c_savequit(const char *a) { (void)a; quit_ans('y'); }
static void c_cquit(const char *a) { quit_ans('n'); ed.exitcode = 1; (void)a; }
static void c_open(const char *a) { if (*a) { char *d = xstrdup(a); int l = -1, c = 0; char *q = strchr(d, ':'); if (q && isdigit((unsigned char)q[1]) && access(d, F_OK)) { *q = 0; sscanf(q + 1, "%d:%d", &l, &c); l--; c = MAX(0, c - 1); } open_at(d, l, c); free(d); } else picker_open(PK_FILES, "files", ed.cwd); }
static void c_new(const char *a) { if (*a) open_path(a); else { fresh(); set_mode(INSERT); } }
static void c_close(const char *a) { (void)a; close_buf(B_, false); }
static void c_closequit(const char *a) { if (ed.bufs.n > 1 && ed.root && ed.root->v) c_close(a); else c_quit(a); }    // split, then tab, then hyprcode
static void c_closef(const char *a) { (void)a; close_buf(B_, true); }
static void c_closeothers(const char *a) { (void)a; for (int i = ed.bufs.n - 1; i >= 0; i--) if (ed.bufs.v[i] != B_ && !buf_modified(ed.bufs.v[i])) close_buf(ed.bufs.v[i], true); }
static void c_reopen(const char *a) { (void)a; if (!ed.closed.n) { msg(0, "No closed files"); return; } char *p = ed.closed.v[--ed.closed.n]; open_path(p); free(p); }
static void c_reload(const char *a) { (void)a; if (buf_modified(B_)) { msg(2, "Unsaved changes: :reload! drops them"); return; } if (buf_reload(B_)) msg(1, "Reloaded"); }
static void c_reloadf(const char *a) { (void)a; if (buf_reload(B_)) msg(1, "Reloaded from disk (Ctrl+Z brings your version back)"); }
static int cur_i(void) { for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] == B_) return i; return 0; }
static void c_next(const char *a) { (void)a; view_open(ed.bufs.v[(cur_i() + 1) % ed.bufs.n]); }
static void c_prev(const char *a) { (void)a; view_open(ed.bufs.v[(cur_i() + ed.bufs.n - 1) % ed.bufs.n]); }
static void c_tabn(const char *a) { int i = atoi(a) - 1; if (i >= 0 && i < ed.bufs.n) view_open(ed.bufs.v[i]); }
static void c_lastfile(const char *a) { (void)a; Buf *n = NULL; for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] != B_ && (!n || ed.bufs.v[i]->used > n->used)) n = ed.bufs.v[i]; if (n) view_open(n); }
static void c_files(const char *a) { picker_open(PK_FILES, "files", ed.cwd); if (*a) picker_preset(a); }
static void c_pfiles(const char *a) { (void)a; picker_open(PK_FILES, "project files", ed.gitroot ? ed.gitroot : ed.cwd); }
static void c_explorer(const char *a) { char *p = *a ? abspath(a) : B_->path ? dir_name(B_->path) : xstrdup(ed.cwd); picker_open(PK_EXPLORE, NULL, strncmp(p, ed.cwd, strlen(ed.cwd)) || *a ? p : ed.cwd); free(p); }
static void c_buffers(const char *a) { (void)a; picker_open(PK_BUFFERS, "open files", NULL); }
static void c_recent(const char *a) { (void)a; picker_open(PK_RECENT, "recent files", NULL); }
static void c_grep(const char *a) {
    picker_open(PK_GREP, "search in files", ed.gitroot && !strncmp(ed.cwd, ed.gitroot, strlen(ed.gitroot)) ? ed.gitroot : ed.cwd);
    Sel *s = psel(V); size_t n = sto(s) - sfrom(s);
    if (*a) picker_preset(a);
    else if (n > (ed.mode == INSERT ? 0u : 1u) && n < 200 && tx_line(TX, sfrom(s)) == tx_line(TX, sto(s))) { char z[256]; tx_copy(TX, sfrom(s), n, z); z[n] = 0; picker_preset(z); }
}
static void c_palette(const char *a) { (void)a; picker_open(PK_COMMANDS, "commands", NULL); }
static void c_themes(const char *a) { (void)a; picker_open(PK_THEMES, "themes", NULL); }
static void c_theme(const char *a) { if (!*a) { c_themes(a); return; } if (!config_set("theme", a)) msg(3, "No theme called \"%s\"", a); }
static void c_config(const char *a) { (void)a; char *p = config_path(); if (access(p, F_OK)) config_write_default(p); open_path(p); free(p); }
static void c_luaconfig(const char *a) { (void)a; char *p = lua_path(); if (access(p, F_OK)) lua_write_default(p); open_path(p); free(p); }
static void c_lua(const char *a) { if (*a) lua_eval(a); else cmdline_open("lua "); }
static void c_configreload(const char *a) { (void)a; ed.msgk = 0; config_load(); if (ed.msgk < 2) msg(1, "Settings reloaded"); }
static void c_set(const char *a) {
    char *d = xstrdup(a), *v = strpbrk(d, " ="); 
    if (v) { *v++ = 0; while (*v == ' ' || *v == '=') v++; }
    if (!*d) msg(2, "Usage: :set NAME VALUE  (names: Ctrl+,)"); else if (config_set(d, v && *v ? v : "toggle")) { msg(0, "%s: %s", d, v && *v ? v : "toggled"); view_fix(V); } else msg(3, "Can't set \"%s\"", a);
    free(d);
}
static void c_lang(const char *a) { Lang *l = lang_named(a, (int)strlen(a)); if (!l) { msg(3, "No language called \"%s\"", a); return; } lsp_detach(B_); B_->lang = l; B_->hl.n = 0; B_->hl_valid = 0; lsp_attach(B_); }
static void c_cd(const char *a) { char *p = abspath(*a ? a : "~"); if (chdir(p)) msg(3, "%s: %s", p, strerror(errno)); else { free(ed.cwd); ed.cwd = xstrdup(p); git_discover(); msg(0, "%s", p); } free(p); }

// ── splits ──
static void c_vsplit(const char *a) { view_split(true); if (*a) open_path(a); }
static void c_hsplit(const char *a) { view_split(false); if (*a) open_path(a); }
static void c_splitclose(const char *a) { (void)a; if (ed.root->v) msg(0, "Only one split"); else view_close(V); }
static void c_splitnext(const char *a) { (void)a; view_next(); }
static void c_fl(const char *a) { (void)a; view_focus(0, -1); }
static void c_fr(const char *a) { (void)a; view_focus(0, 1); }
static void c_fu(const char *a) { (void)a; view_focus(-1, 0); }
static void c_fd(const char *a) { (void)a; view_focus(1, 0); }

// ── code ──
static char *word_here(void) { size_t p = cur_pos(B_, psel(V)), a = word_start(B_, p), b = word_end(B_, p); if (a == b) return NULL; char *z = xmalloc(b - a + 1); tx_copy(TX, a, b - a, z); z[b - a] = 0; return z; }
#define DEFRE "(?:(?<!\\w)(?:function\\*?|def|class|struct|enum|union|interface|type|trait|impl|fn|func|mod|module|namespace|const|let|var|val|static|macro_rules!|typedef|object|record|protocol)\\s+(?:\\([^)]*\\)\\s*)?[*&]*%s\\b|^\\s*#\\s*define\\s+%s\\b|^[A-Za-z_][\\w \\t*,<>:]*?[ \\t*]%s[ \\t]*\\([^;\\n]*$|\\}\\s*%s\\s*;|^\\s*%s\\s*(?:=[^=]|\\(\\)\\s*\\{))"
static void c_def(const char *a) {
    if (lsp_request(L_DEF, a)) return;
    char *w = word_here(); if (!w) return;          // no language server: look for something that defines it
    char *re = xfmt(DEFRE, w, w, w, w, w), *t = xfmt("definitions of %s", w); picker_grep_regex(re, t, true); free(re); free(t); free(w);
}
static void c_refs(const char *a) { if (lsp_request(L_REFS, a)) return; char *w = word_here(); if (!w) return; char *re = xfmt("\\b%s\\b", w), *t = xfmt("uses of %s", w); picker_grep_regex(re, t, false); free(re); free(t); free(w); }
static void nolsp(void) { const Lang *l = B_->lang; const char *st = lsp_status(B_); if (st) msg(2, "%s", st); else if (B_->srv) msg(2, "The language server can't do that"); else if (l->hint) msg(2, "Needs a language server: %s", pkg_hint(l->hint)); else msg(2, "No language server for %s", l->name); }
static void c_typedef(const char *a) { if (!lsp_request(L_TYPEDEF, a)) nolsp(); }
static void c_impl(const char *a) { if (!lsp_request(L_IMPL, a)) nolsp(); }
static void c_hover(const char *a) {
    size_t p = cur_pos(B_, psel(V)); Str o = {0};
    for (int i = 0; i < B_->diags.n; i++) { Diag *d = &B_->diags.v[i]; if (p >= d->a && p <= d->b) sfmt(&o, "%s%s%s%s", o.n ? "\n\n" : "", d->msg, d->src ? "  — " : "", d->src ? d->src : ""); }
    if (o.n) popup_show(o.p, false, p);
    else if (!lsp_request(L_HOVER, a)) nolsp();
    sfree(&o);
}
static void rename_done(const char *z) { if (*z && !lsp_rename(z)) msg(3, "Rename failed"); }
static void c_rename(const char *a) {
    if (lsp_can(B_, "renameProvider")) { if (*a) { rename_done(a); return; } char *w = word_here(); if (w) prompt_open("rename to", w, rename_done, NULL, NULL); free(w); return; }
    if (!sel_to_find(true)) return;                 // no server: put a cursor on every use in this file
    c_selmatches(""); if (ed.msgk == 1) msg(1, "%d uses in this file selected: type the new name", V->s.n); set_mode(INSERT);
}
static void c_action(const char *a) { if (!lsp_request(L_ACTIONS, a)) nolsp(); }
static void c_complete(const char *a) { (void)a; compl_trigger(true); }
static void c_symbols(const char *a) { if (!lsp_request(L_SYMBOLS, a)) { picker_open(PK_LOCS, "symbols", NULL);
        Re *r = re_new("^[ \\t]*(?:(?:export|default|public|private|protected|static|async|abstract|final|pub(?:\\([^)]*\\))?|unsafe|inline|extern|typedef)\\s+)*(?:function\\*?|def|class|struct|enum|union|interface|trait|impl|fn|func|type|module|namespace|macro_rules!|#\\s*define)\\s+[^\\n]*|^[A-Za-z_][\\w\\s*]*[\\s*]\\w+\\s*\\([^;\\n]*$|^#{1,6} [^\\n]*|^\\[[^\\n]*\\]\\s*$|^[.#@\\w][^\\n;{]*\\{", SF_REGEX | SF_CASE, NULL, 0);
        const char *t = tx_all(TX); size_t n = tx_len(TX), p = 0, x, y;
        while (r && re_exec(r, t, n, p, &x, &y) && y > x) { while (x < y && isspace((unsigned char)t[x])) x++; int l = tx_line(TX, x); size_t e = MIN(tx_eol(TX, l), x + 160); while (e > x && (isspace((unsigned char)t[e - 1]) || t[e - 1] == '{')) e--; char h[8]; size_t m = MIN(e - x, 7); memcpy(h, t + x, m); h[m] = 0;
            if (strncmp(h, "if", 2) && strncmp(h, "for", 3) && strncmp(h, "while", 5) && strncmp(h, "return", 6) && strncmp(h, "else", 4) && strncmp(h, "switch", 6)) { PkItem it = {.text = xstrndup(t + x, e - x), .path = xstrdup(B_->path ? B_->path : ""), .line = l, .col = (int)(x - tx_bol(TX, l))}; picker_add(it); }
            p = y; }
        re_free(r); picker_done(); } }
static void c_wsymbols(const char *a) { if (!lsp_request(L_WSYMBOLS, a)) nolsp(); }
static void c_diags(const char *a) {
    (void)a; picker_open(PK_LOCS, "problems", NULL); static const char *S[] = {"", "error", "warning", "info", "hint"};
    for (int k = 0; k < ed.bufs.n; k++) { Buf *b = ed.bufs.v[k]; for (int i = 0; i < b->diags.n; i++) { Diag *d = &b->diags.v[i]; int l = tx_line(&b->t, d->a); PkItem it = {.text = xfmt("%.*s", (int)strcspn(d->msg, "\n"), d->msg), .path = xstrdup(b->path ? b->path : ""), .note = xfmt("%s %s:%d", S[CLAMP(d->sev, 0, 4)], base_name(buf_name(b)), l + 1), .line = l, .col = (int)(d->a - tx_bol(&b->t, l))}; picker_add(it); } }
    picker_done();
}
static void diag_go(int dir) {
    size_t p = psel(V)->h; Diag *best = NULL, *wrap = NULL;
    for (int i = 0; i < B_->diags.n; i++) { Diag *d = &B_->diags.v[i]; if (dir > 0 ? d->a > p : d->a < p) { if (!best || (dir > 0 ? d->a < best->a : d->a > best->a)) best = d; } if (!wrap || (dir > 0 ? d->a < wrap->a : d->a > wrap->a)) wrap = d; }
    if (!best) best = wrap;
    if (best) goto_pos(best->a, best->a); else msg(1, "No problems in this file");
}
static void c_dnext(const char *a) { (void)a; diag_go(1); }
static void c_dprev(const char *a) { (void)a; diag_go(-1); }
static void c_gnext(const char *a) { (void)a; if (!git_goto_hunk(1)) msg(0, "No more changes below"); }
static void c_gprev(const char *a) { (void)a; if (!git_goto_hunk(-1)) msg(0, "No more changes above"); }
static void c_greset(const char *a) { (void)a; if (!ro()) git_reset_hunk(); }
static void c_gfiles(const char *a) { (void)a; git_changed_files(); }
static void c_restart(const char *a) { (void)a; lsp_restart(); }

// formatting: the language server if it can, otherwise the language's command line formatter
typedef struct { Buf *b; uint64_t ver; bool save; } Fmt;
static void fmt_done(int st, Str *out, Str *err, void *u) {
    Fmt f = *(Fmt *)u; free(u);
    if (!buf_alive(f.b)) return;
    if (st) msg(3, "Formatter: %.*s", err->n ? (int)strcspn(err->p, "\n") : 6, err->n ? err->p : "failed");
    else if (f.b->ver != f.ver) msg(2, "File changed while formatting: skipped");
    else if (out->n) { undo_begin(f.b, V->b == f.b ? V : NULL, U_OTHER); apply_text(f.b, out->p, out->n); undo_end(f.b, V->b == f.b ? V : NULL); if (!f.save) msg(1, "Formatted"); }
    if (f.save) buf_save(f.b, NULL, false);
    ed.dirty = true;
}
static bool fmt_ext(Buf *b, bool save) {
    const char *f = config_lang(b->lang->name, "formatter"); if (!f) f = b->lang->fmt;
    for (const char *s = f; s && *s;) {
        const char *e = strchrnul(s, '|'); char *cmd = xstrndup(s, (size_t)(e - s)), *av[24]; int n = 0;
        for (char *t = cmd, *sv; n < 23 && (t = strtok_r(t, " ", &sv)); t = NULL) av[n++] = !strcmp(t, "%") ? (b->path ? b->path : "x") : t;
        av[n] = NULL;
        char *exe = n ? find_exe(av[0], ed.gitroot ? ed.gitroot : ed.cwd) : NULL;
        if (exe) { av[0] = exe; Fmt *u = xmalloc(sizeof *u); *u = (Fmt){b, b->ver, save}; char *d = b->path ? dir_name(b->path) : NULL; job_run(av, d, tx_all(&b->t), tx_len(&b->t), fmt_done, u); free(d); free(exe); free(cmd); return true; }
        free(cmd); s = *e ? e + 1 : e;
    }
    return false;
}
void format_buf(Buf *b, bool sel, bool save) {
    if (sel && psel(V)->a != psel(V)->h && lsp_can(b, "documentRangeFormattingProvider")) { lsp_request(L_FORMAT_SEL, ""); return; }
    if (sel && psel(V)->a != psel(V)->h) { msg(2, "Can't format just a selection here: Shift+Alt+F formats the file"); return; }
    if (config_lang(b->lang->name, "formatter") && fmt_ext(b, save)) return;
    if (lsp_can(b, "documentFormattingProvider") && lsp_request(L_FORMAT, save ? "save" : "")) return;
    if (fmt_ext(b, save)) return;
    if (save) buf_save(b, NULL, false);
    else if (b->lang->fmt) msg(2, "No formatter found: install %.*s", (int)strcspn(b->lang->fmt, " |"), b->lang->fmt);
    else msg(2, "No formatter for %s", b->lang->name);
}
static void c_format(const char *a) { (void)a; if (!ro()) format_buf(B_, ed.mode == INSERT && V->s.n == 1 && psel(V)->a != psel(V)->h, false); }
static void c_formatsel(const char *a) { (void)a; if (!ro()) format_buf(B_, true, false); }

// ── shell ──
static void sh_done(int st, Str *out, Str *err, void *u) {
    (void)u; Str o = {0}; if (out->n) sput(&o, out->p, out->n); if (err->n) sput(&o, err->p, err->n);
    while (o.n && o.p[o.n - 1] == '\n') sdel(&o, o.n - 1, 1);
    if (!o.n) msg(st ? 3 : 1, st ? "Exited with %d" : "Done", st);
    else if (o.n < 200 && !strchr(o.p, '\n')) msg(st ? 3 : 0, "%s", o.p);
    else { Buf *b = buf_new(NULL); b->title = xstrdup("output"); buf_edit(b, 0, 0, o.p, o.n); view_open(b); sel_single(V, 0, 0); }
    sfree(&o); ed.dirty = true;
}
static void c_sh(const char *a) { if (!*a) { cmdline_open("sh "); return; } char *av[] = {"sh", "-c", (char *)a, NULL}; msg(0, "Running..."); job_run(av, ed.cwd, NULL, 0, sh_done, NULL); }
static void c_terminal(const char *a) {
    (void)a; const char *sh = getenv("SHELL"); char *av[] = {(char *)(sh && *sh ? sh : "sh"), NULL};
    run_fg(av, -1, false, "Type exit to go back to hyprcode", false);
}
static char *lastrun;
static void run_done(const char *z) {
    if (!*z) return;
    free(lastrun); lastrun = xstrdup(z);
    if (B_->path && buf_modified(B_) && !buf_save(B_, NULL, false)) return;
    char *av[] = {"sh", "-c", lastrun, NULL}; run_fg(av, -1, false, lastrun, true);
}
static void c_run(const char *a) {
    if (*a) { run_done(a); return; }
    static const char *R[][2] = {{"python", "python %s"}, {"bash", "bash %s"}, {"fish", "fish %s"}, {"javascript", "node %s"}, {"typescript", "node %s"}, {"go", "go run %s"}, {"lua", "lua %s"}, {"ruby", "ruby %s"}, {"perl", "perl %s"}, {"php", "php %s"}, {"rust", "cargo run"}, {"zig", "zig run %s"},
        {"c", "cc -Wall %s -o /tmp/hc-$$ && /tmp/hc-$$; rm -f /tmp/hc-$$"}, {"cpp", "c++ -Wall %s -o /tmp/hc-$$ && /tmp/hc-$$; rm -f /tmp/hc-$$"}};
    static const char *P[][2] = {{"Makefile", "make"}, {"Cargo.toml", "cargo run"}, {"PKGBUILD", "makepkg -f"}};
    char *g = lastrun ? xstrdup(lastrun) : NULL;
    if (!g && B_->path) {
        Str q = {0}; sputch(&q, '\''); for (const char *s = relpath(B_->path); *s; s++) if (*s == '\'') sputs(&q, "'\\''"); else sputch(&q, *s);
        sputch(&q, '\'');
        bool pkg = !strcmp(buf_name(B_), "PKGBUILD");
        for (int i = 0; i < LEN(P) && !g; i++) { char *f = xfmt("%s/%s", ed.cwd, P[i][0]); bool c = !strcmp(B_->lang->name, "c") || !strcmp(B_->lang->name, "cpp") || !strcmp(B_->lang->name, "rust") || !strcmp(B_->lang->name, "make") || pkg; if (c && !access(f, F_OK)) g = xstrdup(P[i][1]); free(f); }
        for (int i = 0; i < LEN(R) && !g; i++) if (!strcmp(R[i][0], B_->lang->name)) g = strstr(R[i][1], "%s") ? xfmt(R[i][1], q.p) : xstrdup(R[i][1]);
        sfree(&q);
    }
    prompt_open("run", g ? g : "", run_done, NULL, NULL); free(g);
}
static void goto_done(const char *z) { if (isdigit((unsigned char)*z)) c_goto(z); }
static void c_gotoask(const char *a) { (void)a; prompt_open("go to line", "", goto_done, NULL, NULL); }
static void pipe_fn(Buf *b, Sel *s, int i, const void *c) {
    (void)i; size_t lo = sfrom(s), hi = sto(s); char *av[] = {"sh", "-c", (char *)c, NULL}; Str o = {0}, w = {0};
    char *in = xstrndup(tx_ptr(&b->t, lo, hi - lo, &w), hi - lo);
    bool nl = hi > lo && in[hi - lo - 1] == '\n';
    if (job_sync(av, ed.cwd, in, hi - lo, &o, 10000)) { if (!nl && o.n && o.p[o.n - 1] == '\n') o.n--; buf_replace(b, lo, hi - lo, o.n ? o.p : "", o.n); s->a = lo; s->h = lo + o.n; } else msg(3, "Command failed: nothing changed");
    free(in); sfree(&o); sfree(&w);
}
static void c_pipe(const char *a) { if (!*a) { cmdline_open("pipe "); return; } edit_each(U_OTHER, pipe_fn, a); }
static void c_find(const char *a) { if (*a) { set_find(a, 0); search_next(1, false); } else find_open(false); }
static void c_replace(const char *a) { (void)a; if (!ro()) find_open(true); }
static void c_select(const char *a) { ext = true; run_action(a, false); ext = false; }
static void c_help(const char *a) { (void)a; help_open(); }
static void c_health(const char *a) { (void)a; Str o = {0}; char exe[PATH_MAX]; ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1); if (n > 0) { exe[n] = 0; char *q = xfmt("'%s' --health", exe); c_sh(q); free(q); } sfree(&o); }
static void c_nop(const char *a) { (void)a; }
static void c_nohl(const char *a) { (void)a; ed.find_hl = false; }

#define E C_EDIT
const Cmd CMDS[] = {
    {"save", "Save file", c_save, C_ARG}, {"save!", "Save, overwriting changes made on disk", c_savef, 0}, {"save-as", "Save under another name", c_saveas, C_ARG}, {"save-as!", "Save as, replacing an existing file", c_saveasf, C_ARG}, {"save-all", "Save every open file", c_saveall, 0},
    {"quit", "Quit (asks about unsaved files)", c_quit, 0}, {"quit!", "Quit and discard unsaved changes", c_quitf, 0}, {"save-quit", "Save everything and quit", c_savequit, 0}, {"cquit", "Quit with an error code (aborts git commit)", c_cquit, 0}, {"cut-or-quit", "Cut the selection, or quit if nothing is selected", c_cutquit, C_HIDE},
    {"open", "Open a file by path", c_open, C_ARG}, {"new", "New file", c_new, C_ARG}, {"close", "Close tab", c_close, 0}, {"close-or-quit", "Close split or tab, quit on the last one", c_closequit, 0}, {"close!", "Close tab and discard changes", c_closef, 0}, {"close-others", "Close all other saved tabs", c_closeothers, 0}, {"reopen", "Reopen the last closed tab", c_reopen, 0},
    {"reload", "Reload from disk", c_reload, 0}, {"reload!", "Reload from disk, dropping changes", c_reloadf, 0},
    {"files", "Find file in this folder", c_files, C_ARG}, {"project-files", "Find file in the git project", c_pfiles, 0}, {"explorer", "File explorer (new, rename, delete)", c_explorer, C_ARG}, {"buffers", "Open files", c_buffers, 0}, {"recent", "Recent files", c_recent, 0}, {"grep", "Search text in the project", c_grep, C_ARG}, {"changed-files", "Files changed since the last commit", c_gfiles, 0},
    {"palette", "All commands", c_palette, C_HIDE}, {"cmdline", "Type a command", c_cmdline, C_HIDE}, {"help", "Keys and help", c_help, 0}, {"health", "Check language servers and tools", c_health, 0},
    {"config", "Open settings", c_config, 0}, {"config-reload", "Reload settings", c_configreload, 0}, {"set", "Change a setting until restart", c_set, C_ARG}, {"theme", "Set theme by name", c_theme, C_ARG}, {"themes", "Pick a theme (live preview)", c_themes, 0}, {"language", "Set the file's language", c_lang, C_ARG}, {"cd", "Change folder", c_cd, C_ARG},
    {"next-tab", "Next tab", c_next, 0}, {"prev-tab", "Previous tab", c_prev, 0}, {"tab", "Go to tab N", c_tabn, C_ARG | C_HIDE}, {"last-file", "Switch to the last used file", c_lastfile, 0},
    {"vsplit", "Split side by side", c_vsplit, C_ARG}, {"hsplit", "Split top and bottom", c_hsplit, C_ARG}, {"split-close", "Close split", c_splitclose, 0}, {"split-next", "Next split", c_splitnext, 0}, {"focus-left", "Focus split on the left", c_fl, 0}, {"focus-right", "Focus split on the right", c_fr, 0}, {"focus-up", "Focus split above", c_fu, 0}, {"focus-down", "Focus split below", c_fd, 0},
    {"lua-config", "Your own code (init.lua)", c_luaconfig, 0}, {"lua", "Run a line of Lua", c_lua, 0},
    {"cut-line", "Cut the line; again to collect more", c_cutline, E}, {"run", "Run this file or a command", c_run, 0}, {"terminal", "Open a shell, exit comes back", c_terminal, 0}, {"goto-prompt", "Go to line...", c_gotoask, 0},
    {"undo", "Undo", c_undo, E}, {"redo", "Redo", c_redo, E}, {"copy", "Copy (whole line if nothing is selected)", c_copy, 0}, {"cut", "Cut (whole line if nothing is selected)", c_cut, E}, {"paste", "Paste", c_paste, E}, {"yank", "Copy inside the editor only", c_yank, 0}, {"paste-after", "Paste yanked text after", c_pafter, E}, {"paste-before", "Paste yanked text before", c_pbefore, E}, {"replace-yank", "Replace selection with yanked text", c_ryank, E},
    {"newline", "New line", c_newline, E | C_HIDE}, {"tab-key", "", c_tab, E | C_HIDE}, {"backspace", "Delete left", c_backspace, E | C_HIDE}, {"delete", "Delete selection or character", c_delete, E | C_HIDE}, {"change", "Delete selection and type", c_change, E | C_HIDE}, {"delete-word-left", "Delete word left", c_dwl, E}, {"delete-word-right", "Delete word right", c_dwr, E}, {"delete-line", "Delete line", c_delline, E},
    {"open-below", "New line below", c_openb, E}, {"open-above", "New line above", c_opena, E}, {"indent", "Indent lines", c_indent, E}, {"unindent", "Unindent lines", c_unindent, E}, {"comment", "Toggle comment", c_comment, E}, {"move-line-up", "Move line up", c_mlup, E}, {"move-line-down", "Move line down", c_mldown, E}, {"copy-line-up", "Duplicate line up", c_clup, E}, {"copy-line-down", "Duplicate line down", c_cldown, E}, {"join", "Join lines", c_join, E}, {"sort", "Sort selected lines", c_sort, E},
    {"lowercase", "lowercase selection", c_lower, E}, {"uppercase", "UPPERCASE selection", c_upper, E}, {"switch-case", "Switch case", c_swapcase, E}, {"replace-char", "Replace with a character", c_rchar, E}, {"surround-add", "Surround selection", c_sadd, E}, {"surround-replace", "Replace surrounding pair", c_srep, E}, {"surround-delete", "Delete surrounding pair", c_sdel, E}, {"pipe", "Pipe selection through a shell command", c_pipe, C_ARG}, {"pipe-prompt", "Pipe selection through a shell command", c_pipe, E | C_HIDE}, {"sh", "Run a shell command", c_sh, C_ARG},
    {"left", "Left", c_left, C_HIDE}, {"right", "Right", c_right, C_HIDE}, {"up", "Up", c_up, C_HIDE}, {"down", "Down", c_down, C_HIDE}, {"word-left", "Word left", c_wleft, C_HIDE}, {"word-right", "Word right", c_wright, C_HIDE}, {"home", "Line start (first text, then column 1)", c_home, C_HIDE}, {"line-start", "Column 1", c_bol, C_HIDE}, {"end", "Line end", c_end, C_HIDE}, {"top", "File start", c_top, C_HIDE}, {"bottom", "File end", c_bottom, C_HIDE},
    {"page-up", "Page up", c_pgup, C_HIDE}, {"page-down", "Page down", c_pgdn, C_HIDE}, {"half-up", "Half page up", c_hup, C_HIDE}, {"half-down", "Half page down", c_hdown, C_HIDE}, {"para-prev", "Previous block", c_pprev, C_HIDE}, {"para-next", "Next block", c_pnext, C_HIDE}, {"goto-line", "Go to line N", c_goto, C_ARG}, {"view-top", "Cursor to top of screen", c_vtop, C_HIDE}, {"view-middle", "Cursor to middle of screen", c_vmid, C_HIDE}, {"view-bottom", "Cursor to bottom of screen", c_vbot, C_HIDE}, {"center", "Center the cursor line", c_center, 0}, {"scroll-top", "Cursor line to top", c_ztop, C_HIDE}, {"scroll-bottom", "Cursor line to bottom", c_zbot, C_HIDE},
    {"hx-w", "Next word", c_hw, C_HIDE}, {"hx-b", "Previous word", c_hb, C_HIDE}, {"hx-e", "Word end", c_he, C_HIDE}, {"hx-W", "Next WORD", c_hW, C_HIDE}, {"hx-B", "Previous WORD", c_hB, C_HIDE}, {"hx-E", "WORD end", c_hE, C_HIDE}, {"find-char", "Find character", c_f, C_HIDE}, {"till-char", "Till character", c_t, C_HIDE}, {"find-char-back", "Find character back", c_F, C_HIDE}, {"till-char-back", "Till character back", c_T, C_HIDE},
    {"jump-back", "Back to where you were", c_jback, 0}, {"jump-forward", "Forward again", c_jfwd, 0}, {"last-edit", "Go to last edit", c_lastedit, 0}, {"match-bracket", "Matching bracket", c_match, 0},
    {"select", "Extend selection with a motion", c_select, C_ARG | C_HIDE}, {"select-all", "Select all", c_selall, 0}, {"select-line", "Select line (repeat for more)", c_selline, 0}, {"line-bounds", "Extend selection to whole lines", c_linebounds, C_HIDE}, {"expand", "Grow selection", c_expand, 0}, {"shrink", "Shrink selection", c_shrink, 0}, {"inside", "Select inside...", c_inside, C_HIDE}, {"around", "Select around...", c_around, C_HIDE},
    {"add-next", "Add cursor at the next match (first press selects the word)", c_addnext, 0}, {"add-above", "Add cursor above", c_addabove, 0}, {"add-below", "Add cursor below", c_addbelow, 0}, {"select-matches", "Select all matches", c_selmatches, 0}, {"split-lines", "One cursor per selected line", c_splitlines, 0}, {"select-regex", "Select matches inside the selection", c_selre, C_ARG}, {"split-regex", "Split the selection on a pattern", c_splitre, C_ARG}, {"keep-primary", "Back to one cursor", c_keep, C_HIDE}, {"collapse", "Drop selection", c_collapse, C_HIDE}, {"flip", "Swap selection ends", c_flip, C_HIDE}, {"next-cursor", "Next cursor", c_nextcur, C_HIDE}, {"prev-cursor", "Previous cursor", c_prevcur, C_HIDE},
    {"find", "Find in file", c_find, C_ARG}, {"replace", "Find and replace", c_replace, E}, {"find-next", "Next match", c_fnext, C_HIDE}, {"find-prev", "Previous match", c_fprev, C_HIDE}, {"find-word", "Search for the word under the cursor", c_findword, C_HIDE}, {"clear-search", "Stop highlighting matches", c_nohl, 0},
    {"complete", "Autocomplete", c_complete, E | C_HIDE}, {"definition", "Go to definition", c_def, 0}, {"type-definition", "Go to type definition", c_typedef, 0}, {"implementation", "Go to implementation", c_impl, 0}, {"references", "Find all usages", c_refs, 0}, {"hover", "Show documentation", c_hover, 0}, {"rename", "Rename symbol", c_rename, E}, {"code-action", "Quick fixes", c_action, E}, {"symbols", "Symbols in this file", c_symbols, 0}, {"workspace-symbols", "Symbols in the project", c_wsymbols, C_ARG}, {"diagnostics", "List problems", c_diags, 0}, {"next-diagnostic", "Next problem", c_dnext, 0}, {"prev-diagnostic", "Previous problem", c_dprev, 0}, {"format", "Format file", c_format, E}, {"format-selection", "Format selection", c_formatsel, E}, {"lsp-restart", "Restart language servers", c_restart, 0},
    {"next-change", "Next git change", c_gnext, 0}, {"prev-change", "Previous git change", c_gprev, 0}, {"reset-change", "Undo the git change under the cursor", c_greset, E},
    {"insert", "Insert mode", c_insert, C_HIDE}, {"insert-toggle", "Back to Insert mode", c_instog, C_HIDE}, {"append", "Insert after", c_append, C_HIDE}, {"insert-line-start", "Insert at line start", c_insI, C_HIDE}, {"insert-line-end", "Insert at line end", c_insA, C_HIDE}, {"normal", "Normal mode", c_normal, C_HIDE}, {"select-mode", "Select mode", c_selmode, C_HIDE}, {"escape", "Drop extra cursors, then Normal mode", c_escape, C_HIDE},
    {"nop", "Do nothing", c_nop, C_HIDE},
};
const int NCMDS = LEN(CMDS);
static const char *ALIAS[][2] = {{"w", "save"}, {"write", "save"}, {"w!", "save!"}, {"wa", "save-all"}, {"q", "quit"}, {"q!", "quit!"}, {"qa", "quit"}, {"qa!", "quit!"}, {"wq", "save-quit"}, {"x", "save-quit"}, {"wqa", "save-quit"}, {"cq", "cquit"}, {"o", "open"}, {"e", "open"}, {"n", "new"}, {"bc", "close"}, {"bc!", "close!"}, {"buffer-close", "close"}, {"bn", "next-tab"}, {"bp", "prev-tab"}, {"rl", "reload"}, {"rl!", "reload!"}, {"fmt", "format"}, {"vs", "vsplit"}, {"hs", "hsplit"}, {"g", "goto-line"}, {"noh", "clear-search"}, {"lang", "language"}, {"s", "sort"}};
const Cmd *cmd_find(const char *n) {
    for (int i = 0; i < LEN(ALIAS); i++) if (!strcmp(ALIAS[i][0], n)) { n = ALIAS[i][1]; break; }
    for (int i = cmd_count() - 1; i >= 0; i--) if (!strcmp(cmd_at(i)->name, n)) return cmd_at(i);     // Lua first: scripts may replace a command
    return NULL;
}
static void run_one(const char *line, bool key) {
    while (*line == ':' || *line == ' ') line++;
    char nm[64]; size_t n = strcspn(line, " "); snprintf(nm, sizeof nm, "%.*s", (int)n, line);
    const char *arg = line + n; while (*arg == ' ') arg++;
    if (!strcmp(nm, "tab") && !*arg) strcpy(nm, "tab-key");
    const Cmd *c = cmd_find(nm);
    if (!c) { if (isdigit((unsigned char)*nm)) { ed.count = atoi(nm); c_goto(""); } else msg(3, "No command called \"%s\"", nm); return; }
    if (key && (c->flags & C_EDIT) && ed.mode != INSERT && cfg.normal_ro) { msg(2, "Normal mode is read-only: press i to edit"); return; }
    char *a = xstrdup(arg);
    if (c->fn) c->fn(a); else lua_cmd(lua_cmd_index(c), a);
    free(a);
}
void run_action(const char *act, bool key) {
    char *d = xstrdup(act);
    for (char *l = d, *sv; (l = strtok_r(l, "\n", &sv)); l = NULL) run_one(l, key);
    free(d);
    if (V && !ed.quit) { sels_norm(V); view_fix(V); }
}
void run_cmdline(const char *l) { run_action(l, false); }

// ── input ──
void handle_key(Key k) {
    if (lua_key(k)) return;
    if (ui_key(k)) { if (V) view_fix(V); return; }
    if (ed.msgk != 9) { *ed.msg = 0; ed.msgk = 0; }
    popup_close();
    if (ed.await) { void (*f)(Key) = ed.await; ed.await = NULL; if (k.k != K_ESC) { f(k); sels_norm(V); view_fix(V); } return; }
    if (ed.npend && k.k == K_ESC) { ed.npend = 0; ed.count = 0; return; }
    if (ed.mode != INSERT && !ed.npend && !k.m && k.k >= (ed.count ? '0' : '1') && k.k <= '9') { ed.count = MIN(ed.count, 1000000) * 10 + (int)(k.k - '0'); return; }
    ed.pend[ed.npend++] = k;
    const char *act; int r = bind_find(ed.mode, ed.pend, ed.npend, &act);
    if (r == 0 && ed.npend < 4) return;
    int np = ed.npend; ed.npend = 0;
    if (r > 0) {
        bool ins = ed.mode == INSERT; uint64_t ver = B_->ver; Buf *b = B_;
        char *a = xstrdup(act); run_action(a, true); free(a);
        if (!ed.npend && !ed.await) ed.count = 0;
        if (ins && compl_active()) { if (b == B_ && ver != B_->ver) compl_typed(); else if (strcmp(act, "complete")) compl_close(); }
        return;
    }
    ed.count = 0;
    if (ed.mode == INSERT && np == 1 && k.k < K_BASE && !(k.m & ~MOD_S) && k.k >= 32) {
        char z[4]; int n = u8enc(k.k, z);
        insert_text(z, (size_t)n, true);
        view_fix(V);
        compl_typed();
    }
}
static size_t press_at; static int clicks; static int64_t click_t; static int click_x, click_y;
static const Buf *press_b;
void handle_mouse(Event *e) {
    if (ui_mouse(e)) return;
    if (e->btn == MB_UP || e->btn == MB_DOWN) { View *v = view_hit(e->y, e->x); if (!v) { if (e->y == 0 && e->press) { if (e->btn == MB_UP) c_prev(""); else c_next(""); } return; } int n = cfg.scroll_lines * (e->btn == MB_UP ? -1 : 1); if (!cfg.wrap && (e->mods & MOD_S)) v->left = MAX(0, v->left + n * 3); else view_scroll(v, n); return; }
    if (!e->press) return;
    int t;
    if (e->y == 0 && cfg.bufferline && ed.bufs.n > 1 && !e->drag) { if ((t = tab_hit(e->x)) >= 0) { if (e->btn == MB_MID) close_buf(ed.bufs.v[t], false); else view_open(ed.bufs.v[t]); } return; }
    View *v = e->drag ? V : view_hit(e->y, e->x);
    if (!v) return;
    size_t p;
    compl_close(); popup_close();
    if (e->drag) {
        if (e->btn != MB_LEFT || v->b != press_b) return;       // the press was in another file
        if (e->y < v->y) view_scroll(v, -1); else if (e->y >= v->y + v->h) view_scroll(v, 1);
        view_click(v, e->y, e->x, &p);
        size_t a = MIN(press_at, tx_len(&v->b->t)); while (a && a < tx_len(&v->b->t) && (tx_at(&v->b->t, a) & 0xC0) == 0x80) a--;    // text may have changed since
        if (clicks == 2) { size_t lo = MIN(a, p), hi = MAX(a, p); lo = word_start(v->b, lo); hi = word_end(v->b, hi); if (p < a) sel_single(v, hi, lo); else sel_single(v, lo, hi); }
        else if (clicks >= 3) { int l0 = tx_line(&v->b->t, MIN(a, p)), l1 = tx_line(&v->b->t, MAX(a, p)); if (p < a) sel_single(v, tx_bol(&v->b->t, l1 + 1), tx_bol(&v->b->t, l0)); else sel_single(v, tx_bol(&v->b->t, l0), tx_bol(&v->b->t, l1 + 1)); }
        else sel_single(v, a, p);
        return;
    }
    ed.v = v; *ed.msg = 0;
    view_click(v, e->y, e->x, &p);
    if (e->btn == MB_MID) { sel_single(v, p, p); if (ed.mode == INSERT) { Str o = {0}; char *av[] = {"wl-paste", "--primary", "--no-newline", NULL}; if (job_sync(av, NULL, NULL, 0, &o, 1500) && o.n) paste_text(o.p, o.n); sfree(&o); } return; }
    if (e->btn != MB_LEFT) return;
    int64_t now = now_ms();
    clicks = now - click_t < 400 && abs(e->x - click_x) < 2 && e->y == click_y ? clicks % 3 + 1 : 1;
    click_t = now; click_x = e->x; click_y = e->y; press_at = p; press_b = v->b;
    if (e->mods & MOD_A) { Sel s = {p, p, -1}; vpush(v->s, s); v->pri = v->s.n - 1; sels_norm(v); return; }
    if (e->mods & MOD_S) { psel(v)->h = p; press_at = psel(v)->a; return; }
    if (e->mods & MOD_C) { goto_pos(p, p); c_def(""); return; }
    if (clicks == 2) sel_single(v, word_start(v->b, p), word_end(v->b, p));
    else if (clicks == 3) { int l = tx_line(&v->b->t, p); sel_single(v, tx_bol(&v->b->t, l), tx_bol(&v->b->t, l + 1)); }
    else sel_single(v, p, p);
}

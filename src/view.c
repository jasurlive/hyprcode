// Splits, line layout (wrapping, tabs, inlay hints) and drawing.
#include "hc.h"

// ── layout of one line ──
static int hint_first(Buf *b, size_t p) {
    int lo = 0, hi = b->hints.n;
    while (lo < hi) { int m = (lo + hi) / 2; if (b->hints.v[m].pos < p) lo = m + 1; else hi = m; }
    return lo;
}
// Lays out bytes [i, l->n) starting at (row, col); stops after row "r1", or once past column "c1".
// Everything a wrapped row depends on is where it starts, so a long line is kept as a list of row starts and only the rows in view are laid out.
typedef struct { int i, col; } Ck;
typedef struct { Buf *b; uint64_t ver; size_t bol; int n, W, tw, ind, hints, rows, endcol; unsigned used; VEC(Ck) ck; } Long;
#define LONG_LINE 16384
#define CK_STEP 2048
static void run(Buf *b, Layout *l, int i, int row, int col, int ind, int W, int r1, int c1, Long *rec) {
    int tw = b->tabw, brk = -1, first = 0, h = cfg.hints ? hint_first(b, l->bol + (size_t)i) : b->hints.n;
    const char *s = l->s - l->off;
    static const bool SEP[256] = {[' '] = 1, ['-'] = 1, [','] = 1, [';'] = 1};
    l->g.n = 0;
    bool plain = h >= b->hints.n && c1 == INT_MAX && !(rec && W == INT_MAX);
    vreserve(l->g, rec ? 8 : l->n - i + 8);
    while (i <= l->n) {
        if (plain && rec) vreserve(l->g, l->g.n + W + 8);
        if (plain) {                                // most text is this: one byte, one column
            Glyph *g = l->g.v + l->g.n, *g0 = g; int e = i + MIN(l->n - 1 - i, W - col);
            for (unsigned char c; i < e && (c = (unsigned char)s[i]) >= 0x20 && c < 0x7F && (unsigned char)s[i + 1] < 0x80; i++, col++, g++) {
                *g = (Glyph){i, 1, row, col, 1, NULL};
                if (SEP[c]) brk = (int)(g - l->g.v) + 1;
            }
            l->g.n += (int)(g - g0);
        }
        Glyph g = {.i = i, .row = row, .col = col};
        if (h < b->hints.n && b->hints.v[h].pos == l->bol + (size_t)i) { g.hint = &b->hints.v[h++]; g.w = MIN(g.hint->w, W / 2); }
        else {
            if (i == l->n) break;
            unsigned char c = (unsigned char)s[i];
            if (c == '\t') { g.len = 1; g.w = tw - col % tw; }
            else if (c < 0x80 && (i + 1 == l->n || (unsigned char)s[i + 1] < 0x80)) { g.len = 1; g.w = 1; }
            else g.len = cluster(s + i, (size_t)MIN(l->n - i, 512), &g.w);
        }
        if (col + g.w > W && col > (row ? ind : 0)) {
            row++; col = ind;
            if (brk > first && brk < l->g.n) {      // carry the unfinished word over
                int d = l->g.v[brk].col - ind;
                for (int k = brk; k < l->g.n; k++) { l->g.v[k].row = row; l->g.v[k].col -= d; col = l->g.v[k].col + l->g.v[k].w; }
                first = brk;
            } else first = l->g.n;
            brk = -1;
            g.row = row; g.col = col;
            if (g.len && s[i] == '\t') g.w = tw - col % tw;
            if (rec) {                              // only counting: keep the row start, drop the glyphs before it
                int start = first < l->g.n ? l->g.v[first].i : i;
                vpush(rec->ck, ((Ck){start, ind}));
                memmove(l->g.v, l->g.v + first, sizeof(Glyph) * (size_t)(l->g.n - first)); l->g.n -= first; first = 0;
            }
        }
        if (row > r1 && l->g.n && l->g.v[l->g.n - 1].row > r1) break;
        if (col > c1) break;
        if (rec && W == INT_MAX) { if (i >= rec->ck.v[rec->ck.n - 1].i + CK_STEP && g.len) vpush(rec->ck, ((Ck){i, col})); l->g.n = 0; }
        vpush(l->g, g);
        col += g.w;
        if (g.len && (s[i] == ' ' || s[i] == '\t' || s[i] == '-' || s[i] == ',' || s[i] == ';')) brk = l->g.n;
        i += g.len;
    }
    l->rows = row + 1; l->endcol = col;
}
static int wrap_w(View *v) { return cfg.wrap ? MAX(v->w - 1, 4) : INT_MAX; }
static int indent_w(Buf *b, const Layout *l, int W) {
    int ind = 0;
    if (cfg.wrap && cfg.wrap_indent) for (int i = 0; i < l->n; i++) { char c = tx_at(&b->t, l->bol + (size_t)i); if (c == ' ') ind++; else if (c == '\t') ind += b->tabw - ind % b->tabw; else break; if (ind > W / 2) return 0; }
    return ind;
}
static Long *long_line(View *v, Layout *l) {        // row starts, remembered until the text or the width changes
    static Long pool[8]; static unsigned tick;
    Buf *b = v->b; int W = wrap_w(v); Long *o = &pool[0]; int nh = cfg.hints ? b->hints.n : 0;
    for (int k = 0; k < LEN(pool); k++) {
        Long *q = &pool[k];
        if (q->b == b && q->ver == b->ver && q->bol == l->bol && q->n == l->n && q->W == W && q->tw == b->tabw && q->hints == nh && q->ck.n) { q->used = ++tick; return q; }
        if (q->used < o->used) o = q;
    }
    o->ck.n = 0; o->b = b; o->ver = b->ver; o->bol = l->bol; o->n = l->n; o->W = W; o->tw = b->tabw; o->hints = nh; o->used = ++tick; o->ind = indent_w(b, l, W);
    vpush(o->ck, ((Ck){0, 0}));
    Layout t = {.bol = l->bol, .n = l->n}; t.s = tx_ptr(&b->t, l->bol, (size_t)l->n, &t.tmp);
    run(b, &t, 0, 0, 0, o->ind, W, INT_MAX, INT_MAX, o);
    o->rows = t.rows; o->endcol = t.endcol;
    vfree(t.g); sfree(&t.tmp);
    return o;
}
static void window(View *v, Layout *l, Long *g, int k0, int k1) {   // glyphs of checkpoints k0..k1
    k0 = CLAMP(k0, 0, g->ck.n - 1); k1 = CLAMP(k1, k0, g->ck.n - 1);
    int from = g->ck.v[k0].i, to = k1 + 1 < g->ck.n ? MIN(g->ck.v[k1 + 1].i + 4096, l->n) : l->n; bool w = g->W != INT_MAX;
    l->off = from; l->s = tx_ptr(&v->b->t, l->bol + (size_t)from, (size_t)(to - from), &l->tmp);
    int n = l->n; l->n = to;
    run(v->b, l, from, w ? k0 : 0, g->ck.v[k0].col, g->ind, g->W, w ? k1 : INT_MAX, !w && k1 + 1 < g->ck.n ? g->ck.v[k1 + 1].col : INT_MAX, NULL);
    l->n = n; l->rows = g->rows; l->endcol = g->endcol;
}
static bool head(View *v, int line, Layout *l) {    // true when the line is a long one
    Buf *b = v->b; l->bol = tx_bol(&b->t, line); l->n = (int)MIN(tx_eol(&b->t, line) - l->bol, (size_t)INT_MAX - 4096); l->off = 0;
    return l->n > LONG_LINE;
}
static void whole(View *v, Layout *l) {
    Buf *b = v->b; int W = wrap_w(v);
    l->s = tx_ptr(&b->t, l->bol, (size_t)l->n, &l->tmp);
    vreserve(l->g, l->n + 8);
    run(b, l, 0, 0, 0, indent_w(b, l, W), W, INT_MAX, INT_MAX, NULL);
}
static int ck_col(const Long *g, int col) { int lo = 0, hi = g->ck.n; while (lo + 1 < hi) { int m = (lo + hi) / 2; if (g->ck.v[m].col <= col) lo = m; else hi = m; } return lo; }
static int ck_pos(const Long *g, int i) { int lo = 0, hi = g->ck.n; while (lo + 1 < hi) { int m = (lo + hi) / 2; if (g->ck.v[m].i <= i) lo = m; else hi = m; } return lo; }
// the part of a line that shows rows r0..r1 and columns c0..c1
static void layout(View *v, int line, Layout *l, int r0, int r1, int c0, int c1) {
    if (!head(v, line, l)) { whole(v, l); return; }
    Long *g = long_line(v, l);
    if (cfg.wrap) window(v, l, g, r0, r1); else window(v, l, g, ck_col(g, c0), ck_col(g, c1));
}
static Layout L1;
static int line_rows(View *v, int line) {
    if (!cfg.wrap) return 1;
    Buf *b = v->b;
    size_t p = tx_bol(&b->t, line), n = tx_eol(&b->t, line) - p;
    if (!b->hints.n && n * (size_t)b->tabw < (size_t)MAX(v->w - 1, 4)) return 1;
    // one frame asks for the same line many times
    static struct { Buf *b; uint64_t ver; size_t p; uint32_t n; int w, tab, rows; const Hint *h; } memo[256];
    int k = (int)((p * 2654435761u >> 7) & 255); const Hint *h = cfg.hints && b->hints.n ? b->hints.v : NULL;
    if (memo[k].b == b && memo[k].ver == b->ver && memo[k].p == p && memo[k].n == (uint32_t)n && memo[k].w == v->w && memo[k].tab == b->tabw + cfg.wrap_indent * 1000 && memo[k].h == h && !b->hints.n) return memo[k].rows;
    int r;
    if (head(v, line, &L1)) r = long_line(v, &L1)->rows; else { whole(v, &L1); r = L1.rows; }
    memo[k].b = b; memo[k].ver = b->ver; memo[k].p = p; memo[k].n = (uint32_t)n; memo[k].w = v->w; memo[k].tab = b->tabw + cfg.wrap_indent * 1000; memo[k].h = h; memo[k].rows = r;
    return r;
}
void view_locate(View *v, size_t pos, int *row, int *col) {
    int line = tx_line(&v->b->t, pos);
    if (head(v, line, &L1)) { Long *g = long_line(v, &L1); int k = ck_pos(g, (int)(pos - L1.bol)); window(v, &L1, g, k, k); } else whole(v, &L1);
    int i = (int)(pos - L1.bol), lo = 0, hi = L1.g.n;
    *row = L1.rows - 1; *col = L1.endcol;
    while (lo < hi) { int m = (lo + hi) / 2; if (L1.g.v[m].i + MAX(L1.g.v[m].len, 1) <= i || (!L1.g.v[m].len && L1.g.v[m].i <= i)) lo = m + 1; else hi = m; }
    if (lo < L1.g.n) { *row = L1.g.v[lo].row; *col = L1.g.v[lo].col; }
}
size_t view_at(View *v, int line, int row, int col) {
    line = CLAMP(line, 0, tx_lines(&v->b->t) - 1);
    if (head(v, line, &L1)) { int n = long_line(v, &L1)->rows; if (row < 0 || row >= n) row = n - 1; }
    layout(v, line, &L1, row, row, col, col);
    if (row < 0 || row >= L1.rows) row = L1.rows - 1;
    int last = -1;
    for (int k = 0; k < L1.g.n; k++) {
        Glyph *g = &L1.g.v[k];
        if (g->row > row) break;
        if (g->row < row || !g->len) continue;
        if (g->col <= col || last < 0) last = k; else break;
    }
    if (last < 0) return L1.bol + (size_t)(L1.n);
    Glyph *g = &L1.g.v[last];
    if (row == L1.rows - 1 && col >= g->col + g->w) return L1.bol + (size_t)(g->i + g->len >= L1.n || col >= L1.endcol ? L1.n : g->i + g->len);
    return L1.bol + (size_t)g->i;
}
void view_vmove(View *v, size_t *pos, int *goal, int dir) {
    int line = tx_line(&v->b->t, *pos), row, col;
    view_locate(v, *pos, &row, &col);
    int rows = L1.rows;
    if (*goal < 0) *goal = col;
    if (dir > 0) {
        if (row + 1 < rows) row++;
        else if (line + 1 < tx_lines(&v->b->t)) { line++; row = 0; }
        else { *pos = tx_len(&v->b->t); return; }
    } else {
        if (row > 0) row--;
        else if (line > 0) { line--; row = line_rows(v, line) - 1; }
        else { *pos = 0; return; }
    }
    *pos = view_at(v, line, row, *goal);
}

// ── scrolling ──
static void rows_back(View *v, int *line, int *row, int k) {
    while (k > *row) { if (!*line) { *row = 0; return; } k -= *row + 1; --*line; *row = line_rows(v, *line) - 1; }
    *row -= k;
}
void view_scroll(View *v, int k) {
    if (k < 0) { rows_back(v, &v->top, &v->sub, -k); return; }
    int last = tx_lines(&v->b->t) - 1;
    while (k > 0) {
        int left = line_rows(v, v->top) - 1 - v->sub;
        if (k <= left) { v->sub += k; return; }
        if (v->top >= last) return;
        k -= left + 1; v->top++; v->sub = 0;
    }
}
size_t cur_pos(const Buf *b, const Sel *s) { return ed.mode != INSERT && s->h > s->a ? tx_prev(&b->t, s->h) : s->h; }
void view_fix(View *v) {
    if (v->h <= 0 || !v->s.n) return;
    size_t p = cur_pos(v->b, psel(v));
    int line = tx_line(&v->b->t, p), row, col;
    view_locate(v, p, &row, &col);
    v->top = MIN(v->top, tx_lines(&v->b->t) - 1);
    if (!cfg.wrap) {
        int m = MIN(6, v->w / 4);
        if (col < v->left + m) v->left = MAX(0, col - m);
        if (col >= v->left + v->w - m) v->left = col - v->w + m + 1;
    } else v->left = 0;
    int off = MIN(cfg.scrolloff, (v->h - 1) / 2);
    int hl = line, hr = row, ll = line, lr = row;
    rows_back(v, &hl, &hr, off);                    // highest allowed top is "off" rows above the cursor
    rows_back(v, &ll, &lr, v->h - 1 - off);
    bool above = v->top > hl || (v->top == hl && v->sub > hr), below = v->top < ll || (v->top == ll && v->sub < lr);
    if (v->center || (above && v->top - hl > v->h) || (below && ll - v->top > v->h)) {
        v->top = line; v->sub = row; rows_back(v, &v->top, &v->sub, v->h / 2); v->center = false;
    } else if (above) { v->top = hl; v->sub = hr; }
    else if (below) { v->top = ll; v->sub = lr; }
}

// ── splits ──
static void each(Node *n, void (*fn)(View *, void *), void *u) { if (!n) return; if (n->v) fn(n->v, u); else { each(n->a, fn, u); each(n->b, fn, u); } }
void view_each(void (*fn)(View *, void *), void *u) { each(ed.root, fn, u); }
static Node *node_of(Node *n, View *v) { if (!n || n->v == v) return n; if (n->v) return NULL; Node *r = node_of(n->a, v); return r ? r : node_of(n->b, v); }
static int tabs_h(void) { return cfg.bufferline && ed.bufs.n > 1; }
static void place(Node *n, int y, int x, int h, int w, bool solo) {
    n->y = y; n->x = x; n->h = h; n->w = w;
    if (n->v) {
        View *v = n->v;
        int lines = tx_lines(&v->b->t), d = 3;
        for (int k = 1000; k <= lines; k *= 10) { d++; if (k > 100000000) break; }
        v->gw = MIN(d + 2, w / 2);
        v->y = y + !solo; v->x = x + v->gw; v->h = MAX(h - !solo, 0); v->w = MAX(w - v->gw, 1);
        return;
    }
    if (n->cols) { int a = CLAMP((int)((float)w * n->ratio), 1, MAX(1, w - 2)); place(n->a, y, x, h, a, false); place(n->b, y, x + a + 1, h, MAX(w - a - 1, 1), false); }
    else { int a = CLAMP((int)((float)h * n->ratio), 1, MAX(1, h - 1)); place(n->a, y, x, a, w, false); place(n->b, y + a, x, MAX(h - a, 1), w, false); }
}
static int bar_h(void) { return cfg.keybar && ROWS > 9; }
void views_layout(void) { if (ed.root) place(ed.root, tabs_h(), 0, ROWS - 1 - tabs_h() - bar_h(), COLS, ed.root->v != NULL); }
View *view_open(Buf *b) {
    if (!ed.root) { ed.root = xcalloc(1, sizeof(Node)); ed.v = ed.root->v = xcalloc(1, sizeof(View)); }
    View *v = ed.v;
    if (v->b == b) return v;
    if (v->b) { sels_copy(&v->b->last, &v->s); v->b->last_top = v->top; v->b->used = now_ms(); }
    v->b = b; v->expand.n = 0; v->left = 0;
    sels_copy(&v->s, &b->last);
    if (!v->s.n) { Sel z = {0, 0, -1}; vpush(v->s, z); }
    v->pri = v->s.n - 1;
    v->sub = 0;
    if (b->last_top >= 0) v->top = b->last_top; else { v->top = 0; v->center = tx_line(&b->t, psel(v)->h) > 0; }
    sels_norm(v);
    b->used = now_ms() + 1;
    views_layout();
    if (b->path) {
        for (int i = 0; i < ed.recent.n; i++) if (!strcmp(ed.recent.v[i], b->path)) { free(ed.recent.v[i]); vdel(ed.recent, i); break; }
        vins(ed.recent, 0, xstrdup(b->path));
    }
    beat(b->hint_due = now_ms() + 100);
    return v;
}
View *view_split(bool cols) {
    Node *n = node_of(ed.root, ed.v);
    if (cols ? n->w < 30 : n->h < 6) { msg(2, "Not enough room to split"); return ed.v; }
    View *o = n->v, *v = xcalloc(1, sizeof *v);
    v->b = o->b; v->top = o->top; v->sub = o->sub; v->pri = o->pri;
    sels_copy(&v->s, &o->s);
    n->a = xcalloc(1, sizeof(Node)); n->b = xcalloc(1, sizeof(Node));
    n->a->v = o; n->b->v = v; n->a->up = n->b->up = n; n->v = NULL; n->cols = cols; n->ratio = 0.5f;
    ed.v = v;
    views_layout();
    view_fix(o); view_fix(v);
    return v;
}
void view_close(View *v) {
    Node *n = node_of(ed.root, v), *p = n->up;
    if (!p) return;
    sels_copy(&v->b->last, &v->s);
    Node *k = p->a == n ? p->b : p->a, *up = p->up;
    *p = *k; p->up = up;
    if (p->a) { p->a->up = p; p->b->up = p; }
    free(k); free(n); vfree(v->s); vfree(v->expand);
    if (ed.v == v) { Node *f = p; while (!f->v) f = f->a; ed.v = f->v; }
    free(v);
    views_layout();
}
typedef struct { int y, x; View *r; } Hit;
static void hit_fn(View *v, void *u) { Hit *h = u; if (h->y >= v->y - 1 && h->y < v->y + v->h && h->x >= v->x - v->gw && h->x < v->x + v->w) h->r = v; }
View *view_hit(int y, int x) { Hit h = {y, x, NULL}; view_each(hit_fn, &h); return h.r; }
void view_focus(int dy, int dx) {
    View *v = ed.v; int row, col;
    view_locate(v, psel(v)->h, &row, &col);
    int y = dy < 0 ? v->y - 2 : dy > 0 ? v->y + v->h : v->y + v->h / 2, x = dx < 0 ? v->x - v->gw - 2 : dx > 0 ? v->x + v->w + 1 : v->x + v->w / 2;
    View *t = view_hit(y, x);
    if (t) ed.v = t;
}
typedef struct { View *first, *next; bool seen; } Nx;
static void next_fn(View *v, void *u) { Nx *n = u; if (!n->first) n->first = v; if (n->seen && !n->next) n->next = v; if (v == ed.v) n->seen = true; }
void view_next(void) { Nx n = {0}; view_each(next_fn, &n); ed.v = n.next ? n.next : n.first; }
bool view_click(View *v, int y, int x, size_t *pos) {
    int line = v->top, sub = v->sub, r = CLAMP(y - v->y, 0, MAX(v->h - 1, 0));
    int last = tx_lines(&v->b->t) - 1;
    for (; r > 0; r--) { if (sub + 1 < line_rows(v, line)) sub++; else if (line < last) { line++; sub = 0; } else { *pos = tx_len(&v->b->t); return true; } }
    *pos = view_at(v, line, sub, MAX(0, x - v->x + v->left));
    return true;
}

// ── drawing ──
static uint32_t sevcol(int s) { return s == 1 ? th.red : s == 2 ? th.yellow : s == 3 ? th.blue : th.muted; }
static int indent_of(Buf *b, int line) {            // columns; -1 for a blank line
    size_t p = tx_bol(&b->t, line), e = tx_eol(&b->t, line); int c = 0;
    for (; p < e; p++) { unsigned char k = tx_at(&b->t, p); if (k == ' ') c++; else if (k == '\t') c += b->tabw - c % b->tabw; else return c; }
    return -1;
}
bool screen_pos(View *v, size_t p, int *y, int *x) {
    int line = tx_line(&v->b->t, p), row, col, cy = -v->sub;
    if (line < v->top || line > v->top + v->h) return false;
    for (int k = v->top; k < line && cy < v->h; k++) cy += line_rows(v, k);
    view_locate(v, p, &row, &col);
    cy += row; col -= v->left;
    *y = v->y + cy; *x = v->x + col;
    return cy >= 0 && cy < v->h && col >= 0 && col < v->w;
}
static VEC(uint8_t) tk;
static void draw_view(View *v, bool solo) {
    static Layout l; static Sels hits;
    Buf *b = v->b;
    bool act = v == ed.v;
    int lines = tx_lines(&b->t), x0 = v->x - v->gw;
    Style bg = {th.fg, th.bg, 0, 0};
    if (!solo) {
        Style h = {act ? th.strong : th.muted, th.panel, 0, act ? AT_BOLD : 0};
        fill(v->y - 1, x0, 1, v->gw + v->w, h);
        int k = text(v->y - 1, x0 + 1, v->gw + v->w - 4, buf_name(b), -1, h);
        if (buf_modified(b)) { h.fg = th.accent; text(v->y - 1, x0 + 2 + k, 1, "●", -1, h); }
    }
    fill(v->y, x0, v->h, v->gw + v->w, bg);
    int cline = tx_line(&b->t, cur_pos(b, psel(v)));
    hits.n = 0;
    if (ed.find_hl && ed.find && act) {
        int end = MIN(v->top + v->h, lines - 1);
        size_t lo = tx_bol(&b->t, v->top), hi = tx_eol(&b->t, end);
        if (hi - lo < (4 << 20)) search_all(lo, hi, &hits, 20000);
    }
    size_t br = SIZE_MAX, br2 = SIZE_MAX;
    if (act && v->s.n == 1) { size_t c = cur_pos(b, psel(v)); br2 = match_bracket(b, c); br = c; if (br2 == SIZE_MAX && ed.mode == INSERT && c && psel(v)->a == psel(v)->h) { br2 = match_bracket(b, c - 1); br = c - 1; } }
    LexState st = buf_state(b, v->top);
    int hi = 0, y = 0, sub = v->sub;
    for (int line = v->top; line < lines && y < v->h; line++, sub = 0) {
        layout(v, line, &l, sub, sub + v->h - y - 1, v->left, v->left + v->w);
        int ln = MIN(l.n, 100000);
        static Str lt; const char *ls = l.n > LONG_LINE ? tx_ptr(&b->t, l.bol, (size_t)ln, &lt) : l.s, *S = l.s - l.off;
        vreserve(tk, ln + 8);
        st = lex_line(b->lang, ls, ln, st, tk.v);
        size_t eol = l.bol + (size_t)l.n;
        bool here = act && line == cline && cfg.cursorline;
        uint32_t lbg = here ? th.line : th.bg;
        // gutter
        int sev = 0; const Diag *dg = NULL;
        for (int i = 0; i < b->diags.n; i++) { Diag *d = &b->diags.v[i]; if (d->a >= l.bol && d->a <= eol && (!sev || d->sev < sev)) { sev = d->sev; dg = d; } }
        int vis = MIN(l.rows - sub, v->h - y);
        if (here) fill(v->y + y, x0, vis, v->gw + v->w, (Style){th.fg, lbg, 0, 0});
        if (!sub) {
            char nb[16]; int nn = cfg.relnum && line != cline && act ? abs(line - cline) : line + 1;
            int k = snprintf(nb, sizeof nb, "%d", nn);
            Style ns = {line == cline && act ? th.strong : th.faint, lbg, 0, 0};
            text(v->y + y, x0 + v->gw - 1 - k, k, nb, k, ns);
            if (sev) text(v->y + y, x0, 1, "●", -1, (Style){sevcol(sev), lbg, 0, 0});
        }
        uint8_t mark = line < b->marks.n ? b->marks.v[line] : 0;
        if (mark) for (int r = 0; r < vis; r++) put(v->y + y + r, x0 + v->gw - 1, mark == 4 ? "▔" : "▎", 3, 1, (Style){mark == 1 ? th.green : mark == 2 ? th.blue : th.red, lbg, 0, 0});
        // text
        int si = 0, lo = 0, hi2 = v->s.n;
        while (lo < hi2) { int m = (lo + hi2) / 2; if (sto(&v->s.v[m]) < l.bol) lo = m + 1; else hi2 = m; }
        si = lo;
        while (hi < hits.n && hits.v[hi].h <= l.bol) hi++;
        int h2 = hi, lead = 0;
        while (lead < ln && (ls[lead] == ' ' || ls[lead] == '\t')) lead++;
        for (int k = 0; k < l.g.n; k++) {
            Glyph *g = &l.g.v[k];
            if (g->row < sub) continue;
            int gy = y + g->row - sub, gx = g->col - v->left;
            if (gy >= v->h) break;
            size_t p = l.bol + (size_t)g->i;
            if (g->hint) { if (gx >= 0 && gx + g->w <= v->w) text(v->y + gy, v->x + gx, g->w, g->hint->s, g->hint->n, (Style){th.faint, lbg, 0, AT_ITALIC}); continue; }
            if (gx < 0 || gx + (g->len && S[g->i] == '\t' ? 1 : g->w) > v->w) continue;
            Style s = th.tok[g->i < ln ? tk.v[g->i] : 0];
            s.bg = lbg;
            while (h2 < hits.n && hits.v[h2].h <= p) h2++;
            bool hit = h2 < hits.n && hits.v[h2].a <= p, now = hit && v->s.n == 1 && hits.v[h2].a == sfrom(psel(v)) && hits.v[h2].h == sto(psel(v));
            if (hit) s.bg = th.sel;                 // the other matches stay quiet
            while (si < v->s.n && sto(&v->s.v[si]) < p) si++;
            bool cur = false;
            for (int q = si; q < v->s.n && sfrom(&v->s.v[q]) <= p; q++) {
                Sel *e = &v->s.v[q];
                if (p >= sfrom(e) && p < sto(e)) s.bg = th.sel;
                if (cur_pos(b, e) == p && (q != v->pri || !act)) cur = true;
            }
            if (now) { s.bg = th.yellow; s.fg = th.bg; s.at = AT_BOLD; }     // the match you are on
            else if (p == br2 || (p == br && br2 != SIZE_MAX)) { s.at |= AT_BOLD; s.fg = th.accent; if (s.bg == lbg) s.bg = th.border; }
            for (int d = 0; dg && d < b->diags.n; d++) { Diag *e = &b->diags.v[d]; if (p >= e->a && p < MAX(e->b, e->a + 1) && e->sev <= 3) { s.at |= AT_CURL; s.ul = sevcol(e->sev); break; } }
            if (cur && act) { s.bg = th.accent; s.fg = th.on_accent; }
            unsigned char c = (unsigned char)S[g->i];
            if (c == '\t' || (c == ' ' && g->i < lead)) {
                bool guide = cfg.guides && g->i < lead && g->col && g->col % b->tabw == 0 && !g->row && !cur;
                for (int w = 0; w < g->w && gx + w < v->w; w++) { Style z = s; if (w) { z.at = 0; if (cur) z.bg = lbg; } put(v->y + gy, v->x + gx + w, " ", 1, 1, z); }
                if (guide) { s.fg = th.border; s.at = 0; put(v->y + gy, v->x + gx, "▏", 3, 1, s); }
            } else if (c < 0x20 || c == 0x7F) { s.fg = th.red; put(v->y + gy, v->x + gx, "·", 2, 1, s); }
            else if (c >= 0x80 && g->len == 1) { s.fg = th.red; put(v->y + gy, v->x + gx, "\xEF\xBF\xBD", 3, 1, s); }
            else put(v->y + gy, v->x + gx, S + g->i, g->len, g->w, s);
        }
        int ey = y + l.rows - 1 - sub, ex = l.endcol - v->left;
        if (!l.n && cfg.guides) {                   // carry guides through blank lines
            int in = -1;
            for (int k = line + 1; k < MIN(lines, line + 40) && in < 0; k++) in = indent_of(b, k);
            for (int c = b->tabw; c < in; c += b->tabw) if (c - v->left >= 0 && c - v->left < v->w) put(v->y + y, v->x + c - v->left, "▏", 3, 1, (Style){th.border, lbg, 0, 0});
        }
        if (ey < v->h && ex >= 0 && ex < v->w) {
            for (int q = si; q < v->s.n && sfrom(&v->s.v[q]) <= eol; q++) {
                Sel *e = &v->s.v[q];
                bool cur = cur_pos(b, e) == eol && (q != v->pri || !act);
                if (cur && act) put(v->y + ey, v->x + ex, " ", 1, 1, (Style){th.on_accent, th.accent, 0, 0});
                else if (sfrom(e) <= eol && sto(e) > eol) put(v->y + ey, v->x + ex, " ", 1, 1, (Style){th.fg, th.sel, 0, 0});
            }
            if (dg && cfg.eol_diag && v->w - ex > 8) {
                int nl = (int)strcspn(dg->msg, "\n");
                text(v->y + ey, v->x + ex + 2, v->w - ex - 3, dg->msg, nl, (Style){sevcol(sev), lbg, 0, AT_ITALIC});
            }
        }
        y += vis;
    }
    if (act && !ui_active()) {
        int cy, cx;
        if (screen_pos(v, cur_pos(b, psel(v)), &cy, &cx)) term_cursor(cy, cx, ed.mode == INSERT ? 6 : ed.mode == NORMAL ? 2 : 4);
        else term_cursor(-1, 0, 2);
    }
}
void draw_buf_preview(Buf *b, int line, int h0, int h1, int y, int x, int h, int w) {
    int n = tx_lines(&b->t), top = MAX(0, MIN(line - h / 3, n - h));
    LexState st = buf_state(b, top);
    static Str tmp;
    for (int r = 0; r < h && top + r < n; r++) {
        size_t p = tx_bol(&b->t, top + r); int len = (int)MIN(tx_eol(&b->t, top + r) - p, 4000), col = 0, cw;
        const char *s = tx_ptr(&b->t, p, (size_t)len, &tmp);
        vreserve(tk, len + 8);
        st = lex_line(b->lang, s, len, st, tk.v);
        bool on = top + r == line && h1 >= 0;
        if (on) fill(y + r, x, 1, w, (Style){th.fg, th.line, 0, 0});
        char nb[16]; int k = snprintf(nb, sizeof nb, "%4d ", top + r + 1);
        text(y + r, x, w, nb, k, (Style){on ? th.accent : th.faint, on ? th.line : th.bg, 0, 0});
        for (int i = 0; i < len; col += cw) {
            int g = cluster(s + i, (size_t)(len - i), &cw);
            if (s[i] == '\t') cw = b->tabw - col % b->tabw;
            if (k + col + cw > w) break;
            Style z = th.tok[tk.v[i]]; z.bg = on ? th.line : th.bg;
            if (on && i >= h0 && i < h1) { z.bg = th.sel; z.at |= AT_BOLD; }
            if ((unsigned char)s[i] < 0x20) for (int c = 0; c < cw; c++) put(y + r, x + k + col + c, " ", 1, 1, z); else put(y + r, x + k + col, s + i, g, cw, z);
            i += g;
        }
    }
}

// ── tab bar and status line ──
static struct { int a, b, i; } tabx[256];
static int ntabx;
int tab_hit(int x) { for (int i = 0; i < ntabx; i++) if (x >= tabx[i].a && x < tabx[i].b) return tabx[i].i; return -1; }
static void tab_label(int i, char *o, size_t n) {
    Buf *b = ed.bufs.v[i]; const char *nm = base_name(buf_name(b)); bool dup = false;
    for (int j = 0; j < ed.bufs.n; j++) if (j != i && !strcmp(base_name(buf_name(ed.bufs.v[j])), nm)) dup = true;
    if (dup && b->path) { char *d = dir_name(b->path); snprintf(o, n, "%s/%s", base_name(d), nm); free(d); } else snprintf(o, n, "%s", nm);
}
uint32_t git_color(char c) { return c == 'M' ? th.yellow : c == 'A' || c == 'U' ? th.green : c == 'R' ? th.blue : th.red; }
static int tab_w(int i, const char *s) { return strwidth(s, (int)strlen(s)) + 2 + (buf_modified(ed.bufs.v[i]) ? 2 : 0) + (git_letter(ed.bufs.v[i]->path, false) ? 2 : 0); }
static void draw_tabs(void) {
    static int off;
    ntabx = 0;
    if (!tabs_h()) return;
    fill(0, 0, 1, COLS, (Style){th.muted, th.panel, 0, 0});
    char s[128]; int x = 0, a = 0, z = 0;
    for (int i = 0; i < ed.bufs.n; i++) { tab_label(i, s, sizeof s); int w = tab_w(i, s); if (ed.bufs.v[i] == ed.v->b) { a = x; z = x + w; } x += w; }
    if (z - off > COLS) off = z - COLS;
    if (a < off) off = a;
    if (x <= COLS) off = 0;
    x = -off;
    for (int i = 0; i < ed.bufs.n && x < COLS; i++) {
        Buf *b = ed.bufs.v[i]; bool on = b == ed.v->b;
        tab_label(i, s, sizeof s);
        int w = tab_w(i, s); char g = git_letter(b->path, false);
        Style st = {on ? th.strong : th.muted, on ? th.bg : th.panel, 0, on ? AT_BOLD : 0};
        if (x >= 0) {
            fill(0, x, 1, w, st);
            int p = x + 1; Style ds = st; ds.fg = th.accent;
            if (buf_modified(b)) { text(0, p, COLS - p, "●", -1, ds); p += 2; }      // ● name U
            text(0, p, MIN(x + w - p, COLS - p), s, -1, st);
            if (g) { st.fg = git_color(g); text(0, x + w - 2, COLS - x - w + 2, &g, 1, st); }
        } else if (x + w > 0) fill(0, 0, 1, x + w, st);
        if (ntabx < LEN(tabx)) { tabx[ntabx].a = x; tabx[ntabx].b = x + w; tabx[ntabx++].i = i; }
        x += w;
    }
}
static int right_min;                               // the right side of the status line stops here
static int right(int x, uint32_t fg, int at, const char *f, ...) {
    char t[256]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a);
    int w = strwidth(t, (int)strlen(t));
    if (x - w - 2 < right_min) return x;
    text(ROWS - 1, x - w, w, t, -1, (Style){fg, th.panel, 0, (uint8_t)at});
    return x - w - 2;
}
// the nano line: ^K Cut line …
static void draw_bar(void) {
    static const char *K[][2] = {{"^S", "Save"}, {"^Q", "Close"}, {"M-H", "Help"}, {"^P", "Files"}, {"^F", "Find"}, {"^K", "Cut line"}, {"^U", "Paste"}, {"^Z", "Undo"}, {"M-P", "Commands"}, {"M-C", "Comment"}, {"M-G", "Go to line"}, {"^E", "Explorer"}, {"F5", "Run"}};
    if (!bar_h()) return;
    int y = ROWS - 2, x = 1; fill(y, 0, 1, COLS, (Style){th.muted, th.bg, 0, 0});
    for (int i = 0; i < LEN(K); i++) {
        int a = (int)strlen(K[i][0]), z = (int)strlen(K[i][1]); if (x + a + z + 2 > COLS) break;
        text(y, x, a, K[i][0], -1, (Style){th.accent, th.bg, 0, AT_BOLD}); text(y, x + a + 1, z, K[i][1], -1, (Style){th.muted, th.bg, 0, 0}); x += a + z + 4;
    }
}
static void draw_status(void) {
    View *v = ed.v; Buf *b = v->b; int y = ROWS - 1;
    Style base = {th.muted, th.panel, 0, 0};
    fill(y, 0, 1, COLS, base);
    static const char *M[] = {" INSERT ", " NORMAL ", " SELECT "};
    uint32_t mc = ed.mode == INSERT ? th.green : ed.mode == NORMAL ? th.blue : th.purple;
    int x = text(y, 0, COLS, M[ed.mode], -1, (Style){th.bg, mc, 0, AT_BOLD}) + 1;
    right_min = COLS / 3;
    if (*ed.msg) {                                  // a message takes the place of the name, in its own colour, and is shown whole if it can be
        int mw = strwidth(ed.msg, (int)strlen(ed.msg)) + 2, room = MAX(0, COLS - x); uint32_t bg = ed.msgk == 1 ? th.green : ed.msgk == 2 ? th.yellow : ed.msgk == 3 ? th.red : th.accent;
        Style s = {th.bg, bg, 0, AT_BOLD}; mw = MIN(mw, room);
        fill(y, x, 1, mw, s); text(y, x + 1, MAX(0, mw - 1), ed.msg, -1, s);
        x += mw; right_min = MAX(right_min, x);
    } else {
    if (buf_modified(b)) x += text(y, x, 2, "● ", -1, (Style){th.accent, th.panel, 0, 0});
    x += text(y, x, COLS / 3, buf_name(b), -1, (Style){th.fg, th.panel, 0, 0});
    char g = git_letter(b->path, false); if (g) { x++; x += text(y, x, 1, &g, 1, (Style){git_color(g), th.panel, 0, AT_BOLD}); }
    if (b->root) x += text(y, x, 6, " root", -1, (Style){th.yellow, th.panel, 0, 0});
    if (b->readonly) x += text(y, x, 12, " read-only", -1, (Style){th.yellow, th.panel, 0, 0});
    }
    x += 2;
    int r = COLS - 1, e = 0, w = 0;
    r = right(r, th.muted, 0, "%s", b->lang->name);
    const char *us = lua_status(); if (us && *us) r = right(r, th.accent, 0, "%s", us);
    if (b->crlf) r = right(r, th.muted, 0, "CRLF");
    size_t p = cur_pos(b, psel(v)); int line = tx_line(&b->t, p), n = tx_lines(&b->t), col = 1;
    for (size_t q = tx_bol(&b->t, line), lim = MIN(p, q + 100000); q < lim; q = tx_next(&b->t, q)) col++;
    int mk = line < b->marks.n ? b->marks.v[line] : 0;   // on a git change the percentage takes its colour
    r = right(r, mk == 1 ? th.green : mk == 2 ? th.blue : mk ? th.red : th.muted, mk ? AT_UNDER : 0, "%d%%", n > 1 ? line * 100 / (n - 1) : 100);
    r = right(r, th.muted, 0, "%d:%d", line + 1, col);
    if (v->s.n > 1) r = right(r, th.accent, AT_BOLD, "%d sels", v->s.n);
    else if (sto(psel(v)) - sfrom(psel(v)) > (ed.mode == INSERT ? 0u : 1u)) {
        size_t a = sfrom(psel(v)), z = sto(psel(v)); int nl = tx_line(&b->t, z) - tx_line(&b->t, a);
        if (nl) r = right(r, th.accent, 0, "%d lines", nl + (tx_bol(&b->t, tx_line(&b->t, z)) != z)); else r = right(r, th.accent, 0, "%zu selected", z - a);
    }
    for (int i = 0; i < b->diags.n; i++) { if (b->diags.v[i].sev == 1) e++; else if (b->diags.v[i].sev == 2) w++; }
    if (w) r = right(r, th.yellow, 0, "▲ %d", w);
    if (e) r = right(r, th.red, 0, "● %d", e);
    const char *ls = lsp_status(b);
    if (ls && *ls) r = right(r, th.faint, 0, "%s", ls);
    if (ed.npend || ed.count) { char t[80] = ""; if (ed.count) snprintf(t, sizeof t, "%d", ed.count); for (int i = 0; i < ed.npend; i++) { char k[32]; key_name(ed.pend[i], k, sizeof k); size_t q = strlen(t); snprintf(t + q, sizeof t - q, "%s%s", q ? " " : "", k); } r = right(r, th.accent, AT_BOLD, "%s", t); }
    if (!*ed.msg) {
        // the full text of the problem under the cursor beats the branch name
        const Diag *d = NULL;
        for (int i = 0; i < b->diags.n; i++) if (p >= b->diags.v[i].a && p <= b->diags.v[i].b && (!d || b->diags.v[i].sev < d->sev)) d = &b->diags.v[i];
        if (d) { char t[300]; snprintf(t, sizeof t, "%.*s", (int)MIN(strcspn(d->msg, "\n"), 290), d->msg); text(y, x, MAX(0, r - x), t, -1, (Style){sevcol(d->sev), th.panel, 0, 0}); }
        else if (ed.branch) text(y, x, MAX(0, r - x), ed.branch, -1, (Style){th.faint, th.panel, 0, 0});
    }
}
static void sep(Node *n) {
    if (n->v) return;
    if (n->cols) for (int r = 0; r < n->h; r++) put(n->y + r, n->b->x - 1, "│", 3, 1, (Style){th.border, th.bg, 0, 0});
    sep(n->a); sep(n->b);
}
static void dv(View *v, void *u) { draw_view(v, *(bool *)u); }
void draw_all(void) {
    views_layout();
    bool solo = ed.root->v != NULL;
    term_cursor(-1, 0, 2);
    view_each(dv, &solo);
    sep(ed.root);
    draw_tabs();
    draw_bar();
    draw_status();
    ui_draw();
    term_flush();
}

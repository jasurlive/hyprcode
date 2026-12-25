// Text storage: gap buffer + gap array of line starts.
// Line starts before the line gap are absolute; those after it are stored as distance from the end,
// so an edit at the gap never has to touch them.
#include "hc.h"

void tx_init(Text *t, char *data, size_t n, size_t cap) {
    *t = (Text){0};
    if (!data) { cap = 256; data = xmalloc(cap); n = 0; }
    t->b = data; t->cap = cap; t->gs = n; t->ge = cap;
    int lines = 1;
    for (const char *p = data, *e = data + n; (p = memchr(p, '\n', (size_t)(e - p))); p++) lines++;
    t->lcap = lines + 256;
    t->ln = xmalloc(sizeof *t->ln * (size_t)t->lcap);
    int i = 0;
    t->ln[i++] = 0;
    for (const char *p = data, *e = data + n; (p = memchr(p, '\n', (size_t)(e - p))); p++) t->ln[i++] = (size_t)(p - data) + 1;
    t->lgs = i; t->lge = t->lcap;
}
void tx_free(Text *t) { free(t->b); free(t->ln); *t = (Text){0}; }

static void gap_to(Text *t, size_t p) {
    if (p < t->gs) { size_t k = t->gs - p; memmove(t->b + t->ge - k, t->b + p, k); t->gs -= k; t->ge -= k; }
    else if (p > t->gs) { size_t k = p - t->gs; memmove(t->b + t->gs, t->b + t->ge, k); t->gs += k; t->ge += k; }
}
int tx_line(const Text *t, size_t p) {
    int lo = 0, hi = tx_lines(t) - 1;               // last line whose start is <= p
    while (lo < hi) { int m = lo + (hi - lo + 1) / 2; if (tx_bol(t, m) <= p) lo = m; else hi = m - 1; }
    return lo;
}
size_t tx_eol(const Text *t, int l) { return l + 1 < tx_lines(t) ? tx_bol(t, l + 1) - 1 : tx_len(t); }

void tx_replace(Text *t, size_t p, size_t del, const char *ins, size_t n) {
    size_t len = tx_len(t);
    p = MIN(p, len); del = MIN(del, len - p);
    // line gap: starts <= p go before it, the rest after
    int l = tx_line(t, p) + 1;
    while (t->lgs > l) t->ln[--t->lge] = len - t->ln[--t->lgs];
    while (t->lgs < l) { t->ln[t->lgs] = len - t->ln[t->lge]; t->lgs++; t->lge++; }
    while (t->lge < t->lcap && len - t->ln[t->lge] <= p + del) t->lge++;   // starts inside the deleted range
    gap_to(t, p);
    t->ge += del;
    if (t->ge - t->gs < n) {
        size_t tail = t->cap - t->ge, ncap = t->cap + n + MIN(t->cap / 2, (size_t)1 << 20) + 256;
        t->b = xrealloc(t->b, ncap);
        memmove(t->b + ncap - tail, t->b + t->ge, tail);
        t->ge = ncap - tail; t->cap = ncap;
    }
    if (n) memcpy(t->b + t->gs, ins, n);
    t->gs += n;
    for (const char *q = ins, *e = ins + n; n && (q = memchr(q, '\n', (size_t)(e - q))); q++) {
        if (t->lgs == t->lge) {
            int tail = t->lcap - t->lge, ncap = t->lcap * 2 + 256;
            t->ln = xrealloc(t->ln, sizeof *t->ln * (size_t)ncap);
            memmove(t->ln + ncap - tail, t->ln + t->lge, sizeof *t->ln * (size_t)tail);
            t->lge = ncap - tail; t->lcap = ncap;
        }
        t->ln[t->lgs++] = p + (size_t)(q - ins) + 1;
    }
}
void tx_copy(const Text *t, size_t p, size_t n, char *d) {
    size_t k = p < t->gs ? MIN(n, t->gs - p) : 0;
    if (k) memcpy(d, t->b + p, k);
    if (n > k) memcpy(d + k, t->b + p + k + (t->ge - t->gs), n - k);
}
const char *tx_ptr(const Text *t, size_t p, size_t n, Str *s) {
    if (p + n <= t->gs) return t->b + p;
    if (p >= t->gs) return t->b + p + (t->ge - t->gs);
    sclear(s);
    if (s->cap < n + 1) { s->p = xrealloc(s->p, n + 1); s->cap = n + 1; }
    tx_copy(t, p, n, s->p);
    s->n = n; s->p[n] = 0;
    return s->p;
}
const char *tx_all(Text *t) { gap_to(t, tx_len(t)); return t->b; }
size_t tx_next(const Text *t, size_t p) {
    size_t len = tx_len(t);
    if (p >= len) return len;
    if (tx_at(t, p) == 10 || (tx_at(t, p) < 0x80 && tx_at(t, p + 1) < 0x80)) return p + 1;
    char tmp[64]; size_t n = MIN(len - p, sizeof tmp); int w;
    tx_copy(t, p, n, tmp);
    return p + (size_t)cluster(tmp, n, &w);
}
size_t tx_prev(const Text *t, size_t p) {
    if (!p) return 0;
    if (tx_at(t, p - 1) < 0x80) return p - 1;
    // walk clusters forward from a safe point (after an ASCII byte) so both directions agree
    size_t q = p - 1, lim = p > 96 ? p - 96 : 0;
    while (q > lim && tx_at(t, q - 1) >= 0x80) q--;
    if (q > 0 && tx_at(t, q - 1) != '\n') q--;
    while (q < p && (tx_at(t, q) & 0xC0) == 0x80) q++;
    size_t last = q;
    while (q < p) { last = q; q = tx_next(t, q); }
    return last;
}

// Searching, on top of PCRE2 with its JIT.
#define PCRE2_CODE_UNIT_WIDTH 8
#include "hc.h"
#include <pcre2.h>

// before 10.34 PCRE2 refused text that isn't valid UTF-8, so there is a second, byte-wise pattern for that
#ifndef PCRE2_MATCH_INVALID_UTF
#define OLD_PCRE 1
#define PCRE2_MATCH_INVALID_UTF 0
#endif
struct Re { pcre2_code *c, *raw; pcre2_match_data *m; bool jit; };

Re *re_new(const char *pat, unsigned f, char *err, size_t en) {
    if (!*pat) return NULL;
    Str p = {0};
    if (f & SF_WORD) sputs(&p, "\\b(?:");
    if (f & SF_REGEX) sputs(&p, pat);
    else {
        sputs(&p, "\\Q");
        for (const char *s = pat; *s; s++) { if (s[0] == '\\' && s[1] == 'E') { sputs(&p, "\\E\\\\E\\Q"); s++; } else sputch(&p, *s); }
        size_t k = strlen(pat);
        if (k && pat[k - 1] == '\\') { p.n--; p.p[p.n] = 0; sputs(&p, "\\E\\\\"); } else sputs(&p, "\\E");
    }
    if (f & SF_WORD) sputs(&p, ")\\b");
    bool upper = false, ascii = true;
    for (const char *s = pat; *s; s++) {
        if ((unsigned char)*s >= 0x80) ascii = false;
        if ((f & SF_REGEX) && *s == '\\' && s[1]) { s++; continue; }
        if (isupper((unsigned char)*s)) upper = true;
    }
    uint32_t o = PCRE2_MULTILINE | (!(f & SF_CASE) && !upper ? PCRE2_CASELESS : 0);
    if ((f & SF_REGEX) || !ascii) o |= PCRE2_UTF | PCRE2_MATCH_INVALID_UTF;
    int e; PCRE2_SIZE off;
    pcre2_code *c = pcre2_compile((PCRE2_SPTR)p.p, p.n, o, &e, &off, NULL);
#ifdef OLD_PCRE
    int e2; PCRE2_SIZE o2; pcre2_code *raw = c && (o & PCRE2_UTF) ? pcre2_compile((PCRE2_SPTR)p.p, p.n, o & ~(uint32_t)PCRE2_UTF, &e2, &o2, NULL) : NULL;
#endif
    sfree(&p);
    if (!c) { if (err) pcre2_get_error_message(e, (PCRE2_UCHAR *)err, en); return NULL; }
    Re *r = xcalloc(1, sizeof *r);
    r->c = c;
#ifdef OLD_PCRE
    r->raw = raw;
#endif
    r->jit = !pcre2_jit_compile(c, PCRE2_JIT_COMPLETE);
    r->m = pcre2_match_data_create_from_pattern(c, NULL);
    return r;
}
void re_free(Re *r) { if (r) { pcre2_code_free(r->c); pcre2_code_free(r->raw); pcre2_match_data_free(r->m); free(r); } }
bool re_exec(Re *r, const char *s, size_t n, size_t from, size_t *a, size_t *b) {
    if (from > n) return false;
    int e = pcre2_match(r->c, (PCRE2_SPTR)s, n, from, 0, r->m, NULL);
    if (e < PCRE2_ERROR_PARTIAL && r->raw) e = pcre2_match(r->raw, (PCRE2_SPTR)s, n, from, 0, r->m, NULL);
    if (e < 0) return false;
    PCRE2_SIZE *v = pcre2_get_ovector_pointer(r->m);
    *a = v[0]; *b = v[1];
    return v[1] >= v[0];
}
bool re_subst(Re *r, const char *s, size_t n, size_t a, const char *rep, bool regex, Str *out) {
    if (!regex) { sputs(out, rep); return true; }
#ifndef PCRE2_SUBSTITUTE_REPLACEMENT_ONLY         // 10.38: older ones return the whole text, so cut the middle out
#define PCRE2_SUBSTITUTE_REPLACEMENT_ONLY 0
    size_t ma, mb; if (!re_exec(r, s, n, a, &ma, &mb)) return false;
    size_t skip = ma, tail = n - mb;
#else
    size_t skip = 0, tail = 0;
#endif
    PCRE2_SIZE cap = 256 + skip + tail;
    for (int t = 0; t < 2; t++) {
        PCRE2_UCHAR *o = xmalloc(cap);
        PCRE2_SIZE k = cap;
        int e = pcre2_substitute(r->c, (PCRE2_SPTR)s, n, a, PCRE2_SUBSTITUTE_OVERFLOW_LENGTH | PCRE2_SUBSTITUTE_REPLACEMENT_ONLY | PCRE2_SUBSTITUTE_EXTENDED | PCRE2_SUBSTITUTE_UNSET_EMPTY | PCRE2_SUBSTITUTE_UNKNOWN_UNSET, NULL, NULL, (PCRE2_SPTR)rep, PCRE2_ZERO_TERMINATED, o, &k);
        if (e >= 0) { sput(out, o + skip, k - skip - tail); free(o); return true; }
        free(o);
        if (e != PCRE2_ERROR_NOMEMORY) return false;
        cap = k + 1;
    }
    return false;
}

static Re *cached(void) {                           // compiled form of ed.find
    static Re *r; static char *pat; static unsigned fl;
    if (!ed.find || !*ed.find) return NULL;
    if (pat && !strcmp(pat, ed.find) && fl == ed.findf) return r;
    re_free(r); free(pat);
    pat = xstrdup(ed.find); fl = ed.findf;
    return r = re_new(pat, fl, NULL, 0);
}
int search_all(size_t lo, size_t hi, Sels *out, int max) {
    Re *r = cached();
    out->n = 0;
    if (!r || !ed.v) return 0;
    static Str tmp;
    Text *t = &ed.v->b->t;
    bool whole = lo == 0 && hi >= tx_len(t);
    const char *s = whole ? tx_all(t) : tx_ptr(t, lo, hi - lo, &tmp);
    size_t n = MIN(hi, tx_len(t)) - lo, p = 0, a, b;
    while (out->n < max && re_exec(r, s, n, p, &a, &b)) {
        if (b == a) { p = b + 1; if (p > n) break; continue; }
        Sel m = {lo + a, lo + b, -1};
        vpush(*out, m);
        p = b;
    }
    return out->n;
}
bool search_next(int dir, bool extend) {
    Re *r = cached();
    if (!r) { msg(2, ed.find && *ed.find ? "Search pattern isn't valid" : "Nothing to search for yet: Ctrl+F"); return false; }
    View *v = ed.v; Text *t = &v->b->t;
    const char *s = tx_all(t);
    size_t n = tx_len(t), a = 0, b = 0, from = sfrom(psel(v)), to = sto(psel(v));
    bool ok = false, wrapped = false;
    if (dir > 0) {
        for (size_t p = to; (ok = re_exec(r, s, n, p, &a, &b)) && a == b; p = b + 1) if (b >= n) { ok = false; break; }
        if (!ok) { wrapped = true; for (size_t p = 0; (ok = re_exec(r, s, n, p, &a, &b)) && a == b; p = b + 1) if (b >= n) { ok = false; break; } }
    } else {
        for (int pass = 0; pass < 2 && !ok; pass++) {
            size_t lim = pass ? n : from;
            wrapped = pass;
            for (size_t win = 1 << 16;; win *= 8) { // last match that ends before lim, looking back in growing steps
                size_t lo = lim > win ? lim - win : 0, p, x, y;
                while (lo && s[lo - 1] != '\n') lo--;
                for (p = lo; p <= lim && re_exec(r, s, n, p, &x, &y) && x < lim && (y <= lim || pass); p = y > x ? y : y + 1) if (y > x) { ok = true; a = x; b = y; }
                if (ok || !lo) break;
            }
        }
    }
    if (!ok) { msg(2, "No match for \"%s\"", ed.find); return false; }
    if (extend) { Sel m = {a, b, -1}; vpush(v->s, m); v->pri = v->s.n - 1; sels_norm(v); }
    else goto_pos(a, b);
    ed.find_hl = true;
    if (wrapped) msg(0, dir > 0 ? "Search continued from the top" : "Search continued from the bottom");
    return true;
}

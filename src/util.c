// Memory, strings, UTF-8, paths and JSON.
#include "hc.h"
#include <wchar.h>

static void oom(void) { fputs("hyprcode: out of memory\n", stderr); recover_dump(); term_fini(); _exit(1); }
void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) oom(); return p; }
void *xcalloc(size_t n, size_t s) { void *p = calloc(n ? n : 1, s ? s : 1); if (!p) oom(); return p; }
void *xrealloc(void *q, size_t n) { void *p = realloc(q, n ? n : 1); if (!p) oom(); return p; }
char *xstrndup(const char *s, size_t n) { char *p = xmalloc(n + 1); if (n) memcpy(p, s, n); p[n] = 0; return p; }
char *xstrdup(const char *s) { return xstrndup(s ? s : "", s ? strlen(s) : 0); }
char *xfmt(const char *f, ...) {
    va_list a; char *p = NULL;
    va_start(a, f); int r = vasprintf(&p, f, a); va_end(a);
    if (r < 0) oom();
    return p;
}

static void sgrow(Str *s, size_t add) {
    if (s->n + add + 1 <= s->cap) return;
    s->cap = MAX(s->n + add + 1, s->cap * 2 + 32);
    s->p = xrealloc(s->p, s->cap);
}
void sput(Str *s, const void *d, size_t n) { sgrow(s, n); if (n) memcpy(s->p + s->n, d, n); s->n += n; s->p[s->n] = 0; }
void sputs(Str *s, const char *z) { sput(s, z, strlen(z)); }
void sputch(Str *s, char c) { sgrow(s, 1); s->p[s->n++] = c; s->p[s->n] = 0; }
void sclear(Str *s) { s->n = 0; if (s->p) s->p[0] = 0; }
void sfree(Str *s) { free(s->p); *s = (Str){0}; }
void sfmt(Str *s, const char *f, ...) {
    va_list a, b;
    va_start(a, f); va_copy(b, a);
    int n = vsnprintf(NULL, 0, f, a);
    va_end(a);
    sgrow(s, (size_t)n);
    vsnprintf(s->p + s->n, (size_t)n + 1, f, b);
    va_end(b);
    s->n += (size_t)n;
}
void sins(Str *s, size_t at, const char *d, size_t n) {
    sgrow(s, n);
    memmove(s->p + at + n, s->p + at, s->n - at);
    memcpy(s->p + at, d, n);
    s->n += n; s->p[s->n] = 0;
}
void sdel(Str *s, size_t at, size_t n) {
    if (at >= s->n) return;
    n = MIN(n, s->n - at);
    memmove(s->p + at, s->p + at + n, s->n - at - n);
    s->n -= n; s->p[s->n] = 0;
}

// ── UTF-8 ──
int u8dec(const char *z, size_t n, uint32_t *cp) {
    const unsigned char *s = (const unsigned char *)z;
    if (!n) { *cp = 0; return 0; }
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    int len = s[0] >= 0xF0 && s[0] < 0xF5 ? 4 : s[0] >= 0xE0 && s[0] < 0xF0 ? 3 : s[0] >= 0xC2 && s[0] < 0xE0 ? 2 : 0;
    if (!len || (size_t)len > n) { *cp = 0xFFFD; return 1; }
    uint32_t c = s[0] & (0xFF >> (len + 1));
    for (int i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        c = c << 6 | (s[i] & 0x3F);
    }
    if ((len == 3 && c < 0x800) || (len == 4 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c < 0xE000)) { *cp = 0xFFFD; return 1; }
    *cp = c;
    return len;
}
int u8enc(uint32_t c, char *o) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63));
    return 4;
}
int cpwidth(uint32_t c) {
    if (c < 0x20 || c == 0x7F) return 1;            // drawn as one placeholder cell
    if (c < 0x300) return c == 0xAD ? 0 : 1;
    if ((c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D || (c >= 0x1F3FB && c <= 0x1F3FF)) return 0;
    int w = wcwidth((wchar_t)c);
    return w < 0 ? 1 : w;
}
int cluster(const char *s, size_t n, int *width) {
    uint32_t c;
    int i = u8dec(s, n, &c), w = cpwidth(c);
    if (c < 0x80 && ((size_t)i >= n || (unsigned char)s[i] < 0x80)) { *width = 1; return i; }
    if (c == 0xFFFD && i == 1) { *width = 1; return 1; }
    if (!w) w = 1;
    bool ri = c >= 0x1F1E6 && c <= 0x1F1FF;
    if (ri) w = 1;
    while ((size_t)i < n && s[i] != '\n') {
        uint32_t d;
        int k = u8dec(s + i, n - (size_t)i, &d);
        if (d < 0x300 || (d == 0xFFFD && k == 1)) break;
        if (d == 0x200D) {                          // ZWJ glues the next code point
            i += k;
            if ((size_t)i < n && (unsigned char)s[i] >= 0xE2) i += u8dec(s + i, n - (size_t)i, &d);
            continue;
        }
        if (ri && d >= 0x1F1E6 && d <= 0x1F1FF) { i += k; w = 2; ri = false; continue; }
        if (cpwidth(d)) break;
        if (d == 0xFE0F) w = 2;
        i += k;
    }
    *width = w;
    return i;
}
int strwidth(const char *s, int n) {
    int w = 0, k;
    for (int i = 0; i < n; w += k) i += cluster(s + i, (size_t)(n - i), &k);
    return w;
}

// ── files and paths ──
int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
bool read_file(const char *path, Str *o) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) || S_ISDIR(st.st_mode)) { close(fd); errno = EISDIR; return false; }
    sgrow(o, (size_t)MAX(st.st_size, 64) + 4200);
    for (;;) {
        if (o->cap - o->n < 4096) sgrow(o, o->cap);
        ssize_t r = read(fd, o->p + o->n, o->cap - o->n - 1);
        if (r < 0) { if (errno == EINTR) continue; close(fd); return false; }
        if (!r) break;
        o->n += (size_t)r;
    }
    o->p[o->n] = 0;
    close(fd);
    return true;
}
bool mkdirs(const char *path) {
    char *p = xstrdup(path);
    for (char *q = p + 1; *q; q++)
        if (*q == '/') { *q = 0; if (mkdir(p, 0755) && errno != EEXIST) { free(p); return false; } *q = '/'; }
    free(p);
    return true;
}
char *abspath(const char *p) {
    char *full;
    if (p[0] == '~' && (p[1] == '/' || !p[1])) full = xfmt("%s%s", getenv("HOME") ? getenv("HOME") : "", p + 1);
    else if (p[0] == '/') full = xstrdup(p);
    else { char cwd[PATH_MAX]; full = xfmt("%s/%s", getcwd(cwd, sizeof cwd) ? cwd : "", p); }
    char *r = realpath(full, NULL);
    if (r) { free(full); return r; }
    // not there yet: tidy up . and .. by hand
    char *o = xmalloc(strlen(full) + 2), *w = o;
    for (const char *s = full; *s;) {
        while (*s == '/') s++;
        const char *e = strchrnul(s, '/');
        if (e - s == 2 && s[0] == '.' && s[1] == '.') { while (w > o && *--w != '/'); }
        else if (e > s && !(e - s == 1 && s[0] == '.')) { *w++ = '/'; memcpy(w, s, (size_t)(e - s)); w += e - s; }
        s = e;
    }
    if (w == o) *w++ = '/';
    *w = 0;
    free(full);
    return o;
}
const char *relpath(const char *p) {
    static char buf[4][PATH_MAX]; static int k;
    size_t n = ed.cwd ? strlen(ed.cwd) : 0;
    if (n && !strncmp(p, ed.cwd, n) && p[n] == '/') return p + n + 1;
    const char *h = getenv("HOME");
    n = h ? strlen(h) : 0;
    if (n && !strncmp(p, h, n) && p[n] == '/') { k = (k + 1) & 3; snprintf(buf[k], PATH_MAX, "~%s", p + n); return buf[k]; }
    return p;
}
const char *base_name(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
char *dir_name(const char *p) { const char *s = strrchr(p, '/'); return !s ? xstrdup(".") : s == p ? xstrdup("/") : xstrndup(p, (size_t)(s - p)); }
char *find_exe(const char *name, const char *root) {
    if (strchr(name, '/')) { char *p = abspath(name); if (!access(p, X_OK)) return p; free(p); return NULL; }
    static const char *local[] = {"node_modules/.bin", ".venv/bin", "venv/bin", "vendor/bin"};
    for (int i = 0; root && i < LEN(local); i++) {
        char *p = xfmt("%s/%s/%s", root, local[i], name);
        if (!access(p, X_OK)) return p;
        free(p);
    }
    const char *path = getenv("PATH");
    for (const char *s = path ? path : "/usr/bin"; *s;) {
        const char *e = strchrnul(s, ':');
        char *p = xfmt("%.*s/%s", (int)(e - s), s, name);
        if (!access(p, X_OK)) return p;
        free(p);
        s = *e ? e + 1 : e;
    }
    return NULL;
}
static char *xdg(const char *var, const char *def) {
    const char *x = getenv(var), *h = getenv("HOME");
    return x && *x ? xfmt("%s/hyprcode", x) : xfmt("%s/%s/hyprcode", h ? h : "/tmp", def);
}
char *config_dir(void) { return xdg("XDG_CONFIG_HOME", ".config"); }
char *state_dir(void) { return xdg("XDG_STATE_HOME", ".local/state"); }
bool has_upper(const char *s) { for (; *s; s++) if (isupper((unsigned char)*s)) return true; return false; }

// ── JSON ──
struct ABlk { struct ABlk *next; size_t n, cap; _Alignas(16) char d[]; };
void *aalloc(Arena *a, size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (!a->b || a->b->n + n > a->b->cap) {
        size_t cap = MAX(n, a->b ? MIN(a->b->cap * 2, (size_t)1 << 20) : 4096);
        struct ABlk *b = xmalloc(sizeof *b + cap);
        b->next = a->b; b->n = 0; b->cap = cap; a->b = b;
    }
    void *p = a->b->d + a->b->n;
    a->b->n += n;
    return p;
}
void afree(Arena *a) { while (a->b) { struct ABlk *n = a->b->next; free(a->b); a->b = n; } }

typedef struct { const char *s, *e; Arena *a; int depth; } JP;
static void jws(JP *p) { while (p->s < p->e && (*p->s == ' ' || *p->s == '\n' || *p->s == '\t' || *p->s == '\r')) p->s++; }
static int hex4(const char *s) { int v = 0; for (int i = 0; i < 4; i++) { int c = s[i], d = isdigit(c) ? c - '0' : isxdigit(c) ? (c | 32) - 'a' + 10 : -1; if (d < 0) return -1; v = v << 4 | d; } return v; }
static char *jstring(JP *p, int *len) {
    const char *q = ++p->s;
    while (q < p->e && *q != '"') q += *q == '\\' ? 2 : 1;
    if (q >= p->e) return NULL;
    char *o = aalloc(p->a, (size_t)(q - p->s) + 1), *w = o;
    while (p->s < q) {
        if (*p->s != '\\') { *w++ = *p->s++; continue; }
        char c = p->s[1];
        p->s += 2;
        if (c == 'u' && q - p->s >= 4) {
            int v = hex4(p->s); p->s += 4;
            if (v >= 0xD800 && v < 0xDC00 && q - p->s >= 6 && p->s[0] == '\\' && p->s[1] == 'u') {
                int lo = hex4(p->s + 2);
                if (lo >= 0xDC00 && lo < 0xE000) { v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); p->s += 6; }
            }
            w += u8enc(v < 0 || (v >= 0xD800 && v < 0xE000) ? 0xFFFD : (uint32_t)v, w);
        } else *w++ = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
    }
    *w = 0;
    *len = (int)(w - o);
    p->s = q + 1;
    return o;
}
static J *jval(JP *p) {
    jws(p);
    if (p->s >= p->e || p->depth > 200) return NULL;
    J *j = aalloc(p->a, sizeof *j);
    memset(j, 0, sizeof *j);
    j->raw = p->s;
    char c = *p->s;
    if (c == '{' || c == '[') {
        j->t = c == '{' ? J_OBJ : J_ARR;
        J **tail = &j->child;
        p->s++; p->depth++;
        for (;;) {
            jws(p);
            if (p->s >= p->e) return NULL;
            if (*p->s == (c == '{' ? '}' : ']')) { p->s++; break; }
            if (*p->s == ',') { p->s++; continue; }
            char *key = NULL; int kn;
            if (c == '{') {
                if (*p->s != '"' || !(key = jstring(p, &kn))) return NULL;
                jws(p);
                if (p->s >= p->e || *p->s++ != ':') return NULL;
            }
            J *k = jval(p);
            if (!k) return NULL;
            k->key = key; *tail = k; tail = &k->next; j->n++;
        }
        p->depth--;
    } else if (c == '"') { j->t = J_STR; if (!(j->s = jstring(p, &j->n))) return NULL; }
    else if (c == 't' && p->e - p->s >= 4) { j->t = J_BOOL; j->num = 1; p->s += 4; }
    else if (c == 'f' && p->e - p->s >= 5) { j->t = J_BOOL; p->s += 5; }
    else if (c == 'n' && p->e - p->s >= 4) p->s += 4;
    else if (c == '-' || isdigit((unsigned char)c)) {
        char tmp[64]; int n = 0;
        while (p->s < p->e && n < 63 && (isalnum((unsigned char)*p->s) || strchr("+-.", *p->s))) tmp[n++] = *p->s++;
        tmp[n] = 0; j->t = J_NUM; j->num = strtod(tmp, NULL);
    } else return NULL;
    j->rawn = (int)(p->s - j->raw);
    return j;
}
J *jparse(Arena *a, const char *s, size_t n) { JP p = {s, s + n, a, 0}; return jval(&p); }
J *jget(J *j, const char *path) {
    while (j && *path) {
        const char *e = strchrnul(path, '.');
        size_t n = (size_t)(e - path);
        J *k = j->t == J_OBJ ? j->child : NULL;
        while (k && (strncmp(k->key, path, n) || k->key[n])) k = k->next;
        j = k;
        path = *e ? e + 1 : e;
    }
    return j;
}
const char *jstr(J *j, const char *p) { j = jget(j, p); return j && j->t == J_STR ? j->s : NULL; }
int jint(J *j, const char *p, int d) { j = jget(j, p); return j && j->t == J_NUM ? (int)CLAMP(j->num, -2147483648.0, 2147483647.0) : d; }
bool jtrue(J *j, const char *p) { j = jget(j, p); return j && (j->t == J_OBJ || (j->t == J_BOOL && j->num != 0)); }
void jesc(Str *o, const char *s, size_t n) {
    sputch(o, '"');
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { sputch(o, '\\'); sputch(o, (char)c); i++; }
        else if (c == '\n') { sputs(o, "\\n"); i++; }
        else if (c == '\t') { sputs(o, "\\t"); i++; }
        else if (c < 0x20 || c == 0x7F) { sfmt(o, "\\u%04x", c); i++; }
        else if (c < 0x80) {
            size_t j = i + 1;
            while (j < n && (unsigned char)s[j] >= 0x20 && (unsigned char)s[j] < 0x7F && s[j] != '"' && s[j] != '\\') j++;
            sput(o, s + i, j - i); i = j;
        } else {
            uint32_t cp; int k = u8dec(s + i, n - i, &cp);
            if (cp == 0xFFFD && k == 1) sputs(o, "\\ufffd"); else sput(o, s + i, (size_t)k);
            i += (size_t)k;
        }
    }
    sputch(o, '"');
}

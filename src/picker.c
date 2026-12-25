// The list popup behind files, search, buffers, commands, symbols... and the threads that feed it.
#include "hc.h"
#include <malloc.h>
#include <dirent.h>
#include <fnmatch.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/mman.h>

typedef VEC(PkItem) Items;
static bool on;
static PkKind kind;
static char *title, *root;
static Items items;
static VEC(int) idx;
static Line q;
static int sel, top;
static bool moved, busy, single, isre;
static char *themewas;
static int lx, ly, lw, lh;                          // list area, for the mouse

static void item_free(PkItem *i) { free(i->text); free(i->path); free(i->note); }

// ── ignore rules (gitignore syntax) ──
typedef struct { char *pat; int base; bool neg, dir, anch; } Rule;
typedef VEC(Rule) Rules;
static const char *DEFIGN = ".git/\n.hg/\n.svn/\nnode_modules/\n.next/\n.nuxt/\n.svelte-kit/\n.turbo/\n.parcel-cache/\ndist/\nbuild/\ncoverage/\n.venv/\nvenv/\n__pycache__/\n*.pyc\n.pytest_cache/\n.mypy_cache/\n.ruff_cache/\n.tox/\n*.egg-info/\ntarget/\nvendor/\n.cache/\n.idea/\n.vscode/\n";
static void rules_add(Rules *r, char *s, int base) {
    for (char *l = s, *sv; (l = strtok_r(l, "\r\n", &sv)); l = NULL) {
        Rule u = {.base = base}; size_t n = strlen(l);
        while (n && l[n - 1] == ' ') l[--n] = 0;
        if (!n || *l == '#') continue;
        if (*l == '!') { u.neg = true; l++; n--; }
        if (n && l[n - 1] == '/') { u.dir = true; l[--n] = 0; }
        if (strchr(l, '/')) u.anch = true;
        if (*l == '/') l++;
        if (!*l) continue;
        u.pat = xstrdup(l); vpush(*r, u);
    }
}
static void rules_file(Rules *r, const char *path, int base) { Str s = {0}; if (read_file(path, &s) && s.p) rules_add(r, s.p, base); sfree(&s); }
static bool ignored(const Rules *r, const char *rel, const char *name, bool dir) {
    for (int i = r->n - 1; i >= 0; i--) {
        const Rule *u = &r->v[i];
        if (u->dir && !dir) continue;
        const char *s = u->anch ? rel + u->base : name; bool hit;
        if (!strpbrk(u->pat, "*?[")) hit = !strcmp(u->pat, s);
        else if (u->anch && strstr(u->pat, "**")) { const char *p = u->pat; if (!strncmp(p, "**/", 3)) hit = !fnmatch(p + 3, name, 0) || !fnmatch(p + 3, s, 0); else hit = !fnmatch(p, s, 0); }
        else hit = !fnmatch(u->pat, s, u->anch ? FNM_PATHNAME : 0);
        if (hit) return !u->neg;
    }
    return false;
}

// ── background work ──
static atomic_int stop;
static pthread_t lead; static bool running;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static Items inbox; static bool inbox_done, inbox_more;
static char *wroot;
typedef struct { char *p; } FileE;
static VEC(FileE) files; static bool files_done; static int fnext; static char *froot;   // file list, reused while the popup is open
static char *gpat; static unsigned gflags; static atomic_int ghits;

static void emit(Items *b, bool force) {
    if (!b->n || (!force && b->n < 512)) return;
    pthread_mutex_lock(&mu);
    vreserve(inbox, inbox.n + b->n); memcpy(inbox.v + inbox.n, b->v, sizeof(PkItem) * (size_t)b->n); inbox.n += b->n;
    bool w = !inbox_more; inbox_more = true;
    pthread_mutex_unlock(&mu);
    b->n = 0;
    if (w) wake();
}
static void walk(char *path, int rn, int rel, Rules *r, void (*fn)(const char *rel, void *u), void *u, int depth) {
    if (stop || depth > 60) return;
    DIR *d = opendir(path);
    if (!d) return;
    int keep = r->n; size_t pl = strlen(path);
    if (pl + 300 < PATH_MAX) {
        strcpy(path + pl, "/.ignore"); rules_file(r, path, rel);
        if (cfg.gitignore) { strcpy(path + pl, "/.gitignore"); rules_file(r, path, rel); }
        path[pl] = 0;
    }
    VEC(char *) dirs = {0}; struct dirent *e;
    while (!stop && (e = readdir(d))) {
        const char *n = e->d_name; size_t k = strlen(n);
        if (n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2]) || !cfg.hidden)) continue;
        if (pl + k + 2 >= PATH_MAX) continue;
        path[pl] = '/'; memcpy(path + pl + 1, n, k + 1);
        int t = e->d_type;
        if (t == DT_UNKNOWN || t == DT_LNK) { struct stat st; if ((t == DT_LNK ? stat : lstat)(path, &st)) { path[pl] = 0; continue; } bool ln = t == DT_LNK; t = S_ISREG(st.st_mode) ? DT_REG : S_ISDIR(st.st_mode) && !ln ? DT_DIR : 0; }
        if ((t == DT_REG || t == DT_DIR) && !ignored(r, path + rn, path + pl + 1, t == DT_DIR)) { if (t == DT_DIR) vpush(dirs, xstrdup(n)); else fn(path + rn, u); }
        path[pl] = 0;
    }
    closedir(d);
    for (int i = 0; i < dirs.n; i++) {
        if (!stop) { path[pl] = '/'; strcpy(path + pl + 1, dirs.v[i]); walk(path, rn, (int)(strlen(path + rn) + 1), r, fn, u, depth + 1); path[pl] = 0; }
        free(dirs.v[i]);
    }
    vfree(dirs);
    while (r->n > keep) free(r->v[--r->n].pat);
}
static void walk_root(void (*fn)(const char *, void *), void *u) {
    Rules r = {0}; char path[PATH_MAX]; const char *h = getenv("HOME");
    char *cd = config_dir(), *a = xfmt("%s/ignore", cd), *b = xfmt("%s/.config/helix/ignore", h ? h : "");
    if (!access(a, F_OK)) rules_file(&r, a, 0);
    else if (!access(b, F_OK)) rules_file(&r, b, 0);         // already have a Helix ignore list: use it
    else { char *d = xstrdup(DEFIGN); rules_add(&r, d, 0); free(d); }
    free(cd); free(a); free(b);
    snprintf(path, sizeof path, "%s", strcmp(wroot, "/") ? wroot : "");
    walk(path, (int)strlen(path) + 1, 0, &r, fn, u, 0);
    while (r.n) free(r.v[--r.n].pat);
    vfree(r);
}
static void file_item(const char *rel, void *u) { PkItem i = {.text = xstrdup(rel), .line = -1}; vpush(*(Items *)u, i); emit(u, false); }
static void finish(void) { pthread_mutex_lock(&mu); inbox_done = true; pthread_mutex_unlock(&mu); wake(); }
static void *files_main(void *u) { (void)u; Items b = {0}; walk_root(file_item, &b); emit(&b, true); vfree(b); if (!stop) finish(); return NULL; }

static void file_push(const char *rel, void *u) { (void)u; FileE f = {xstrdup(rel)}; pthread_mutex_lock(&mu); vpush(files, f); pthread_cond_signal(&cv); pthread_mutex_unlock(&mu); }
static _Thread_local char *buf; static _Thread_local size_t cap;    // one file at a time per worker
static void grep_file(const char *rel, Re *re, Items *out) {
    char path[PATH_MAX]; snprintf(path, sizeof path, "%s/%s", wroot, rel);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK); struct stat st;
    if (fd < 0) return;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || !st.st_size || st.st_size > 16 << 20) { close(fd); return; }
    size_t n = 0, want = (size_t)st.st_size;
    if (cap < want + 1) { cap = want + 65536; free(buf); buf = xmalloc(cap); }
    while (n < want) { ssize_t k = read(fd, buf + n, want - n); if (k <= 0) break; n += (size_t)k; if (n >= 1 && memchr(buf, 0, MIN(n, 1024))) { close(fd); return; } }
    close(fd);
    size_t p = 0, a, b, counted = 0; int line = 0;
    while (!stop && re_exec(re, buf, n, p, &a, &b)) {
        if (b == a) { p = b + 1; continue; }
        for (const char *c = buf + counted; (c = memchr(c, '\n', (size_t)(buf + a - c))); c++) line++;
        counted = a;
        size_t s = a, e = a;
        while (s && buf[s - 1] != '\n') s--;
        while (e < n && buf[e] != '\n') e++;
        size_t t = s; while (t < a && isspace((unsigned char)buf[t])) t++;
        if (a - t > 60) { t = a - 40; while (t < a && ((unsigned char)buf[t] & 0xC0) == 0x80) t++; }
        PkItem it = {.text = xstrndup(buf + t, MIN(e - t, 200)), .path = xfmt("%s/%s", wroot, rel), .line = line, .col = (int)(a - s), .ecol = (int)(MIN(b, e) - s), .tag = (int)(a - t)};
        vpush(*out, it);
        if (++ghits > 10000) { stop = 2; break; }
        p = MAX(e, b);                              // one result per line
    }
}
static void *grep_worker(void *u) {
    (void)u; Re *re = re_new(gpat, gflags, NULL, 0); Items out = {0}; int64_t last = now_ms();
    while (re && !stop) {
        pthread_mutex_lock(&mu);
        while (fnext >= files.n && !files_done && !stop) pthread_cond_wait(&cv, &mu);
        char *f = fnext < files.n ? files.v[fnext++].p : NULL;
        pthread_mutex_unlock(&mu);
        if (!f) break;
        grep_file(f, re, &out);
        if (out.n >= 256 || (out.n && now_ms() - last > 30)) { emit(&out, true); last = now_ms(); }
    }
    emit(&out, true); vfree(out); re_free(re); free(buf); buf = NULL; cap = 0;
    return NULL;
}
static void *grep_main(void *u) {
    (void)u; pthread_t t[8]; int n = (int)CLAMP(sysconf(_SC_NPROCESSORS_ONLN), 1, 8), k = 0;
    while (k < n && !pthread_create(&t[k], NULL, grep_worker, NULL)) k++;
    if (!files_done) { walk_root(file_push, NULL); pthread_mutex_lock(&mu); if (!stop) files_done = true; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); }
    for (int i = 0; i < k; i++) pthread_join(t[i], NULL);
    if (stop != 1) finish();
    return NULL;
}
static void work_stop(void) {
    if (running) { pthread_mutex_lock(&mu); stop = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); pthread_join(lead, NULL); running = false; }
    for (int i = 0; i < inbox.n; i++) item_free(&inbox.v[i]);
    inbox.n = 0; inbox_done = inbox_more = false; stop = 0;
}
static void files_drop(void) { for (int i = 0; i < files.n; i++) free(files.v[i].p); vfree(files); files_done = false; free(froot); froot = NULL; }
static void start(void *(*fn)(void *)) {
    free(wroot); wroot = xstrdup(root);
    sigset_t all, old; sigfillset(&all); pthread_sigmask(SIG_SETMASK, &all, &old);      // signals stay with the main thread
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 1 << 20);
    running = !pthread_create(&lead, &at, fn, NULL); pthread_attr_destroy(&at);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    busy = running;
}
static void items_clear(void) { for (int i = 0; i < items.n; i++) item_free(&items.v[i]); items.n = 0; idx.n = 0; sel = top = 0; }
static void grep_go(void) {
    work_stop(); items_clear(); busy = false; moved = false;
    const char *z = q.s.p ? q.s.p : "";
    if (!isre && strlen(z) < 2) return;
    if (froot && strcmp(froot, root)) files_drop();
    if (!files_done) files_drop();
    if (!froot) froot = xstrdup(root);
    free(gpat); gpat = xstrdup(z); gflags = isre ? SF_REGEX | SF_CASE : 0; fnext = 0; ghits = 0;
    char err[100] = ""; Re *t = re_new(gpat, gflags, err, sizeof err);
    if (!t) { msg(3, "%s", err); return; }
    re_free(t);
    start(grep_main);
}

// ── filtering ──
static const char *cistr(const char *h, const char *n, bool cs) { return cs ? strstr(h, n) : strcasestr(h, n); }
static int fscore(const char *s, char *const *t, const bool *cs, int nt) {     // every word must appear; lower is better
    int sc = 0; const char *b = base_name(s);
    for (int i = 0; i < nt; i++) {
        const char *p = cistr(b, t[i], cs[i]);
        if (p) { size_t n = strlen(t[i]); sc += p == b ? 0 : !isalnum((unsigned char)p[-1]) ? 20 : 50; if (p == b && (p[n] == 0 || p[n] == '.')) sc -= 30; }
        else if (cistr(s, t[i], cs[i])) sc += 300; else return -1;
    }
    return 100 + sc + (int)MIN(strlen(s), 200) / 2;
}
static int subseq(const char *s, const char *z) {   // last resort: letters in order
    int k = 0, gap = 0, last = -1;
    for (int i = 0; s[i] && z[k]; i++) if (tolower((unsigned char)s[i]) == tolower((unsigned char)z[k])) { if (last >= 0) gap += i - last - 1; last = i; k++; }
    return z[k] ? -1 : gap;
}
static int icmp(const void *a, const void *b) { int x = *(const int *)a, y = *(const int *)b; return items.v[x].score != items.v[y].score ? (items.v[x].score < items.v[y].score ? -1 : 1) : x - y; }
static void topsort(void) {                         // only what can be seen soon has to be in order
    int n = idx.n, k = 400, lo = 0, hi = n - 1;
    if (n > 4000) while (lo < hi) { int pv = idx.v[(lo + hi) / 2], i = lo, j = hi; while (i <= j) { while (icmp(&idx.v[i], &pv) < 0) i++; while (icmp(&idx.v[j], &pv) > 0) j--; if (i <= j) { int t = idx.v[i]; idx.v[i++] = idx.v[j]; idx.v[j--] = t; } } if (k <= j) hi = j; else if (k >= i) lo = i; else break; }
    if (n) qsort(idx.v, (size_t)(n > 4000 ? k : n), sizeof(int), icmp);
}
static int rrank(const char *t) {                   // position among recently used files
    size_t rn = root ? strlen(root) : 0, n = strlen(t);
    for (int i = 0; i < ed.recent.n && i < 30; i++) { const char *p = ed.recent.v[i]; if (strlen(p) == rn + 1 + n && !strcmp(p + rn + 1, t) && !strncmp(p, root, rn)) return i; }
    return -1;
}
static void preview_theme(void) { if (kind == PK_THEMES && idx.n) theme_set(items.v[idx.v[sel]].text); }
static void filter(void) {
    int keep = moved && sel < idx.n ? idx.v[sel] : -1;
    idx.n = 0;
    if (kind == PK_GREP) { for (int i = 0; i < items.n; i++) vpush(idx, i); sel = CLAMP(sel, 0, MAX(0, idx.n - 1)); return; }
    char *z = xstrdup(q.s.p ? q.s.p : ""), *t[8]; bool cs[8]; int nt = 0;
    for (char *w = z, *sv; nt < 8 && (w = strtok_r(w, " ", &sv)); w = NULL) { cs[nt] = has_upper(w); t[nt++] = w; }
    vreserve(idx, items.n);
    for (int i = 0; i < items.n; i++) {
        PkItem *it = &items.v[i];
        if (!nt) it->score = it->tag < 0 ? it->tag : i;
        else if (kind == PK_COMMANDS) { it->score = -1; bool all = true; for (int k = 0; k < nt; k++) { const char *p = strcasestr(it->text, t[k]); if (!p) { all = false; break; } it->score += 1 + (p == it->text ? 0 : p > strstr(it->text, "  ") ? 40 : 10); } if (!all) continue; }
        else { it->score = fscore(it->text, t, cs, nt); if (it->score < 0) continue; if (it->tag < 0) it->score = MAX(0, it->score - 40); }
        idx.v[idx.n++] = i;
    }
    if (!idx.n && nt == 1 && !busy) for (int i = 0; i < items.n; i++) if ((items.v[i].score = subseq(items.v[i].text, t[0])) >= 0) idx.v[idx.n++] = i;
    free(z);
    if (nt || kind == PK_FILES) topsort();
    sel = top = 0;
    if (keep >= 0) for (int i = 0; i < idx.n; i++) if (idx.v[i] == keep) { sel = i; break; }
    preview_theme();
}
static int gcmp(const void *a, const void *b) { const PkItem *x = a, *y = b; int c = strcmp(x->path, y->path); return c ? c : x->line - y->line; }
static void accept(bool split);
void picker_wake(void) {
    if (!on) return;
    pthread_mutex_lock(&mu);
    Items got = inbox; inbox = (Items){0}; bool done = inbox_done; inbox_done = false; inbox_more = false;
    pthread_mutex_unlock(&mu);
    if (!got.n && !done) return;
    vreserve(items, items.n + got.n);
    for (int i = 0; i < got.n; i++) { if (kind == PK_FILES) { int r = rrank(got.v[i].text); got.v[i].tag = r >= 0 ? r - 1000 : 0; } items.v[items.n++] = got.v[i]; }
    vfree(got);
    if (done) { pthread_join(lead, NULL); running = false; busy = false; }
    if (kind == PK_GREP && !moved && items.n && (done || items.n < 5000)) qsort(items.v, (size_t)items.n, sizeof(PkItem), gcmp);
    filter();
    if (done && single) { single = false; if (items.n == 1) { accept(false); return; } if (!items.n) { char *t = xstrdup(title); picker_close(); msg(2, "No %s found", t); free(t); } }
    ed.dirty = true;
}

// ── opening ──
bool picker_active(void) { return on; }
void picker_add(PkItem i) { vpush(items, i); }
void picker_done(void) { filter(); ed.dirty = true; }
void picker_close(void) {
    if (!on) return;
    work_stop(); items_clear(); vfree(items); vfree(idx); files_drop(); on = false; busy = false; single = false; isre = false;
    free(themewas); themewas = NULL; ed.dirty = true;
#ifdef __GLIBC__
    malloc_trim(0);                                 // a search through a big tree gives its memory back
#endif
}
static int dcmp(const void *a, const void *b) { const PkItem *x = a, *y = b; return x->dir != y->dir ? y->dir - x->dir : strcasecmp(x->text, y->text); }
static void list_dir(void) {
    items_clear(); DIR *d = opendir(root); struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, ".git") || (!cfg.hidden && e->d_name[0] == '.')) continue;
        char *p = xfmt("%s/%s", strcmp(root, "/") ? root : "", e->d_name); struct stat st; bool dir = !stat(p, &st) && S_ISDIR(st.st_mode);
        PkItem i = {.text = xfmt("%s%s", e->d_name, dir ? "/" : ""), .path = p, .dir = dir, .line = -1}; vpush(items, i);
    }
    if (d) closedir(d);
    if (items.n) qsort(items.v, (size_t)items.n, sizeof(PkItem), dcmp);
    free(title); title = xstrdup(relpath(root)); if (!strcmp(root, ed.cwd)) { free(title); title = xstrdup(base_name(root)); }
    line_set(&q, ""); moved = false; filter();
}
void picker_open(PkKind k, const char *t, const char *r) {
    picker_close(); compl_close(); popup_close();
    on = true; kind = k; title = (free(title), xstrdup(t ? t : "")); free(root); root = r ? xstrdup(r) : NULL;
    line_set(&q, ""); sel = top = 0; moved = false; ed.dirty = true;
    if (k == PK_FILES || k == PK_EXPLORE || k == PK_BUFFERS || k == PK_RECENT) git_status();
    if (k == PK_FILES) start(files_main);
    else if (k == PK_EXPLORE) list_dir();
    else if (k == PK_BUFFERS) {
        for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (b == ed.v->b) sels_copy(&b->last, &ed.v->s); PkItem it = {.text = xstrdup(buf_name(b)), .path = b->path ? xstrdup(b->path) : NULL, .note = buf_modified(b) ? xstrdup("unsaved") : NULL, .line = b->path ? tx_line(&b->t, b->last.v[0].h) : -1, .col = i}; vpush(items, it); }
        filter(); if (idx.n > 1) for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] == ed.v->b) sel = i;
    } else if (k == PK_RECENT) {
        for (int i = 0; i < ed.recent.n; i++) if ((!ed.v->b->path || strcmp(ed.recent.v[i], ed.v->b->path)) && !access(ed.recent.v[i], F_OK)) { PkItem it = {.text = xstrdup(relpath(ed.recent.v[i])), .path = xstrdup(ed.recent.v[i]), .line = -1}; vpush(items, it); }
        filter();
    } else if (k == PK_COMMANDS) {
        for (int i = 0; i < cmd_count(); i++) {
            const Cmd *C = cmd_at(i); if ((C->flags & C_HIDE) || (!*C->desc && i < NCMDS)) continue;
            char key[64] = "";
            for (int m = 0; m < 2 && !*key; m++) for (int j = 0; j < binds.n && !*key; j++) if (binds.v[j].mode == m && !strcmp(binds.v[j].act, C->name)) for (int s = 0; s < binds.v[j].n; s++) { char one[32]; key_name(binds.v[j].seq[s], one, sizeof one); size_t l = strlen(key); snprintf(key + l, sizeof key - l, "%s%s", s ? " " : "", one); }
            PkItem it = {.text = xfmt("%-19s  %s", C->name, C->desc), .path = xstrdup(C->name), .note = xstrdup(key), .line = -1}; vpush(items, it);
        }
        filter();
    } else if (k == PK_THEMES) { themewas = xstrdup(th.name); const char *n; int at = 0; for (int i = 0; (n = theme_name_at(i)); i++) { if (!strcmp(n, th.name)) at = i; PkItem it = {.text = xstrdup(n), .note = i ? NULL : xstrdup("follows hyprminimal"), .line = -1}; vpush(items, it); } filter(); sel = at; preview_theme(); }
}
void picker_preset(const char *z) { line_set(&q, z); if (kind == PK_GREP) grep_go(); else filter(); }
void picker_grep_regex(const char *re, const char *t, bool jump) { picker_open(PK_GREP, t, ed.gitroot ? ed.gitroot : ed.cwd); isre = true; single = true; line_set(&q, re); grep_go(); if (!jump) single = false; line_set(&q, ""); }

static void accept(bool split) {
    if (!idx.n) { if (kind == PK_THEMES || busy) return; return; }
    PkItem it = items.v[idx.v[sel]]; PkKind k = kind;
    if (k == PK_EXPLORE && it.dir) { free(root); root = xstrdup(it.path); list_dir(); return; }
    char *p = it.path ? xstrdup(it.path) : k == PK_FILES ? xfmt("%s/%s", root, it.text) : NULL, *t = xstrdup(it.text);
    picker_close();
    if (split && ed.v) view_split(true);
    if (k == PK_COMMANDS) { const Cmd *c = cmd_find(p); if (c && (c->flags & C_ARG) && (!strcmp(c->name, "set") || !strcmp(c->name, "open") || !strcmp(c->name, "cd") || !strcmp(c->name, "language") || !strcmp(c->name, "goto-line") || !strcmp(c->name, "sh") || !strcmp(c->name, "pipe"))) { char *z = xfmt("%s ", p); cmdline_open(z); free(z); } else run_action(p, false); }
    else if (k == PK_THEMES) { config_set("theme", t); config_save_theme(t); msg(1, "Theme: %s", t); }
    else if (k == PK_BUFFERS) { if (it.col < ed.bufs.n) view_open(ed.bufs.v[it.col]); }
    else if (k == PK_ACTIONS) lsp_run_action(it.tag);
    else if (k == PK_LUA) lua_picked(t, it.tag);
    else if (p && !*p) { jump_push(); size_t s = tx_bol(&ed.v->b->t, it.line) + (size_t)it.col; sel_single(ed.v, s, s); ed.v->center = true; sels_norm(ed.v); }
    else if (p) open_at(p, it.line, it.col);
    free(p); free(t);
    if (ed.v) view_fix(ed.v);
}

// explorer file operations
static char *target;
static void redir(void) { char *r = xstrdup(root); picker_open(PK_EXPLORE, NULL, r); free(r); }
static void new_done(const char *z) {
    if (!*z) { redir(); return; }
    char *p = z[0] == '/' ? xstrdup(z) : xfmt("%s/%s", root, z); size_t n = strlen(p);
    if (p[n - 1] == '/') { if (mkdirs(p)) redir(); else msg(3, "can't create %s: %s", z, strerror(errno)); }
    else if (!access(p, F_OK)) open_path(p);
    else { int fd = mkdirs(p) ? open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666) : -1; if (fd < 0) msg(3, "can't create %s: %s", z, strerror(errno)); else { close(fd); open_path(p); } }
    free(p);
}
static void back(const char *z) { (void)z; redir(); }
static void ren_done(const char *z) {
    char *to = strchr(z, '/') ? abspath(z) : xfmt("%s/%s", root, z);
    if (*z && strcmp(to, target)) {
        if (!access(to, F_OK)) msg(3, "%s already exists", z);
        else if (!mkdirs(to) || rename(target, to)) msg(3, "can't rename: %s", strerror(errno));
        else { size_t n = strlen(target); for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (b->path && !strncmp(b->path, target, n) && (!b->path[n] || b->path[n] == '/')) { char *np = xfmt("%s%s", to, b->path + n); lsp_detach(b); free(b->path); b->path = np; watch_buf(b); lsp_attach(b); git_refresh(b); } } msg(1, "Renamed"); }
    }
    free(to); redir();
}
static void trash(char c) {
    if (c == 'y') {
        const char *h = getenv("HOME"), *x = getenv("XDG_DATA_HOME"); char *d = x && *x ? xfmt("%s/Trash", x) : xfmt("%s/.local/share/Trash", h ? h : ""), *to = NULL, *inf = NULL; int fd = -1;
        char *probe = xfmt("%s/files/", d), *probe2 = xfmt("%s/info/", d); mkdirs(probe); mkdirs(probe2); free(probe); free(probe2);
        for (int i = 0; i < 1000 && fd < 0; i++) { free(to); free(inf); to = i ? xfmt("%s/files/%s.%d", d, base_name(target), i) : xfmt("%s/files/%s", d, base_name(target)); inf = i ? xfmt("%s/info/%s.%d.trashinfo", d, base_name(target), i) : xfmt("%s/info/%s.trashinfo", d, base_name(target)); if (access(to, F_OK)) fd = open(inf, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); }
        if (fd >= 0) {
            time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm); char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", &tm); Str s = {0}; sputs(&s, "[Trash Info]\nPath=");
            for (const char *p = target; *p; p++) if (isalnum((unsigned char)*p) || strchr("/-_.~", *p)) sputch(&s, *p); else sfmt(&s, "%%%02X", (unsigned char)*p);
            sfmt(&s, "\nDeletionDate=%s\n", ts); bool ok = write(fd, s.p, s.n) == (ssize_t)s.n; close(fd); sfree(&s);
            if (ok && !rename(target, to)) msg(1, "Moved %s to the trash", base_name(target)); else { msg(3, "can't trash %s: %s", base_name(target), strerror(errno)); unlink(inf); }
        } else msg(3, "can't use the trash folder");
        free(d); free(to); free(inf);
    }
    redir();
}

bool picker_key(Key k) {
    int n = idx.n, page = MAX(1, lh - 1);
    if (k.k == K_ESC || (k.m == MOD_C && (k.k == 'c' || k.k == 'q'))) { if (themewas) theme_set(themewas); picker_close(); return true; }
    if (k.k == K_RET) { accept(k.m & MOD_A); return true; }
    if (k.m == MOD_C && k.k == '\\') { accept(true); return true; }
    if (kind == PK_EXPLORE && k.m == MOD_C && k.k == 'p') { run_action("files", false); return true; }
    int d = k.k == K_DOWN || (k.k == K_TAB && !k.m) || (k.m == MOD_C && (k.k == 'n' || k.k == 'j') && kind != PK_EXPLORE) ? 1 : k.k == K_UP || k.k == K_TAB || (k.m == MOD_C && (k.k == 'p' || k.k == 'k')) ? -1 : k.k == K_PGDN ? page : k.k == K_PGUP ? -page : 0;
    if (d) { if (n) { sel = abs(d) == 1 ? (sel + d + n) % n : CLAMP(sel + d, 0, n - 1); moved = true; preview_theme(); } return true; }
    if (k.m == MOD_C && (k.k == K_HOME || k.k == K_END)) { sel = k.k == K_HOME ? 0 : MAX(0, n - 1); moved = true; return true; }
    if (kind == PK_EXPLORE) {
        if ((k.k == K_BS && !q.s.n) || (k.k == K_LEFT && !q.s.n)) { if (strcmp(root, "/")) { char *was = xstrdup(base_name(root)), *u = dir_name(root); free(root); root = u; list_dir(); for (int i = 0; i < idx.n; i++) { const char *t = items.v[idx.v[i]].text; size_t l = strlen(was); if (!strncmp(t, was, l) && t[l] == '/') sel = i; } free(was); } return true; }
        if (k.k == K_RIGHT && !q.s.n) { accept(false); return true; }
        if (k.m == MOD_C && k.k == 'n') { char *r = xstrdup(root); picker_close(); prompt_open("new file (end with / for a folder)", "", new_done, NULL, back); free(root); root = r; return true; }
        if (n && (k.k == K_F1 + 1 || (k.k == K_DEL && !q.s.n))) {
            free(target); target = xstrdup(items.v[idx.v[sel]].path); char *r = xstrdup(root); picker_close(); free(root); root = r;
            if (k.k == K_DEL) { static char z[300]; snprintf(z, sizeof z, "Move %.200s to the trash?  y yes  Esc cancel", base_name(target)); ask(z, "y", trash); } else prompt_open("rename", base_name(target), ren_done, NULL, back);
            return true;
        }
    }
    if (kind == PK_BUFFERS && n && k.m == MOD_C && k.k == 'w') { int i = items.v[idx.v[sel]].col; Buf *b = ed.bufs.v[i]; if (buf_modified(b)) { picker_close(); view_open(b); close_buf(b, false); } else { close_buf(b, true); picker_open(PK_BUFFERS, "open files", NULL); } return true; }
    if (kind == PK_GREP && k.m == MOD_A && k.k == 'r') { isre = !isre; grep_go(); return true; }
    size_t was = q.s.n; char *old = xstrdup(q.s.p ? q.s.p : "");
    if (line_key(&q, k) && (q.s.n != was || strcmp(old, q.s.p))) { moved = false; if (kind == PK_GREP) { if (isre && !strncmp(title, "search", 6) == 0) isre = false; grep_go(); } else filter(); }
    free(old);
    return true;
}
void picker_paste(const char *s, size_t n) { line_paste(&q, s, n); if (kind == PK_GREP) grep_go(); else filter(); }
bool picker_mouse(Event *e) {
    if (!e->press) return true;
    if (e->btn == MB_UP || e->btn == MB_DOWN) { if (idx.n) { sel = CLAMP(sel + (e->btn == MB_UP ? -3 : 3), 0, idx.n - 1); moved = true; preview_theme(); } return true; }
    if (e->drag || e->btn != MB_LEFT) return true;
    if (e->y >= ly && e->y < ly + lh && e->x >= lx && e->x < lx + lw) { int i = top + e->y - ly; if (i < idx.n) { sel = i; accept(false); } return true; }
    if (themewas) theme_set(themewas);
    picker_close();
    return true;
}

// ── drawing ──
static Buf pv; static char *pvp; static struct timespec pvt;
static Buf *preview_buf(const char *p) {
    Buf *b = buf_find(p);
    if (b) return b;
    struct stat st;
    if (stat(p, &st) || !S_ISREG(st.st_mode) || st.st_size > 8 << 20) return NULL;
    if (pvp && !strcmp(pvp, p) && pvt.tv_sec == st.st_mtim.tv_sec && pvt.tv_nsec == st.st_mtim.tv_nsec) return pv.readonly ? NULL : &pv;
    free(pvp); pvp = xstrdup(p); pvt = st.st_mtim; Str s = {0};
    pv.readonly = !read_file(p, &s) || (s.n && memchr(s.p, 0, MIN(s.n, 2048)));
    tx_free(&pv.t);
    if (pv.readonly || !s.p) { sfree(&s); tx_init(&pv.t, NULL, 0, 0); } else { pv.lang = lang_for(p, s.p, s.n); tx_init(&pv.t, s.p, s.n, s.cap); }
    if (!pv.lang) pv.lang = &LANGS[0];
    pv.hl.n = 0; pv.hl_valid = 0; pv.hl_dirty = 0; pv.tabw = 4;
    return pv.readonly ? NULL : &pv;
}
static void hltext(int y, int x, int w, const char *s, Style st) {     // matched words stand out
    int k = text(y, x, w, s, -1, st); (void)k;
    if (!q.s.n || kind == PK_GREP) return;
    char *z = xstrdup(q.s.p); Style m = st; m.fg = th.accent; m.at |= AT_BOLD;
    for (char *t = z, *sv; (t = strtok_r(t, " ", &sv)); t = NULL) { const char *p = kind == PK_COMMANDS ? strcasestr(s, t) : NULL; if (!p) p = strcasestr(base_name(s), t); if (!p) p = strcasestr(s, t); if (p) { int c = strwidth(s, (int)(p - s)), n = (int)strlen(t); if (c + n < w) text(y, x + c, w - c, p, n, m); } }
    free(z);
}
void picker_draw(void) {
    bool wantp = kind == PK_FILES || kind == PK_GREP || kind == PK_LOCS || kind == PK_BUFFERS || kind == PK_RECENT || kind == PK_EXPLORE, small = kind == PK_THEMES || kind == PK_ACTIONS || kind == PK_LUA;
    int W = small ? MIN(COLS, 60) : COLS >= 60 ? COLS - COLS / 12 : COLS, H = small ? MIN(ROWS - 1, MAX(8, MIN(items.n + 4, 24))) : ROWS - 1 - (ROWS > 30 ? 4 : 0), y = (ROWS - 1 - H) / 2, x = kind == PK_THEMES ? COLS - W : (COLS - W) / 2;
    bool pvw = wantp && W >= 96; int w = pvw ? W / 2 : W; Style bd = {th.border, th.bg, 0, 0}, in = {th.fg, th.bg, 0, 0};
    if (kind == PK_COMMANDS) { W = MIN(COLS, 100); w = W; x = (COLS - W) / 2; }
    char tl[200]; snprintf(tl, sizeof tl, "%s", title);
    frame(y, x, H, w, bd, in, tl);
    char cn[48]; snprintf(cn, sizeof cn, "%s%d%s", busy ? "… " : "", idx.n, kind == PK_GREP ? items.n >= 10000 ? "+" : "" : ""); int cw = strwidth(cn, (int)strlen(cn));
    text(y + 1, x + 2, 2, "›", -1, (Style){th.accent, th.bg, 0, AT_BOLD});
    int cx = line_draw(&q, y + 1, x + 4, w - cw - 8, (Style){th.strong, th.bg, 0, 0});
    text(y + 1, x + w - cw - 2, cw, cn, -1, (Style){th.faint, th.bg, 0, 0});
    lx = x + 1; ly = y + 2; lw = w - 2; lh = H - 3;
    if (sel < top) top = sel;
    if (sel >= top + lh) top = sel - lh + 1;
    if (top + lh > idx.n) top = MAX(0, idx.n - lh);
    for (int i = 0; i < lh && top + i < idx.n; i++) {
        PkItem *it = &items.v[idx.v[top + i]]; bool o = top + i == sel; Style s = {o ? th.strong : th.fg, o ? th.sel : th.bg, 0, 0}, m = {o ? th.fg : th.faint, s.bg, 0, 0}; int r = ly + i, av = lw - 2;
        fill(r, lx, 1, lw, s);
        if (it->note && *it->note) { int n = strwidth(it->note, (int)strlen(it->note)); if (n + 10 < av) { text(r, lx + lw - 1 - n, n, it->note, -1, m); av -= n + 2; } }
        if (kind == PK_GREP) {
            const char *rl = it->path + strlen(root) + 1; char loc[300]; snprintf(loc, sizeof loc, "%s:%d", rl, it->line + 1); int lwid = strwidth(loc, (int)strlen(loc)), mx = lw / 2;
            int k = lwid > mx ? text(r, lx + 1, mx, loc + (strlen(loc) - (size_t)mx), -1, m) : text(r, lx + 1, mx, loc, -1, m);
            int tx = lx + 1 + k + 2, tw = lw - k - 4, a = strwidth(it->text, MIN(it->tag, (int)strlen(it->text)));
            text(r, tx, tw, it->text, -1, s);
            int n = MIN(it->ecol - it->col, (int)strlen(it->text) - it->tag); Style hl = s; hl.fg = th.accent; hl.at = AT_BOLD; if (a < tw && n > 0) text(r, tx + a, tw - a, it->text + it->tag, n, hl);
        } else if (kind == PK_COMMANDS) { const char *p = strstr(it->text, "  "); hltext(r, lx + 1, av, it->text, m); if (p) { char nm[64]; snprintf(nm, sizeof nm, "%.*s", (int)strcspn(it->text, " "), it->text); hltext(r, lx + 1, av, nm, s); } }
        else {
            const char *b = kind == PK_FILES || kind == PK_BUFFERS || kind == PK_RECENT ? strrchr(it->text, '/') : NULL;
            if (kind == PK_EXPLORE && it->dir) s.fg = th.blue;
            char g = 0; if (kind == PK_FILES || kind == PK_BUFFERS || kind == PK_RECENT || kind == PK_EXPLORE) { char *fp = it->path ? NULL : kind == PK_FILES ? xfmt("%s/%s", root, it->text) : NULL; g = git_letter(fp ? fp : it->path, it->dir); free(fp); }
            if (g) av -= 2;
            int full = strwidth(it->text, (int)strlen(it->text)); const char *t = it->text;
            if (full > av && b) { while (*t && strwidth(t, (int)strlen(t)) > av) { t++; while (((unsigned char)*t & 0xC0) == 0x80) t++; } }
            hltext(r, lx + 1, av, t, s);
            if (g && av > 0) text(r, lx + 2 + MIN(strwidth(t, (int)strlen(t)), av), 1, &g, 1, (Style){git_color(g), s.bg, 0, AT_BOLD});
            if (b && b > t && !q.s.n) text(r, lx + 1, av, t, (int)(b + 1 - t), m);
        }
    }
    if (!idx.n && !busy) text(ly, lx + 1, lw - 2, kind == PK_GREP && q.s.n < 2 && !isre ? "Type to search. Alt+R regex" : kind == PK_EXPLORE && !items.n ? "Empty folder. Ctrl+N new file" : "Nothing found", -1, (Style){th.faint, th.bg, 0, 0});
    if (kind == PK_EXPLORE && w > 48) text(y + H - 1, x + 2, w - 4, w > 62 ? " Ctrl+P find  Ctrl+N new  F2 rename  Del trash  Backspace up " : " Ctrl+N new  F2 rename  Del trash  Backspace up ", -1, (Style){th.faint, th.bg, 0, 0});
    if (kind == PK_GREP && w > 30) text(y + H - 1, x + 2, w - 4, " Alt+R regex  Alt+Enter split ", -1, (Style){isre ? th.accent : th.faint, th.bg, 0, 0});
    if (pvw) {
        int px = x + w, pw = W - w; frame(y, px, H, pw, bd, in, NULL);
        if (idx.n) {
            PkItem *it = &items.v[idx.v[sel]]; char *p = it->path && *it->path ? xstrdup(it->path) : kind == PK_FILES ? xfmt("%s/%s", root, it->text) : NULL;
            if (it->dir) { DIR *d = opendir(p); struct dirent *e; int r = 0; while (d && (e = readdir(d)) && r < H - 2) if (e->d_name[0] != '.') text(y + 1 + r++, px + 2, pw - 3, e->d_name, -1, (Style){e->d_type == DT_DIR ? th.blue : th.muted, th.bg, 0, 0}); if (d) closedir(d); }
            else { Buf *b = p ? preview_buf(p) : ed.v->b; if (kind == PK_BUFFERS) b = ed.bufs.v[it->col]; if (b) draw_buf_preview(b, MAX(0, it->line), it->col, kind == PK_GREP ? it->ecol : it->line >= 0 ? 0 : -1, y + 1, px + 1, H - 2, pw - 2); else text(y + 1, px + 2, pw - 3, "No preview", -1, (Style){th.faint, th.bg, 0, 0}); }
            free(p);
        }
    }
    term_cursor(y + 1, cx, 6);
}

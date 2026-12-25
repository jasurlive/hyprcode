// Files in memory: loading, saving, undo, and everything that must follow an edit.
#include "hc.h"

View *edit_view;
bool auto_saving;

void sels_copy(Sels *d, const Sels *s) { d->n = 0; vreserve(*d, s->n); if (s->n) memcpy(d->v, s->v, sizeof(Sel) * (size_t)s->n); d->n = s->n; }
const char *buf_name(Buf *b) { return b->path ? relpath(b->path) : b->title ? b->title : "untitled"; }

static void detect_indent(Buf *b) {
    const char *c = config_lang(b->lang->name, "indent"), *tb = config_lang(b->lang->name, "tabs");
    b->tabs = b->lang->indent < 0; b->tabw = abs(b->lang->indent);
    int tabs = 0, hist[9] = {0}, prev = 0, nl = MIN(tx_lines(&b->t), 3000);
    for (int l = 0; l < nl; l++) {
        size_t p = tx_bol(&b->t, l), e = tx_eol(&b->t, l), q = p;
        if (p == e) continue;
        if (tx_at(&b->t, p) == '\t') { tabs++; prev = 0; continue; }
        while (q < e && tx_at(&b->t, q) == ' ') q++;
        if (q == e || tx_at(&b->t, q) == '*') continue;     // blank, or a block comment body
        int d = abs((int)(q - p) - prev);
        prev = (int)(q - p);
        if (d >= 2 && d <= 8) hist[d]++;
    }
    int best = 0, sp = 0;
    for (int i = 2; i <= 8; i++) { sp += hist[i]; if (hist[i] > hist[best]) best = i; }
    if (tabs > sp && tabs) b->tabs = true;
    else if (best && hist[best] > 1) { b->tabs = false; b->tabw = best; }
    if (c && atoi(c) > 0) b->tabw = CLAMP(atoi(c), 1, 16);
    if (tb) b->tabs = !strcmp(tb, "true");
    if (cfg.tab_width) b->tabw = CLAMP(cfg.tab_width, 1, 16);
}
static uint64_t vers;                               // unique across files, so caches never mix two of them up
static char *recover_path(const char *path) {
    char *d = state_dir(), *r = xfmt("%s/recover/%s", d, path);
    for (char *p = r + strlen(d) + 9; *p; p++) if (*p == '/') *p = '%';
    free(d);
    return r;
}
static void load_text(Buf *b, Str *s) {
    char *nl = s->n ? memchr(s->p, '\n', s->n) : NULL;
    b->crlf = false;
    if (nl && nl > s->p && nl[-1] == '\r') {        // only when every line agrees, so mixed files survive untouched
        size_t lf = 0, cr = 0;
        for (char *p = s->p, *e = s->p + s->n; (p = memchr(p, '\n', (size_t)(e - p))); p++) { lf++; if (p > s->p && p[-1] == '\r') cr++; }
        if (lf == cr) {
            b->crlf = true;
            char *w = s->p;
            for (size_t i = 0; i < s->n; i++) if (!(s->p[i] == '\r' && i + 1 < s->n && s->p[i + 1] == '\n')) *w++ = s->p[i];
            s->n = (size_t)(w - s->p);
        }
    }
    tx_free(&b->t);
    if (s->p) tx_init(&b->t, s->p, s->n, s->cap); else tx_init(&b->t, NULL, 0, 0);
    *s = (Str){0};
    b->hl.n = 0; b->hl_valid = 0; b->hl_dirty = 0; b->marks.n = 0; b->ver = ++vers;
}
static void stat_buf(Buf *b) {
    struct stat st;
    if (b->path && !stat(b->path, &st)) { b->mtime = st.st_mtim; b->fsize = st.st_size; b->gone = false; } else { b->mtime = (struct timespec){0}; b->fsize = -1; b->gone = true; }
    b->stale = false;
}
Buf *buf_new(const char *path) {
    Str s = {0};
    struct stat st;
    if (path && !stat(path, &st)) {
        if (S_ISDIR(st.st_mode)) { msg(3, "%s is a folder", relpath(path)); return NULL; }
        if (!S_ISREG(st.st_mode)) { msg(3, "%s isn't a regular file", relpath(path)); return NULL; }
        if (!read_file(path, &s)) { msg(3, "can't open %s: %s", relpath(path), strerror(errno)); return NULL; }
    }
    Buf *b = xcalloc(1, sizeof *b);
    b->path = path ? xstrdup(path) : NULL;
    if (path) {
        char *r = recover_path(path);
        Str rs = {0};
        if (read_file(r, &rs)) { sfree(&s); s = rs; b->recovered = true; msg(2, "Recovered unsaved changes: Ctrl+S keeps them, :reload! drops them"); unlink(r); }
        free(r);
    }
    b->lang = lang_for(path, s.p ? s.p : "", s.n);
    bool bin = s.n && memchr(s.p, 0, MIN(s.n, 8192));
    load_text(b, &s);
    if (bin) { b->readonly = true; b->lang = &LANGS[0]; msg(2, "Binary file: opened read-only"); }
    else if (path && !access(path, F_OK) && access(path, W_OK)) b->root = true;
    detect_indent(b);
    stat_buf(b);
    b->used = now_ms();
    size_t p = path ? history_pos(path) : 0;
    Sel one = {0, 0, -1};
    one.a = one.h = MIN(p, tx_len(&b->t));
    vpush(b->last, one);
    b->last_top = -1;
    vpush(ed.bufs, b);
    if (path) { watch_buf(b); lsp_attach(b); git_refresh(b); }
    return b;
}
Buf *buf_find(const char *path) {
    for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i]->path && !strcmp(ed.bufs.v[i]->path, path)) return ed.bufs.v[i];
    return NULL;
}
static void undo_free(Undo *u) { for (int i = 0; i < u->e.n; i++) { free(u->e.v[i].del); free(u->e.v[i].ins); } vfree(u->e); vfree(u->before); vfree(u->after); }
static void diags_free(Buf *b) { for (int i = 0; i < b->diags.n; i++) { free(b->diags.v[i].msg); free(b->diags.v[i].src); free(b->diags.v[i].raw); } vfree(b->diags); }
void buf_free(Buf *b) {
    lsp_detach(b);
    for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i] == b) { vdel(ed.bufs, i); break; }
    for (int i = 0; i < b->undo.n; i++) undo_free(&b->undo.v[i]);
    diags_free(b);
    for (int i = 0; i < b->hints.n; i++) free(b->hints.v[i].s);
    vfree(b->undo); vfree(b->hints); vfree(b->hl); vfree(b->marks); vfree(b->hunks); vfree(b->last);
    sfree(&b->lsp_chg); free(b->git); free(b->path); free(b->title); tx_free(&b->t); free(b);
}

// ── highlighting states ──
LexState buf_state(Buf *b, int line) {
    static Str tmp; static VEC(uint8_t) o;
    LexState zero = {0, 0};
    if (b->lang->lexer == 0 || line <= 0) return zero;
    if (!b->hl.n) { vpush(b->hl, zero); b->hl_valid = 0; }
    if (line <= b->hl_valid) return b->hl.v[line];
    bool guess = line - b->hl_valid > 40000;        // far jump: start a little above, the idle pass fixes the rest
    int l = guess ? line - 1500 : b->hl_valid;
    LexState st = guess ? zero : b->hl.v[l];
    for (; l < line; l++) {
        size_t p = tx_bol(&b->t, l); int n = (int)MIN(tx_eol(&b->t, l) - p, 100000);
        vreserve(o, n + 8);
        st = lex_line(b->lang, tx_ptr(&b->t, p, (size_t)n, &tmp), n, st, o.v);
        if (guess) continue;
        if (l + 1 < b->hl.n) {
            bool same = l + 1 > b->hl_dirty && b->hl.v[l + 1].in == st.in && b->hl.v[l + 1].out == st.out;
            b->hl.v[l + 1] = st; b->hl_valid = l + 1;
            if (same) { b->hl_valid = b->hl.n - 1; b->hl_dirty = 0; if (line <= b->hl_valid) return b->hl.v[line]; l = b->hl_valid - 1; st = b->hl.v[b->hl_valid]; }
        } else { vpush(b->hl, st); b->hl_valid = l + 1; }
    }
    return st;
}
bool buf_lex_idle(void) {
    Buf *b = ed.v ? ed.v->b : NULL;
    if (!b || !b->lang->lexer) return false;
    int last = tx_lines(&b->t) - 1;
    if (b->hl_valid >= last) return false;
    buf_state(b, MIN(last, b->hl_valid + 4000));
    return true;
}

// ── edits ──
static inline size_t shift(size_t p, size_t at, size_t del, size_t n) {
    if (p < at) return p;
    if (p >= at + del) return p - del + n;
    return at + MIN(p - at, n);
}
static void shift_view(View *v, void *u) {
    size_t *a = u;
    if (v == edit_view || v->b != (Buf *)a[3]) return;
    for (int i = 0; i < v->s.n; i++) { v->s.v[i].a = shift(v->s.v[i].a, a[0], a[1], a[2]); v->s.v[i].h = shift(v->s.v[i].h, a[0], a[1], a[2]); }
}
void buf_edit(Buf *b, size_t p, size_t del, const char *ins, size_t n) {
    size_t len = tx_len(&b->t);
    p = MIN(p, len); del = MIN(del, len - p);
    if (!del && !n) return;
    lsp_note_edit(b, p, del, ins, n);
    int L = tx_line(&b->t, p), rem = del ? tx_line(&b->t, p + del) - L : 0, before = tx_lines(&b->t);
    tx_replace(&b->t, p, del, ins, n);
    int add = tx_lines(&b->t) - before + rem;
    // keep per-line data lined up
    if (b->hl.n > L + 1) {
        int r = MIN(rem, b->hl.n - L - 1);
        vreserve(b->hl, b->hl.n + add);
        memmove(b->hl.v + L + 1 + add, b->hl.v + L + 1 + r, sizeof(LexState) * (size_t)(b->hl.n - L - 1 - r));
        for (int i = 0; i < add; i++) b->hl.v[L + 1 + i] = (LexState){~0ull, ~0u};
        b->hl.n += add - r;
    }
    if (b->hl_dirty > L) b->hl_dirty = MAX(L, b->hl_dirty + add - rem);
    b->hl_dirty = MAX(b->hl_dirty, L + add);
    b->hl_valid = MIN(b->hl_valid, L);
    if (b->marks.n && rem + add) {
        int at = MIN(L + 1, b->marks.n), r = MIN(rem, b->marks.n - at);
        vreserve(b->marks, b->marks.n + add);
        memmove(b->marks.v + at + add, b->marks.v + at + r, (size_t)(b->marks.n - at - r));
        memset(b->marks.v + at, 0, (size_t)add);
        b->marks.n += add - r;
    }
    for (int i = 0; i < b->diags.n; i++) { Diag *d = &b->diags.v[i]; d->a = shift(d->a, p, del, n); d->b = MAX(d->a, shift(d->b, p, del, n)); }
    for (int i = 0; i < b->hints.n; i++) b->hints.v[i].pos = shift(b->hints.v[i].pos, p, del, n);
    for (int i = 0; i < b->last.n; i++) { b->last.v[i].a = shift(b->last.v[i].a, p, del, n); b->last.v[i].h = shift(b->last.v[i].h, p, del, n); }
    size_t a[4] = {p, del, n, (size_t)b};
    view_each(shift_view, a);
    b->ver = ++vers;
    b->last_edit = p + n;
    if (b->git) beat(b->git_due = now_ms() + 120);
    if (b->hints.n || cfg.hints) beat(b->hint_due = now_ms() + 500);
}

// ── undo ── a group is created on the first real edit between undo_begin and undo_end
static struct { Buf *b; Sels before; int kind; bool made; } cur;
void undo_begin(Buf *b, View *v, int kind) {
    if (b->udepth++) return;
    cur.b = b; cur.kind = kind; cur.made = false;
    if (v) sels_copy(&cur.before, &v->s); else cur.before.n = 0;
}
static bool sels_eq(const Sels *a, const Sels *b) {
    if (a->n != b->n) return false;
    for (int i = 0; i < a->n; i++) if (a->v[i].a != b->v[i].a || a->v[i].h != b->v[i].h) return false;
    return true;
}
static void undo_group(Buf *b, const char *ins, size_t n) {
    cur.made = true;
    if (b->upos == b->undo.n && b->upos > 0 && b->upos != b->usaved && cur.kind != U_OTHER) {
        Undo *u = &b->undo.v[b->upos - 1];
        if (u->kind == cur.kind && sels_eq(&u->after, &cur.before) && now_ms() - u->t < 3000 && u->e.n) {
            EditRec *e = &u->e.v[u->e.n - 1];
            bool brk = cur.kind == U_TYPE && n && e->in && isspace((unsigned char)e->ins[e->in - 1]) && !isspace((unsigned char)ins[0]);
            if (!brk) return;                       // continue the previous group
        }
    }
    while (b->undo.n > b->upos) undo_free(&b->undo.v[--b->undo.n]);
    if (b->usaved > b->upos) b->usaved = -1;
    Undo u = {.kind = cur.kind};
    sels_copy(&u.before, &cur.before);
    vpush(b->undo, u);
    b->upos++;
}
void buf_replace(Buf *b, size_t p, size_t del, const char *ins, size_t n) {
    size_t len = tx_len(&b->t);
    p = MIN(p, len); del = MIN(del, len - p);
    if (!del && !n) return;
    bool solo = !b->udepth;
    if (solo) undo_begin(b, NULL, U_OTHER);
    if (!cur.made) undo_group(b, ins, n);
    Undo *u = &b->undo.v[b->upos - 1];
    EditRec *l = u->e.n ? &u->e.v[u->e.n - 1] : NULL;
    if (l && !del && l->pos + l->in == p && l->in + n < 65536) {
        l->ins = xrealloc(l->ins, l->in + n + 1); memcpy(l->ins + l->in, ins, n); l->in += n;
    } else {
        EditRec e = {p, xmalloc(del + 1), xstrndup(ins ? ins : "", n), del, n};
        tx_copy(&b->t, p, del, e.del);
        vpush(u->e, e);
    }
    buf_edit(b, p, del, ins, n);
    if (solo) undo_end(b, NULL);
}
void undo_end(Buf *b, View *v) {
    if (--b->udepth) return;
    if (cur.made) {
        Undo *u = &b->undo.v[b->upos - 1];
        if (v) sels_copy(&u->after, &v->s); else u->after.n = 0;
        u->t = now_ms();
    }
    cur.b = NULL;
}
bool undo_do(View *v, bool redo) {
    Buf *b = v->b;
    if (redo ? b->upos >= b->undo.n : b->upos <= 0) return false;
    Undo *u = &b->undo.v[redo ? b->upos : b->upos - 1];
    for (int i = 0; i < u->e.n; i++) {
        EditRec *e = &u->e.v[redo ? i : u->e.n - 1 - i];
        if (redo) buf_edit(b, e->pos, e->dn, e->ins, e->in); else buf_edit(b, e->pos, e->in, e->del, e->dn);
    }
    b->upos += redo ? 1 : -1;
    Sels *s = redo ? &u->after : &u->before;
    if (s->n) { sels_copy(&v->s, s); v->pri = v->s.n - 1; }
    else if (u->e.n) { size_t p = MIN(u->e.v[0].pos, tx_len(&b->t)); sel_single(v, p, p); }
    sels_norm(v);
    return true;
}

// ── saving ──
static void tidy(Buf *b) {
    undo_begin(b, NULL, U_OTHER);
    if (cfg.trim && strcmp(b->lang->name, "markdown") && strcmp(b->lang->name, "diff"))
        for (int l = tx_lines(&b->t) - 1; l >= 0; l--) {
            size_t s = tx_bol(&b->t, l), e = tx_eol(&b->t, l), q = e;
            while (q > s && (tx_at(&b->t, q - 1) == ' ' || tx_at(&b->t, q - 1) == '\t')) q--;
            if (q == e) continue;
            if (auto_saving && ed.v && ed.v->b == b && tx_line(&b->t, psel(ed.v)->h) == l) continue;    // don't move the cursor mid-thought
            buf_replace(b, q, e - q, "", 0);
        }
    size_t n = tx_len(&b->t);
    if (cfg.final_nl && n && tx_at(&b->t, n - 1) != '\n') {
        // text after the cursor must not push it down a line
        Sels keep = {0}; View *v = ed.v && ed.v->b == b ? ed.v : NULL;
        if (v) sels_copy(&keep, &v->s);
        buf_replace(b, n, 0, "\n", 1);
        if (v) { sels_copy(&v->s, &keep); vfree(keep); }
    }
    undo_end(b, NULL);
}
static bool write_all(int fd, Buf *b) {
    size_t n = tx_len(&b->t);
    const char *part[2] = {b->t.b, b->t.b + b->t.ge};
    size_t len[2] = {b->t.gs, n - b->t.gs};
    Str cr = {0};
    if (b->crlf) {
        for (int k = 0; k < 2; k++) for (size_t i = 0; i < len[k]; i++) { if (part[k][i] == '\n') sputch(&cr, '\r'); sputch(&cr, part[k][i]); }
        part[0] = cr.p; len[0] = cr.n; len[1] = 0;
    }
    bool ok = true;
    for (int k = 0; k < 2 && ok; k++) for (size_t o = 0; o < len[k];) {
        ssize_t r = write(fd, part[k] + o, len[k] - o);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { ok = false; break; }
        o += (size_t)r;
    }
    sfree(&cr);
    return ok;
}
// files you may not write (say /etc/pacman.conf): ask, then hand the text to sudo
static Buf *rootb; static char *rootp; static bool as_root;
static bool root_write(const char *dst, Buf *b) {
    static const char *SU[] = {"sudo", "doas", "run0"}; const char *su = NULL;
    for (int i = 0; i < 3 && !su; i++) { char *e = find_exe(SU[i], NULL); if (e) su = SU[i]; free(e); }
    if (!su) { errno = EACCES; return false; }
    int fd = mem_fd(); if (fd < 0) return false;
    bool ok = write_all(fd, b); lseek(fd, 0, SEEK_SET);
    char *t = xfmt("Saving %s as root", dst), *av[] = {(char *)su, "sh", "-c", "cat > \"$1\"", "sh", (char *)dst, NULL};
    if (ok) ok = run_fg(av, fd, true, t, false) == 0;
    free(t); close(fd); if (!ok) errno = EACCES;
    return ok;
}
static void root_ans(char c) {
    if (c == 'y' && buf_alive(rootb)) { as_root = true; if (buf_save(rootb, rootp, true) && ed.v->b == rootb) set_mode(NORMAL); as_root = false; }
    free(rootp); rootp = NULL;
}
static bool root_ask(Buf *b, const char *as, const char *path) {
    if (auto_saving) return false;
    static char q[300]; snprintf(q, sizeof q, "%.200s needs root. Save it with sudo?  y yes  Esc cancel", relpath(path));
    free(rootp); rootp = as ? xstrdup(as) : NULL; rootb = b; ask(q, "yn", root_ans);
    return false;
}
bool buf_save(Buf *b, const char *as, bool force) {
    char *path = as ? abspath(as) : b->path ? xstrdup(b->path) : NULL;
    if (!path) return false;
    bool renamed = !b->path || strcmp(path, b->path);
    if (renamed && !force && !access(path, F_OK)) { msg(3, "%s already exists (:save-as! to replace it)", relpath(path)); free(path); return false; }
    if (b->readonly && !renamed && !force) { msg(3, "%s is read-only (:save-as NAME for a copy)", relpath(path)); free(path); return false; }
    if (!renamed && !force) {
        struct stat st;
        if (!stat(path, &st) && !b->gone && (st.st_mtim.tv_sec != b->mtime.tv_sec || st.st_mtim.tv_nsec != b->mtime.tv_nsec)) {
            b->stale = true;
            if (!auto_saving) msg(3, "File changed on disk: :save! overwrites it, :reload! takes the new version");
            free(path); return false;
        }
    }
    if (!renamed && b->root && !as_root) { root_ask(b, NULL, path); free(path); return false; }
    if (!as_root) lua_event("save", b);
    if (tx_len(&b->t) && !(b->readonly && renamed)) tidy(b);
    if (!as_root && !mkdirs(path)) { msg(3, "can't create folder for %s: %s", relpath(path), strerror(errno)); free(path); return false; }
    char *real = realpath(path, NULL), *dst = real ? real : path;
    struct stat st; bool exists = !stat(dst, &st), ok = false;
    if (as_root) ok = root_write(dst, b);
    // replace atomically when that keeps owner and links intact, otherwise rewrite in place
    else if (!exists || (st.st_nlink == 1 && st.st_uid == geteuid())) {
        char *tmp = xfmt("%s.hc%d~", dst, (int)getpid());
        int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, exists ? st.st_mode & 0777 : 0666);
        if (fd >= 0) {
            if (exists && (fchmod(fd, st.st_mode & 07777) || (st.st_gid != getegid() && fchown(fd, (uid_t)-1, st.st_gid)))) { close(fd); unlink(tmp); }
            else {
                ok = write_all(fd, b);
                if (close(fd)) ok = false;
                if (ok && rename(tmp, dst)) ok = false;
                if (!ok) { int e = errno; unlink(tmp); errno = e; if (e == ENOSPC) { msg(3, "disk full: %s not saved", relpath(path)); free(tmp); free(real); free(path); return false; } }
            }
        }
        free(tmp);
    }
    if (!ok && !as_root) {
        int fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        if (fd >= 0) { ok = write_all(fd, b); if (close(fd)) ok = false; }
    }
    free(real);
    if (!ok && !as_root && (errno == EACCES || errno == EPERM)) { root_ask(b, renamed ? path : NULL, path); free(path); return false; }
    if (!ok && as_root) { msg(3, "%s was not saved", relpath(path)); free(path); return false; }
    if (!ok) { msg(3, "can't save %s: %s", relpath(path), strerror(errno)); free(path); return false; }
    if (renamed) {
        lsp_detach(b);
        free(b->path); b->path = xstrdup(path); b->readonly = false; b->root = access(path, W_OK) != 0;
        Str head = {0}; size_t n = MIN(tx_len(&b->t), 256); vreserve(b->marks, 1);
        const char *h = tx_ptr(&b->t, 0, n, &head);
        b->lang = lang_for(path, h, n); b->hl.n = 0; b->hl_valid = 0;
        sfree(&head);
    }
    b->usaved = b->upos; b->recovered = false;
    stat_buf(b);
    if (renamed) { watch_buf(b); lsp_attach(b); }
    git_refresh(b);
    lsp_saved(b);
    if (config_changed()) { ed.msgk = 0; config_load(); term_redraw(); if (ed.msgk < 2) msg(1, "Settings applied"); }
    else if (!auto_saving) msg(1, "Saved %s", relpath(path));
    lua_event("saved", b);
    free(path);
    return true;
}
bool buf_reload(Buf *b) {
    Str s = {0};
    if (!b->path || !read_file(b->path, &s)) { sfree(&s); return false; }
    // replace only the lines that differ: cursors, undo and the language server keep working
    if (b->crlf) { char *w = s.p; for (size_t i = 0; i < s.n; i++) if (!(s.p[i] == '\r' && i + 1 < s.n && s.p[i + 1] == '\n')) *w++ = s.p[i]; s.n = (size_t)(w - s.p); }
    apply_text(b, s.p, s.n);
    sfree(&s);
    b->usaved = b->upos; b->recovered = false;
    stat_buf(b);
    git_refresh(b);
    return true;
}
void buf_check_disk(Buf *b) {
    struct stat st;
    if (!b->path || stat(b->path, &st)) { return; }
    if (st.st_mtim.tv_sec == b->mtime.tv_sec && st.st_mtim.tv_nsec == b->mtime.tv_nsec && st.st_size == b->fsize) return;
    if (buf_modified(b)) { if (!b->stale) msg(2, "%s changed on disk (:reload! takes it, :save! overwrites it)", buf_name(b)); b->stale = true; return; }
    if (buf_reload(b)) { msg(0, "Reloaded %s", buf_name(b)); ed.dirty = true; }
}

// ── history: last cursor position and recent files ──
typedef struct { char *path; size_t pos; } Hist;
static VEC(Hist) hist;
static void hist_read(void) {
    for (int i = 0; i < hist.n; i++) free(hist.v[i].path);
    hist.n = 0;
    char *d = state_dir(), *f = xfmt("%s/history", d);
    Str s = {0};
    if (read_file(f, &s) && s.p) for (char *l = s.p, *sv; (l = strtok_r(l, "\n", &sv)); l = NULL) {
        char *t = strchr(l, '\t');
        if (t) { Hist h = {xstrdup(t + 1), strtoull(l, NULL, 10)}; vpush(hist, h); }
    }
    sfree(&s); free(f); free(d);
}
void history_load(void) {
    hist_read();
    for (int i = 0; i < hist.n; i++) vpush(ed.recent, xstrdup(hist.v[i].path));
}
size_t history_pos(const char *p) { for (int i = 0; i < hist.n; i++) if (!strcmp(hist.v[i].path, p)) return hist.v[i].pos; return 0; }
static void hist_put(const char *p, size_t pos) {
    for (int i = 0; i < hist.n; i++) if (!strcmp(hist.v[i].path, p)) { free(hist.v[i].path); vdel(hist, i); break; }
    Hist h = {xstrdup(p), pos}; vins(hist, 0, h);
}
void history_save(void) {
    hist_read();                                    // other windows may have written since
    if (ed.v && ed.v->s.n) sels_copy(&ed.v->b->last, &ed.v->s);
    for (int i = ed.recent.n - 1; i >= 0; i--) hist_put(ed.recent.v[i], history_pos(ed.recent.v[i]));
    for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (b->path && b->last.n) for (int j = 0; j < hist.n; j++) if (!strcmp(hist.v[j].path, b->path)) hist.v[j].pos = b->last.v[0].h; }
    char *d = state_dir(), *f = xfmt("%s/history", d), *t = xfmt("%s/history.%d", d, (int)getpid());
    mkdirs(f);
    FILE *o = fopen(t, "w");
    if (o) {
        for (int i = 0; i < MIN(hist.n, 500); i++) if (!strchr(hist.v[i].path, '\n')) fprintf(o, "%zu\t%s\n", hist.v[i].pos, hist.v[i].path);
        if (fclose(o) || rename(t, f)) unlink(t);
    }
    free(d); free(f); free(t);
}
void recover_dump(void) {                           // killed or crashed: keep unsaved work
    for (int i = 0; i < ed.bufs.n; i++) {
        Buf *b = ed.bufs.v[i];
        if (!buf_modified(b) || !b->path || b->readonly) continue;
        char *r = recover_path(b->path);
        mkdirs(r);
        int fd = open(r, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd >= 0) { write_all(fd, b); close(fd); }
        free(r);
    }
}

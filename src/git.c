// Child processes, and git: change bars, hunks, branch.
#include "hc.h"
#include <sys/syscall.h>
#include <termios.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

// ── jobs ──
typedef struct { pid_t pid; int in, out, err; Str ib, ob, eb; size_t io; JobFn fn; void *u; bool dead; } Job;
static VEC(Job *) jobs;
static pid_t spawn(char *const av[], const char *cwd, int p[3], bool quiet) {
    int a[2], b[2], c[2];
    if (pipe2(a, O_CLOEXEC)) return -1;
    if (pipe2(b, O_CLOEXEC)) { close(a[0]); close(a[1]); return -1; }
    if (pipe2(c, O_CLOEXEC)) { close(a[0]); close(a[1]); close(b[0]); close(b[1]); return -1; }
    pid_t pid = fork();
    if (!pid) {
        setsid();
        signal(SIGPIPE, SIG_DFL);
        int nul = open("/dev/null", O_RDWR);
        dup2(a[0], 0); dup2(quiet ? nul : b[1], 1); dup2(quiet ? nul : c[1], 2);
        if (cwd && chdir(cwd)) _exit(127);
        execvp(av[0], av);
        _exit(127);
    }
    close(a[0]); close(b[1]); close(c[1]);
    p[0] = a[1]; p[1] = b[0]; p[2] = c[0];
    if (pid < 0) for (int i = 0; i < 3; i++) close(p[i]);
    return pid;
}
static void nonblock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
void job_run(char *const av[], const char *cwd, const char *in, size_t n, JobFn fn, void *u) {
    int p[3]; pid_t pid = spawn(av, cwd, p, false); Str e = {0};
    if (pid < 0) { sputs(&e, "can't start process"); fn(127, &e, &e, u); sfree(&e); return; }
    Job *j = xcalloc(1, sizeof *j);
    *j = (Job){.pid = pid, .in = p[0], .out = p[1], .err = p[2], .fn = fn, .u = u};
    for (int i = 0; i < 3; i++) nonblock(p[i]);
    if (n) sput(&j->ib, in, n); else { close(j->in); j->in = -1; }
    vpush(jobs, j);
}
int jobs_poll(void *v, int max) {
    struct pollfd *f = v; int k = 0;
    for (int i = 0; i < jobs.n && k + 3 <= max; i++) { Job *j = jobs.v[i]; if (j->in >= 0) f[k++] = (struct pollfd){j->in, POLLOUT, 0}; if (j->out >= 0) f[k++] = (struct pollfd){j->out, POLLIN, 0}; if (j->err >= 0) f[k++] = (struct pollfd){j->err, POLLIN, 0}; }
    return k;
}
static void drain(int *fd, Str *o) {
    char b[65536];
    for (;;) { ssize_t r = read(*fd, b, sizeof b); if (r > 0) { sput(o, b, (size_t)r); continue; } if (r < 0 && (errno == EAGAIN || errno == EINTR)) return; close(*fd); *fd = -1; return; }
}
static void feed(Job *j) {
    while (j->io < j->ib.n) { ssize_t r = write(j->in, j->ib.p + j->io, j->ib.n - j->io); if (r < 0) { if (errno == EAGAIN) return; break; } j->io += (size_t)r; }
    close(j->in); j->in = -1;
}
static void job_free(Job *j) { if (j->in >= 0) close(j->in); if (j->out >= 0) close(j->out); if (j->err >= 0) close(j->err); sfree(&j->ib); sfree(&j->ob); sfree(&j->eb); free(j); }
void jobs_ready(int fd, int ev) {
    (void)ev;
    for (int i = 0; i < jobs.n; i++) {
        Job *j = jobs.v[i];
        if (fd == j->in) feed(j); else if (fd == j->out) drain(&j->out, &j->ob); else if (fd == j->err) drain(&j->err, &j->eb); else continue;
        if (j->out < 0 && j->err < 0) {
            int st = 0; vdel(jobs, i);
            waitpid(j->pid, &st, 0);
            j->fn(WIFEXITED(st) ? WEXITSTATUS(st) : 128, &j->ob, &j->eb, j->u);
            job_free(j);
        }
        return;
    }
}
bool job_sync(char *const av[], const char *cwd, const char *in, size_t n, Str *o, int ms) {
    int p[3], st = 0; pid_t pid = spawn(av, cwd, p, false);
    if (pid < 0) return false;
    Job j = {.pid = pid, .in = p[0], .out = p[1], .err = p[2]};
    for (int i = 0; i < 3; i++) nonblock(p[i]);
    if (n) sput(&j.ib, in, n); else { close(j.in); j.in = -1; }
    int64_t end = now_ms() + ms; bool late = false;
    while (j.out >= 0 || j.err >= 0) {
        struct pollfd f[3] = {{j.in, POLLOUT, 0}, {j.out, POLLIN, 0}, {j.err, POLLIN, 0}};
        int left = (int)(end - now_ms());
        if (left <= 0 || (poll(f, 3, left) < 0 && errno != EINTR)) { late = true; break; }
        if (f[0].revents) feed(&j);
        if (f[1].revents) drain(&j.out, &j.ob);
        if (f[2].revents) drain(&j.err, &j.eb);
    }
    if (late) kill(-pid, SIGKILL);
    waitpid(pid, &st, 0);
    bool ok = !late && WIFEXITED(st) && !WEXITSTATUS(st);
    if (j.ob.n) sput(o, j.ob.p, j.ob.n);
    if (j.in >= 0) close(j.in);
    if (j.out >= 0) close(j.out);
    if (j.err >= 0) close(j.err);
    sfree(&j.ib); sfree(&j.ob); sfree(&j.eb);
    return ok;
}
int mem_fd(void) {
#ifdef SYS_memfd_create
    int m = (int)syscall(SYS_memfd_create, "hc", 1u); if (m >= 0) return m;      // asked directly: old libcs don't know it
#endif
    char t[] = "/tmp/hcXXXXXX"; int fd = mkostemp(t, O_CLOEXEC); if (fd >= 0) unlink(t);
    return fd;
}
static int memfile(const char *s, size_t n) {
    int fd = mem_fd();
    while (fd >= 0 && n) { ssize_t r = write(fd, s, n); if (r < 0 && errno == EINTR) continue; if (r <= 0) { close(fd); return -1; } s += r; n -= (size_t)r; }
    if (fd >= 0) lseek(fd, 0, SEEK_SET);
    return fd;
}
pid_t job_feed(char *const av[], const char *in, size_t n) {
    int fd = memfile(in, n); if (fd < 0) return -1;
    pid_t pid = fork();
    if (!pid) { setsid(); int nul = open("/dev/null", O_RDWR); dup2(fd, 0); dup2(nul, 1); dup2(nul, 2); execvp(av[0], av); _exit(127); }
    close(fd);
    return pid;
}
int run_fg(char *const av[], int in, bool quiet, const char *title, bool wait) {
    term_fini();
    if (title) dprintf(STDERR_FILENO, "\x1b[1m%s\x1b[0m\n", title);
    struct sigaction ign = {.sa_handler = SIG_IGN}, oi, oq, ot;      // Ctrl+C is for the program, not for us
    sigaction(SIGINT, &ign, &oi); sigaction(SIGQUIT, &ign, &oq); sigaction(SIGTTOU, &ign, &ot);
    int st = -1, tt = open("/dev/tty", O_RDWR | O_CLOEXEC); pid_t pid = fork();
    if (!pid) {
        signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL); signal(SIGTTOU, SIG_DFL); signal(SIGPIPE, SIG_DFL);
        if (ed.cwd && chdir(ed.cwd)) _exit(126);
        if (in >= 0) dup2(in, 0); else if (tt >= 0) dup2(tt, 0);
        if (quiet) { int nul = open("/dev/null", O_WRONLY); dup2(nul, 1); } else if (tt >= 0) dup2(tt, 1);
        execvp(av[0], av); perror(av[0]); _exit(127);
    }
    while (pid > 0 && waitpid(pid, &st, 0) < 0 && errno == EINTR) ;
    if (tt >= 0) {
        tcsetpgrp(tt, getpgrp());
        if (wait) {
            if (WIFEXITED(st) && WEXITSTATUS(st)) dprintf(tt, "\n\x1b[31mexit code %d\x1b[0m", WEXITSTATUS(st));
            dprintf(tt, "\n\x1b[2mPress Enter to go back\x1b[0m"); tcflush(tt, TCIFLUSH);
            char c; while (read(tt, &c, 1) == 1 && c != '\n' && c != '\r') ;
        }
        close(tt);
    }
    sigaction(SIGINT, &oi, NULL); sigaction(SIGQUIT, &oq, NULL); sigaction(SIGTTOU, &ot, NULL);
    term_start(); ed.dirty = true;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128;
}

// ── line diff (Myers, with common ends trimmed) ──
typedef struct { const char *s; int n; uint32_t h; } Ln;
typedef VEC(Ln) Lns; typedef VEC(Hunk) Hunks;
static void split(const char *s, size_t n, Lns *o) {
    for (size_t i = 0; i < n;) { const char *e = memchr(s + i, '\n', n - i); size_t k = e ? (size_t)(e - s) - i : n - i; uint32_t h = 2166136261u; for (size_t j = 0; j < k; j++) h = (h ^ (unsigned char)s[i + j]) * 16777619u; Ln l = {s + i, (int)k, h}; vpush(*o, l); i += k + 1; }
}
static inline bool leq(const Ln *a, const Ln *b) { return a->h == b->h && a->n == b->n && !memcmp(a->s, b->s, (size_t)a->n); }
static void hunk_add(Hunks *h, int a, int an, int b, int bn) {
    if (h->n) { Hunk *l = &h->v[h->n - 1]; if (l->a + l->an == a && l->b + l->bn == b) { l->an += an; l->bn += bn; return; } }
    Hunk x = {a, an, b, bn}; vpush(*h, x);
}
static void diff(const Lns *A, const Lns *B, Hunks *out) {
    int s = 0, ea = A->n, eb = B->n; out->n = 0;
    while (s < ea && s < eb && leq(&A->v[s], &B->v[s])) s++;
    while (ea > s && eb > s && leq(&A->v[ea - 1], &B->v[eb - 1])) { ea--; eb--; }
    int N = ea - s, M = eb - s;
    if (!N && !M) return;
    if (!N || !M) { hunk_add(out, s, N, s, M); return; }
    int max = MIN(N + M, 1500), off = max + 1; const Ln *a = A->v + s, *b = B->v + s;
    int *V = xcalloc((size_t)(2 * max + 3), sizeof(int)); VEC(int) tr = {0}; int D = -1;
    for (int d = 0; d <= max && D < 0; d++) {
        for (int k = -d; k <= d; k += 2) {
            int x = k == -d || (k != d && V[off + k - 1] < V[off + k + 1]) ? V[off + k + 1] : V[off + k - 1] + 1, y = x - k;
            while (x < N && y < M && leq(&a[x], &b[y])) { x++; y++; }
            V[off + k] = x;
            if (x >= N && y >= M) { D = d; break; }
        }
        vreserve(tr, tr.n + 2 * d + 1);             // keep only the diagonals this round could reach
        memcpy(tr.v + tr.n, V + off - d, sizeof(int) * (size_t)(2 * d + 1)); tr.n += 2 * d + 1;
    }
    if (D < 0) { hunk_add(out, s, N, s, M); free(V); vfree(tr); return; }
    Hunks rev = {0}; int x = N, y = M;
    for (int d = D; d > 0; d--) {
        const int *P = tr.v + (d - 1) * (d - 1) + (d - 1);  // round d-1, centred on diagonal 0
        #define AT(k) ((k) < -(d - 1) || (k) > d - 1 ? -1 : P[k])
        int k = x - y; bool down = k == -d || (k != d && AT(k - 1) < AT(k + 1)); int pk = down ? k + 1 : k - 1, px = AT(pk), py = px - pk;
        Hunk h = down ? (Hunk){px, 0, py, 1} : (Hunk){px, 1, py, 0}; vpush(rev, h);
        x = px; y = py;
    }
    for (int i = rev.n - 1; i >= 0; i--) hunk_add(out, s + rev.v[i].a, rev.v[i].an, s + rev.v[i].b, rev.v[i].bn);
    free(V); vfree(tr); vfree(rev);
}
void apply_text(Buf *b, const char *s, size_t n) {
    size_t bn = tx_len(&b->t); char *old = xstrndup(tx_all(&b->t), bn); Lns A = {0}, B = {0}; Hunks h = {0};
    split(old, bn, &A); split(s, n, &B); diff(&A, &B, &h);
    undo_begin(b, ed.v && ed.v->b == b ? ed.v : NULL, U_OTHER);
    for (int i = h.n - 1; i >= 0; i--) {
        Hunk *k = &h.v[i];
        size_t p = k->a < A.n ? (size_t)(A.v[k->a].s - old) : bn, e = k->a + k->an < A.n ? (size_t)(A.v[k->a + k->an].s - old) : bn;
        const char *q = k->b < B.n ? B.v[k->b].s : s + n, *r = k->b + k->bn < B.n ? B.v[k->b + k->bn].s : s + n;
        // trim what is equal inside the hunk so cursors in it stay put
        size_t dn = e - p, in = (size_t)(r - q), a = 0;
        while (a < dn && a < in && old[p + a] == q[a]) a++;
        while (a && a < in && ((unsigned char)q[a] & 0xC0) == 0x80) a--;
        while (dn > a && in > a && old[p + dn - 1] == q[in - 1] && ((unsigned char)q[in - 1] < 0x80)) { dn--; in--; }
        buf_replace(b, p + a, dn - a, q + a, in - a);
    }
    size_t now = tx_len(&b->t);                     // a missing or extra final newline isn't a line of its own
    if (now > n && now - n == 1 && tx_at(&b->t, now - 1) == '\n') buf_replace(b, now - 1, 1, "", 0);
    else if (now + 1 == n && n && s[n - 1] == '\n') buf_replace(b, now, 0, "\n", 1);
    undo_end(b, ed.v && ed.v->b == b ? ed.v : NULL);
    if (ed.v && ed.v->b == b) sels_norm(ed.v);
    free(old); vfree(A); vfree(B); vfree(h);
}

// ── git ──
static char *gitdir;
typedef struct { char *path; char c; } GitSt;       // relative to gitroot; an untracked folder ends with /
static VEC(GitSt) gst;
static bool gst_busy, gst_again;
static int gst_cmp(const void *a, const void *b) { return strcmp(((const GitSt *)a)->path, ((const GitSt *)b)->path); }
static void gst_clear(void) { for (int i = 0; i < gst.n; i++) free(gst.v[i].path); gst.n = 0; }
static void gst_done(int st, Str *out, Str *err, void *u) {
    (void)err; char *from = u; bool same = ed.gitroot && !strcmp(from, ed.gitroot); free(from);
    gst_busy = false;
    if (same) {
        gst_clear();
        for (size_t i = 0; !st && i + 3 < out->n;) {
            char *l = out->p + i, x = l[0], y = l[1]; i += strnlen(l, out->n - i) + 1;
            char c = x == '?' ? 'U' : x == 'U' || y == 'U' || (x == y && (x == 'A' || x == 'D')) ? '!' : x == 'D' || y == 'D' ? 'D' : x == 'A' || x == 'C' || y == 'A' ? 'A' : x == 'R' || y == 'R' ? 'R' : 'M';
            GitSt g = {xstrndup(l + 3, out->n - (size_t)(l + 3 - out->p)), c}; vpush(gst, g);
            if ((x == 'R' || x == 'C' || y == 'R' || y == 'C') && i < out->n) i += strnlen(out->p + i, out->n - i) + 1;    // the old name
        }
        if (gst.n) qsort(gst.v, (size_t)gst.n, sizeof *gst.v, gst_cmp);
        ed.dirty = true;
    }
    if (gst_again) { gst_again = false; git_status(); }
}
void git_status(void) {
    if (!ed.started || !gitdir) return;
    if (gst_busy) { gst_again = true; return; }
    gst_busy = true;
    char *av[] = {"git", "--no-optional-locks", "status", "--porcelain", "-z", "-unormal", NULL};
    job_run(av, ed.gitroot, NULL, 0, gst_done, xstrdup(ed.gitroot));
}
static int gst_at(const char *p, size_t n) {        // first entry not before p
    int lo = 0, hi = gst.n;
    while (lo < hi) { int k = (lo + hi) / 2; if (strncmp(gst.v[k].path, p, n) < 0) lo = k + 1; else hi = k; }
    return lo;
}
char git_letter(const char *path, bool dir) {
    if (!gst.n || !path || !ed.gitroot) return 0;
    size_t rn = strcmp(ed.gitroot, "/") ? strlen(ed.gitroot) : 0;
    if (strncmp(path, ed.gitroot, rn) || path[rn] != '/' || !path[rn + 1]) return 0;
    const char *p = path + rn + 1; size_t n = strlen(p);
    for (int i = gst_at(p, n + 1); i < gst.n && !strcmp(gst.v[i].path, p); i++) return gst.v[i].c;
    for (size_t k = 1; k < n; k++) if (p[k] == '/') { int i = gst_at(p, k + 1); if (i < gst.n && !strncmp(gst.v[i].path, p, k + 1) && !gst.v[i].path[k + 1]) return gst.v[i].c; }
    if (!dir) return 0;
    char *d = xfmt("%s/", p), c = 0;                // a folder: what its files share, otherwise M
    for (int i = gst_at(d, n + 1); i < gst.n && !strncmp(gst.v[i].path, d, n + 1); i++) { char g = gst.v[i].c; if (g == '!') { c = g; break; } c = !c || c == g ? g : 'M'; }
    free(d);
    return c;
}
static void branch_read(void) {
    free(ed.branch); ed.branch = NULL;
    if (!gitdir) return;
    char *p = xfmt("%s/HEAD", gitdir); Str s = {0};
    if (read_file(p, &s) && s.n) { s.p[strcspn(s.p, "\n")] = 0; ed.branch = !strncmp(s.p, "ref: refs/heads/", 16) ? xstrdup(s.p + 16) : xstrndup(s.p, 8); }
    free(p); sfree(&s);
}
void git_discover(void) {
    free(gitdir); gitdir = NULL; free(ed.gitroot); ed.gitroot = NULL; gst_clear();
    for (char *d = xstrdup(ed.cwd);;) {
        char *g = xfmt("%s/.git", strcmp(d, "/") ? d : ""); struct stat st;
        if (!stat(g, &st)) {
            ed.gitroot = d; gitdir = g;
            if (S_ISREG(st.st_mode)) { Str s = {0}; if (read_file(g, &s) && s.n > 8 && !strncmp(s.p, "gitdir: ", 8)) { s.p[strcspn(s.p, "\n")] = 0; free(gitdir); gitdir = s.p[8] == '/' ? xstrdup(s.p + 8) : xfmt("%s/%s", d, s.p + 8); } sfree(&s); }
            break;
        }
        free(g);
        if (!strcmp(d, "/")) { free(d); break; }
        char *u = dir_name(d); free(d); d = u;
    }
    branch_read(); git_status();
}
static void show_done(int st, Str *out, Str *err, void *u) {
    (void)err; Buf *b = u;
    if (!buf_alive(b)) return;
    free(b->git); b->git = NULL; b->gitn = 0;
    if (!st) {
        if (b->crlf) { char *w = out->p; for (size_t i = 0; i < out->n; i++) if (out->p[i] != '\r') *w++ = out->p[i]; out->n = out->n ? (size_t)(w - out->p) : 0; }
        b->git = out->p ? out->p : xstrdup(""); b->gitn = out->n; *out = (Str){0};
    }
    git_diff(b); ed.dirty = true;
}
void git_refresh(Buf *b) {
    if (!ed.started || !b->path || !gitdir) return;
    git_status();
    size_t n = strlen(ed.gitroot);
    if (strncmp(b->path, ed.gitroot, n) || b->path[n] != '/' || b->fsize > 4 << 20) return;
    char *spec = xfmt("HEAD:%s", b->path + n + 1), *av[] = {"git", "--no-optional-locks", "cat-file", "blob", spec, NULL};
    job_run(av, ed.gitroot, NULL, 0, show_done, b);
    free(spec); branch_read();
}
void git_diff(Buf *b) {
    b->git_due = 0; b->marks.n = 0; b->hunks.n = 0;
    size_t n = tx_len(&b->t);
    if (!b->git || n > 4 << 20) return;
    Lns A = {0}, B = {0}; Hunks h = {0};
    split(b->git, b->gitn, &A); split(tx_all(&b->t), n, &B); diff(&A, &B, &h);
    if (h.n) {
        int lines = tx_lines(&b->t); vreserve(b->marks, lines); memset(b->marks.v, 0, (size_t)lines); b->marks.n = lines;
        for (int i = 0; i < h.n; i++) { Hunk *k = &h.v[i]; vpush(b->hunks, *k); if (!k->bn) b->marks.v[MIN(k->b, lines - 1)] = 4; else for (int l = k->b; l < k->b + k->bn && l < lines; l++) b->marks.v[l] = k->an ? 2 : 1; }
    }
    vfree(A); vfree(B); vfree(h);
}
bool git_goto_hunk(int dir) {
    Buf *b = ed.v->b; git_diff(b); int l = tx_line(&b->t, psel(ed.v)->h), best = -1;
    for (int i = 0; i < b->hunks.n; i++) { int t = b->hunks.v[i].b; if (dir > 0 ? t > l && (best < 0 || t < best) : t < l && t > best) best = t; }
    if (best < 0) return false;
    size_t p = tx_bol(&b->t, MIN(best, tx_lines(&b->t) - 1)); goto_pos(p, p); return true;
}
void git_reset_hunk(void) {
    Buf *b = ed.v->b; git_diff(b); int l = tx_line(&b->t, psel(ed.v)->h); Lns A = {0};
    for (int i = 0; i < b->hunks.n; i++) {
        Hunk k = b->hunks.v[i];
        if (l < k.b || l >= k.b + MAX(k.bn, 1)) continue;
        split(b->git, b->gitn, &A);
        size_t p = tx_bol(&b->t, k.b), e = tx_bol(&b->t, k.b + k.bn); Str o = {0};
        for (int j = k.a; j < k.a + k.an; j++) { sput(&o, A.v[j].s, (size_t)A.v[j].n); sputch(&o, '\n'); }
        undo_begin(b, ed.v, U_OTHER); buf_replace(b, p, e - p, o.n ? o.p : "", o.n); sels_norm(ed.v); undo_end(b, ed.v);
        sfree(&o); vfree(A); git_diff(b); msg(1, "Change undone"); return;
    }
    msg(0, "No git change on this line");
}
static void status_done(int st, Str *out, Str *err, void *u) {
    (void)u; (void)err;
    if (st) { msg(2, "Not a git project"); ed.dirty = true; return; }
    picker_open(PK_LOCS, "changed files", ed.gitroot);
    for (size_t i = 0; i + 3 < out->n;) { char *l = out->p + i; size_t n = strlen(l); char x = l[0], y = l[1]; if (y != 'D' && x != 'D' && l[n - 1] != '/') { PkItem it = {.text = xstrdup(l + 3), .path = xfmt("%s/%s", ed.gitroot, l + 3), .note = xstrdup(x == '?' ? "new" : x == 'A' ? "added" : x == 'R' ? "renamed" : "modified"), .line = -1}; picker_add(it); } i += n + 1; if (x == 'R' || x == 'C') i += strlen(out->p + i) + 1; }
    picker_done();
}
void git_changed_files(void) { if (!ed.gitroot) { msg(2, "Not a git project"); return; } char *av[] = {"git", "--no-optional-locks", "status", "--porcelain", "-z", "-uall", NULL}; job_run(av, ed.gitroot, NULL, 0, status_done, NULL); }
char *git_dir(void) { return gitdir; }

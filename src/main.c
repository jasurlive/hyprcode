// Start-up and the event loop. When nothing happens the process sleeps in poll() with no timers at all.
#include "hc.h"
#include <langinfo.h>
#include <locale.h>
#include <malloc.h>
#include <poll.h>
#include <signal.h>
#include <sys/inotify.h>

Ed ed;
static int wp[2] = {-1, -1}, ino = -1;
static int64_t due = INT64_MAX;
static volatile sig_atomic_t winch, term;
char *git_dir(void);

void msg(int k, const char *f, ...) { va_list a; va_start(a, f); vsnprintf(ed.msg, sizeof ed.msg, f, a); va_end(a); ed.msgk = k; for (char *p = ed.msg; *p; p++) if (*p == '\n') *p = ' '; ed.dirty = true; }
void wake(void) { char c = 1; ssize_t r = write(wp[1], &c, 1); (void)r; }
void beat(int64_t t) { due = MIN(due, t); }
static void on_sig(int s) { if (s == SIGWINCH) winch = 1; else term = s; int e = errno; wake(); errno = e; }
static void on_crash(int s) { signal(s, SIG_DFL); recover_dump(); term_fini(); static const char m[] = "hyprcode crashed. Unsaved changes were kept: open the file again to get them back.\n"; ssize_t r = write(2, m, sizeof m - 1); (void)r; raise(s); }

// ── file watching ──
typedef struct { int wd; char *dir; } Wd;
static VEC(Wd) wds;
static void watch_dir(const char *d) { for (int i = 0; i < wds.n; i++) if (!strcmp(wds.v[i].dir, d)) return; int w = inotify_add_watch(ino, d, IN_CLOSE_WRITE | IN_MOVED_TO | IN_ONLYDIR); if (w >= 0) { Wd x = {w, xstrdup(d)}; vpush(wds, x); } }
static void watch_file(const char *p) { char *r = realpath(p, NULL), *d = dir_name(r ? r : p); watch_dir(d); free(d); free(r); }
void watch_buf(Buf *b) { if (ino >= 0 && b->path) watch_file(b->path); }
static void on_files(void) {
    _Alignas(struct inotify_event) char b[8192]; ssize_t n; bool git = false, theme = false, conf = false;
    char *tf = theme_follow_file();
    while ((n = read(ino, b, sizeof b)) > 0) for (char *p = b; p < b + n;) {
        struct inotify_event *e = (void *)p; p += sizeof *e + e->len; if (!e->len) continue;
        for (int i = 0; i < wds.n; i++) if (wds.v[i].wd == e->wd) {
            char *f = xfmt("%s/%s", wds.v[i].dir, e->name); char *gd = git_dir();
            if (!strcmp(f, tf)) theme = true;
            if (config_changed()) conf = true;
            if (gd && !strcmp(wds.v[i].dir, gd) && (!strcmp(e->name, "HEAD") || !strcmp(e->name, "index"))) git = true;
            for (int k = 0; k < ed.bufs.n; k++) if (ed.bufs.v[k]->path && !strcmp(base_name(ed.bufs.v[k]->path), e->name)) buf_check_disk(ed.bufs.v[k]);
            free(f); break;
        }
    }
    if (conf) { config_load(); ed.dirty = true; }
    if (theme && !strcmp(cfg.theme, "auto")) { theme_set("auto"); ed.dirty = true; }
    if (git) git_status();
    if (git) for (int i = 0; i < ed.bufs.n; i++) git_refresh(ed.bufs.v[i]);
    free(tf);
}

static void tick(void) {
    int64_t now = now_ms(); if (now < due) return;
    due = INT64_MAX;
    if (ed.due_complete) { if (ed.due_complete <= now) { compl_trigger(false); ed.dirty = true; } else beat(ed.due_complete); }
    for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (!b->git_due) continue; if (b->git_due <= now) { git_diff(b); ed.dirty = true; } else beat(b->git_due); }
    lsp_tick(now); lua_tick(now);
}
static void events(bool flush) {
    static Event e; int n = 0;
    while (!ed.quit && term_event(&e, flush)) {
        ed.dirty = true;
        if (e.t == EV_KEY) handle_key(e.key);
        else if (e.t == EV_MOUSE) handle_mouse(&e);
        else if (e.t == EV_PASTE) { if (ui_active()) ui_paste(e.text.p, e.text.n); else if (ed.mode == INSERT || !cfg.normal_ro) { compl_close(); paste_text(e.text.p, e.text.n); view_fix(ed.v); } else msg(2, "Normal mode is read-only: press i to edit"); }
        else if (e.t == EV_FOCUS) { lua_event("focus", NULL); git_status(); for (int i = 0; i < ed.bufs.n; i++) buf_check_disk(ed.bufs.v[i]); }
        else if (e.t == EV_BLUR && !lua_event("blur", NULL) && cfg.autosave) { auto_saving = true; for (int i = 0; i < ed.bufs.n; i++) { Buf *b = ed.bufs.v[i]; if (b->path && buf_modified(b) && !b->readonly && !b->recovered) buf_save(b, NULL, false); } auto_saving = false; }
        if (++n > 5000) break;
    }
}
static void usage(void) {
    puts("hyprcode " HC_VERSION " - fast insert-first code editor\n\n"
         "  hc                    explore this folder\n  hc FILE...            open files (FILE:LINE:COL works)\n  hc *                  open every file here\n  hc +LINE FILE         open at a line\n  hc FOLDER             explore a folder\n  command | hc -        read from a pipe\n\n"
         "  --health              check language servers, formatters and clipboard\n  --version, --help\n\nPress F1 inside for the keys.");
}
int main(int argc, char **argv) {
    if (!setlocale(LC_CTYPE, "") || strcasecmp(nl_langinfo(CODESET), "UTF-8")) { if (!setlocale(LC_CTYPE, "C.UTF-8")) setlocale(LC_CTYPE, "en_US.UTF-8"); }
#ifdef __GLIBC__
    mallopt(M_ARENA_MAX, 2); mallopt(M_TRIM_THRESHOLD, 256 * 1024); mallopt(M_MMAP_THRESHOLD, 256 * 1024);
#endif
    char cwd[PATH_MAX]; ed.cwd = xstrdup(getcwd(cwd, sizeof cwd) ? cwd : "/");
    VEC(char *) args = {0}; int line = -1; bool pipein = false, opts = true;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (opts && !strcmp(a, "--")) opts = false;
        else if (opts && (!strcmp(a, "--help") || !strcmp(a, "-h"))) { usage(); return 0; }
        else if (opts && (!strcmp(a, "--version") || !strcmp(a, "-V"))) { puts("hyprcode " HC_VERSION); return 0; }
        else if (opts && !strcmp(a, "--health")) { config_load(); lsp_health(); return 0; }
        else if (opts && !strcmp(a, "-")) pipein = true;
        else if (opts && a[0] == '+' && isdigit((unsigned char)a[1])) line = atoi(a + 1) - 1;
        else if (opts && a[0] == '-' && a[1]) { fprintf(stderr, "hyprcode: unknown option %s (try --help)\n", a); return 2; }
        else vpush(args, a);
    }
    Str piped = {0};
    if (pipein) { char b[65536]; ssize_t n; while ((n = read(0, b, sizeof b)) > 0) sput(&piped, b, (size_t)n); }
    const char *dir = NULL; struct stat st;
    if (args.n == 1 && !stat(args.v[0], &st) && S_ISDIR(st.st_mode)) { dir = args.v[0]; if (!chdir(dir)) { free(ed.cwd); ed.cwd = xstrdup(getcwd(cwd, sizeof cwd) ? cwd : "/"); } }
    config_load(); ed.mode = cfg.start_insert ? INSERT : NORMAL;
    if (pipe2(wp, O_CLOEXEC | O_NONBLOCK)) return 1;
    ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    git_discover(); history_load();
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {.sa_handler = on_sig}; sigaction(SIGWINCH, &sa, NULL); sigaction(SIGTERM, &sa, NULL); sigaction(SIGHUP, &sa, NULL); sigaction(SIGINT, &sa, NULL);
    struct sigaction sc = {.sa_handler = on_crash}; sigaction(SIGSEGV, &sc, NULL); sigaction(SIGABRT, &sc, NULL); sigaction(SIGBUS, &sc, NULL); sigaction(SIGFPE, &sc, NULL);

    Buf *first = NULL;
    for (int i = 0; i < args.n && !dir; i++) {
        char *a = xstrdup(args.v[i]); int l = line, c = 0;
        char *q = strrchr(a, ':'); if (access(a, F_OK) && q) { q = strchr(a, ':'); while (q && !isdigit((unsigned char)q[1])) q = strchr(q + 1, ':'); if (q) { *q = 0; sscanf(q + 1, "%d:%d", &l, &c); l--; c = MAX(0, c - 1); } }
        char *f = abspath(a); struct stat s2; Buf *b = !stat(f, &s2) && S_ISDIR(s2.st_mode) ? NULL : buf_find(f); if (!b && (stat(f, &s2) || !S_ISDIR(s2.st_mode))) b = buf_new(f);
        if (b && l >= 0) { size_t p = tx_bol(&b->t, MIN(l, tx_lines(&b->t) - 1)); p = MIN(p + (size_t)c, tx_eol(&b->t, tx_line(&b->t, p))); b->last.v[0] = (Sel){p, p, -1}; }
        if (b && !first) first = b;
        free(a); free(f); line = -1;
    }
    bool explore = !first && !pipein;               // no file to edit: show the folder
    if (!first) { first = buf_new(NULL); if (piped.n) buf_replace(first, 0, 0, piped.p, piped.n); }
    sfree(&piped);
    char openerr[sizeof ed.msg]; memcpy(openerr, ed.msg, sizeof openerr); int ek = ed.msgk;
    term_init(pipein);
    view_open(first); view_fix(ed.v);
    if (explore) picker_open(PK_EXPLORE, NULL, ed.cwd);
    if (*openerr) { memcpy(ed.msg, openerr, sizeof openerr); ed.msgk = ek; }
    draw_all();
    // the first frame is on screen: now start what isn't needed to begin typing
    ed.started = true;
    git_status();
    for (int i = 0; i < ed.bufs.n; i++) { lsp_attach(ed.bufs.v[i]); git_refresh(ed.bufs.v[i]); }
    if (ino >= 0) { char *t = theme_follow_file(), *c = config_path(), *gd = git_dir(); watch_file(t); watch_file(c); { char *lp = lua_path(); watch_file(lp); free(lp); } if (gd) watch_dir(gd); free(t); free(c); }

    lua_event("start", NULL);
    struct pollfd p[128];
    while (!ed.quit) {
        for (int i = 0; i < ed.bufs.n; i++) lsp_flush(ed.bufs.v[i]);
        if (ed.dirty) { lua_pulse(); ed.dirty = false; if (ed.quit) break; draw_all(); }
        int n = 0; p[n++] = (struct pollfd){term_fd(), POLLIN, 0}; p[n++] = (struct pollfd){wp[0], POLLIN, 0}; p[n++] = (struct pollfd){ino, POLLIN, 0};
        int nj = jobs_poll(p + n, 40), j0 = n; n += nj; int l0 = n, nl = lsp_poll(p + n, 128 - n); n += nl;
        bool esc = term_pending_esc(); int64_t now = now_ms(); int to = due == INT64_MAX ? -1 : (int)CLAMP(due - now, 0, 1000000);
        if (esc) to = to < 0 ? 20 : MIN(to, 20);
        int r = poll(p, (nfds_t)n, 0);
        if (r == 0) { if (buf_lex_idle()) continue; r = poll(p, (nfds_t)n, to); }
        if (r < 0 && errno != EINTR) break;
        if (winch) { winch = 0; term_resize(); views_layout(); view_fix(ed.v); ed.dirty = true; }
        if (term) { recover_dump(); break; }
        if (r > 0) {
            if (p[1].revents) { char b[256]; while (read(wp[0], b, sizeof b) > 0) {} picker_wake(); }
            if (p[2].revents & POLLIN) on_files();
            for (int i = j0; i < j0 + nj; i++) if (p[i].revents) jobs_ready(p[i].fd, p[i].revents);
            for (int i = l0; i < l0 + nl; i++) if (p[i].revents) lsp_ready(p[i].fd, p[i].revents);
            if (p[0].revents & POLLIN) { term_feed(); events(false); }
            else if (p[0].revents & (POLLHUP | POLLERR)) { recover_dump(); break; }
        } else if (esc) events(true);
        tick();
    }
    if (!term) lua_event("quit", NULL);
    picker_close();
    lsp_stop_all();
    history_save();
    term_fini();
    if (term) { signal(term, SIG_DFL); raise(term); }
    return ed.exitcode;
}

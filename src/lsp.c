// Language Server Protocol client: one process per server and project, everything asynchronous.
#include "hc.h"
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

#define TSCONF "{\"inlayHints\":{\"parameterNames\":{\"enabled\":\"literals\"},\"functionLikeReturnTypes\":{\"enabled\":true}}}"
enum { R_INIT = 100, R_SHUT, R_RESOLVE, R_EXTRA, R_RENAME, R_EXEC, R_ACTRES };
typedef struct { int id, kind; Buf *b; uint64_t ver; bool save; int64_t t; } Pend;
typedef struct Srv {
    char *cmd, *root, *name; pid_t pid; int in, out; Str rb, wb; size_t ro, wo;
    int state;                                      // 0 starting, 1 ready, 2 dead
    bool u8, incr, failed; Arena ca; J *caps; int id; VEC(Pend) pend; char prog[64]; int nprog;
} Srv;
static VEC(Srv *) srvs;

// ── protocol ──
static void flushw(Srv *s) {
    while (s->wo < s->wb.n) { ssize_t r = write(s->in, s->wb.p + s->wo, s->wb.n - s->wo); if (r < 0) { if (errno == EINTR) continue; break; } s->wo += (size_t)r; }
    if (s->wo >= s->wb.n) { sclear(&s->wb); s->wo = 0; if (s->wb.cap > 1 << 20) sfree(&s->wb); }
}
static void trace(const char *dir, const char *s, size_t n) {     // HYPRCODE_LSP_LOG=file records the traffic
    static FILE *f; static bool init; if (!init) { init = true; const char *p = getenv("HYPRCODE_LSP_LOG"); if (p && *p) f = fopen(p, "ae"); }
    if (f) { fprintf(f, "%s %.*s\n", dir, (int)MIN(n, 4000), s); fflush(f); }
}
static void sendm(Srv *s, const Str *m) { if (s->state == 2) return; trace("->", m->p, m->n); sfmt(&s->wb, "Content-Length: %zu\r\n\r\n", m->n); sput(&s->wb, m->p, m->n); flushw(s); }
static void notify(Srv *s, const char *method, const char *params) { Str m = {0}; sfmt(&m, "{\"jsonrpc\":\"2.0\",\"method\":\"%s\",\"params\":", method); sputs(&m, params); sputch(&m, '}'); sendm(s, &m); sfree(&m); }
static int request(Srv *s, int kind, const char *method, const char *params, Buf *b) {
    Str m = {0}; int id = ++s->id; sfmt(&m, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":", id, method); sputs(&m, params); sputch(&m, '}'); sendm(s, &m); sfree(&m);
    Pend p = {id, kind, b, b ? b->ver : 0, false, now_ms()}; vpush(s->pend, p); return id;
}
static void uri(Str *o, const char *path) { sputs(o, "\"file://"); for (const char *p = path; *p; p++) if (isalnum((unsigned char)*p) || strchr("/-_.~", *p)) sputch(o, *p); else sfmt(o, "%%%02X", (unsigned char)*p); sputch(o, '"'); }
static char *unuri(const char *u) { if (!u || strncmp(u, "file://", 7)) return NULL; u += 7; char *o = xmalloc(strlen(u) + 1), *w = o; while (*u) { unsigned v; if (*u == '%' && sscanf(u + 1, "%2x", &v) == 1) { *w++ = (char)v; u += 3; } else *w++ = *u++; } *w = 0; return o; }
static int units(Srv *s, const char *z, size_t n) { if (s->u8) return (int)n; int c = 0; for (size_t i = 0; i < n; i++) { unsigned char x = (unsigned char)z[i]; if ((x & 0xC0) != 0x80) c += x >= 0xF0 ? 2 : 1; } return c; }
static void posj(Srv *s, Buf *b, size_t p, Str *o) { static Str t; int l = tx_line(&b->t, p); size_t bol = tx_bol(&b->t, l); sfmt(o, "{\"line\":%d,\"character\":%d}", l, units(s, tx_ptr(&b->t, bol, p - bol, &t), p - bol)); }
static size_t topos(Srv *s, Buf *b, J *j) {
    int l = jint(j, "line", 0), c = jint(j, "character", 0); static Str t;
    if (l >= tx_lines(&b->t)) return tx_len(&b->t);
    size_t bol = tx_bol(&b->t, MAX(l, 0)), n = tx_eol(&b->t, MAX(l, 0)) - bol;
    if (s->u8) return bol + MIN((size_t)MAX(c, 0), n);
    const char *z = tx_ptr(&b->t, bol, n, &t); size_t i = 0;
    while (i < n && c > 0) { unsigned char x = (unsigned char)z[i]; c -= x >= 0xF0 ? 2 : 1; i++; while (i < n && ((unsigned char)z[i] & 0xC0) == 0x80) i++; }
    return bol + i;
}
static void docj(Buf *b, Str *o) { sputs(o, "{\"textDocument\":{\"uri\":"); uri(o, b->path); sputch(o, '}'); }
static J *cap(Srv *s, const char *c) { return s && s->state == 1 ? jget(s->caps, c) : NULL; }
bool lsp_can(Buf *b, const char *c) { return b->srv && jtrue(b->srv->caps, c) && b->srv->state == 1; }
static const char *langid(Buf *b) { const char *e = b->path ? strrchr(b->path, '.') : NULL; if (e && !strcmp(e, ".jsx")) return "javascriptreact"; return b->lang->lsp_id ? b->lang->lsp_id : b->lang->name; }

static void did_open(Srv *s, Buf *b) {
    Str o = {0}; sputs(&o, "{\"textDocument\":{\"uri\":"); uri(&o, b->path); b->lsp_ver = 1;
    sfmt(&o, ",\"languageId\":\"%s\",\"version\":1,\"text\":", langid(b)); jesc(&o, tx_all(&b->t), tx_len(&b->t)); sputs(&o, "}}");
    notify(s, "textDocument/didOpen", o.p); sfree(&o);
    b->lsp_open = true; b->lsp_nchg = 0; b->lsp_full = false; sclear(&b->lsp_chg);
    beat(b->hint_due = now_ms() + 200);
}
static void init(Srv *s) {
    Str o = {0}; sfmt(&o, "{\"processId\":%d,\"clientInfo\":{\"name\":\"hyprcode\",\"version\":\"" HC_VERSION "\"},\"rootPath\":", (int)getpid()); jesc(&o, s->root, strlen(s->root));
    sputs(&o, ",\"rootUri\":"); uri(&o, s->root); sputs(&o, ",\"workspaceFolders\":[{\"uri\":"); uri(&o, s->root); sputs(&o, ",\"name\":"); jesc(&o, base_name(s->root), strlen(base_name(s->root)));
    sputs(&o, "}],\"capabilities\":{\"general\":{\"positionEncodings\":[\"utf-8\",\"utf-16\"]},\"window\":{\"workDoneProgress\":true},"
        "\"workspace\":{\"applyEdit\":true,\"workspaceEdit\":{\"documentChanges\":true},\"configuration\":true,\"workspaceFolders\":true,\"symbol\":{},\"executeCommand\":{}},"
        "\"textDocument\":{\"synchronization\":{\"didSave\":true},\"publishDiagnostics\":{\"relatedInformation\":false},"
        "\"completion\":{\"contextSupport\":true,\"completionItem\":{\"snippetSupport\":SNIP ,\"documentationFormat\":[\"markdown\",\"plaintext\"],\"insertReplaceSupport\":false,\"resolveSupport\":{\"properties\":[\"documentation\",\"detail\",\"additionalTextEdits\"]}}},"
        "\"hover\":{\"contentFormat\":[\"markdown\",\"plaintext\"]},\"signatureHelp\":{\"signatureInformation\":{\"parameterInformation\":{\"labelOffsetSupport\":true},\"activeParameterSupport\":true}},"
        "\"definition\":{\"linkSupport\":true},\"typeDefinition\":{\"linkSupport\":true},\"implementation\":{\"linkSupport\":true},\"references\":{},\"rename\":{},\"formatting\":{},\"rangeFormatting\":{},"
        "\"documentSymbol\":{\"hierarchicalDocumentSymbolSupport\":true},\"inlayHint\":{},"
        "\"codeAction\":{\"codeActionLiteralSupport\":{\"codeActionKind\":{\"valueSet\":[\"\",\"quickfix\",\"refactor\",\"source\",\"source.organizeImports\"]}},\"dataSupport\":true,\"resolveSupport\":{\"properties\":[\"edit\"]}}}},"
        "\"initializationOptions\":{\"preferences\":{\"includeInlayParameterNameHints\":\"literals\",\"includeInlayFunctionLikeReturnTypeHints\":true}}}");
    char *sn = strstr(o.p, "SNIP "); if (sn) memcpy(sn, !strncmp(s->name, "vscode-", 7) ? "true " : "false", 5);   // snippets only for the servers that insist
    request(s, R_INIT, "initialize", o.p, NULL); sfree(&o);
}
static char *root_for(Buf *b) {
    static const char *M[] = {"compile_commands.json", ".clangd", "package.json", "tsconfig.json", "Cargo.toml", "go.mod", "pyproject.toml", "setup.py", "requirements.txt", "composer.json", "Makefile", ".git"};
    size_t n = ed.gitroot ? strlen(ed.gitroot) : 0;
    bool strict = !strcmp(b->lang->name, "rust") || !strcmp(b->lang->name, "go");
    if (n && !strict && !strncmp(b->path, ed.gitroot, n) && b->path[n] == '/') return xstrdup(ed.gitroot);
    char *dir = dir_name(b->path), *d = xstrdup(dir), *best = NULL;
    while (strcmp(d, "/")) {
        for (int i = 0; i < LEN(M); i++) { if (strict && i != 4 && i != 5) continue; char *p = xfmt("%s/%s", d, M[i]); bool ok = !access(p, F_OK); free(p); if (ok) { free(best); best = xstrdup(d); break; } }
        if (best && !strict) break;
        char *u = dir_name(d); free(d); d = u;
    }
    free(d);
    if (best) { free(dir); return best; }
    return dir;
}
static int snippet(char *z, int *c0, int *c1) {      // expand in place; the cursor goes to the first stop
    int holes = 0, best = 1000, depth = 0, nums[8]; bool drop[8] = {0}; char *w = z;
    for (const char *q = z; (q = strstr(q, "${")); q += 2) { int k = 2; while (isdigit((unsigned char)q[k])) k++; if (k > 2 && q[k] == ':') holes++; }
    *c0 = *c1 = -1;
    for (const char *q = z; *q;) {
        if (*q == '\\' && q[1]) { *w++ = q[1]; q += 2; continue; }
        if (*q == '$' && (isdigit((unsigned char)q[1]) || (q[1] == '{' && isdigit((unsigned char)q[2])))) {
            bool br = q[1] == '{'; q += br ? 2 : 1; int n = 0; while (isdigit((unsigned char)*q)) n = n * 10 + *q++ - '0';
            if (!n) n = 999;                        // $0 is where it ends
            bool here = n < best; if (here) { best = n; *c0 = *c1 = (int)(w - z); }
            if (!br) continue;
            if (*q == '|') { q++; while (*q && *q != ',' && *q != '|') *w++ = *q++; while (*q && *q != '}') q++; if (*q) q++; if (here) *c1 = (int)(w - z); continue; }
            if (*q == ':') q++;
            if (depth < 8) { nums[depth] = here ? n : 0; drop[depth] = holes > 1; if (drop[depth]) { int d = 1; while (*q && d) { if (*q == '{') d++; else if (*q == '}') d--; q++; } } else depth++; }
            continue;
        }
        if (*q == '}' && depth) { depth--; if (nums[depth] == best) *c1 = (int)(w - z); q++; continue; }
        *w++ = *q++;
    }
    *w = 0;
    return (int)(w - z);
}
static Srv *start(const char *cmd, char *root) {
    for (int i = 0; i < srvs.n; i++) if (!strcmp(srvs.v[i]->cmd, cmd) && !strcmp(srvs.v[i]->root, root)) return srvs.v[i]->failed ? NULL : srvs.v[i];
    char *c = xstrdup(cmd), *av[16]; int n = 0, a[2], b[2];
    for (char *t = c, *sv; n < 15 && (t = strtok_r(t, " ", &sv)); t = NULL) av[n++] = t;
    av[n] = NULL;
    char *exe = n ? find_exe(av[0], root) : NULL;
    if (!exe) { free(c); return NULL; }
    char *nm = xstrdup(base_name(av[0])); av[0] = exe;
    if (pipe2(a, O_CLOEXEC) || pipe2(b, O_CLOEXEC)) { free(c); free(exe); free(nm); return NULL; }
    pid_t pid = fork();
    if (!pid) { setsid(); signal(SIGPIPE, SIG_DFL); int nul = open("/dev/null", O_WRONLY); dup2(a[0], 0); dup2(b[1], 1); dup2(nul, 2); if (chdir(root)) _exit(127); execv(exe, av); _exit(127); }
    close(a[0]); close(b[1]); free(c); free(exe);
    if (pid < 0) { close(a[1]); close(b[0]); free(nm); return NULL; }
    Srv *s = xcalloc(1, sizeof *s); s->cmd = xstrdup(cmd); s->root = xstrdup(root); s->name = nm; s->pid = pid; s->in = a[1]; s->out = b[0];
    fcntl(s->in, F_SETFL, O_NONBLOCK); fcntl(s->out, F_SETFL, O_NONBLOCK);
    vpush(srvs, s); init(s);
    return s;
}
void lsp_attach(Buf *b) {
    if (!ed.started || b->srv || !b->path || b->readonly || b->fsize > 20 << 20) return;
    const char *l = config_lang(b->lang->name, "lsp"); if (!l) l = b->lang->lsp;
    if (!l || !*l || !strcmp(l, "none")) return;
    char *root = root_for(b);
    for (const char *p = l; *p;) { const char *e = strchrnul(p, '|'); char *c = xstrndup(p, (size_t)(e - p)); Srv *s = start(c, root); free(c); if (s) { b->srv = s; if (s->state == 1) did_open(s, b); break; } p = *e ? e + 1 : e; }
    free(root);
}
static void clear_info(Buf *b) { for (int i = 0; i < b->diags.n; i++) { free(b->diags.v[i].msg); free(b->diags.v[i].src); free(b->diags.v[i].raw); } b->diags.n = 0; for (int i = 0; i < b->hints.n; i++) free(b->hints.v[i].s); b->hints.n = 0; }
void lsp_detach(Buf *b) {
    Srv *s = b->srv; if (!s) return;
    if (b->lsp_open && s->state == 1) { Str o = {0}; docj(b, &o); sputch(&o, '}'); notify(s, "textDocument/didClose", o.p); sfree(&o); }
    for (int i = 0; i < s->pend.n; i++) if (s->pend.v[i].b == b) s->pend.v[i].b = NULL;
    b->srv = NULL; b->lsp_open = false; clear_info(b);
}
void lsp_note_edit(Buf *b, size_t p, size_t del, const char *ins, size_t n) {
    if (!b->lsp_open || b->lsp_full) return;
    if (!b->srv->incr || b->lsp_nchg > 400) { b->lsp_full = true; b->lsp_nchg = 1; sclear(&b->lsp_chg); return; }
    Str *o = &b->lsp_chg; if (b->lsp_nchg++) sputch(o, ',');
    sputs(o, "{\"range\":{\"start\":"); posj(b->srv, b, p, o); sputs(o, ",\"end\":"); posj(b->srv, b, p + del, o); sputs(o, "},\"text\":"); jesc(o, ins ? ins : "", n); sputch(o, '}');
}
void lsp_flush(Buf *b) {
    if (!b->lsp_open || !b->lsp_nchg) return;
    Str o = {0}; sputs(&o, "{\"textDocument\":{\"uri\":"); uri(&o, b->path); sfmt(&o, ",\"version\":%d},\"contentChanges\":[", ++b->lsp_ver);
    if (b->lsp_full) { sputs(&o, "{\"text\":"); jesc(&o, tx_all(&b->t), tx_len(&b->t)); sputch(&o, '}'); } else sput(&o, b->lsp_chg.p, b->lsp_chg.n);
    sputs(&o, "]}"); notify(b->srv, "textDocument/didChange", o.p); sfree(&o);
    sclear(&b->lsp_chg); b->lsp_nchg = 0; b->lsp_full = false;
}
void lsp_saved(Buf *b) { if (!b->lsp_open) return; lsp_flush(b); Str o = {0}; docj(b, &o); sputch(&o, '}'); notify(b->srv, "textDocument/didSave", o.p); sfree(&o); }

// ── edits from the server ──
static bool at_same(Buf *b, size_t p, const char *z, size_t n) { for (size_t i = 0; i < n; i++) if (tx_at(&b->t, p + i) != (unsigned char)z[i]) return false; return true; }
typedef struct { size_t a, b; const char *s; int n, i; } TE;
static int tecmp(const void *x, const void *y) { const TE *a = x, *b = y; return a->a != b->a ? (a->a < b->a ? 1 : -1) : b->i - a->i; }
static void apply_edits(Srv *s, Buf *b, J *edits) {
    VEC(TE) t = {0}; if (!edits || edits->t != J_ARR) return;
    for (J *e = edits->child; e; e = e->next) { J *x = jget(e, "newText"); if (!x || x->t != J_STR) continue; TE q = {topos(s, b, jget(e, "range.start")), topos(s, b, jget(e, "range.end")), x->s, x->n, t.n}; if (q.b >= q.a) vpush(t, q); }
    if (t.n) qsort(t.v, (size_t)t.n, sizeof(TE), tecmp);
    View *v = ed.v && ed.v->b == b ? ed.v : NULL; undo_begin(b, v, U_OTHER);
    for (int i = 0; i < t.n; i++) {
        TE *q = &t.v[i]; char *z = xmalloc((size_t)q->n + 1), *w = z; for (int k = 0; k < q->n; k++) if (q->s[k] != '\r') *w++ = q->s[k];
        size_t n = (size_t)(w - z), d = q->b - q->a;
        if (d > 200 && t.n == 1) {                  // whole-file rewrite: reduce it to the lines that changed
            size_t len = tx_len(&b->t), tail = len - q->b; Str f = {0}; const char *all = tx_all(&b->t); sput(&f, all, q->a); sput(&f, z, n); sput(&f, all + q->b, tail); apply_text(b, f.p, f.n); sfree(&f);
        } else if (!(d == n && at_same(b, q->a, z, n))) buf_replace(b, q->a, d, z, n);
        free(z);
    }
    if (v) sels_norm(v);
    undo_end(b, v); vfree(t);
}
static int apply_wedit(Srv *s, J *w) {              // returns the number of files touched
    int n = 0; J *l = jget(w, "documentChanges"), *c = jget(w, "changes");
    for (J *e = l && l->t == J_ARR ? l->child : c && c->t == J_OBJ ? c->child : NULL; e; e = e->next) {
        if (l && jstr(e, "kind")) {
            char *a = unuri(jstr(e, "kind")[0] == 'r' ? jstr(e, "oldUri") : jstr(e, "uri")), *z = unuri(jstr(e, "newUri"));
            if (a && !strcmp(jstr(e, "kind"), "create")) { mkdirs(a); int fd = open(a, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0666); if (fd >= 0) close(fd); }
            else if (a && z && access(z, F_OK)) { mkdirs(z); if (!rename(a, z)) { Buf *b = buf_find(a); if (b) { lsp_detach(b); free(b->path); b->path = xstrdup(z); lsp_attach(b); } } }
            free(a); free(z); continue;
        }
        char *p = unuri(l ? jstr(e, "textDocument.uri") : e->key); if (!p) continue;
        Buf *b = buf_find(p); if (!b) b = buf_new(p);
        if (b) { apply_edits(s, b, l ? jget(e, "edits") : e); n++; }
        free(p);
    }
    return n;
}

// ── answers ──
static VEC(char *) acts; static Srv *actsrv;
static const char *mdtext(J *j, Str *o) {
    if (!j) return "";
    if (j->t == J_STR) sputs(o, j->s);
    else if (j->t == J_ARR) for (J *k = j->child; k; k = k->next) { if (o->n) sputs(o, "\n\n"); mdtext(k, o); }
    else if (j->t == J_OBJ) { const char *l = jstr(j, "language"), *v = jstr(j, "value"); if (l) sfmt(o, "```%s\n%s\n```", l, v ? v : ""); else if (v) sputs(o, v); }
    return o->p ? o->p : "";
}
static char *line_text(const char *p, int l) {      // for result lists
    static Str f; static char *last; Buf *b = buf_find(p);
    if (b) { if (l >= tx_lines(&b->t)) return xstrdup(""); size_t s = tx_bol(&b->t, l), n = MIN(tx_eol(&b->t, l) - s, 200); char *z = xmalloc(n + 1); tx_copy(&b->t, s, n, z); z[n] = 0; char *q = z; while (isspace((unsigned char)*q)) q++; char *r = xstrdup(q); free(z); return r; }
    if (!last || strcmp(last, p)) { sclear(&f); read_file(p, &f); free(last); last = xstrdup(p); }
    const char *q = f.p; while (q && l-- > 0) { q = strchr(q, '\n'); if (q) q++; }
    if (!q) return xstrdup("");
    while (*q == ' ' || *q == '\t') q++;
    return xstrndup(q, MIN(strcspn(q, "\n"), 200));
}
static void jump(Srv *s, const char *p, J *start) { open_at(p, jint(start, "line", 0), 0); if (ed.v->b->path && !strcmp(ed.v->b->path, p)) { size_t a = topos(s, ed.v->b, start); sel_single(ed.v, a, a); ed.v->center = true; } }
static void locations(Srv *s, J *r, const char *what) {
    int n = !r ? 0 : r->t == J_ARR ? r->n : r->t == J_OBJ ? 1 : 0;
    if (!n) { msg(2, "No %s found", what); return; }
    J *f = r->t == J_ARR ? r->child : r;
    #define LURI(e) (jstr(e, "uri") ? jstr(e, "uri") : jstr(e, "targetUri"))
    #define LST(e) (jget(e, "range.start") ? jget(e, "range.start") : jget(e, "targetSelectionRange.start"))
    if (n == 1) { char *p = unuri(LURI(f)); if (p) jump(s, p, LST(f)); free(p); return; }
    char t[64]; snprintf(t, sizeof t, "%s", what); picker_open(PK_LOCS, t, NULL);
    for (J *e = f; e; e = e->next) { char *p = unuri(LURI(e)); if (!p) continue; int l = jint(LST(e), "line", 0); PkItem it = {.text = line_text(p, l), .path = p, .note = xfmt("%s:%d", relpath(p), l + 1), .line = l, .col = jint(LST(e), "character", 0)}; picker_add(it); }
    picker_done();
}
static void symbols(J *l, int depth, const char *path) {
    static const char *K[] = {"", "file", "module", "namespace", "package", "class", "method", "property", "field", "constructor", "enum", "interface", "function", "variable", "constant", "string", "number", "boolean", "array", "object", "key", "null", "enum member", "struct", "event", "operator", "type"};
    for (J *e = l && l->t == J_ARR ? l->child : NULL; e; e = e->next) {
        J *r = jget(e, "selectionRange.start"); if (!r) r = jget(e, "location.range.start"); const char *n = jstr(e, "name"); if (!n || !r) continue;
        char *p = jget(e, "location") ? unuri(jstr(e, "location.uri")) : xstrdup(path);
        PkItem it = {.text = xfmt("%*s%s", depth * 2, "", n), .path = p, .note = xstrdup(K[CLAMP(jint(e, "kind", 0), 0, 26)]), .line = jint(r, "line", 0), .col = jint(r, "character", 0)}; picker_add(it);
        symbols(jget(e, "children"), depth + 1, path);
    }
}
static void completion(Srv *s, Buf *b, const char *body, size_t n) {
    Arena a = {0}; char *z = aalloc(&a, n); memcpy(z, body, n); J *r = jget(jparse(&a, z, n), "result"), *l = r && r->t == J_ARR ? r : jget(r, "items");
    if (ed.v->b != b || ed.mode != INSERT) { afree(&a); return; }
    static const char *K[] = {"", "text", "method", "function", "constructor", "field", "variable", "class", "interface", "module", "property", "unit", "value", "enum", "keyword", "snippet", "color", "file", "reference", "folder", "enum member", "constant", "struct", "event", "operator", "type"};
    size_t p = psel(ed.v)->h, st = word_start(b, p);
    J *f = l && l->t == J_ARR ? l->child : NULL, *te = jget(f, "textEdit.range.start");
    if (te) { size_t x = topos(s, b, te); if (x <= p && x + 100 > p) st = x; }
    Arena carena = {0}; compl_begin(st); compl_take(a); int cnt = 0;
    for (J *e = f; e && cnt < 5000; e = e->next, cnt++) {
        const char *lb = jstr(e, "label"); if (!lb) continue;
        J *t = jget(e, "textEdit"); const char *ins = t ? jstr(t, "newText") : jstr(e, "insertText"); if (!ins) ins = lb;
        while (*lb == ' ') lb++;
        const char *ft = jstr(e, "filterText"), *d = jstr(e, "detail"), *doc = jstr(e, "documentation"); if (!doc) doc = jstr(e, "documentation.value");
        int c0 = -1, c1 = -1;
        if (jint(e, "insertTextFormat", 1) == 2 && strpbrk(ins, "$\\}")) { char *w = aalloc(&carena, strlen(ins) + 1); strcpy(w, ins); snippet(w, &c0, &c1); ins = w; }
        CItem it = {.label = (char *)lb, .ins = (char *)ins, .detail = (char *)(d ? d : K[CLAMP(jint(e, "kind", 0), 0, 25)]), .filter = (char *)(ft && *ft != ' ' ? ft : lb), .doc = (char *)doc, .lsp = true, .snip = c0 >= 0, .c0 = c0, .c1 = c1};
        char *raw = NULL; if (e->raw) { raw = (char *)e->raw; raw[e->rawn] = 0; } it.raw = raw;   // the byte after an item is ',' or ']'
        if (t) { J *g = jget(t, "range"); if (!g) g = jget(t, "replace"); if (g) { it.range = true; it.a = topos(s, b, jget(g, "start")); it.b = topos(s, b, jget(g, "end")); } }
        compl_add(it);
    }
    if (carena.b) compl_take(carena);
    compl_show();
}
static int hintcmp(const void *a, const void *b) { size_t x = ((const Hint *)a)->pos, y = ((const Hint *)b)->pos; return x < y ? -1 : x > y; }
static void died(Srv *s);
static void answer(Srv *s, Pend p, J *m, const char *body, size_t n) {
    J *r = jget(m, "result"); Buf *b = p.b; const char *err = jstr(m, "error.message");
    if (r && r->t == J_NULL) r = NULL;
    if (p.kind == R_INIT) {
        if (err) { died(s); return; }
        s->ca = (Arena){0}; J *c = jget(r, "capabilities"); char *z = aalloc(&s->ca, c ? (size_t)c->rawn + 1 : 1); if (c) memcpy(z, c->raw, (size_t)c->rawn); s->caps = jparse(&s->ca, z, c ? (size_t)c->rawn : 0);
        const char *pe = jstr(s->caps, "positionEncoding"); s->u8 = pe && !strcmp(pe, "utf-8"); J *sy = jget(s->caps, "textDocumentSync"); s->incr = (sy && sy->t == J_NUM ? (int)sy->num : jint(sy, "change", 0)) == 2;
        s->state = 1; notify(s, "initialized", "{}"); notify(s, "workspace/didChangeConfiguration", "{\"settings\":{\"typescript\":" TSCONF ",\"javascript\":" TSCONF ",\"js/ts\":" TSCONF "}}");
        for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i]->srv == s) did_open(s, ed.bufs.v[i]);
        return;
    }
    if (err && (p.kind == L_FORMAT || p.kind == L_FORMAT_SEL || p.kind == R_RENAME || p.kind == R_EXEC)) msg(3, "%s: %.300s", s->name, err);
    switch (p.kind) {
    case L_DEF: locations(s, r, "definition"); break;
    case L_TYPEDEF: locations(s, r, "type definition"); break;
    case L_IMPL: locations(s, r, "implementation"); break;
    case L_REFS: locations(s, r, "usages"); break;
    case L_HOVER: if (b && b == ed.v->b) { Str o = {0}; const char *t = mdtext(jget(r, "contents"), &o); if (*t) popup_show(t, true, cur_pos(b, psel(ed.v))); else msg(0, "No documentation here"); sfree(&o); } break;
    case L_SIG: {
        int i = jint(r, "activeSignature", 0); J *g = jget(r, "signatures"); g = g ? g->child : NULL; while (g && i-- > 0 && g->next) g = g->next;
        if (!g || !jstr(g, "label")) { sigs_show(NULL, 0, 0); break; }
        int ap = jint(g, "activeParameter", jint(r, "activeParameter", 0)), a = 0, z = 0; J *q = jget(g, "parameters"); q = q ? q->child : NULL; while (q && ap-- > 0) q = q->next; J *l = jget(q, "label"); const char *lb = jstr(g, "label");
        if (l && l->t == J_STR) { const char *h = strstr(lb, l->s); if (h) { a = (int)(h - lb); z = a + l->n; } } else if (l && l->t == J_ARR && l->n == 2) { a = CLAMP((int)l->child->num, 0, (int)strlen(lb)); z = CLAMP((int)l->child->next->num, a, (int)strlen(lb)); }
        sigs_show(lb, a, z); break; }
    case L_SYMBOLS: case L_WSYMBOLS: picker_open(PK_LOCS, "symbols", NULL); symbols(r, 0, b && b->path ? b->path : ""); picker_done(); break;
    case L_COMPLETE: if (b && b == ed.v->b) completion(s, b, body, n); break;
    case L_FORMAT: case L_FORMAT_SEL:
        if (!b) break;
        if (b->ver == p.ver && !err) { apply_edits(s, b, r); if (!p.save) msg(1, "Formatted"); } else if (!err) msg(2, "File changed while formatting: skipped");
        if (p.save) buf_save(b, NULL, false);
        break;
    case L_HINTS:
        if (!b) break;
        if (b->ver != p.ver) { beat(b->hint_due = now_ms() + 500); break; }
        for (int i = 0; i < b->hints.n; i++) free(b->hints.v[i].s);
        b->hints.n = 0;
        for (J *e = r && r->t == J_ARR ? r->child : NULL; e; e = e->next) { J *l = jget(e, "label"); Str o = {0}; if (jtrue(e, "paddingLeft")) sputch(&o, ' '); if (l && l->t == J_STR) sputs(&o, l->s); else for (J *k = l ? l->child : NULL; k; k = k->next) if (jstr(k, "value")) sputs(&o, jstr(k, "value")); if (jtrue(e, "paddingRight")) sputch(&o, ' '); if (!o.n) continue; Hint h = {topos(s, b, jget(e, "position")), o.p, (int)o.n, strwidth(o.p, (int)o.n)}; vpush(b->hints, h); }
        if (b->hints.n) qsort(b->hints.v, (size_t)b->hints.n, sizeof(Hint), hintcmp);
        break;
    case L_ACTIONS: {
        for (int i = 0; i < acts.n; i++) free(acts.v[i]);
        acts.n = 0; actsrv = s;
        if (!r || !r->n) { msg(0, "No quick fixes here"); break; }
        picker_open(PK_ACTIONS, "quick fixes", NULL);
        for (J *e = r->child; e; e = e->next) if (jstr(e, "title") && !jget(e, "disabled")) { PkItem it = {.text = xstrdup(jstr(e, "title")), .note = jstr(e, "kind") ? xstrdup(jstr(e, "kind")) : NULL, .tag = acts.n, .line = -1}; vpush(acts, xstrndup(e->raw, (size_t)e->rawn)); picker_add(it); }
        picker_done(); break; }
    case R_ACTRES: if (r) apply_wedit(s, jget(r, "edit")); break;
    case R_RENAME: if (r) { int k = apply_wedit(s, r); if (k > 1) msg(1, "Renamed in %d files: :save-all writes them", k); else msg(k ? 1 : 2, k ? "Renamed" : "Nothing to rename"); } break;
    case R_RESOLVE: if (r) { Str o = {0}; mdtext(jget(r, "documentation"), &o); compl_doc(jstr(r, "label") ? jstr(r, "label") + strspn(jstr(r, "label"), " ") : "", jstr(r, "detail"), o.p); sfree(&o); } break;
    case R_EXTRA: if (b) apply_edits(s, b, jget(r, "additionalTextEdits")); break;
    }
}
static int dcmp(const void *a, const void *b) { const Diag *x = a, *y = b; return x->a != y->a ? (x->a < y->a ? -1 : 1) : x->sev - y->sev; }
static void handle(Srv *s, const char *body, size_t n) {
    trace("<-", body, n);
    Arena a = {0}; J *m = jparse(&a, body, n); const char *me = jstr(m, "method"); J *id = jget(m, "id");
    if (me && id) {                                 // the server asks us something
        Str o = {0}; sputs(&o, "{\"jsonrpc\":\"2.0\",\"id\":"); sput(&o, id->raw, (size_t)id->rawn); sputs(&o, ",\"result\":");
        if (!strcmp(me, "workspace/configuration")) { J *it = jget(m, "params.items"); sputch(&o, '['); 
            for (J *e = it ? it->child : NULL; e; e = e->next) {
                const char *k = jstr(e, "section"); if (e != it->child) sputch(&o, ',');
                if (k && (!strcmp(k, "typescript") || !strcmp(k, "javascript") || !strcmp(k, "js/ts"))) sputs(&o, TSCONF);
                else sputs(&o, "{}");
            }
            sputch(&o, ']'); }
        else if (!strcmp(me, "workspace/applyEdit")) { apply_wedit(s, jget(m, "params.edit")); sputs(&o, "{\"applied\":true}"); }
        else if (!strcmp(me, "workspace/workspaceFolders")) { sputs(&o, "[{\"uri\":"); uri(&o, s->root); sputs(&o, ",\"name\":\"root\"}]"); }
        else sputs(&o, "null");
        sputch(&o, '}'); sendm(s, &o); sfree(&o);
    } else if (me && !strcmp(me, "textDocument/publishDiagnostics")) {
        char *p = unuri(jstr(m, "params.uri")); Buf *b = p ? buf_find(p) : NULL; free(p);
        if (b && b->srv == s) {
            lsp_flush(b);
            for (int i = 0; i < b->diags.n; i++) { free(b->diags.v[i].msg); free(b->diags.v[i].src); free(b->diags.v[i].raw); }
            b->diags.n = 0; J *l = jget(m, "params.diagnostics");
            for (J *e = l ? l->child : NULL; e && b->diags.n < 2000; e = e->next) { Diag d = {topos(s, b, jget(e, "range.start")), topos(s, b, jget(e, "range.end")), jint(e, "severity", 1), xstrdup(jstr(e, "message")), jstr(e, "source") ? xstrdup(jstr(e, "source")) : NULL, xstrndup(e->raw, (size_t)e->rawn)}; d.b = MAX(d.a, d.b); vpush(b->diags, d); }
            if (b->diags.n) qsort(b->diags.v, (size_t)b->diags.n, sizeof(Diag), dcmp);
            ed.dirty = true;
        }
    } else if (me && !strcmp(me, "$/progress")) {
        const char *k = jstr(m, "params.value.kind"), *t = jstr(m, "params.value.title");
        if (k && !strcmp(k, "begin")) { s->nprog++; snprintf(s->prog, sizeof s->prog, "%s", t ? t : "working"); } else if (k && !strcmp(k, "end") && --s->nprog <= 0) { s->nprog = 0; s->prog[0] = 0; }
        if (k && *k != 'r') ed.dirty = true;
    } else if (me && !strcmp(me, "window/showMessage")) { if (jint(m, "params.type", 4) <= 2) { msg(jint(m, "params.type", 1) == 1 ? 3 : 2, "%s: %.400s", s->name, jstr(m, "params.message") ? jstr(m, "params.message") : ""); ed.dirty = true; } }
    else if (id && id->t == J_NUM) for (int i = 0; i < s->pend.n; i++) if (s->pend.v[i].id == (int)id->num) {
        Pend p = s->pend.v[i]; vdel(s->pend, i); bool stale = false;
        for (int k = 0; k < s->pend.n; k++) if (s->pend.v[k].kind == p.kind && (p.kind == L_COMPLETE || p.kind == R_RESOLVE || p.kind == L_SIG || p.kind == L_HOVER)) stale = true;    // a newer one is on its way
        if (!stale) { answer(s, p, m, body, n); if (ed.v) { sels_norm(ed.v); if (p.kind < L_HINTS || p.kind > L_COMPLETE) view_fix(ed.v); } ed.dirty = true; }
        break;
    }
    afree(&a);
}

// ── requests ──
bool lsp_request(LspReq r, const char *arg) {
    static const struct { const char *m, *c; } T[] = {[L_DEF] = {"textDocument/definition", "definitionProvider"}, [L_TYPEDEF] = {"textDocument/typeDefinition", "typeDefinitionProvider"}, [L_IMPL] = {"textDocument/implementation", "implementationProvider"}, [L_REFS] = {"textDocument/references", "referencesProvider"}, [L_HOVER] = {"textDocument/hover", "hoverProvider"}, [L_SIG] = {"textDocument/signatureHelp", "signatureHelpProvider"}, [L_SYMBOLS] = {"textDocument/documentSymbol", "documentSymbolProvider"}, [L_WSYMBOLS] = {"workspace/symbol", "workspaceSymbolProvider"}, [L_ACTIONS] = {"textDocument/codeAction", "codeActionProvider"}, [L_FORMAT] = {"textDocument/formatting", "documentFormattingProvider"}, [L_FORMAT_SEL] = {"textDocument/rangeFormatting", "documentRangeFormattingProvider"}, [L_HINTS] = {"textDocument/inlayHint", "inlayHintProvider"}, [L_COMPLETE] = {"textDocument/completion", "completionProvider"}};
    Buf *b = ed.v->b; Srv *s = b->srv;
    if (!lsp_can(b, T[r].c) || !b->lsp_open) return false;
    lsp_flush(b); Str o = {0}; Sel *q = psel(ed.v);
    if (r == L_WSYMBOLS) { sputs(&o, "{\"query\":"); jesc(&o, arg, strlen(arg)); sputch(&o, '}'); }
    else {
        docj(b, &o);
        if (r <= L_SIG || r == L_COMPLETE) { sputs(&o, ",\"position\":"); posj(s, b, cur_pos(b, q), &o); }
        if (r == L_REFS) sputs(&o, ",\"context\":{\"includeDeclaration\":true}");
        if (r == L_COMPLETE) { size_t p = q->h; char c = p ? (char)tx_at(&b->t, p - 1) : 0; if (lsp_trigger(b, c, false)) { sputs(&o, ",\"context\":{\"triggerKind\":2,\"triggerCharacter\":"); jesc(&o, &c, 1); sputch(&o, '}'); } else sputs(&o, ",\"context\":{\"triggerKind\":1}"); }
        if (r == L_FORMAT || r == L_FORMAT_SEL) sfmt(&o, ",\"options\":{\"tabSize\":%d,\"insertSpaces\":%s,\"trimTrailingWhitespace\":true}", b->tabw, b->tabs ? "false" : "true");
        if (r == L_FORMAT_SEL || r == L_ACTIONS) { sputs(&o, ",\"range\":{\"start\":"); posj(s, b, sfrom(q), &o); sputs(&o, ",\"end\":"); posj(s, b, sto(q), &o); sputch(&o, '}'); }
        if (r == L_HINTS) { int n = tx_lines(&b->t), t = n < 3000 ? 0 : MAX(0, ed.v->top - 500), e = n < 3000 ? n : MIN(n, ed.v->top + ed.v->h + 500); sputs(&o, ",\"range\":{\"start\":"); posj(s, b, tx_bol(&b->t, t), &o); sputs(&o, ",\"end\":"); posj(s, b, tx_bol(&b->t, e), &o); sputch(&o, '}'); }
        if (r == L_ACTIONS) { int l0 = tx_line(&b->t, sfrom(q)), l1 = tx_line(&b->t, sto(q)); bool f = true; sputs(&o, ",\"context\":{\"diagnostics\":["); for (int i = 0; i < b->diags.n; i++) { Diag *d = &b->diags.v[i]; if (tx_line(&b->t, d->a) > l1 || tx_line(&b->t, d->b) < l0) continue; if (!f) sputch(&o, ','); f = false; sputs(&o, d->raw); } sputs(&o, "]}"); }
        sputch(&o, '}');
    }
    request(s, (int)r, T[r].m, o.p, b); sfree(&o);
    if (r == L_FORMAT && !strcmp(arg, "save")) { s->pend.v[s->pend.n - 1].save = true; beat(now_ms() + 3000); }
    return true;
}
bool lsp_rename(const char *name) {
    Buf *b = ed.v->b; if (!lsp_can(b, "renameProvider")) return false;
    lsp_flush(b); Str o = {0}; docj(b, &o); sputs(&o, ",\"position\":"); posj(b->srv, b, cur_pos(b, psel(ed.v)), &o); sputs(&o, ",\"newName\":"); jesc(&o, name, strlen(name)); sputch(&o, '}');
    request(b->srv, R_RENAME, "textDocument/rename", o.p, b); sfree(&o); return true;
}
bool lsp_trigger(Buf *b, char c, bool sig) {
    J *l = c ? jget(cap(b->srv, sig ? "signatureHelpProvider" : "completionProvider"), "triggerCharacters") : NULL;
    for (J *e = l && l->t == J_ARR ? l->child : NULL; e; e = e->next) if (e->t == J_STR && e->n == 1 && e->s[0] == c && !isspace((unsigned char)c)) return true;
    return false;
}
void lsp_run_action(int i) {
    if (i < 0 || i >= acts.n || !actsrv) return;
    Arena a = {0}; J *j = jparse(&a, acts.v[i], strlen(acts.v[i])), *e = jget(j, "edit"), *c = jget(j, "command");
    if (e) { int n = apply_wedit(actsrv, e); msg(1, n > 1 ? "Changed %d files" : "Applied", n); }
    else if (!c && jtrue(actsrv->caps, "codeActionProvider.resolveProvider")) request(actsrv, R_ACTRES, "codeAction/resolve", acts.v[i], NULL);
    if (c) { J *k = c->t == J_OBJ ? c : j; Str o = {0}; const char *n = jstr(k, "command"); J *g = jget(k, "arguments"); if (n) { sputs(&o, "{\"command\":"); jesc(&o, n, strlen(n)); if (g) { sputs(&o, ",\"arguments\":"); sput(&o, g->raw, (size_t)g->rawn); } sputch(&o, '}'); lsp_flush(ed.v->b); request(actsrv, R_EXEC, "workspace/executeCommand", o.p, NULL); } sfree(&o); }
    afree(&a);
}
void lsp_resolve(const char *raw) { Buf *b = ed.v->b; if (b->srv && jtrue(b->srv->caps, "completionProvider.resolveProvider")) request(b->srv, R_RESOLVE, "completionItem/resolve", raw, b); }
void lsp_apply_extra(const char *raw) {
    Buf *b = ed.v->b; if (!b->srv) return;
    Arena a = {0}; J *j = jparse(&a, raw, strlen(raw)), *e = jget(j, "additionalTextEdits");
    if (e && e->n) apply_edits(b->srv, b, e); else if (!e && jtrue(b->srv->caps, "completionProvider.resolveProvider")) request(b->srv, R_EXTRA, "completionItem/resolve", raw, b);
    afree(&a);
}

// ── process handling ──
static void died(Srv *s) {
    if (s->state == 2) return;
    bool early = s->state == 0; s->state = 2; close(s->in); close(s->out); s->in = s->out = -1; kill(-s->pid, SIGKILL); waitpid(s->pid, NULL, 0);
    for (int i = 0; i < s->pend.n; i++) if (s->pend.v[i].save && s->pend.v[i].b) buf_save(s->pend.v[i].b, NULL, false);
    s->pend.n = 0;
    for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i]->srv == s) { ed.bufs.v[i]->lsp_open = false; clear_info(ed.bufs.v[i]); }
    if (ed.quit) return;
    ed.dirty = true;
    if (!early) { msg(2, "%s stopped (:lsp-restart brings it back)", s->name); return; }
    s->failed = true; bool other = false;           // never got going: try the next server on the list
    for (int i = 0; i < ed.bufs.n; i++) if (ed.bufs.v[i]->srv == s) { ed.bufs.v[i]->srv = NULL; lsp_attach(ed.bufs.v[i]); if (ed.bufs.v[i]->srv) other = true; }
    if (!other) msg(2, "%s didn't start (hc --health)", s->name);
}
int lsp_poll(void *v, int max) { struct pollfd *f = v; int k = 0; for (int i = 0; i < srvs.n && k + 2 <= max; i++) { Srv *s = srvs.v[i]; if (s->state == 2) continue; f[k++] = (struct pollfd){s->out, POLLIN, 0}; if (s->wo < s->wb.n) f[k++] = (struct pollfd){s->in, POLLOUT, 0}; } return k; }
void lsp_ready(int fd, int ev) {
    for (int i = 0; i < srvs.n; i++) {
        Srv *s = srvs.v[i]; if (s->state == 2 || (fd != s->out && fd != s->in)) continue;
        if (fd == s->in) { if (ev & (POLLERR | POLLHUP)) died(s); else flushw(s); return; }
        char b[65536]; bool eof = false;
        for (int k = 0; k < 64; k++) { ssize_t r = read(fd, b, sizeof b); if (r > 0) { sput(&s->rb, b, (size_t)r); continue; } if (r == 0 || (errno != EAGAIN && errno != EINTR)) eof = true; break; }
        while (s->rb.n > s->ro) {
            char *h = s->rb.p + s->ro, *e = memmem(h, s->rb.n - s->ro, "\r\n\r\n", 4); if (!e) break;
            char *c = strcasestr(h, "content-length:"); size_t n = c && c < e ? strtoul(c + 15, NULL, 10) : 0;
            size_t at = (size_t)(e - s->rb.p) + 4; if (s->rb.n - at < n) break;
            s->ro = at + n; if (n) handle(s, s->rb.p + at, n);
            if (s->state == 2) return;
        }
        if (s->ro) { sdel(&s->rb, 0, s->ro); s->ro = 0; }
        if (!s->rb.n && s->rb.cap > 1 << 20) sfree(&s->rb);
        if (eof) died(s);
        return;
    }
}
void lsp_stop_all(void) {
    for (int i = 0; i < srvs.n; i++) {
        Srv *s = srvs.v[i]; if (s->state == 2) { goto fr; }
        if (s->state == 1) { request(s, R_SHUT, "shutdown", "null", NULL); notify(s, "exit", "null"); }
        close(s->in); close(s->out); kill(-s->pid, SIGTERM);
    fr: afree(&s->ca); vfree(s->pend); sfree(&s->rb); sfree(&s->wb); free(s->cmd); free(s->root); free(s->name); free(s);
    }
    srvs.n = 0; actsrv = NULL;
}
void lsp_restart(void) { for (int i = 0; i < ed.bufs.n; i++) lsp_detach(ed.bufs.v[i]); lsp_stop_all(); for (int i = 0; i < ed.bufs.n; i++) lsp_attach(ed.bufs.v[i]); msg(0, "Language servers restarted"); }
const char *lsp_status(Buf *b) { Srv *s = b->srv; static char t[128]; if (!s) return NULL; if (s->state == 0) snprintf(t, sizeof t, "%s starting", s->name); else if (s->state == 2) snprintf(t, sizeof t, "%s stopped", s->name); else if (s->prog[0]) snprintf(t, sizeof t, "%s", s->prog); else return NULL; return t; }
void lsp_tick(int64_t now) {
    for (int i = 0; i < srvs.n; i++) for (int k = 0; k < srvs.v[i]->pend.n; k++) { Pend *p = &srvs.v[i]->pend.v[k]; if (!p->save) continue; if (now - p->t < 3000) { beat(p->t + 3000); continue; } p->save = false; Buf *b = p->b; p->b = NULL; if (b) { buf_save(b, NULL, false); msg(2, "Saved without formatting: the server took too long"); ed.dirty = true; } }
    Buf *b = ed.v->b;
    if (b->hint_due && b->hint_due <= now) { b->hint_due = 0; if (cfg.hints) lsp_request(L_HINTS, ""); } else if (b->hint_due) beat(b->hint_due);
}
// hints are written for pacman; other distros get their own words
const char *pkg_hint(const char *h) {
    static const char *PM[] = {"pacman", "apt", "dnf", "yum", "zypper", "apk", "xbps-install", "emerge"}, *DO[] = {"pacman -S", "apt install", "dnf install", "yum install", "zypper install", "apk add", "xbps-install -S", "emerge"};
    static const char *NPM[][2] = {{"pyright", "pyright"}, {"typescript-language-server", "typescript typescript-language-server"}, {"bash-language-server", "bash-language-server"}, {"yaml-language-server", "yaml-language-server"}};
    static char o[160]; static int pm = -1;
    if (strncmp(h, "sudo pacman -S ", 15)) return h;
    if (pm < 0) { pm = LEN(PM); for (int i = 0; i < LEN(PM); i++) { char *e = find_exe(PM[i], NULL); if (e) { free(e); pm = i; break; } } }
    if (!pm) return h;
    const char *p = h + 15;
    for (int i = 0; i < LEN(NPM); i++) if (!strcmp(p, NPM[i][0])) { snprintf(o, sizeof o, "sudo npm i -g %s", NPM[i][1]); return o; }
    if (!strcmp(p, "clang")) p = pm == 1 ? "clangd" : pm == 2 || pm == 3 ? "clang-tools-extra" : pm == 5 ? "clang-extra-tools" : p;
    if (pm < LEN(PM)) snprintf(o, sizeof o, "sudo %s %s", DO[pm], p); else snprintf(o, sizeof o, "install %s", p);
    return o;
}
void lsp_health(void) {
    static const char *TL[][2] = {{"wl-copy", "clipboard on Wayland (package wl-clipboard)"}, {"git", "change bars and branch"}};
    printf("hyprcode " HC_VERSION "\n\n"); char *c = config_path(), *f = theme_follow_file(); printf("config      %s%s\n", c, access(c, F_OK) ? "  (not created yet: Space , makes it)" : ""); printf("theme file  %s%s\n\n", f, access(f, F_OK) ? "  (missing: using charcoal)" : ""); free(c); free(f);
    for (int i = 0; i < LEN(TL); i++) { char *e = find_exe(TL[i][0], NULL); printf("  %s %-12s %s\n", e ? "ok     " : "missing", TL[i][0], TL[i][1]); free(e); }
    printf("\n%-12s %-36s %s\n", "language", "server", "formatter");
    for (int i = 0; i < NLANGS; i++) {
        const char *k[2] = {config_lang(LANGS[i].name, "lsp"), config_lang(LANGS[i].name, "formatter")}; if (!k[0]) k[0] = LANGS[i].lsp; if (!k[1]) k[1] = LANGS[i].fmt; char o[2][64] = {"-", "-"}; if (!k[0] && !k[1]) continue; bool have = false;
        for (int j = 0; j < 2; j++) for (const char *p = k[j]; p && *p;) { const char *e = strchrnul(p, '|'); char *n = xstrndup(p, strcspn(p, " |")), *x = find_exe(n, ed.cwd); if (x) { snprintf(o[j], 64, "ok %s", n); if (!j) have = true; } free(n); if (x) { free(x); break; } p = *e ? e + 1 : e; }
        if (!have && LANGS[i].hint) snprintf(o[0], 64, "%.60s", pkg_hint(LANGS[i].hint));
        printf("%-12s %-36s %s\n", LANGS[i].name, o[0], o[1]);
    }
}

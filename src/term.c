// Terminal: raw mode, key decoding (old terminals, modifyOtherKeys, and the newer CSI u keys) and a diffing cell grid.
#include "hc.h"
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>

int ROWS = 24, COLS = 80;
static int tty = -1;
static struct termios orig;
static bool active;
static Cell *front, *back;
static bool full = true;
static Str out, in;
static size_t inpos;
static int cur_y = -1, cur_x, cur_shape, last_shape = -1;

int term_fd(void) { return tty; }
void term_write(const char *s, size_t n) {
    while (n) {
        ssize_t r = write(tty, s, n);
        if (r < 0) { if (errno == EINTR) continue; if (errno == EAGAIN) { poll(&(struct pollfd){tty, POLLOUT, 0}, 1, 1000); continue; } return; }
        s += r; n -= (size_t)r;
    }
}
#define W(z) term_write(z, sizeof(z) - 1)

// what the terminal can do; anything unknown gets the safe version
static int depth = 24; static bool vt;              // colours: 24 bit, 256 or 16; vt: the bare Linux console
static void detect(void) {
    const char *t = getenv("TERM"), *c = getenv("COLORTERM"); if (!t) t = "";
    static const char *RGB[] = {"direct", "truecolor", "24bit", "kitty", "ghostty", "alacritty", "foot", "wezterm", "contour", "rio"};
    vt = !strcmp(t, "linux") || !strcmp(t, "dumb") || !strncmp(t, "vt", 2);
    depth = strstr(t, "256") ? 256 : vt || !strcmp(t, "xterm") || !strncmp(t, "screen", 6) || !strncmp(t, "rxvt", 4) || !strcmp(t, "ansi") ? 16 : 256;
    for (int i = 0; i < LEN(RGB); i++) if (strstr(t, RGB[i]) || (i && c && strstr(c, RGB[i]))) depth = 24;
}
static int near256(uint32_t c) {
    int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
    static const int L[] = {0, 95, 135, 175, 215, 255};
#define NEAR(v) ((v) < 48 ? 0 : (v) < 115 ? 1 : ((v) - 35) / 40)
    int R = NEAR(r), G = NEAR(g), B = NEAR(b), k = CLAMP(((r + g + b) / 3 - 3) / 10, 0, 23), y = 8 + k * 10;
#define SQ(x) ((x) * (x))
    int dc = SQ(L[R] - r) + SQ(L[G] - g) + SQ(L[B] - b), dg = SQ(y - r) + SQ(y - g) + SQ(y - b);
    return dg < dc ? 232 + k : 16 + 36 * R + 6 * G + B;
}
static int near16(uint32_t c, bool bg) {
    int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, hi = MAX(r, MAX(g, b)), lo = MIN(r, MIN(g, b));
    if (hi - lo < 48) return bg ? (hi < 128 ? 0 : 7) : hi < 90 ? 8 : hi < 200 ? 7 : 15;
    int m = (hi + lo) / 2, n = (r > m) | (g > m) << 1 | (b > m) << 2;
    return n + (!bg && hi > 200 ? 8 : 0);
}
void term_init(bool use_tty) {
    detect();
    tty = use_tty ? open("/dev/tty", O_RDWR | O_CLOEXEC) : STDIN_FILENO;
    if (tty < 0 || tcgetattr(tty, &orig)) { fputs("hyprcode: needs a terminal\n", stderr); exit(1); }
    term_start();
}
void term_start(void) {
    struct termios t = orig;
    cfmakeraw(&t);
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
    tcsetattr(tty, TCSAFLUSH, &t);
    active = true;
    if (vt) W("\x1b[?1049h\x1b[?7l\x1b[2J");
    // alternate screen, bracketed paste, focus events, then the two ways to ask for unambiguous keys (ignored where unknown)
    else W("\x1b[?1049h\x1b[?2004h\x1b[?1004h\x1b[>4;2m\x1b[>5u\x1b[?7l");
    if (cfg.mouse) W("\x1b[?1002h\x1b[?1006h");
    term_resize();
}
void term_fini(void) {
    if (!active) return;
    active = false;
    if (vt) W("\x1b[?1006l\x1b[?1002l\x1b[?7h\x1b[?25h\x1b[0m\x1b[2J\x1b[H\x1b[?1049l");
    else W("\x1b[?2026l\x1b[<u\x1b[>4;0m\x1b[?1006l\x1b[?1002l\x1b[?1004l\x1b[?2004l\x1b[?7h\x1b[0 q\x1b[?25h\x1b[0m\x1b[2J\x1b[?1049l");
    tcsetattr(tty, TCSAFLUSH, &orig);
}
void term_resize(void) {
    struct winsize w = {0};
    if (ioctl(tty, TIOCGWINSZ, &w) || !w.ws_row || !w.ws_col) { w.ws_row = 24; w.ws_col = 80; }
    ROWS = CLAMP(w.ws_row, 3, 1000); COLS = CLAMP(w.ws_col, 10, 2000);
    front = xrealloc(front, sizeof(Cell) * (size_t)(ROWS * COLS));
    back = xrealloc(back, sizeof(Cell) * (size_t)(ROWS * COLS));
    full = true;
}
void term_redraw(void) { full = true; }

// ── drawing ──
static VEC(char *) longc;                           // clusters of more than 4 bytes (emoji sequences)
#define CW(c) ((c)->bg >> 24)
#define CAT(c) ((c)->fg >> 24)
static uint32_t enc(const char *s, int n) {
    uint32_t v = 0;
    if (n <= 4) { memcpy(&v, s, (size_t)n); return v; }
    if (n > 31) { n = 31; while (n > 1 && ((unsigned char)s[n] & 0xC0) == 0x80) n--; }
    for (int i = 0; i < longc.n; i++) if (!strncmp(longc.v[i], s, (size_t)n) && !longc.v[i][n]) return 0xFFu | (uint32_t)i << 8;
    if (longc.n >= 4096) { memcpy(&v, "\xEF\xBF\xBD", 3); return v; }
    vpush(longc, xstrndup(s, (size_t)n));
    return 0xFFu | (uint32_t)(longc.n - 1) << 8;
}
static Cell mkcell(uint32_t ch, int w, const Style *st) { return (Cell){ch, (st->fg & 0xFFFFFF) | (uint32_t)st->at << 24, (st->bg & 0xFFFFFF) | (uint32_t)w << 24, st->ul}; }
Cell *cell_at(int y, int x) { return y >= 0 && y < ROWS && x >= 0 && x < COLS ? &back[y * COLS + x] : NULL; }
void put(int y, int x, const char *s, int n, int w, Style st) {
    Cell *c = cell_at(y, x);
    if (!c || x + w > COLS) return;
    if (!CW(c) && x > 0 && CW(c - 1) == 2) { c[-1].ch = ' '; c[-1].bg = (c[-1].bg & 0xFFFFFF) | 1u << 24; }
    *c = mkcell(n == 1 ? (uint32_t)(unsigned char)*s : enc(s, n), w, &st);
    if (w == 2) c[1] = mkcell(0, 0, &st);
}
int text(int y, int x, int maxw, const char *s, int n, Style st) {
    int col = 0, w;
    if (n < 0) n = (int)strlen(s);
    for (int i = 0; i < n;) {
        int k = cluster(s + i, (size_t)(n - i), &w);
        if (col + w > maxw) { if (maxw > 0 && col) put(y, x + MIN(col, maxw - 1), "…", 3, 1, st); return maxw; }
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) put(y, x + col, " ", 1, 1, st); else put(y, x + col, s + i, k, w, st);
        col += w; i += k;
    }
    return col;
}
void fill(int y, int x, int h, int w, Style st) {
    const Cell z = mkcell(' ', 1, &st);
    int a = MAX(x, 0), b = MIN(x + w, COLS);
    for (int r = MAX(y, 0); r < MIN(y + h, ROWS) && a < b; r++) { put(r, a, " ", 1, 1, st); for (Cell *c = back + r * COLS + a + 1, *e = back + r * COLS + b; c < e; c++) *c = z; }
}
void frame(int y, int x, int h, int w, Style b, Style inner, const char *title) {
    fill(y, x, h, w, inner);
    for (int c = 1; c < w - 1; c++) { put(y, x + c, "─", 3, 1, b); put(y + h - 1, x + c, "─", 3, 1, b); }
    for (int r = 1; r < h - 1; r++) { put(y + r, x, "│", 3, 1, b); put(y + r, x + w - 1, "│", 3, 1, b); }
    put(y, x, "┌", 3, 1, b); put(y, x + w - 1, "┐", 3, 1, b); put(y + h - 1, x, "└", 3, 1, b); put(y + h - 1, x + w - 1, "┘", 3, 1, b);
    if (title && *title && w > 6) { Style t = b; t.at |= AT_BOLD; t.fg = th.accent; int k = text(y, x + 2, w - 5, title, -1, t); put(y, x + 1, " ", 1, 1, t); put(y, x + 2 + k, " ", 1, 1, t); }
}
void term_cursor(int y, int x, int shape) { cur_y = y; cur_x = x; cur_shape = shape; }

static void num(Str *s, unsigned v) { char t[12]; int i = 12; do t[--i] = (char)('0' + v % 10); while (v /= 10); sput(s, t + i, (size_t)(12 - i)); }
static void rgb(Str *s, const char *pre, uint32_t c) { sputs(s, pre); num(s, c >> 16 & 255); sputch(s, ';'); num(s, c >> 8 & 255); sputch(s, ';'); num(s, c & 255); }
static void paint(Str *s, uint32_t c, bool bg) {
    if (depth == 24) { rgb(s, bg ? "\x1b[48;2;" : "\x1b[38;2;", c); sputch(s, 'm'); return; }
    static uint32_t key[64]; static int16_t val[64]; uint32_t h = (c * 2654435761u >> 27) + (bg ? 32 : 0);   // nearest colour, remembered
    if (key[h] != (c | 1u << 24)) { key[h] = c | 1u << 24; val[h] = (int16_t)(depth == 256 ? near256(c) : near16(c, bg)); }
    int v = val[h]; sputs(s, "\x1b[");
    if (depth == 256) { sputs(s, bg ? "48;5;" : "38;5;"); num(s, (unsigned)v); } else num(s, (unsigned)(v < 8 ? (bg ? 40 : 30) + v : 82 + v));
    sputch(s, 'm');
}
void term_flush(void) {
    sclear(&out);
    sputs(&out, vt ? "\x1b[?25l" : "\x1b[?2026h\x1b[?25l");
    size_t base = out.n;
    uint32_t fg = 0, bg = 0, ul = 0; int at = -1, py = -1, px = -1;
    for (int y = 0; y < ROWS; y++) {
        Cell *b = back + y * COLS, *f = front + y * COLS;
        if (!full && !memcmp(b, f, sizeof(Cell) * (size_t)COLS)) continue;
        for (int x = 0; x < COLS; x++) {
            const Cell *c = b + x; int w = (int)CW(c), at2 = (int)CAT(c); uint32_t f2 = c->fg & 0xFFFFFF, b2 = c->bg & 0xFFFFFF;
            if (!w || (!full && !memcmp(c, f + x, sizeof(Cell)) && !(w == 2 && memcmp(c + 1, f + x + 1, sizeof(Cell))))) continue;
            if (py != y || px != x) { sputs(&out, "\x1b["); num(&out, (unsigned)y + 1); sputch(&out, ';'); num(&out, (unsigned)x + 1); sputch(&out, 'H'); }
            if (at != at2 || (at2 & AT_CURL && ul != c->ul)) {
                sputs(&out, "\x1b[0");
                int a = at2;
                if (a & AT_BOLD) sputs(&out, ";1");
                if (a & AT_DIM) sputs(&out, ";2");
                if (a & AT_ITALIC) sputs(&out, ";3");
                if (a & AT_UNDER || (a & AT_CURL && depth != 24)) sputs(&out, ";4");
                if (a & AT_REV) sputs(&out, ";7");
                if (a & AT_STRIKE) sputs(&out, ";9");
                sputch(&out, 'm');
                if (a & AT_CURL && depth == 24) { sputs(&out, "\x1b[4:3m"); rgb(&out, "\x1b[58:2::", c->ul); for (char *q = out.p + out.n - 1; *q != ':'; q--) if (*q == ';') *q = ':'; sputch(&out, 'm'); }
                at = a; ul = c->ul; fg = ~f2; bg = ~b2;
            }
            if (fg != f2) paint(&out, fg = f2, false);
            if (bg != b2) paint(&out, bg = b2, true);
            if ((c->ch & 0xFF) == 0xFF) sputs(&out, longc.v[c->ch >> 8]); else { char q[4]; memcpy(q, &c->ch, 4); int n = 1; while (n < 4 && q[n]) n++; sput(&out, q, (size_t)n); }
            py = y; px = x + w;
            if (w != 1) px = -1;  // never trust emoji widths: re-position
        }
        memcpy(f, b, sizeof(Cell) * (size_t)COLS);
    }
    full = false;
    bool painted = out.n > base;
    static int ly = -2, lx = -2;
    if (!painted && ly == cur_y && lx == cur_x && last_shape == cur_shape) return;
    ly = cur_y; lx = cur_x;
    if (painted) sputs(&out, "\x1b[0m");
    if (cur_y >= 0) {
        if (cur_shape != last_shape) { if (!vt) sfmt(&out, "\x1b[%d q", cur_shape); }
        sfmt(&out, "\x1b[%d;%dH\x1b[?25h", cur_y + 1, cur_x + 1);
    }
    last_shape = cur_shape;
    if (!vt) sputs(&out, "\x1b[?2026l");
    term_write(out.p, out.n);
}

// ── input ──
void term_feed(void) {
    if (inpos) { sdel(&in, 0, inpos); inpos = 0; }
    char tmp[65536];
    for (;;) { ssize_t r = read(tty, tmp, sizeof tmp); if (r <= 0) break; sput(&in, tmp, (size_t)r); if ((size_t)r < sizeof tmp) break; }
}
bool term_pending_esc(void) { return in.n > inpos; }

static const struct { const char *n; uint32_t k; } NAMES[] = {
    {"esc", K_ESC}, {"ret", K_RET}, {"enter", K_RET}, {"tab", K_TAB}, {"backspace", K_BS}, {"del", K_DEL}, {"ins", K_INS},
    {"left", K_LEFT}, {"right", K_RIGHT}, {"up", K_UP}, {"down", K_DOWN}, {"home", K_HOME}, {"end", K_END},
    {"pageup", K_PGUP}, {"pagedown", K_PGDN}, {"space", ' '}, {"minus", '-'}, {"plus", '+'}, {"lt", '<'}, {"gt", '>'},
};
static Key norm(uint32_t k, int m) {
    if (k < 128 && isupper((int)k) && (m & (MOD_C | MOD_A))) { k = (uint32_t)tolower((int)k); m |= MOD_S; }
    else if (k < 128 && islower((int)k) && (m & MOD_S) && !(m & (MOD_C | MOD_A))) { k = (uint32_t)toupper((int)k); m &= ~MOD_S; }
    else if (k < K_BASE && k != ' ' && (m & MOD_S) && !(m & (MOD_C | MOD_A)) ) m &= ~MOD_S;
    return (Key){k, m};
}
bool key_parse(const char *s, Key *key) {
    int m = 0;
    while (s[0] && s[1] == '-' && s[2]) {
        if (*s == 'C') m |= MOD_C; else if (*s == 'A') m |= MOD_A; else if (*s == 'S') m |= MOD_S; else if (*s == 'W') m |= MOD_W; else break;
        s += 2;
    }
    size_t n = strlen(s);
    for (int i = 0; i < LEN(NAMES); i++) if (!strcasecmp(s, NAMES[i].n) && n > 1) { *key = (Key){NAMES[i].k, m}; return true; }
    if ((*s == 'F' || *s == 'f') && isdigit((unsigned char)s[1])) { int f = atoi(s + 1); if (f >= 1 && f <= 12) { *key = (Key){(uint32_t)(K_F1 + f - 1), m}; return true; } }
    uint32_t cp;
    if (!n || (size_t)u8dec(s, n, &cp) != n) return false;
    *key = norm(cp, m);
    return true;
}
void key_name(Key k, char *o, size_t n) {
    char b[8] = {0}; const char *z = b;
    if (k.k >= K_F1 && k.k <= K_F12) snprintf(b, sizeof b, "F%d", (int)(k.k - K_F1) + 1);
    else {
        z = NULL;
        for (int i = 0; i < LEN(NAMES) && !z; i++) if (NAMES[i].k == k.k && (k.k >= K_BASE || k.k == ' ')) z = NAMES[i].n;
        if (!z) { u8enc(k.k, b); if ((k.m & (MOD_C | MOD_A)) && isalpha((unsigned char)b[0])) b[0] = (char)toupper(b[0]); z = b; }
    }
    char t[16]; snprintf(t, sizeof t, "%s", z);
    if (strlen(t) > 1 && islower((unsigned char)t[0])) t[0] = (char)toupper(t[0]);
    if (!strcmp(t, "Ret")) strcpy(t, "Enter");
    snprintf(o, n, "%s%s%s%s%s", k.m & MOD_W ? "Super+" : "", k.m & MOD_C ? "Ctrl+" : "", k.m & MOD_A ? "Alt+" : "", k.m & MOD_S ? "Shift+" : "", t);
}
static uint32_t cp_key(uint32_t c) {
    static const uint32_t kp[] = {K_LEFT, K_RIGHT, K_UP, K_DOWN, K_PGUP, K_PGDN, K_HOME, K_END, K_INS, K_DEL};
    if (c == 27) return K_ESC;
    if (c == 13 || c == 57414) return K_RET;
    if (c == 9) return K_TAB;
    if (c == 127 || c == 8) return K_BS;
    if (c >= 57399 && c <= 57408) return '0' + (c - 57399);
    if (c >= 57409 && c <= 57415) return (uint32_t)"./*-+\r="[c - 57409];
    if (c >= 57417 && c <= 57426) return kp[c - 57417];
    if (c >= 57344 && c <= 63743) return K_NONE;     // media keys, lone modifiers
    return c;
}
// returns bytes consumed, 0 if incomplete, and fills e
static size_t parse(const char *s, size_t n, Event *e, bool flush) {
    unsigned char c = (unsigned char)s[0];
    e->t = EV_KEY;
    if (c == 27) {
        if (n == 1) { if (!flush) return 0; e->key = (Key){K_ESC, 0}; return 1; }
        if (s[1] == '[') {
            size_t i = 2;
            while (i < n && !((unsigned char)s[i] >= 0x40 && (unsigned char)s[i] <= 0x7E)) i++;
            if (i >= n) { if (n > 128) { e->t = EV_NONE; return n; } if (flush && n == 2) { e->key = norm('[', MOD_A); return 2; } return 0; }
            char f = s[i], pre = s[2];
            int p[4][4] = {{0}}, pi = 0, si = 0;
            for (size_t j = 2; j < i; j++) {
                if (isdigit((unsigned char)s[j])) { if (p[pi][si] < 100000000) p[pi][si] = p[pi][si] * 10 + s[j] - '0'; }
                else if (s[j] == ';') { if (pi < 3) pi++; si = 0; }
                else if (s[j] == ':') { if (si < 3) si++; }
            }
            size_t used = i + 1;
            if (f == 'M' && pre != '<') { e->t = EV_NONE; return n < used + 3 ? n : used + 3; }
            if (pre == '<' && (f == 'M' || f == 'm')) {
                int b = p[0][0];
                e->t = EV_MOUSE; e->x = p[1][0] - 1; e->y = p[2][0] - 1; e->press = f == 'M'; e->drag = b & 32;
                e->mods = (b & 4 ? MOD_S : 0) | (b & 8 ? MOD_A : 0) | (b & 16 ? MOD_C : 0);
                e->btn = b & 64 ? MB_UP + (b & 3) : b & 3;
                return used;
            }
            if (pre == '?' || pre == '>') { e->t = EV_NONE; return used; }
            if (f == 'I') { e->t = EV_FOCUS; return used; }
            if (f == 'O') { e->t = EV_BLUR; return used; }
            if (f == '~' && p[0][0] == 200) {
                const char *end = memmem(s + used, n - used, "\x1b[201~", 6);
                if (!end) { return 0; }
                e->t = EV_PASTE; sclear(&e->text); sput(&e->text, s + used, (size_t)(end - s) - used);
                return (size_t)(end - s) + 6;
            }
            int mb = p[1][0] > 0 ? p[1][0] - 1 : 0;
            int m = (mb & 1 ? MOD_S : 0) | (mb & 2 ? MOD_A : 0) | (mb & 4 ? MOD_C : 0) | (mb & 8 ? MOD_W : 0);
            uint32_t k = K_NONE;
            if (f == 'u') {
                uint32_t base = (uint32_t)p[0][2], cp = (uint32_t)p[0][0];
                // on a non-Latin layout, shortcuts use the key's position on a Latin one
                if (base && cp > 127 && cp < 57344 && (m & (MOD_C | MOD_A))) cp = base;
                k = cp_key(cp);
                if (!(m & (MOD_C | MOD_A)) && (m & MOD_S) && p[0][1] && k < K_BASE) { k = (uint32_t)p[0][1]; m &= ~MOD_S; }
            } else if (f == '~') {
                static const struct { int n; uint32_t k; } T[] = {{1, K_HOME}, {2, K_INS}, {3, K_DEL}, {4, K_END}, {5, K_PGUP}, {6, K_PGDN}, {7, K_HOME}, {8, K_END},
                    {11, K_F1}, {12, K_F1 + 1}, {13, K_F1 + 2}, {14, K_F1 + 3}, {15, K_F1 + 4}, {17, K_F1 + 5}, {18, K_F1 + 6}, {19, K_F1 + 7}, {20, K_F1 + 8}, {21, K_F1 + 9}, {23, K_F1 + 10}, {24, K_F1 + 11}};
                if (p[0][0] == 27) k = cp_key((uint32_t)p[2][0]);
                else for (int j = 0; j < LEN(T); j++) if (T[j].n == p[0][0]) k = T[j].k;
            } else {
                const char *l = "ABCDHFPQRS", *q = strchr(l, f);
                static const uint32_t K[] = {K_UP, K_DOWN, K_RIGHT, K_LEFT, K_HOME, K_END, K_F1, K_F1 + 1, K_F1 + 2, K_F1 + 3};
                if (f == 'Z') { k = K_TAB; m |= MOD_S; }
                else if (q && f) k = K[q - l];
            }
            if (k == K_NONE || p[1][1] == 3) { e->t = EV_NONE; return used; }
            e->key = norm(k, m);
            return used;
        }
        if (s[1] == 'O') {
            if (n < 3) { if (flush) { e->key = norm('O', MOD_A); return 2; } return 0; }
            const char *l = "ABCDHFPQRS", *q = strchr(l, s[2]);
            static const uint32_t K[] = {K_UP, K_DOWN, K_RIGHT, K_LEFT, K_HOME, K_END, K_F1, K_F1 + 1, K_F1 + 2, K_F1 + 3};
            if (q && s[2]) e->key = (Key){K[q - l], 0}; else e->t = EV_NONE;
            return 3;
        }
        if (s[1] == ']' || s[1] == 'P' || s[1] == '_') { // OSC / DCS / APC reply
            for (size_t i = 2; i < n; i++) if (s[i] == 7 || (s[i] == '\\' && s[i - 1] == 27)) { e->t = EV_NONE; return i + 1; }
            if (!flush) return 0;
            e->key = norm((unsigned char)s[1], MOD_A); return 2;
        }
        if (s[1] == 27) { e->key = (Key){K_ESC, 0}; return 1; }
        size_t u = parse(s + 1, n - 1, e, flush);
        if (!u) return 0;
        if (e->t == EV_KEY) e->key = norm(e->key.k, e->key.m | MOD_A);
        return u + 1;
    }
    if (c == 13) { e->key = (Key){K_RET, 0}; return 1; }
    if (c == 9) { e->key = (Key){K_TAB, 0}; return 1; }
    if (c == 127) { e->key = (Key){K_BS, 0}; return 1; }
    if (c == 8) { e->key = (Key){K_BS, orig.c_cc[VERASE] == 8 ? 0 : MOD_C}; return 1; }    // some old terminals send this for plain Backspace
    if (c == 0) { e->key = (Key){' ', MOD_C}; return 1; }
    if (c == 31) { e->key = (Key){'/', MOD_C}; return 1; }
    if (c < 27) { e->key = (Key){(uint32_t)('a' + c - 1), MOD_C}; return 1; }
    if (c < 32) { e->key = (Key){(uint32_t)("\\]^"[c - 28]), MOD_C}; return 1; }
    int need = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if ((size_t)need > n && !flush) return 0;
    uint32_t cp;
    size_t u = (size_t)u8dec(s, n, &cp);
    e->key = (Key){cp, 0};
    return u;
}
bool term_event(Event *e, bool flush) {
    while (inpos < in.n) {
        size_t u = parse(in.p + inpos, in.n - inpos, e, flush);
        if (!u) return false;
        inpos += u;
        if (e->t != EV_NONE) return true;
    }
    return false;
}

bool term_console(void) { return vt; }

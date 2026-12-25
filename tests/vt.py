"""Runs the editor in a pty and keeps a picture of its screen. Only what hyprcode emits is understood."""
import fcntl, os, pty, re, select, signal, struct, termios, time, unicodedata

SEQ = re.compile(rb'\x1b\[([?<>=]?)([\d;:]*)( ?[@-~])|\x1b\][^\x07]*\x07')
K = {'esc': '\x1b[27u', 'ret': '\r', 'tab': '\t', 'bs': '\x7f', 'del': '\x1b[3~', 'up': '\x1b[A', 'down': '\x1b[B', 'right': '\x1b[C', 'left': '\x1b[D',
     'home': '\x1b[H', 'end': '\x1b[F', 'pgup': '\x1b[5~', 'pgdn': '\x1b[6~', 'f1': '\x1bOP', 'f2': '\x1bOQ', 'f3': '\x1b[13~', 'f5': '\x1b[15~', 'f8': '\x1b[19~', 'f12': '\x1b[24~'}

def key(name):
    """'C-S-f' -> what kitty sends"""
    m, k = 0, name
    while len(k) > 2 and k[1] == '-' and k[0] in 'CSA':
        m |= {'S': 1, 'A': 2, 'C': 4}[k[0]]; k = k[2:]
    if not m: return K.get(k, k)
    if k in K:
        s = K[k]
        if k in ('ret', 'tab', 'bs', 'esc'): return '\x1b[%d;%du' % ({'ret': 13, 'tab': 9, 'bs': 127, 'esc': 27}[k], m + 1)
        if s.endswith('~'): return s[:-1] + ';%d~' % (m + 1)
        return '\x1b[1;%d%s' % (m + 1, s[-1])
    return '\x1b[%d;%du' % (32 if k == 'space' else ord(k), m + 1)

class Term:
    def __init__(self, argv, cwd, env, rows=30, cols=110):
        self.rows, self.cols, self.raw = rows, cols, b''
        self.g = [[(' ', None, None)] * cols for _ in range(rows)]
        self.y = self.x = 0; self.fg = self.bg = None; self.vis = False; self.bytes = 0; self.status = None; self.alt = False
        self.pid, self.fd = pty.fork()
        if not self.pid:
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0)); os.chdir(cwd); os.execvpe(argv[0], argv, env)
        self.size(rows, cols)
    def size(self, r, c):
        self.rows, self.cols = r, c
        self.g = [[(' ', None, None)] * c for _ in range(r)]
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack('HHHH', r, c, 0, 0))
    def feed(self, d):
        self.bytes += len(d); d = self.raw + d; i = 0; self.raw = b''
        while i < len(d):
            if d[i] == 27:
                m = SEQ.match(d, i)
                if not m:
                    if len(d) - i < 200 or d[i:i + 2] == b'\x1b]': self.raw = d[i:]; return
                    raise AssertionError('unknown sequence %r' % d[i:i + 30])
                i = m.end()
                if m.group(3) is None: continue
                pre, arg, f = m.group(1), m.group(2).decode(), m.group(3).decode()
                if pre == b'?' and arg == '25': self.vis = f == 'h'
                if pre == b'?' and arg == '1049': self.alt = f == 'h'
                if pre: continue
                if f == 'H': a = (arg or '1;1').split(';'); self.y, self.x = int(a[0]) - 1, int(a[1]) - 1
                elif f == 'm' and ':' not in arg:
                    a = [int(v or 0) for v in arg.split(';')]
                    if a[0] == 38: self.fg = tuple(a[2:5])
                    elif a[0] == 48: self.bg = tuple(a[2:5])
                    elif a[0] == 0: self.fg = self.bg = None
                continue
            n = 1 if d[i] < 0x80 else 2 if d[i] < 0xE0 else 3 if d[i] < 0xF0 else 4
            if i + n > len(d): self.raw = d[i:]; return
            ch = d[i:i + n].decode('utf8', 'replace'); i += n
            if not self.alt: continue            # a shell or sudo has the terminal
            if ord(ch[0]) < 32: raise AssertionError('control char %r on screen' % ch)
            w = 0 if unicodedata.combining(ch) or ch in '\u200d\ufe0f' or '\U0001f3fb' <= ch <= '\U0001f3ff' else 2 if unicodedata.east_asian_width(ch) in 'WF' else 1
            if self.y >= self.rows or self.x >= self.cols:
                if w: raise AssertionError('drew outside the screen at %d,%d' % (self.y, self.x))
                continue
            if not w: continue
            self.g[self.y][self.x] = (ch, self.fg, self.bg)
            if w == 2 and self.x + 1 < self.cols: self.g[self.y][self.x + 1] = ('', self.fg, self.bg)
            self.x += w
    def pump(self, quiet=0.04, limit=5):
        end = time.time() + limit
        while time.time() < end:
            if not select.select([self.fd], [], [], quiet)[0]: return self
            try: d = os.read(self.fd, 65536)
            except OSError: d = b''
            if not d: self.wait(); return self
            self.feed(d)
        return self
    def send(self, *keys, quiet=0.04):
        for k in keys: os.write(self.fd, key(k).encode())
        return self.pump(quiet)
    def type(self, s, quiet=0.04): os.write(self.fd, s.encode()); return self.pump(quiet)
    def paste(self, s): return self.type('\x1b[200~' + s + '\x1b[201~')
    def mouse(self, y, x, b=0, press=True): return self.type('\x1b[<%d;%d;%d%s' % (b, x + 1, y + 1, 'M' if press else 'm'))
    def row(self, r): return ''.join(c[0] for c in self.g[r])
    def text(self): return '\n'.join(self.row(r).rstrip() for r in range(self.rows))
    def until(self, s, limit=8):
        end = time.time() + limit
        while time.time() < end:
            self.pump(0.02)
            if s in self.text(): return True
        return False
    def wait(self):
        if self.status is None:
            for _ in range(300):
                p, st = os.waitpid(self.pid, os.WNOHANG)
                if p: self.status = st; break
                time.sleep(0.01)
        return self.status
    def kill(self, sig=signal.SIGKILL):
        if self.status is None: os.kill(self.pid, sig); self.wait()
        try: os.close(self.fd)
        except OSError: pass

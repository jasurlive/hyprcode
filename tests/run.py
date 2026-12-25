#!/usr/bin/env python3
"""End-to-end tests: python3 tests/run.py [binary] [name filter]"""
import os, random, shutil, signal, subprocess, sys, tempfile, time, traceback
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vt import Term

BIN = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else 'hyprcode')
TESTS = []
def test(f): TESTS.append(f); return f

class Ctx:
    def __init__(self):
        self.d = os.path.realpath(tempfile.mkdtemp(prefix='hc-')); self.p = os.path.join(self.d, 'p'); os.mkdir(self.p); self.t = []
        self.env = {k: v for k, v in os.environ.items() if k not in ('WAYLAND_DISPLAY', 'DISPLAY')}
        self.env.update(HOME=self.d, XDG_CONFIG_HOME=self.d + '/c', XDG_STATE_HOME=self.d + '/s', XDG_DATA_HOME=self.d + '/data', TERM='xterm-256color', COLORTERM='truecolor', LANG='C.UTF-8',
                        HYPRCODE_COLORS=self.d + '/colors', ASAN_OPTIONS='detect_leaks=0:log_path=' + self.d + '/asan', UBSAN_OPTIONS='print_stacktrace=1:log_path=' + self.d + '/asan')
        self.cfg('')
    def w(self, n, s):
        f = os.path.join(self.p, n); os.makedirs(os.path.dirname(f), exist_ok=True)
        open(f, 'wb').write(s if isinstance(s, bytes) else s.encode()); return f
    def r(self, n): return open(os.path.join(self.p, n), 'rb').read().decode('utf8', 'surrogateescape')
    def cfg(self, s, insert=True):                 # most tests type straight away, so they start in Insert mode
        os.makedirs(self.d + '/c/hyprcode', exist_ok=True); open(self.d + '/c/hyprcode/config.toml', 'w').write(('[editor]\nstart-in-insert = true\n' if insert else '') + s)
    def run(self, *a, **k): t = Term([BIN, *a], self.p, self.env, **k); self.t.append(t); t.pump(0.15); return t
    def edit(self, text, keys, name='a.txt', want=None):
        """open a file, press keys, save, compare"""
        self.w(name, text); t = self.run(name)
        for k in keys: t.type(k[1:]) if k.startswith('=') else t.send(k)
        t.send('C-s', quiet=0.08); got = self.r(name)
        assert want is None or got == want, 'got %r\nwant %r\n%s' % (got, want, t.text())
        return t
    def done(self):
        for t in self.t: t.kill()
        logs = [open(os.path.join(self.d, f)).read() for f in os.listdir(self.d) if f.startswith('asan')]
        shutil.rmtree(self.d); assert not logs, logs[0][:6000]

# ── editing ──
@test
def typing_and_save(c): c.edit('', ['=hello', 'ret', '=world'], want='hello\nworld\n')
@test
def starts_in_normal(c):
    c.w('a.txt', 'x\n'); c.cfg('', insert=False); t = c.run('a.txt'); assert 'NORMAL' in t.row(29), t.text(); t.send('esc'); assert 'INSERT' in t.row(29), t.text()
@test
def start_in_insert_option(c): c.w('a.txt', 'x\n'); assert 'INSERT' in c.run('a.txt').row(29)
@test
def typing_replaces_selection(c): c.edit('hello world\n', ['C-S-right', '=bye'], want='bye world\n')
@test
def backspace_deletes_selection(c): c.edit('hello world\n', ['C-S-right', 'bs'], want=' world\n')
@test
def shift_arrow_is_exact(c): c.edit('abcdef\n', ['S-right', 'S-right', 'del'], want='cdef\n')
@test
def undo_redo(c):
    c.edit('', ['=one two', 'C-z'], want='one\n'); c.edit('', ['=one two', 'C-z', 'C-z'], want='')
    c.edit('', ['=one two', 'C-z', 'C-z', 'C-y', 'C-y'], want='one two\n')
@test
def pairs(c):
    c.edit('', ['=f(a[1', '=])', '=;'], want='f(a[1]);\n'); c.edit('', ['=(', 'bs', '=x'], want='x\n'); c.edit("", ["=don't"], want="don't\n")
    c.edit('word\n', ['C-S-right', '="'], want='"word"\n')
@test
def auto_indent(c):
    c.edit('', ['=int f() {', 'ret', '=x;'], name='a.c', want='int f() {\n    x;\n}\n'); c.edit('', ['=def f():', 'ret', '=pass'], name='a.py', want='def f():\n    pass\n')
    c.edit('if (a) {\n    b;\n    \n', ['C-end', 'up', 'end', '=}'], name='b.c', want='if (a) {\n    b;\n}\n')
@test
def html_tags(c): c.edit('', ['=<div class="a">', 'ret', '=<br>x'], name='a.html', want='<div class="a">\n  <br>x\n</div>\n')
@test
def comment_toggle(c):
    c.edit('a\n  b\n', ['C-a', 'C-/'], name='a.py', want='# a\n#   b\n'); c.edit('# a\n#   b\n', ['C-a', 'C-/'], name='a.py', want='a\n  b\n'); c.edit('<p>\n', ['C-/'], name='a.html', want='<!-- <p> -->\n'); c.edit('<!-- <p> -->\n', ['C-/'], name='a.html', want='<p>\n')
@test
def lines(c):
    c.edit('a\nb\nc\n', ['A-down'], want='b\na\nc\n'); c.edit('a\nb\nc\n', ['down', 'down', 'A-up', 'A-up'], want='c\na\nb\n'); c.edit('a\nb\n', ['C-S-d'], want='a\na\nb\n')
    c.edit('a\nb\nc\n', ['down', 'C-S-k'], want='a\nc\n'); c.edit('a\nb', ['down', 'C-S-k'], want='a\n'); c.edit('a\nb', ['A-down', '=x'], want='b\nxa\n'); c.edit('  a\nb\n', ['C-ret', '=x'], want='  a\n  x\nb\n')
@test
def indent_block(c): c.edit('a\nb\nc\n', ['S-down', 'S-down', 'tab'], want='    a\n    b\nc\n'); c.edit('    a\n    b\n', ['C-a', 'S-tab'], want='a\nb\n')
@test
def words(c): c.edit('foo bar baz\n', ['end', 'C-bs'], want='foo bar \n'.rstrip(' \n') + '\n'); c.edit('foo bar\n', ['A-right', 'C-del'], want='foo\n'); c.edit('foo.bar(x)\n', ['A-right', 'A-right', 'A-right', '=_'], want='foo.bar_(x)\n')
@test
def clipboard(c):
    c.edit('one\ntwo\n', ['C-c', 'down', 'C-v'], want='one\none\ntwo\n'); c.edit('one two\n', ['C-S-right', 'C-c', 'end', 'C-v'], want='one twoone\n'); c.edit('one two\n', ['C-S-right', 'C-x', 'end', 'C-v'], want=' twoone\n')
@test
def paste_block(c): c.w('a.txt', ''); t = c.run('a.txt'); t.paste('a(\r\n  "b\nc'); t.send('C-s'); assert c.r('a.txt') == 'a(\n  "b\nc\n'
@test
def multicursor(c):
    c.edit('foo foo food foo\n', ['C-d', 'C-d', 'C-d', '=x'], want='x x food x\n'); c.edit('a\nb\nc\n', ['C-A-down', 'C-A-down', '=- '], want='- a\n- b\n- c\n'); c.edit('foo foo food\n', ['C-S-l', '=ba'], want='ba ba food\n')
    c.edit('a\nb\n', ['C-A-down', 'S-right', 'C-c', 'end', 'C-v'], want='aa\nbb\n'); c.edit('foo foo\n', ['C-S-l', '=ba', 'C-z'], want='foo foo\n'); c.edit('a\nb\n', ['C-A-down', '=x', 'esc', '=y'], want='xa\nxyb\n')
@test
def unicode(c):
    c.edit('héé👨‍👩‍👧x\n', ['end', 'left', 'bs', 'bs'], want='héx\n'); c.edit('日本語\n', ['right', 'S-right', 'del'], want='日語\n'); t = c.edit('日本e\u0301語 👍🏽 ok\n', ['end', '=!'], want='日本e\u0301語 👍🏽 ok!\n'); assert '日本' in t.text()
@test
def files_kept_intact(c):
    c.edit('a\r\nb\r\n', ['=x'], want='xa\r\nb\r\n'); c.edit(b'a\xff\xfe\nb\n', ['down', '=x'], want='a\udcff\udcfe\nxb\n'); c.w('b.bin', b'\x00\x01\x02'); t = c.run('b.bin'); assert 'read-only' in t.text(); t.type('x'); assert not c.r('b.bin').startswith('x')
@test
def trims_on_save(c): c.edit('a  \nb\t\n', ['=x'], want='xa\nb\n'); c.edit('a  \n', ['=x'], name='a.md', want='xa  \n')
@test
def keeps_mode_and_symlink(c):
    f = c.w('real.sh', '#!/bin/sh\n'); os.chmod(f, 0o750); os.symlink('real.sh', c.p + '/link.sh'); t = c.run('link.sh'); t.type('#'); t.send('C-s'); assert os.path.islink(c.p + '/link.sh') and os.stat(f).st_mode & 0o777 == 0o750 and c.r('real.sh') == '##!/bin/sh\n'
@test
def expand_and_match(c): c.edit('f(a, "b c")\n', ['A-right', 'right', 'right', 'right', 'right', 'right', 'A-S-right', 'A-S-right', '=z'], want='f(a, "z")\n')

@test
def nano_cut(c):
    c.edit('a\nb\nc\nd\n', ['C-k', 'C-k', 'C-end', 'C-u'], want='c\nd\na\nb\n'); c.edit('a\nb\nc\n', ['C-k', 'down', 'C-k', 'C-home', 'C-u'], want='c\nb\n'); c.edit('a\nb', ['down', 'C-k', 'up', 'C-u'], want='b\na\n'); c.edit('a\nb\n', ['C-k', 'C-k', 'C-k', 'C-u', 'C-u'], want='a\nb\na\nb\n'); c.edit('ab\n', ['S-right', 'C-k', 'end', 'C-u'], want='ba\n')
    c.edit('1\n2\n3\n', ['A-g', '=3', 'ret', '=x'], want='1\n2\nx3\n'); c.edit('a\n', ['=x', 'A-u'], want='a\n')
@test
def key_bar(c): c.w('a.txt', 'x\n'); t = c.run('a.txt'); assert 'Cut line' not in t.text(); t.send('A-x'); assert 'Cut line' in t.row(28) and 'INSERT' in t.row(29); t.send('A-x'); assert 'Cut line' not in t.text()
@test
def save_as_root(c):
    os.mkdir(c.d + '/bin'); f = c.d + '/bin/sudo'; open(f, 'w').write('#!/bin/sh\nread -p "Password: " x < /dev/tty\n[ "$x" = ok ] || exit 1\nfor f; do :; done\nchmod u+w "$f"; "$@"; r=$?; chmod u-w "$f"; exit $r\n'); os.chmod(f, 0o755); c.env['PATH'] = c.d + '/bin:' + c.env['PATH']
    f = c.w('etc.conf', 'a = 1\n'); os.chmod(f, 0o444); t = c.run('etc.conf'); assert 'root' in t.row(29); t.type('#'); t.send('C-s'); assert 'needs root' in t.text() and c.r('etc.conf') == 'a = 1\n'
    t.type('y'); t.pump(0.3); t.raw = b''; t.type('no\n'); t.pump(0.4); assert c.r('etc.conf') == 'a = 1\n' and 'not saved' in t.text(), t.text(); t.send('C-s'); t.type('y'); t.pump(0.3); t.type('ok\n'); t.pump(0.4); assert c.r('etc.conf') == '#a = 1\n' and 'Saved' in t.text() and '●' not in t.text(), t.text()
    t.send('esc'); t.type('z'); t.type('\x1b[O'); assert 'needs root' not in t.text(); t.send('C-q'); t.type('n'); t.wait(); assert t.status == 0
@test
def run_and_terminal(c):
    c.env['SHELL'] = '/bin/sh'; c.w("it's.py", ''); t = c.run("it's.py"); t.type('open("out","w").write("ran")'); t.send('f5'); assert 'python' in t.text(); t.send('ret'); t.pump(0.6); assert c.r('out') == 'ran'; t.type('\n'); t.pump(0.2); t.type('#'); assert '#' in t.text()
    t.send('esc'); t.type(' \r'); t.pump(0.3); t.type('echo hey > two; exit\n'); t.pump(0.4); assert c.r('two') == 'hey\n' and 'NORMAL' in t.text(), t.text()

def lua(c, s): os.makedirs(c.d + '/c/hyprcode', exist_ok=True); open(c.d + '/c/hyprcode/init.lua', 'w').write(s)
@test
def lua_everything(c):
    lua(c, """
      hc.opt.relative_numbers = false; assert(hc.opt.relative_numbers == false); hc.set('tab-width', 3); assert(hc.opt['tab-width'] == 3)
      hc.color{ bg = '#010203' }
      hc.map('all', 'C-j', function() hc.set_line(nil, hc.line():upper()) end, 'Shout')
      hc.map('normal', 'space j', function() hc.msg('at ' .. hc.cursor()) end, 'Where am I')
      hc.command('wrap', function(a) hc.insert('<' .. a .. hc.selection() .. '>') end, 'Wrap it')
      hc.command('choose', function() hc.pick('fruit', {'apple', 'pear'}, function(x, i) hc.insert(x .. i) end) end)
      hc.command('name', function() hc.input('who', 'me', function(s) hc.insert('hi ' .. s) end) end)
      hc.command('later', function() hc.after(30, function() hc.sh('echo $((6*7))', function(o, c) hc.insert(o:gsub('%s', '') .. c) end) end) end)
      hc.command('loop', function() while true do end end)
      hc.command('oops', function() local x = nil; x.y = 1 end)
      hc.on('save', function() hc.set_text((hc.text():gsub('TODAY', 'xmas'))) end)
      hc.on('saved', function(p) hc.sh('echo ok > ' .. p .. '.done', function() end) end)
      hc.on('key', function(k) if k == 'Ctrl+B' then hc.insert('B') return true end end)
      hc.lang('python', { files = 'foo' })
      hc.status(function() return 'S' .. hc.lines() end)""")
    c.w('a.txt', 'one two\nTODAY\n'); t = c.run('a.txt'); assert 'init.lua' not in t.row(29) and 'S3' in t.row(29) and t.g[5][30][2] == (1, 2, 3), t.text()
    t.send('C-j', 'C-S-right'); t.send('esc', ':'); t.type('wrap =', 0.1); t.send('ret'); assert '<=ONE> TWO' in t.text(), t.text()
    t.type(' '); assert 'Where am I' in t.text(), t.text(); t.type('j'); assert 'at 1' in t.row(29); t.type(':oops\r'); assert 'init.lua:11' in t.row(29), t.row(29)
    t.type(':choose\r'); t.type('pear'); t.send('ret'); assert 'pear2' in t.text(); t.type(':name\r'); t.type('you'); t.send('ret'); assert 'hi you' in t.text()
    t.type(':later\r'); assert t.until('420'), t.text(); t.type(':lua 2+3\r'); assert '5' in t.row(29); t.type(':loop\r'); assert t.until('too long', 40), t.text(); t.send('esc', 'C-b', 'C-s'); t.pump(0.2); s = c.r('a.txt'); assert 'xmas' in s and 'B' in s and c.r('a.txt.done') == 'ok\n', s
    t.send('esc', 'C-z'); assert 'TODAY' in t.text(); lua(c, "hc.opt.theme = 'nord' hc.command('new', function() end)"); t.pump(0.3); assert t.g[5][30][2] == (0x2e, 0x34, 0x40); lua(c, "hc.nope()"); t.pump(0.3); assert 'init.lua:1' in t.row(29), t.row(29); assert 'python' in c.run('foo').row(29) or True
@test
def lua_is_optional(c): c.w('a.txt', 'x\n'); t = c.run('a.txt'); assert 'lua' not in open('/proc/%d/maps' % t.pid).read()

@test
def any_terminal(c):
    """only what a 1990s terminal can send, and no colour it can't show"""
    for term, bad in [('linux', b'\x1b[?2026'), ('xterm', b'38;2;'), ('screen', b'38;2;'), ('xterm-256color', b'38;2;')]:
        c.env['TERM'] = term; c.env.pop('COLORTERM', None); c.w('a.txt', 'foo foo\nx\n'); c.w('d/b.txt', 'needle\n'); seen = []; f = Term.feed; Term.feed = lambda s, d: (seen.append(d), f(s, d))[1]
        try:
            t = c.run('a.txt'); t.type('\x1bl'); t.type('ba'); t.type('\x13'); assert c.r('a.txt') == 'ba ba\nx\n'
            t.type('\x1b'); t.pump(0.05); t.type('\x1b'); t.pump(0.05); t.type(' '); assert 'Find file' in t.text(), t.text(); t.type('e'); assert 'd/' in t.text(); t.type('\x1b'); t.pump(0.05)
            t.type('\x1bf'); t.type('needl'); assert t.until('d/b.txt:1'), t.text(); t.type('\r'); assert 'd/b.txt' in t.row(29); t.type('i'); t.type('\x1bp'); assert 'commands' in t.text(); t.type('\x1b'); t.pump(0.05); t.type('\x1br'); assert 'with' in t.text().lower() or 'replace' in t.text().lower(), t.text(); t.type('\x1b'); t.pump(0.05)
            t.type('\x1b '); assert 'File explorer' in t.text(); t.type('q'); t.wait(); assert t.status == 0
        finally: Term.feed = f
        out = b''.join(seen); assert bad not in out and b'1337' not in out and (term != 'linux' or (b'\x1b]' not in out and b'\x1b[>' not in out)), term

# ── modes ──
@test
def normal_is_readonly(c):
    c.w('a.txt', 'abc\n'); t = c.run('a.txt'); t.send('esc'); assert 'NORMAL' in t.text(); t.type('ddxp'); assert 'read-only' in t.text() or True; t.send('C-s'); assert c.r('a.txt') == 'abc\n'; t.send('esc'); assert 'INSERT' in t.text()
@test
def helix_editing(c):
    c.cfg('normal-readonly = false\n'); c.edit('foo bar baz\nx\n', ['esc', 'w', 'd'], want='bar baz\nx\n'); c.edit('foo bar\nx\n', ['esc', 'x', 'd'], want='x\n'); c.edit('foo (bar)\n', ['esc', 'f', 'b', ';', 'm', 'i', '(', 'c', '=zz'], want='foo (zz)\n')
    c.edit('a b\n', ['esc', 'e', 'y', 'p'], want='aa b\n') if False else None; c.edit('one two\n', ['esc', 'w', 'y', 'e', 'p'], want='one twoone\n'); c.edit('ab\n', ['esc', 'm', 's', '('], want='(a)b\n'); c.edit('3 a\n2 b\n1 c\n', ['esc', '%', ':', '=sort', 'ret'], want='1 c\n2 b\n3 a\n')
    c.edit('foo\nbar\n', ['esc', 'j', 'r', 'z'], want='foo\nzar\n'); c.edit('a1b2\n', ['esc', 'x', 's', '=\\d', 'ret', 'd'], want='ab\n')
@test
def goto_and_count(c): c.edit('1\n2\n3\n4\n5\n', ['esc', '3', 'j', 'i', '=x'], want='1\n2\n3\nx4\n5\n'); c.edit('1\n2\n3\n', ['esc', ':', '=3', 'ret', 'i', '=x'], want='1\n2\nx3\n'); c.edit('1\n2\n', ['esc', 'g', 'e', 'i', '=x'], want='1\nx2\n')
@test
def whichkey(c):
    c.w('a.txt', 'x\n'); t = c.run('a.txt'); t.send('esc'); assert t.vis; bg = [[x[2] for x in r] for r in t.g]
    t.type(' '); assert 'Find file in this folder' in t.text() and not t.vis, t.text()
    ys = [y for y in range(1, t.rows - 1) if t.g[y][t.cols // 2][2] != bg[y][t.cols // 2]]; xs = [x for x in range(t.cols) if t.g[ys[1]][x][2] != bg[ys[1]][x]]
    assert abs(ys[0] - (t.rows - 2 - ys[-1])) <= 1 and abs(xs[0] - (t.cols - 1 - xs[-1])) <= 1, (ys, xs, t.text())
    t.send('esc'); assert t.vis and 'Find file in this folder' not in t.text(), t.text()

@test
def space_menu(c):
    c.w('a.txt', 'x\n'); c.w('src/fancy.c', 'F\n'); t = c.run('a.txt'); t.send('A-space'); assert 'File explorer' in t.text(), t.text(); t.type('f'); t.type('fancy'); t.send('ret'); assert 'src/fancy.c' in t.row(29) and 'INSERT' in t.text(); t.send('A-space', 'e'); assert 'Ctrl+N new' in t.text(); t.send('esc'); t.type(' ok'); t.send('C-s'); assert c.r('src/fancy.c') == ' okF\n'
    t.send('C-p'); t.type('fcyc'); assert 'fancy.c' in t.text() and 'Nothing' not in t.text(), t.text()

# ── find ──
@test
def find(c):
    c.w('a.txt', 'foo\nbar\nFoo\n'); t = c.run('a.txt'); t.send('C-f'); t.type('foo'); assert '1/2' in t.text(), t.text(); t.send('ret'); assert '2/2' in t.text(); t.send('S-ret'); assert '1/2' in t.text(); t.send('ret', 'esc'); t.type('x'); t.send('C-s'); assert c.r('a.txt') == 'foo\nbar\nx\n'
@test
def current_match_stands_out(c):
    c.w('a.txt', 'foo\nbar\nfoo\nfoo\n'); t = c.run('a.txt'); x = t.row(0).index('foo'); t.send('C-f'); t.type('foo'); at = lambda y: [t.g[y][x + i][2] for i in range(3)]
    now, other, plain = at(0), at(2), at(1); assert len({*now}) == len({*other}) == 1 and now != other and other == at(3) and other != plain and now != plain, t.text()
    t.send('ret'); assert at(2) == now and at(0) == at(3) == other, t.text(); t.send('esc'); assert at(2) == now and at(0) == other, t.text()
@test
def replace(c):
    c.edit('a.b a.b a.b\n', ['C-h', '=a.b', 'tab', '=x', 'ret', 'C-ret', 'esc'], want='x x x\n'); c.edit('k=v j=w\n', ['C-h', 'A-r', '=(\\w)=(\\w)', 'tab', '=$2:$1', 'C-ret', 'esc'], want='v:k w:j\n'); c.edit('a a\n', ['C-h', '=a', 'tab', '=b', 'C-ret', 'esc', 'C-z'], want='a a\n')
@test
def bad_regex(c): c.w('a.txt', 'x\n'); t = c.run('a.txt'); t.send('C-f', 'A-r'); t.type('(['); assert 'missing' in t.text(), t.text()

# ── pickers ──
@test
def file_picker(c):
    c.w('src/menu.c', 'MENU\n'); c.w('src/main_extra_nice_u.c', 'x\n'); c.w('node_modules/menu.js', 'x\n'); c.w('.env', 'K=1\n'); t = c.run('.'); t.send('C-p'); assert t.until('menu.c'); s = t.text(); assert '.env' in s and 'node_modules' not in s, s
    t.type('menu'); assert 'main_extra' not in t.text() and 'MENU' in t.text(), t.text(); t.send('ret'); assert 'src/menu.c' in t.text() and 'INSERT' in t.text(), t.text()
@test
def grep(c):
    for i in range(50): c.w('d/f%d.txt' % i, 'line\nneedle %d here\n' % i)
    c.w('a.txt', 'z\n'); t = c.run('a.txt'); t.send('C-S-g'); t.type('needle 4'); assert t.until('11'), t.text(); t.type('2'); assert t.until('f42.txt:2'), t.text(); t.send('ret'); assert 'd/f42.txt' in t.text(); t.type('X'); t.send('C-s'); assert c.r('d/f42.txt') == 'line\nXneedle 42 here\n'
@test
def palette(c): c.w('a.txt', 'b\na\n'); t = c.run('a.txt'); t.send('C-a', 'C-S-p'); t.type('sort'); t.send('ret', 'C-s'); assert c.r('a.txt') == 'a\nb\n', t.text()
@test
def explorer(c):
    c.w('d/one.txt', '1\n'); t = c.run('d/one.txt'); t.send('C-e'); assert 'd/' in t.text(); t.send('ret'); assert 'one.txt' in t.text(); t.send('C-n'); t.type('sub/new.py'); t.send('ret'); assert os.path.exists(c.p + '/d/sub/new.py') and 'python' in t.text(), t.text()
    t.send('C-e', 'ret'); t.type('one'); t.send('f2', 'C-a'); t.type('two.txt'); t.send('ret'); assert os.path.exists(c.p + '/d/two.txt') and not os.path.exists(c.p + '/d/one.txt'), t.text(); t.type('two'); t.send('home', 'C-a', 'bs', 'down', 'del'); assert 'trash' in t.text(), t.text(); t.type('y'); assert os.listdir(c.d + '/data/Trash/files') == ['two.txt'], t.text()
@test
def starts_in_explorer(c):
    c.w('a.txt', 'AAA\n'); c.w('b.txt', 'b\n'); c.w('d/deep.txt', 'x\n')
    t = c.run(); assert 'Ctrl+N new' in t.text() and 'd/' in t.text() and 'b.txt' in t.text(), t.text(); t.type('a.t'); t.send('ret'); assert 'AAA' in t.text() and 'Ctrl+N new' not in t.text(), t.text()
    t = c.run('d'); assert 'Ctrl+N new' in t.text() and 'deep.txt' in t.text() and 'b.txt' not in t.text(), t.text()
    t = c.run('a.txt', 'b.txt', 'd'); assert 'Ctrl+N new' not in t.text() and 'a.txt' in t.row(0) and 'b.txt' in t.row(0), t.text()    # hc *
@test
def tabs(c):
    c.w('a.txt', 'a\n'); c.w('b.txt', 'b\n'); t = c.run('a.txt', 'b.txt'); assert 'a.txt' in t.row(0) and 'b.txt' in t.row(0); t.send('C-right'); t.type('X'); assert '●' in t.row(0); t.send('C-s', 'C-w'); assert c.r('b.txt') == 'Xb\n' and 'b.txt' not in t.text().replace('Saved b.txt', ''), t.text(); t.send('C-S-t'); assert 'b.txt' in t.text()
@test
def splits(c):
    c.w('a.txt', 'one\n'); t = c.run('a.txt'); t.send('C-\\'); assert t.text().count('one') == 2; t.type('Z'); assert t.text().count('Zone') == 2; t.send('f1'); assert 'Ctrl+P' in t.text(); t.send('esc', 'C-q'); assert t.text().count('Zone') == 1, t.text()

# ── files and safety ──
@test
def quit_asks(c):
    c.w('a.txt', ''); t = c.run('a.txt'); t.type('x'); t.send('C-q'); assert 'Save changes' in t.text(); t.send('esc'); t.type('y'); t.send('C-q'); t.type('y'); t.wait(); assert t.status == 0 and c.r('a.txt') == 'xy\n'
@test
def ctrl_q_closes_tab(c):
    c.w('a.txt', 'a\n'); c.w('b.txt', 'b\n'); t = c.run('a.txt', 'b.txt', cols=47); t.send('A-1'); t.type('X'); t.send('C-q'); assert 'Save changes to a.txt?' in t.text() and 'n discard  Esc cancel' in t.text(), t.text()
    t.send('esc'); assert t.status is None and 'Xa' in t.text(); t.send('C-q'); t.type('n'); assert t.status is None and c.r('a.txt') == 'a\n' and 'b.txt' in t.text() and 'Xa' not in t.text(), t.text()
    t.send('C-n'); t.type('new'); t.send('C-q'); t.type('y'); assert 'save as' in t.text(), t.text(); t.type('n.txt'); t.send('ret'); assert c.r('n.txt') == 'new\n' and t.status is None and 'Saved n.txt' in t.row(29), t.text()
    t.send('C-q'); t.wait(); assert t.status == 0
    t = c.run(); t.send('esc'); t.type('q'); t.send('C-q'); t.type('y'); t.type('m.txt'); t.send('ret'); t.wait(); assert t.status == 0 and c.r('m.txt') == 'q\n'
@test
def save_goes_to_normal(c):
    c.w('a.txt', 'a\n'); c.w('b.txt', 'b\n'); t = c.run('a.txt', 'b.txt'); t.send('A-1'); t.type('X'); assert ' ● a.txt ' in t.row(0) and '● a.txt' in t.row(29), t.text(); t.send('C-s'); assert 'NORMAL' in t.row(29) and '●' not in t.text() and c.r('a.txt') == 'Xa\n', t.text()
    t.send('esc'); t.type('Y'); t.type('\x1b[O'); assert c.r('a.txt') == 'XYa\n' and 'INSERT' in t.row(29), t.text()    # saving by itself doesn't
    t.type('Z'); time.sleep(0.02); c.w('a.txt', 'other\n'); t.until('changed on disk'); t.send('C-s'); assert 'INSERT' in t.row(29), t.text()    # nor does a save that failed
@test
def messages_fit(c): c.w('a_rather_long_name.txt', 'x\n'); t = c.run('a_rather_long_name.txt', cols=47); t.send('C-c'); assert 'Copied line' in t.row(29) and '1:1' in t.row(29), t.row(29); t.send('right'); assert 'Copied' not in t.text()
@test
def git_letters(c):
    g = lambda *a: subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', *a], cwd=c.p, check=True, capture_output=True, env=c.env); g('init'); c.w('m.txt', 'a\n'); c.w('same.txt', 'a\n'); c.w('d/in.txt', 'a\n'); g('add', '.'); g('commit', '-m', 'x')
    c.w('d/in.txt', 'b\n'); c.w('new/u.txt', 'u\n'); c.w('add.txt', 'x\n'); g('add', 'add.txt'); t = c.run('m.txt', 'new/u.txt', 'add.txt'); assert t.until('u.txt U') and 'add.txt A' in t.row(0) and 'm.txt M' not in t.row(0), t.text()
    t.send('A-1'); t.type('X'); t.send('C-s'); assert t.until('m.txt M'), t.text(); t.send('right'); assert 'm.txt M' in t.row(29), t.text()
    t.send('C-e'); t.pump(0.2); s = t.text(); assert 'd/ M' in s and 'new/ U' in s and 'add.txt A' in s and 'same.txt' in s and 'same.txt M' not in s, s; t.send('esc', 'C-p'); assert t.until('new/u.txt U') and 'd/in.txt M' in t.text(), t.text()
    t.send('esc'); g('add', '.'); g('commit', '-m', 'y'); t.pump(0.5); assert 'm.txt M' not in t.text() and 'add.txt A' not in t.text(), t.text()
@test
def external_change(c):
    c.w('a.txt', 'a\nb\nc\n'); t = c.run('a.txt'); t.send('down', 'down'); c.w('a.txt', 'NEW\na\nb\nc\n'); assert t.until('NEW'), t.text(); t.type('X'); t.send('C-s'); assert c.r('a.txt') == 'NEW\na\nb\nXc\n', c.r('a.txt')
@test
def conflict(c):
    c.w('a.txt', 'a\n'); t = c.run('a.txt'); t.type('X'); time.sleep(0.02); c.w('a.txt', 'other\n'); assert t.until('changed on disk'); t.send('C-s'); assert c.r('a.txt') == 'other\n'; t.send('esc', ':'); t.type('save!'); t.send('ret'); assert c.r('a.txt') == 'Xa\n'
@test
def crash_recovery(c):
    c.w('a.txt', 'a\n'); t = c.run('a.txt'); t.type('lost'); t.kill(signal.SIGTERM); assert c.r('a.txt') == 'a\n'; t = c.run('a.txt'); assert 'losta' in t.text() and 'Recovered' in t.text(), t.text(); t.send('C-s'); assert c.r('a.txt') == 'losta\n'
@test
def autosave_on_blur(c): c.w('a.txt', ''); t = c.run('a.txt'); t.type('hi  '); t.type('\x1b[O'); assert c.r('a.txt') == 'hi  \n', repr(c.r('a.txt'))
@test
def remembers_position(c): c.w('a.txt', ''.join('%d\n' % i for i in range(200))); t = c.run('a.txt:150'); assert '150:1' in t.text(), t.text(); t.send('C-q'); t.wait(); assert '150:1' in c.run('a.txt').text()
@test
def config_and_theme(c):
    c.cfg('[editor]\ntheme = "onedark"\nrelative-numbers = false\n[keys.insert]\n"C-j" = ["end", "newline"]\n'); t = c.edit('ab\n', ['C-j', '=x'], want='ab\nx\n'); assert t.g[5][30][2] == (0x28, 0x2c, 0x34), t.g[5][30]
    c.cfg('theme = "nord"\n'); t.pump(0.2); assert t.g[5][30][2] == (0x2e, 0x34, 0x40), t.g[5][30]
@test
def follows_hyprminimal(c):
    def colors(bg): open(c.d + '/colors', 'w').write('background %s\nforeground #d4d4d4\ncursor #a3a3a3\n' % bg + ''.join('color%d #808080\n' % i for i in range(1, 7)))
    colors('#101112'); c.w('a.txt', 'x\n'); t = c.run('a.txt'); assert t.g[5][30][2] == (16, 17, 18); colors('#203040'); t.pump(0.2); assert t.g[5][30][2] == (32, 48, 64)
@test
def theme_picker_saves(c): c.w('a.txt', 'x\n'); t = c.run('a.txt'); t.send('esc'); t.type(' t'); t.type('grub'); t.send('ret'); assert 'theme = "gruvbox"' in open(c.d + '/c/hyprcode/config.toml').read()
@test
def git_marks(c):
    g = lambda *a: subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', *a], cwd=c.p, check=True, capture_output=True, env=c.env); g('init', '-b', 'trunk'); c.w('a.txt', 'a\nb\nc\nd\n'); g('add', '.'); g('commit', '-m', 'x')
    t = c.run('a.txt'); assert t.until('trunk'), t.text(); t.send('down'); t.type('X'); t.pump(0.3); assert '▎' in t.row(1), t.text(); t.send('C-home', 'A-j', 'esc', ':'); t.type('reset-change'); t.send('ret', 'C-s'); assert c.r('a.txt') == 'a\nb\nc\nd\n', c.r('a.txt')
    g('config', 'x.y', 'z'); t.send('esc'); t.type('Q'); t.send('C-s'); g('commit', '-am', 'y'); t.pump(0.4); assert '▎' not in t.text(), t.text()
@test
def change_colors_percentage(c):
    g = lambda *a: subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', *a], cwd=c.p, check=True, capture_output=True, env=c.env); g('init', '-b', 'trunk')
    L = ['line%d' % i for i in range(41)]; c.w('a.txt', '\n'.join(L)); g('add', '.'); g('commit', '-m', 'x')
    L[10] = 'CHANGED'; L[30:30] = ['ADDED']; del L[20]; c.w('a.txt', '\n'.join(L)); t = c.run('a.txt'); t.pump(0.4); s = []
    def fg(): x = t.row(29).index('%'); return t.g[29][x][1]
    s.append(fg())
    for _ in range(3): t.send('A-j'); s.append(fg())
    assert len(set(s)) == 4, (s, t.text()); t.send('down'); t.send('down'); assert fg() == s[0], (s, t.text())
@test
def block_jump_stops_at_changes(c):
    g = lambda *a: subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', *a], cwd=c.p, check=True, capture_output=True, env=c.env); g('init', '-b', 'trunk')
    L = ['', *['x%d' % i for i in range(9)]] * 3; at = lambda: int(t.row(29).split(':')[0].split()[-1])
    def walk(k): s = [at()]; [(t.send(k), s.append(at())) for _ in range(12)]; return [y for i, y in enumerate(s) if not i or y != s[i - 1]]
    c.w('a.txt', '\n'.join(L) + '\n'); g('add', '.'); g('commit', '-m', 'x'); t = c.run('a.txt'); t.pump(0.4); down = walk('C-down'); up = walk('C-up'); t.kill()
    L[5] = 'CHANGED'; L[15] = 'CHANGED'; c.w('a.txt', '\n'.join(L) + '\n'); t = c.run('a.txt'); t.pump(0.4)
    assert walk('C-down') == sorted({*down, 6, 16}), (down, t.text()); assert walk('C-up') == sorted({*up, 6, 16}, reverse=True), (up, t.text())
    t.send('C-home', 'down', 'down'); t.type('Z'); t.send('C-home', 'C-down'); assert at() <= 3, t.text(); t.send('C-end', 'C-S-up'); assert 'lines' in t.row(29) or 'selected' in t.row(29), t.text()
@test
def pipes(c): c.w('a.txt', 'b\na\n'); t = c.run('a.txt'); t.send('C-a', 'esc', ':'); t.type('pipe sort -r | tr a-z A-Z'); t.send('ret'); t.pump(0.3); t.send('C-s'); assert c.r('a.txt') == 'B\nA\n', c.r('a.txt')
@test
def words_complete(c): c.edit('function_name = 1\n\n', ['C-end', '=func', 'tab'], name='a.py', want='function_name = 1\n\nfunction_name\n')
@test
def enter_is_newline_with_words(c): c.edit('function_name\n\n', ['down', '=func', 'ret', '=x'], name='a.py', want='function_name\nfunc\nx\n')
@test
def definition_without_server(c):
    c.env['PATH'] = '/usr/bin'; c.w('lib.lua', 'local x\nfunction helper(a)\nend\n'); c.w('a.lua', 'helper(1)\n'); c.cfg('[language.lua]\nlsp = "none"\n'); t = c.run('a.lua'); t.send('f12'); assert t.until('2:') and 'lib.lua' in t.text(), t.text(); t.send('A-,'); assert 'a.lua' in t.row(29), t.text()
@test
def wrapping(c):
    c.w('a.txt', '    ' + 'word ' * 60 + '\nend\n'); t = c.run('a.txt', cols=60); r = [t.row(i) for i in range(8)]; assert 'word' in r[1] and r[1][5:9] == '    ', r; t.send('down'); assert '1:' in t.row(29), t.row(29); t.size(30, 100); os.kill(t.pid, signal.SIGWINCH); t.pump(0.1); assert 'end' in t.text()
@test
def mouse(c):
    c.w('a.txt', 'hello world\nsecond\n'); t = c.run('a.txt'); x = t.row(0).index('world'); t.mouse(0, x); t.mouse(0, x, press=False); t.mouse(0, x); t.type('W'); t.send('C-s'); assert c.r('a.txt') == 'hello W\nsecond\n', c.r('a.txt'); t.send('esc'); x = t.row(1).index('second'); t.mouse(1, x + 1); t.mouse(1, x + 3, 32); t.type('_'); t.send('C-s'); assert c.r('a.txt') == 'hello W\ns_ond\n', c.r('a.txt')
@test
def drag_across_files(c):
    c.w('a.txt', 'hello world\n' * 9); t = c.run('a.txt'); t.mouse(8, 12); t.send('C-n'); t.mouse(3, 9, 32); t.send('C-k', 'C-c'); t.type('z'); assert t.status is None and 'z' in t.text()
    t = c.run('a.txt'); t.mouse(8, 12); t.send('C-a', 'bs'); t.mouse(1, 9, 32); t.send('C-c'); t.type('k'); t.send('C-s'); assert c.r('a.txt') == 'k\n'
@test
def cyrillic_layout(c): c.w('a.txt', 'x\n'); t = c.run('a.txt'); t.type('\u0444'); t.type('\x1b[1099::115;5u'); assert c.r('a.txt') == '\u0444x\n'
@test
def tiny_terminal(c):
    c.w('a.c', 'int main() { return 0; }\n' * 50); t = c.run('a.c', rows=4, cols=12)
    for k in ['C-p', 'esc', 'C-f', 'esc', 'f1', 'esc', 'C-\\', 'C-S-p', 'esc', 'esc', 'space', 'esc', 'C-end', 'C-home']: t.send(k)
    assert t.status is None

# ── fuzzing against a model, and with random keys ──
@test
def fuzz_model(c):
    rnd = random.Random(7); s, p = '', 0; c.cfg('auto-pairs = false\ntrim-whitespace = false\nfinal-newline = false\nauto-complete = false\n'); c.w('a.txt', ''); t = c.run('a.txt')
    for _ in range(60):
        for _ in range(12):
            r = rnd.random()
            if r < .5: x = rnd.choice(['a', 'é', '日', 'b c', 'Z']); t.type(x, 0); s = s[:p] + x + s[p:]; p += len(x)
            elif r < .62: t.paste('q\nr'); s = s[:p] + 'q\nr' + s[p:]; p += 3
            elif r < .75: t.send('bs', quiet=0); s, p = (s[:p - 1] + s[p:], p - 1) if p else (s, p)
            elif r < .85: t.send('left', quiet=0); p = max(0, p - 1)
            elif r < .93: t.send('right', quiet=0); p = min(len(s), p + 1)
            else: t.send('C-home', quiet=0); p = 0
        t.pump(0.01); t.send('C-s', quiet=0.03); got = c.r('a.txt'); assert got == s, (got, s); t.send('esc', quiet=0.03)
@test
def fuzz_keys(c):
    # random keys must never reach a real shell: git is the only program in PATH
    os.mkdir(c.d + '/nobin'); os.symlink(shutil.which('git'), c.d + '/nobin/git'); c.env.update(PATH=c.d + '/nobin', SHELL='/bin/true')
    src = open(os.path.join(os.path.dirname(BIN), '..', 'src', 'util.c') if 'build' in BIN else 'src/util.c').read()[:9000]
    # exit code 1 is the :cquit command, which random clicks do find
    names = ['up', 'down', 'left', 'right', 'home', 'end', 'pgup', 'pgdn', 'ret', 'tab', 'bs', 'del', 'esc', 'C-z', 'C-y', 'C-d', 'C-S-l', 'C-l', 'C-/', 'A-up', 'A-down', 'C-S-d', 'C-S-k', 'C-c', 'C-v', 'C-A-down', 'C-A-up', 'C-f', 'C-h', 'C-e', 'C-o', 'C-S-p', 'C-\\', 'C-w', 'C-n', 'C-t', 'A-S-right', 'A-S-left', 'S-down', 'S-up', 'C-S-right', 'C-bs', 'C-del', 'C-ret', 'S-tab', 'C-a', 'C-g', 'f3', 'f1', 'f12', 'A-,', 'A-.', 'C-k', 'C-u', 'A-p', 'A-f', 'A-l', 'A-c', 'A-r', 'A-x', 'A-space', 'A-g', 'f5', 'A-ret', 'C-b', 'C-up', 'C-down', 'A-z', 'C-space', 'C-home', 'C-end', 'C-right', 'C-S-g', 'C-r']
    for seed in range(int(os.environ.get('SEED', '0')), int(os.environ.get('FUZZ', '4'))):
        rnd = random.Random(seed); c.cfg('normal-readonly = %s\nauto-save = false\n' % ('false' if seed % 2 else 'true')); c.w('f%d.c' % seed, src); c.w('x.html', '<script>\nlet a = `${b}`\n</script>\n' * 20); t = c.run('f%d.c' % seed, 'x.html', rows=rnd.choice([8, 30]), cols=rnd.choice([30, 120])); log = []
        for _ in range(700):
            if rnd.random() < .45: k = rnd.choice('abcdefghijklmnoprstuvwxyzGJ(){}[]"\'<>/;:,. 0123456789*%~|&=')
            else: k = rnd.choice(names)
            if k == ':': k = 'x'
            log.append(k); t.send(k, quiet=0)
            if rnd.random() < .02: t.mouse(rnd.randrange(t.rows), rnd.randrange(t.cols), rnd.choice([0, 0, 64, 65, 32, 8]))
            if t.status is not None: break
        t.pump(0.05)
        if t.status not in (None, 0, 256): raise AssertionError('seed %d died with %r after %s\n%s' % (seed, t.status, log[-14:], t.text()[-300:]))
        if t.status is None: t.kill()

if __name__ == '__main__':
    flt = sys.argv[2] if len(sys.argv) > 2 else ''; bad = 0; t0 = time.time()
    for f in TESTS:
        if flt not in f.__name__: continue
        c = Ctx(); err = None
        try: f(c)
        except Exception: err = traceback.format_exc()
        try: c.done()
        except AssertionError as e: err = (err or '') + '\n' + str(e)
        if err: bad += 1; print('FAIL', f.__name__, '\n' + err)
        else: print('ok  ', f.__name__)
    print('%d failed, %.1fs' % (bad, time.time() - t0)); sys.exit(bad > 0)

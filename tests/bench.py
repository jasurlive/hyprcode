#!/usr/bin/env python3
"""Compares editors: bench.py FILE MARKER EDITOR... ; MARKER is text visible on the first screen"""
import fcntl, os, pty, re, select, statistics, struct, sys, termios, time
def rd(p, f):
    try: return open('/proc/%d/%s' % (p, f)).read()
    except OSError: return ''
def cpu(p): a = rd(p, 'stat').rsplit(')', 1)[1].split(); return (int(a[11]) + int(a[12])) * 1000 / os.sysconf('SC_CLK_TCK')
def drain(fd, quiet):
    b = b''
    while select.select([fd], [], [], quiet)[0]:
        d = os.read(fd, 1 << 20)
        if not d: break
        b += d
        if b'\x1b[c' in d: os.write(fd, b'\x1b[?0u\x1b[?62c')
    return b
def once(ed, f, mark, full):
    pid, fd = pty.fork()
    if not pid: os.environ.update(TERM='xterm-256color', COLORTERM='truecolor'); os.execvp(ed, [ed, f])
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', 50, 160, 0, 0)); t = time.perf_counter(); b = b''
    while mark not in b:
        if not select.select([fd], [], [], 20)[0]: raise SystemExit('%s: no marker' % ed)
        d = os.read(fd, 1 << 20); b += d
        if b'\x1b[c' in d: os.write(fd, b'\x1b[?0u\x1b[?62c')
    r = {'start ms': (time.perf_counter() - t) * 1000}
    if full:
        drain(fd, 1.0); mem = lambda: int(re.search(r'^Pss:\s+(\d+)', rd(pid, 'smaps_rollup'), re.M).group(1)) / 1024
        r['memory MB'] = mem(); c = cpu(pid); w = int(re.search(r'^voluntary_ctxt_switches:\s+(\d+)', rd(pid, 'status'), re.M).group(1)); time.sleep(5)
        r['idle CPU ms/5s'] = cpu(pid) - c; r['idle wakeups/5s'] = int(re.search(r'^voluntary_ctxt_switches:\s+(\d+)', rd(pid, 'status'), re.M).group(1)) - w
        if 'hyprcode' not in ed: os.write(fd, b'i'); drain(fd, .2)
        lat = []; n = 0
        for i in range(150):
            t = time.perf_counter(); os.write(fd, b'xy z'[i % 4:i % 4 + 1]); select.select([fd], [], [], 5); lat.append((time.perf_counter() - t) * 1e6); n += len(drain(fd, .012))
        r['key to screen us'] = statistics.median(lat); r['worst key us'] = sorted(lat)[-3]; r['bytes per key'] = n / 150; r['memory after MB'] = mem()
    os.kill(pid, 9); os.waitpid(pid, 0); os.close(fd); return r
f, mark, eds = sys.argv[1], sys.argv[2].encode(), sys.argv[3:]
rows = {}
for e in eds: s = [once(e, f, mark, False)['start ms'] for _ in range(10)]; r = once(e, f, mark, True); r['start ms'] = statistics.median(s); rows[e] = r
print('%-18s' % os.path.basename(f) + ''.join('%14s' % os.path.basename(e) for e in eds))
for k in rows[eds[0]]: print('%-18s' % k + ''.join('%14.1f' % rows[e][k] for e in eds))

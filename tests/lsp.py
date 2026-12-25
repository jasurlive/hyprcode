#!/usr/bin/env python3
"""Tests against real language servers. usage: lsp.py BINARY FOLDER_WITH_node_modules"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run
from vt import Term
run.BIN = os.path.abspath(sys.argv[1]); NM = os.path.abspath(sys.argv[2]) + '/node_modules/.bin'

def ctx(): c = run.Ctx(); c.env['PATH'] = NM + ':' + os.environ['PATH']; return c
def ok(cond, what, t): print('ok  ' if cond else 'FAIL', what); (not cond) and print(t.text()); return cond

c = ctx()
c.w('pyrightconfig.json', '{}'); c.w('lib.py', 'def greet(name: str, loud: bool = False) -> str:\n    """Say hello politely."""\n    return name\n')
c.w('a.py', 'from lib import greet\n\nx: int = "no"\ngreet("é日", True)\n'); t = c.run('a.py', cols=140)
ok(t.until('not assignable', 25), 'python: diagnostics', t)
t.send('down', 'down', 'down'); t.send('A-d'); ok(t.until('Say hello', 10), 'python: hover', t)
t.send('esc', 'f12') if 'INSERT' not in t.row(29) else t.send('f12'); ok(t.until('return name', 10) and 'lib.py' in t.row(29), 'python: definition', t); t.send('A-,'); ok('a.py' in t.row(29), 'python: jump back', t)
t.send('S-f12'); ok(t.until('usages', 10), 'python: usages list', t); t.send('esc')
t.send('C-end'); t.type('gre'); ok(t.until('function', 10), 'python: completion', t); t.send('tab'); t.type('('); ok(t.until('loud: bool', 10), 'python: signature', t); t.send('esc') ; t.type('"a"'); t.send('C-s'); ok('greet("a")' in c.r('a.py'), 'python: completed text ' + repr(c.r('a.py')[-14:]), t)
t.send('C-home', 'end', 'left'); t.send('f2'); t.type('hail'); t.send('ret'); ok(t.until('Renamed in 2', 10), 'python: rename across files', t); t.send('esc') ; t.send('esc') if 'NORMAL' in t.row(29) else 0
t.send('C-S-p'); t.type('save-all'); t.send('ret'); ok('def hail' in c.r('lib.py') and 'import hail' in c.r('a.py') and 'hail("é日"' in c.r('a.py'), 'python: files renamed', t)
t.send('C-t'); ok(t.until('symbols', 5), 'python: symbols', t); t.send('esc'); t.send('C-q'); t.wait(); ok(t.status == 0, 'clean exit', t); c.done()

c = ctx(); c.w('tsconfig.json', '{"compilerOptions":{"strict":true}}'); c.w('m.ts', 'export function compute(alpha: number, beta: number) { return alpha + beta }\n'); c.w('a.ts', 'const obj = {title: "x", total: 1}\nfunction  f( a:number ){return a}\nf(2)\n\n'); t = c.run('a.ts', cols=140)
ok(t.until('a: ', 25) or 'a:' in t.row(2), 'ts: inlay hints', t); t.send('C-end'); t.type('obj.'); ok(t.until('total', 15), 'ts: member completion', t); t.type('ti'); t.send('ret'); t.send('C-s'); ok(c.r('a.ts').endswith('obj.title\n'), 'ts: member accepted ' + repr(c.r('a.ts')[-14:]), t)
t.send('ret'); t.type('compu'); ok(t.until('compute', 15), 'ts: auto-import offered', t); t.send('tab'); t.pump(1.5); t.send('C-s'); ok('import { compute }' in c.r('a.ts'), 'ts: import added', t)
t.send('A-S-f'); ok(t.until('Formatted', 10) and 'function f(a' in t.text(), 'ts: format', t)
t.send('ret'); t.type('missingThing'); t.pump(1.5); t.send('C-.'); ok(t.until('quick fixes', 10), 'ts: quick fixes', t); t.send('ret'); t.pump(0.5); ok('missingThing()' in t.text() or 'missingThing' in t.text(), 'ts: quick fix applied', t); t.kill(); c.done()

c = ctx(); c.w('a.css', 'a { col }\n'); t = c.run('a.css'); t.send('A-right', 'A-right', 'A-right'); time.sleep(4); t.pump(); t.send('C-space'); ok(t.until('column', 10), 'css: completion', t); t.kill(); c.done()
c = ctx(); c.w('a.html', '<body>\n\n</body>\n'); t = c.run('a.html'); time.sleep(4); t.send('down'); t.type('<di'); ok(t.until('div', 10), 'html: completion', t); t.kill(); c.done()
c = ctx(); c.w('a.css', 'a {  }\n'); t = c.run('a.css'); time.sleep(4); t.send('end', 'left', 'left'); t.type('colo'); ok(t.until('color', 10), 'css: typing', t); t.send('tab'); t.type('red'); t.send('C-s'); ok('color: red' in c.r('a.css'), 'css: snippet accepted ' + repr(c.r('a.css')), t); t.kill(); c.done()

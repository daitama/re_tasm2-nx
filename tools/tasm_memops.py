#!/usr/bin/env python3
"""tasm2-nx (2026-12-13): the calls of app/src/cpu/tasm_memops.cpp (which says what and why) at the head of the game's
memcpy (sub_823DDA70) and memset (sub_823DB0C0), in the generated functions, in their machine copies and in the copies
inside another function's copy.

  python tools/tasm_memops.py --gen app/generated --guard | --restore
One of the last steps of post_codegen.py (--restore one of the first). Every added line ends in the mark."""
import argparse
import glob
import os
import re
import sys

from tasm_job_queue import edit

MARK = ' // tasm2-nx memops\n'
NAMES = {'823DDA70': 'TasmMemcpy', '823DB0C0': 'TasmMemset'}
ARGS = '(uint8_t*, uint32_t, uint32_t, uint32_t);'


def strip(t):
    return ''.join(l for l in t.splitlines(True) if not l.endswith(MARK))


def call(name, reg, declare):
    fn = NAMES[name]
    return ('\t{ %sif (%s%s(base, %s3.u32, %s4.u32, %s5.u32)) return; }'
            % ('extern bool %s%s ' % (fn, ARGS) if declare else '', '' if declare else '::', fn, reg, reg, reg)) + MARK


def generated(name):
    anchor = '\tREX_FUNC_PROLOGUE();\n'

    def change(t):
        t = strip(t)
        if t.count(anchor) != 1:
            sys.exit('tasm_memops: sub_%s: its head not found once' % name)
        at = t.index(anchor) + len(anchor)
        return t[:at] + call(name, 'ctx.r', True) + t[at:]
    return change


def copies(gen, guard):
    """The working forms only (f_): the logged ones (o_) are the guard build's reference."""
    total = 0
    for path in sorted(glob.glob(os.path.join(gen, 'hot', 'n_*.h'))):
        with open(path, encoding='utf-8', newline='') as f:
            old = f.read()
        new = strip(old)
        used = []
        for name in NAMES if guard else ():
            for m in reversed(list(re.finditer(r'static (?:inline )?void f_sub_%s\(([^\n]*)\) \{\n' % name, new))):
                given = 'PPCRegister& l_r3' in m[1]
                if given and not all('PPCRegister& l_r%d' % i in m[1] for i in (3, 4, 5)):
                    sys.exit('tasm_memops: %s: sub_%s takes its registers another way' % (path, name))
                new = new[:m.end()] + call(name, 'l_r' if given else 'ctx.r', False) + new[m.end():]
                used.append(name)
        if used:
            at = new.index('namespace banjo::hot::n_')
            new = new[:at] + ''.join('extern "C" bool %s%s%s' % (fn, ARGS, MARK) for fn in NAMES.values()) + new[at:]
            total += len(used)
        if new != old:
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(new)
    if guard:
        print('tasm_memops: %d copies' % total)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--guard', action='store_true')
    mode.add_argument('--restore', action='store_true')
    a = ap.parse_args()
    for name in NAMES:
        edit(a.gen, 'sub_' + name, generated(name) if a.guard else strip)
    copies(a.gen, a.guard)

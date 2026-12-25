#!/usr/bin/env python3
"""tasm2-nx (2026-12-13): the calls of app/src/cpu/tasm_vorbis.cpp (which says what and why) at the head of the sound
decoder's functions, in the generated functions, in their machine copies and in the copies inside another function's copy.

  python tools/tasm_vorbis.py --gen app/generated --guard | --restore
One of the last steps of post_codegen.py (--restore one of the first). Every added line ends in the mark."""
import argparse
import glob
import os
import re
import sys

from tasm_job_queue import edit

MARK = ' // tasm2-nx vorbis\n'
NAMES = ('82354B98', '82354F48', '823550F8', '823543E8')  # the last: a book is read
ARGS = ('(PPCContext&, uint8_t*, int, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t&);')


def strip(t):
    return ''.join(l for l in t.splitlines(True) if not l.endswith(MARK))


def call(name, reg, declare):
    q = '' if declare else '::'
    if name == NAMES[3]:
        return '\t{ %s%sTasmVorbisBook(); }' % ('extern void TasmVorbisBook(); ' if declare else '', q) + MARK
    which = NAMES.index(name)
    n = (2, 5, 6)[which]
    args = ', '.join([reg + '1.u32'] + [reg + '%d.u32' % (3 + i) if i < n else '0' for i in range(6)])
    back = '%s3.u64 = out; ' % reg if which == 0 else ''
    return ('\t{ %suint32_t out = 0; if (%sTasmVorbis(ctx, base, %d, %s, out)) { %sreturn; } }'
            % ('extern bool TasmVorbis%s ' % ARGS if declare else '', q, which, args, back)) + MARK


def generated(name):
    anchor = '\tREX_FUNC_PROLOGUE();\n'

    def change(t):
        t = strip(t)
        if t.count(anchor) != 1:
            sys.exit('tasm_vorbis: sub_%s: its head not found once' % name)
        at = t.index(anchor) + len(anchor)
        return t[:at] + call(name, 'ctx.r', True) + t[at:]
    return change


def copies(gen, guard):
    """The working forms only (f_): the logged ones (o_) are the guard build's reference."""
    for path in sorted(glob.glob(os.path.join(gen, 'hot', 'n_*.h'))):
        with open(path, encoding='utf-8', newline='') as f:
            old = f.read()
        new = strip(old)
        used = []
        for name in NAMES if guard else ():
            m = re.search(r'static (?:inline )?void f_sub_%s\(([^\n]*)\) \{\n' % name, new)
            if not m:
                continue
            given = 'PPCRegister& l_r3' in m[1]
            need = {NAMES[0]: (1, 3, 4), NAMES[1]: (1, 3, 4, 5, 6, 7), NAMES[2]: (1, 3, 4, 5, 6, 7, 8)}.get(name, ())
            if given and not all('PPCRegister& l_r%d' % i in m[1] for i in need):
                sys.exit('tasm_vorbis: %s: sub_%s takes its registers another way' % (path, name))
            new = new[:m.end()] + call(name, 'l_r' if given else 'ctx.r', False) + new[m.end():]
            used.append(name)
        if used:
            at = new.index('namespace banjo::hot::n_')
            new = (new[:at] + 'extern "C" bool TasmVorbis' + ARGS + MARK + 'extern "C" void TasmVorbisBook();' + MARK + new[at:])
        if new != old:
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(new)
            print('%s: %s' % (os.path.basename(path), ', '.join(used) or 'restored'))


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

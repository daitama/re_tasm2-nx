#!/usr/bin/env python3
"""tasm2-nx (2026-12-12, console test 2's profile): the game's two allocators start at the first size bin that can hold the
block asked for.

sub_82130FA8 (the main heap and its small-block heaps) and sub_82144010 (the texture heap) keep their free blocks in 12
lists by size. A block goes into list b when 64 << (b - 1) < size <= 64 << b (the last takes everything larger): written so
in sub_82130258, sub_82131CE8, sub_82144250 and sub_821444D0. The search starts at list floor(log2(size)) - 7, so its first
one or two lists only hold blocks that are too small, and it walks every one of them (a cache miss a block: 9.4 % of Main's
samples in the city). The search from the first list whose blocks can be large enough finds the same block.

  python tools/tasm_heap_bins.py --gen app/generated --guard [--diag] | --restore
--diag: app/src/cpu/tasm_heap_diag.cpp counts and checks every search (a test build). --guard is one of the last steps of
post_codegen.py, --restore one of the first. Every added line ends in the mark."""
import argparse
import glob
import os
import re
import sys

from tasm_job_queue import edit

MARK = ' // tasm2-nx heap bins\n'
# function: the label after the game's own start list, the registers of the size, the list, the heap, the alignment and
# the offset in front of it, and the free block's offsets (next, size, address: 0 = the block's own end of header).
SEARCHES = {
    '82130FA8': ('loc_8213100C:\n', 'r28', 'r29', 'r25', 'r26', 'r30', 0),
    '82144010': ('loc_82144074:\n', 'r27', 'r29', 'r24', 'r26', 'r30', 1),
}


def strip(t):
    return ''.join(l for l in t.splitlines(True) if not l.endswith(MARK))


def line(name, declare, diag):
    _, size, at, heap, align, front, kind = SEARCHES[name]
    s, b = size + '.u32', at
    first = '(26u - uint32_t(__builtin_clz((%s - uint32_t(%s != 0)) | 63u)))' % (s, s)
    out = '\t%s.u64 = std::max<uint32_t>(%s.u32, std::min<uint32_t>(%s, 11u));' % (b, b, first) + MARK
    if diag:
        out = ('\t%sTasmHeapDiag(base, %s, %s, %s.u32, %s, %s, %d);' % (
            'extern void TasmHeapDiag(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, int); ' if declare else '::',
            heap + '.u32', s, b, align + '.u32', front + '.u32', kind)) + MARK + out
    return out


def put(t, name, declare, diag, where):
    label, size, at, heap = SEARCHES[name][:4]
    # The registers as the function's own C++ locals (not the context's): written so right in front of the label.
    for r in (size, at, heap):
        if not re.search(r'^\tPPCRegister %s\{\};' % r, t, re.M):
            sys.exit('tasm_heap_bins: %s: sub_%s does not hold %s in a local' % (where, name, r))
    if '\t%s.s64 = 11;\n' % at not in t[:t.find(label)][-120:]:
        sys.exit('tasm_heap_bins: %s: sub_%s: the start list is not %s' % (where, name, at))
    if t.count(label) != 1:
        sys.exit('tasm_heap_bins: %s: the start list of sub_%s not found once' % (where, name))
    return t.replace(label, label + line(name, declare, diag))


def copies(gen, guard, diag):
    """The running forms only (f_): the o_ ones are the guard build's reference."""
    for path in sorted(glob.glob(os.path.join(gen, 'hot', 'n_*.h'))):
        with open(path, encoding='utf-8', newline='') as f:
            old = f.read()
        new = strip(old)
        used = []
        for name in SEARCHES if guard else ():
            head = new.find(' f_sub_%s(' % name)
            while head >= 0 and not new[head:new.index('\n', head)].endswith('{'):
                head = new.find(' f_sub_%s(' % name, head + 1)
            if head < 0:
                continue
            end = new.index('\n}\n', head)
            new = new[:head] + put(new[head:end], name, False, diag, path) + new[end:]
            used.append(name)
        if used and diag:
            at = new.index('namespace banjo::hot::n_')
            new = (new[:at] + 'extern "C" void TasmHeapDiag(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, int);' +
                   MARK + new[at:])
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
    ap.add_argument('--diag', action='store_true')
    a = ap.parse_args()
    for n in SEARCHES:
        edit(a.gen, 'sub_' + n, (lambda t, n=n: put(strip(t), n, True, a.diag, 'the generated code')) if a.guard else strip)
    copies(a.gen, a.guard, a.diag)

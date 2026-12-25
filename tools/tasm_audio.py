#!/usr/bin/env python3
"""tasm2-nx (2026-12-13): the native sample loop of Wwise's peak limiter (app/src/cpu/tasm_audio.cpp says what it does) in
sub_8226D430, in front of the game's loop over one run of samples, in the generated function and its machine copy; and
the reverb's in sub_822C4EB8, all its steps but the last, which the game's own loop does.

  python tools/tasm_audio.py --gen app/generated --guard [--diag] | --restore
--diag: every run by the native on copies and by the game's loop, compared (a test build). Every added line ends in the
mark. One of the last steps of post_codegen.py (--restore one of the first)."""
import argparse
import glob
import os
import re
import sys

from tasm_job_queue import edit

MARK = ' // tasm2-nx audio\n'
ARGS = ('(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t*, uint32_t, double*, float*, float*, const float*, const float*, '
        'const float*, const float*, const float*, bool);')
CHECK_ARGS = '(uint8_t*, uint32_t, double, const float*, const float*);'
LOOP = '\tctr.u64 = r11.u64;\nloc_8226D730:\n'
END = 'loc_8226D7C0:\n'


def strip(t):
    return ''.join(l for l in t.splitlines(True) if not l.endswith(MARK))


def put(t, declare, diag, where):
    # The comments of the generated form sit between the statements.
    m = re.search(r'\tctr\.u64 = r11\.u64;\n(?:\t//[^\n]*\n)*loc_8226D730:\n', t)
    if not m or t.count('loc_8226D730:\n') != 1 or t.count(END) != 1:
        sys.exit('tasm_audio: %s: the limiter\'s loop not found' % where)
    loop = t[m.end():t.index(END)]

    def name(rx, what):
        got = set(re.findall(rx, loop))
        if len(got) != 1:
            sys.exit('tasm_audio: %s: %s is %s' % (where, what, sorted(got)))
        return got.pop()
    r5 = name(r'fb11\.u32 = REX_LOAD_D_U32\((\w+(?:\.r\d+)?)\.u32, 0\);', 'the sample')
    r6 = name(r'REX_LOAD_D_F64ANY\((\w+(?:\.r\d+)?)\.u32, 0\);', 'the delay')
    r9 = name(r'\t(\S+)\.s64 = \S+\.s64 \+ -1;', 'the samples left')
    r20 = name(re.escape(r9) + r'\.u64 = (\S+)\.u64;', 'the window')
    v12 = name(r'simde_mm_store_ps\((\S+)\.f32, rex::ppc::VMaxFp', 'the target')
    v13 = name(r'simde_mm_mul_ps\(simde_mm_load_ps\((\S+?v13)\.f32\)', 'the gain')
    v125 = name(r'simde_mm_mul_ps\(simde_mm_load_ps\(\S+?v13\.f32\), simde_mm_load_ps\((\S+?)\.f32\)', 'the ratio')
    v124 = name(r'simde_mm_load_ps\((\S*v124)\.f32\)', 'the threshold')
    v126 = name(r'(\S*?v126)\.u8', 'the release').split('*)')[-1]
    v127 = name(r'(\S*?v127)\.u8', 'the attack').split('*)')[-1]
    for local in ('r11', 'f0', 'v62', 'r20'):
        if not re.search(r'^\tPPCV?Register %s\{\};' % local, t, re.M):
            sys.exit('tasm_audio: %s: no local %s' % (where, local))
    add = ('\t{ %sif (%sTasmLimiter(base, r11.u32, %s.u32, %s.u32, &%s.u32, %s.u32, &f0.f64, %s.f32, %s.f32, v62.f32, %s.f32, '
           '%s.f32, %s.f32, %s.f32, %s)) { %s.s64 += int64_t(r11.u32) * 4; %s.s64 += int64_t(r11.u32) * 4; goto loc_8226D7C0; } }'
           % (('extern bool TasmLimiter%s ' % ARGS) if declare else '', '' if declare else '::', r5, r6, r9, r20, v12, v13,
              v124, v125, v126, v127, 'true' if diag else 'false', r5, r6)) + MARK
    t = t[:m.start()] + add + t[m.start():]
    if diag:
        t = t.replace(END, END + '\t{ %s%sTasmLimiterCheck(base, %s.u32, f0.f64, %s.f32, %s.f32); }' % (
            ('extern void TasmLimiterCheck%s ' % CHECK_ARGS) if declare else '', '' if declare else '::', r9, v12, v13) + MARK)
    return t


REVERB = ('extern "C" uint32_t TasmReverb(uint8_t*, uint32_t, const uint32_t*, float*, const float*, const float*, const float*);',
          'extern "C" void TasmReverbTry(uint8_t*, uint32_t, const uint32_t*, const float*, const float*, const float*, const float*);',
          'extern "C" void TasmReverbCheck(uint8_t*);')


def put_reverb(t, declare, diag, where):
    label, back = 'loc_822C5148:\n', '\tif (ctr.u32 != 0) goto loc_822C5148;\n'
    if t.count(label) != 1 or t.count(back) != 1:
        sys.exit('tasm_audio: %s: the reverb\'s loop not found' % where)
    loop = t[t.index(label):t.index(back)]

    def reg(n):
        got = set(re.findall(r'(?<![\w.])((?:ll?_|ctx\.)?%s)(?=\.(?:u32|f32|u8)\b)' % n, loop))
        if len(got) != 1:
            sys.exit('tasm_audio: %s: %s is %s' % (where, n, sorted(got)))
        return got.pop()
    r = {n: reg(n) for n in ('r4', 'r5', 'r6', 'r7', 'r8', 'r9', 'r10', 'r27', 'r28', 'r29', 'r30', 'r31', 'v0', 'v8', 'v13', 'v63')}
    for n in ('r27', 'r28', 'r29', 'r30', 'r31', 'v63'):
        if not re.search(r'^\tPPCV?Register %s\{\};' % n, t, re.M):
            sys.exit('tasm_audio: %s: no local %s' % (where, n))
    at = ', '.join(r[n] + '.u32' for n in ('r10', 'r9', 'r8', 'r28', 'r4', 'r7', 'r31', 'r6', 'r30', 'r5', 'r29', 'r27'))
    call = '(base, ctr.u32, at, %(v13)s.f32, %(v0)s.f32, %(v63)s.f32, %(v8)s.f32)' % r
    q = '' if declare else '::'
    here = [d.replace('extern "C" ', 'extern ') + ' ' if declare else '' for d in REVERB]
    if diag:
        add = '\t{ const uint32_t at[12] = {%s}; %s%sTasmReverbTry%s; }' % (at, here[1], q, call) + MARK
        t = t.replace(back, back + '\t{ %s%sTasmReverbCheck(base); }' % (here[2], q) + MARK)
    else:
        steps = ' '.join('%s.s64 += int64_t(n) * 16;' % r[n] for n in ('r10', 'r9', 'r8', 'r28'))
        add = '\t{ const uint32_t at[12] = {%s}; %sconst uint32_t n = %sTasmReverb%s; ctr.u64 -= n; %s }' % (at, here[0], q, call, steps) + MARK
    return t.replace(label, add + label)


def declared(t, at):  # extern "C" is not for a function's inside
    return t[:at] + ''.join(d + MARK for d in REVERB) + t[at:]


def copies(gen, guard, diag):
    for path in sorted(glob.glob(os.path.join(gen, 'hot', 'n_*.h'))):
        with open(path, encoding='utf-8', newline='') as f:
            old = f.read()
        new = strip(old)
        m = re.search(r'^[^\n;]* f_sub_8226D430\([^\n]*\{\n', new, re.M)
        if guard and m:
            end = new.index('\n}\n', m.end())
            new = new[:m.start()] + put(new[m.start():end], False, diag, path) + new[end:]
            at = new.index('namespace banjo::hot::n_')
            new = (new[:at] + 'extern "C" bool TasmLimiter' + ARGS + MARK + 'extern "C" void TasmLimiterCheck' + CHECK_ARGS +
                   MARK + new[at:])
        if guard and 'loc_822C5148:\n' in new:
            parts = re.split(r'(?m)^(?=[^\s#/}][^\n;]*\([^\n]*\{\n)', new)
            new = ''.join(put_reverb(x, False, diag, path) if 'loc_822C5148:\n' in x else x for x in parts)
            new = declared(new, new.index('namespace banjo::hot::n_'))
        if new != old:
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(new)
            print('%s: %s' % (os.path.basename(path), 'written' if guard else 'restored'))


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--guard', action='store_true')
    mode.add_argument('--restore', action='store_true')
    ap.add_argument('--diag', action='store_true')
    a = ap.parse_args()
    edit(a.gen, 'sub_8226D430', (lambda t: put(strip(t), True, a.diag, 'the generated code')) if a.guard else strip)

    def reverb(t):
        return put_reverb(strip(t), True, a.diag, 'the generated code') if a.guard else strip(t)
    edit(a.gen, 'sub_822C4EB8', reverb)
    copies(a.gen, a.guard, a.diag)

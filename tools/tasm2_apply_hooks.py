#!/usr/bin/env python3
"""tasm2-nx (2026-12-09): moves TASM1's Renut hooks (XDK 2.0.21076) to The Amazing Spider-Man 2 (XDK 2.0.21256, D3D9LTCG).

Map: tools/tasm2_hook_map.txt, one line per hook: <TASM1 address> <TASM2 address or -> <kind> | <evidence>
  same   the function's code is TASM1's word for word (branch targets and built addresses aside), or it is the state
         table's record: the handler applies as it is
  hand   found, but link-time code generation changed its arguments: the handler was adapted in the source by hand
  gone   no function of its own here (inlined into its callers, or not linked): compiled out
Every DEADPOOL_RENUT_HOOK(_RAW)(sub_<TASM1>) in app/src/renut_engine/gpu/d3d/hooks is moved or compiled out; `#if 0`
blocks already there are left alone. Run once per map change on a tree with TASM1 addresses (git checkout the hooks first).

  python tools/tasm2_apply_hooks.py [--check]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOOKS = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d', 'hooks')
HOOK = re.compile(r'^\s*DEADPOOL_RENUT_HOOK(_RAW)?\(sub_([0-9A-F]{8})')
NOTE = '// TASM2: TASM1 sub_'


def load_map():
    m = {}
    for line in open(os.path.join(ROOT, 'tools', 'tasm2_hook_map.txt'), encoding='utf-8'):
        if line.strip() and not line.startswith('#'):
            p = line.split('|', 1)[0].split()
            m[p[0]] = (p[1], p[2])
    return m


def body_end(lines, i):
    depth, started = 0, False
    for j in range(i, len(lines)):
        code = re.sub(r'//.*|"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)\'', '', lines[j])
        for ch in code:
            if ch == '{':
                depth, started = depth + 1, True
            elif ch == '}':
                depth -= 1
        if started and depth == 0:
            return j
    raise SystemExit(f'unbalanced RAW hook at line {i + 1}')


def main():
    check = '--check' in sys.argv
    m, left = load_map(), 0
    for fn in sorted(os.listdir(HOOKS)):
        if not fn.endswith('.cpp'):
            continue
        path = os.path.join(HOOKS, fn)
        raw = open(path, 'rb').read().decode('utf-8')
        crlf = '\r\n' in raw
        lines = raw.replace('\r\n', '\n').split('\n')
        out, i, moved, off = [], 0, 0, 0
        while i < len(lines):
            line = lines[i]
            if line.startswith('#if 0'):  # compiled out already: copied as it is
                while not lines[i].startswith('#endif'):
                    out.append(lines[i])
                    i += 1
                out.append(lines[i])
                i += 1
                continue
            h = HOOK.match(line)
            if not h or NOTE in line:
                out.append(line)
                i += 1
                continue
            old = h.group(2)
            if old not in m:
                raise SystemExit(f'{fn}:{i + 1}: sub_{old} is not in the map')
            new, kind = m[old]
            left += 1
            end = body_end(lines, i) if h.group(1) else i
            if kind == 'same':
                block = '\n'.join(lines[i:end + 1]).replace(f'sub_{old}', f'sub_{new}')
                first, _, rest = block.partition('\n')
                out.append(first.rstrip() + f'  {NOTE}{old}' + ('\n' + rest if rest else ''))
                moved += 1
            else:
                out.append(f'#if 0  // tasm2-nx: TASM1 sub_{old} not bound: {kind}, here {new} (tools/tasm2_hook_map.txt)')
                out.extend(lines[i:end + 1])
                out.append('#endif')
                off += 1
            i = end + 1
        text = '\n'.join(out)
        if crlf:
            text = text.replace('\n', '\r\n')
        if not check and text != raw:
            open(path, 'wb').write(text.encode('utf-8'))
        print(f'{fn}: {moved} moved, {off} compiled out')
    if check and left:
        sys.exit(f'{left} hooks still at TASM1 addresses')


if __name__ == '__main__':
    main()

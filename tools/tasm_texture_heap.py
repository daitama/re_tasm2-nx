#!/usr/bin/env python3
"""tasm-nx (2026-12-08, the random console crashes of tests 4, 9 and 10: swinging in the city and in cutscenes).

Their dumps have texture data in the first MB of guest memory (the store cards), so the game had written a texture to a
null pointer: its movable texture heap was full. Two defects of the game's own, both timing dependent:

1. The heap is kept in one piece by a defragmenter. Its copy thread (sub_827864E8) does ResetEvent, then Wait, on a manual
   reset event. The thread that asks for a copy (sub_82787AA0's tick) may see the last one done and ask for the next
   before the copy thread got to its ResetEvent: the request is lost and the tick waits for it for ever, so nothing is
   moved again until the game is restarted. Here: a request (done flag 0, set before the event) is taken whether the
   event is still set or not, and a wake without one is not a copy. Also the order the Xbox 360's in-order CPU gave: the
   block is written before the flag (lwsync), the request before its flag (lwsync), the flag read before the rest.
2. When the texture heap and then the main heap have no room, sub_82787570 goes on with a null block and returns the word
   at guest address 0x14 as the texture's memory. Here: the function's own failure return (0). sub_8271E760 copied into a
   null destination when the data was in its buffer (its other path skips it): skipped too. sub_828A9910 (the sharp
   mips of a streamed texture) leaves the texture as it is.

Both say so in the log (app/src/cpu/tasm_texture_heap.cpp), and the heap's state is logged now and then.

3. (2026-12-08, the two crashes of free roam at night) A city tile's medium and high detail need a buffer each from the
   main heap (the loader's sub_82A87370 and sub_82A88308: the tile's +40 and +44). When the heap refused it, Main's
   sub_82A886B0 / sub_82A887B8 left out the tables' making and then read the tables. Here: the buffer is asked for again,
   and without it the tile stays at the detail it has (the low 7 bits of +17: 0 high, 1 medium, 2 low), which the two
   functions that take the detail back (sub_82A87E38 high, sub_82A87B80 medium) look at. Refused requests are logged.

4. (the same crashes) A loader thread picks a city tile to finish (sub_82978ED0) under the lock at manager+688, waits for
   its textures without it, then marks the tile loaded (sub_8297B780 high, sub_8297B558 medium, sub_8297B3D8). Meanwhile
   Main may have taken the tile out of that queue and asked for its unload, which another thread does: all the pointers
   the marking looks at are 0 by then, so it passes, and Main activates a tile whose memory is gone. Here: the tile must
   still be in the queue, and Main (sub_8297F1D8) leaves a detail alone that it has itself asked to unload.

  python tools/tasm_texture_heap.py --gen app/generated --guard | --restore
--guard is one of the last steps of post_codegen.py, --restore one of the first. Every added line ends in the mark."""
import argparse
import sys

from tasm_job_queue import edit

MARK = ' // tasm-nx texture heap\n'


def strip(t):
    return ''.join(l for l in t.splitlines(True) if not l.endswith(MARK))


def put(t, anchor, text, after=False, start=0):
    at = t.find(anchor, start)
    if at < 0 or t.find(anchor, at + 1) >= 0 and not start:
        sys.exit('tasm_texture_heap: not found once: %r' % anchor)
    if after:
        at += len(anchor)
    return t[:at] + ''.join(l + MARK for l in text) + t[at:]


def worker(t):
    wait = '\t// bl 0x8224d448\n\t__imp__sub_8224D448(ctx, base); REX_R1_ASSUMED();\n'
    t = put(t, wait, ['tasm_requested:;'], after=True)
    t = put(t, wait, ['\tREX_GUEST_SYNC(); if (REX_LOAD_D_U8(r31.u32, 33) == 0 && REX_LOAD_D_U32(r31.u32, 28) != 0) goto tasm_requested;'])
    t = put(t, '\t// lwz r11,28(r31)\n',
            ['\tif (REX_LOAD_D_U8(r31.u32, 33) != 0 || REX_LOAD_D_U32(r31.u32, 28) == 0) goto loc_829EB364;', '\tREX_GUEST_LWSYNC();'])
    return put(t, '\t// stb r30,33(r31)\n', ['\tREX_GUEST_LWSYNC();'])


def request(reg, at):
    return lambda t: put(t, '\t// stb %s,145(%s)' % (reg, at), ['\tREX_GUEST_LWSYNC();'])


def allocate(t):
    return put(t, '\nloc_829EBD0C:\n',
               ['\tif (r26.u32 == 0) { extern void TasmHeapFull(uint8_t*, uint32_t, uint32_t, uint32_t); '
                'TasmHeapFull(base, r30.u32, REX_LOAD_D_U32(r1l.u32, 88), r31.u32); goto loc_829EBDE0; }'], after=True)


# tasm2-nx (2026-12-09): TASM2's functions; every field of the texture heap 4 bytes further than in TASM1 (TASM1's in brackets).
# Parts 1 and 2 only: sub_828A9910's counterpart (the sharp mips) changed shape, and the city tiles' functions (parts 3 and
# 4) have no counterpart close enough to patch (docs/tasm2-notes.md).
EDITS = {
    'sub_829EB340': worker,                                                              # [827864E8] the copy thread
    'sub_829EB9A0': lambda t: put(t, '\nloc_829EB9D8:\n', ['\tREX_GUEST_LWSYNC();'], after=True),  # [827872D0]
    'sub_829EB608': request('r11', 'r31'),                                               # [82786D20]
    'sub_829EB490': request('r10', 'r3'),                                                # [82786C38]
    'sub_829EBA50': request('r22', 'r31'),                                               # [82787760]
    'sub_829EC010': lambda t: put(t, '\t// lwz r11,152(r31)\n', [                        # [82787AA0] the tick
        '\t{ extern void TasmHeapTick(uint8_t*, uint32_t); TasmHeapTick(base, r31.u32); }'], start=1),
    'sub_829EBC18': allocate,                                                            # [82787570]
    # tasm2-nx: anchored on the call's comment: its own line differs between trees (__imp__ or direct, KEEP or ASSUMED)
    'sub_82135EA0': lambda t: put(t, '\t// bl 0x823dda70\n', ['\tif (ctx.r3.u32 >= 0x10000u)'], after=True),  # [8271E760]
    'sub_82A2B9A0': lambda t: put(t, '\tREX_LR_READ(r12);\n', [                         # [82708A08]
        '\t{ extern void TasmMainFull(uint8_t*, uint32_t); TasmMainFull(base, ctx.r4.u32); }']),
}

if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--guard', action='store_true')
    mode.add_argument('--restore', action='store_true')
    a = ap.parse_args()
    for name, change in EDITS.items():
        edit(a.gen, name, (lambda t, c=change: c(strip(t))) if a.guard else strip)

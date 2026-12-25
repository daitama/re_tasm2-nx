#!/usr/bin/env python3
"""tasm2-nx (2026-12-13; the user: "Terapkan glyph yang sama agar tidak mengandalkan assets dari WII U lagi"): from
TASM1's tools/tasm_prompts.py (tasm-nx a2b2ec28). app/src/tasm_prompts.bin, the Nintendo button pictures and the texts
without the Xbox's names, for every NRO. It holds no byte of the game nor of its Wii U version: pictures made from
Kenney's Input Prompts (CC0, www.kenney.nl), the words put into the texts, and where they go. The NRO makes the changed
sectors from the player's own files as they are read (app/src/tasm_prompts_core.h has the format). So this file can be
shared, and it is in the repository; it needs making again only when the pictures change.

TASM2's own (docs/tasm2-notes.md, "Glyph Kenney"): three fonts in Main.pkz (the third, Font_Text_GRID_01, has no second
level and six more stick pictures), and Common.pkz's version-2 package with one loading picture for every language, the
Settings > Controls picture and the four 64x64 face buttons.

  python tools/tasm_prompts.py --data ../game/disc/Data --kenney <kenney_input-prompts_1.5.zip> [--out ...] [--preview out]
"""
import argparse
import difflib
import io
import os
import struct
import sys
import zipfile
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

import tasm_patch as T
import wiiu_icons as W  # (only its reader of the Xbox 360 packages and textures here)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPRITE, TEXT = 1, 2
DARK = (26, 28, 32)
FONTS = ('Font_Text_01', 'Font_Title_01', 'Font_Text_GRID_01')
PICTURES = {  # code point -> picture
    0x304: 'button_l', 0x305: 'button_r', 0x306: 'button_zl', 0x307: 'button_zr', 0x308: 'button_minus', 0x309: 'button_plus',
    0x30A: 'dpad', 0x30B: 'dpad_up', 0x30C: 'dpad_left', 0x30D: 'dpad_down', 0x30E: 'dpad_right',
    0x30F: 'stick_top_l', 0x310: 'stick_top_r', 0x311: 'stick_l', 0x312: 'stick_r', 0x313: 'stick_l_press', 0x314: 'stick_r_press',
    0x315: 'stick_l_up', 0x316: 'stick_l_left', 0x317: 'stick_l_down', 0x318: 'stick_l_right',
    0x319: 'stick_r_up', 0x31A: 'stick_r_left', 0x31B: 'stick_r_down', 0x31C: 'stick_r_right',
}
# TASM2's GRID font only: the sticks both ways and all four ways.
GRID_PICTURES = {
    0x321: 'stick_r_vertical', 0x322: 'stick_r_horizontal', 0x323: 'stick_l_vertical', 0x324: 'stick_l_horizontal',
    0x325: 'stick_l', 0x326: 'stick_r',
}
# The Xbox's X A B Y (0x300-0x303, in grey 0x31D-0x320): by position, by letter.
FACES = {1: 'ybax', 2: 'xaby'}


class Kenney:
    def __init__(self, path):
        self.zip = zipfile.ZipFile(path)
        if b'CC0' not in self.zip.read('License.txt'):
            raise SystemExit('not the CC0 package')

    def get(self, name):
        raw = self.zip.read('Nintendo Switch/Double/switch_%s.png' % name)
        a = np.asarray(Image.open(io.BytesIO(raw)).convert('RGBA'))
        ys, xs = np.where(a[..., 3] > 0)
        return a[ys.min():ys.max() + 1, xs.min():xs.max() + 1]

    def solid(self, name, width, height):
        """The picture fitted into width x height, its holes (the letters) and a thin outline dark: readable on white too."""
        im = Image.fromarray(self.get(name))
        pad = 8
        big = Image.new('RGBA', (im.width + 2 * pad, im.height + 2 * pad))
        big.paste(im, (pad, pad))
        outside = Image.fromarray(np.where(np.asarray(big)[..., 3] > 127, 255, 0).astype(np.uint8)).copy()
        ImageDraw.floodfill(outside, (0, 0), 128)
        shape = Image.fromarray(np.where(np.asarray(outside) == 128, 0, 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(7))
        under = Image.new('RGBA', big.size, DARK + (0,))
        under.putalpha(shape.filter(ImageFilter.GaussianBlur(0.8)))
        under.alpha_composite(big)
        scale = min(width / big.width, height / big.height)
        w, h = max(1, round(big.width * scale)), max(1, round(big.height * scale))
        f = np.asarray(under).astype(np.float32)
        a = f[..., 3:] / 255
        f = np.concatenate([f[..., :3] * a, f[..., 3:]], -1)
        f = np.stack([np.asarray(Image.fromarray(f[..., c]).resize((w, h), Image.LANCZOS)) for c in range(4)], -1)
        f[..., :3] /= np.maximum(f[..., 3:] / 255, 1 / 255)
        out = np.zeros((height, width, 4), np.uint8)
        out[..., :3] = DARK
        y, x = (height - h) // 2, (width - w) // 2
        out[y:y + h, x:x + w] = np.clip(np.rint(f), 0, 255)
        return out


class Blob:
    def __init__(self):
        self.files, self.ops, self.data, self.known = [], [], bytearray(), {}

    def put(self, b):
        if b not in self.known:
            self.known[b] = len(self.data)
            self.data += b
        return self.known[b]

    def file(self, name, variant, raw, ops):
        self.files.append((name, variant, len(self.ops), len(ops), len(raw), T.fnv(raw[:4096])))
        self.ops += ops

    def sprite(self, offset, block, pitch, x, y, rgba, over=0):
        h, w = rgba.shape[:2]
        if offset >= 1 << 32:
            raise SystemExit('a texture past 4 GB of data')
        return struct.pack('<5I4HI', SPRITE, offset, self.put(rgba.tobytes()), block, pitch, x, y, w, h, over)

    def texts(self, p, name):
        ops = []
        work = W.Package.__new__(W.Package)  # texts() edits a copy
        work.data = bytearray(p.data)
        T.texts(work, name)
        old, new, o = bytes(p.data), bytes(work.data), 0
        while True:
            if old[o:] == new[o:]:
                return ops
            while old[o:o + 4096] == new[o:o + 4096]:
                o += 4096
            while old[o] == new[o]:
                o += 1
            s = o & ~1
            if (p.data.find(b'\0\0', s) - s) % 2:
                s += 1
            while old[s - 2:s] != b'\0\0':
                s -= 2
            e = s
            while old[e:e + 2] != b'\0\0':
                e += 2
            a, b = old[s:e].decode('utf-16-be'), new[s:e].decode('utf-16-be')
            line = '\n' if b.endswith('\n') else ''
            b = b[:len(b) - len(line)].rstrip(' ') + line
            pieces = [(i1, i2 - i1, b[j1:j2]) for tag, i1, i2, j1, j2 in
                      difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes() if tag != 'equal']
            d = b''.join(struct.pack('<3H', at, cut, len(t)) + t.encode('utf-16-le') for at, cut, t in pieces)
            ops.append(struct.pack('<5I4HI', TEXT, s, self.put(d), len(a), len(pieces), 0, 0, 0, 0, 0))
            o = e

    def save(self, path):
        packed = zlib.compress(bytes(self.data), 9)
        with open(path, 'wb') as f:
            f.write(struct.pack('<8s4I', b'TASMPRO1', len(self.files), len(self.ops), len(self.data), len(packed)))
            for n, v, first, count, size, h in self.files:
                f.write(struct.pack('<24s4I2Q', n.encode(), v, first, count, 0, size, h))
            f.write(b''.join(self.ops) + packed)
        print('%s: %d KB, %d edits in %d files' % (path, os.path.getsize(path) >> 10, len(self.ops), len(self.files)))


def halved(rgba, x, y):
    """The picture at half size on the next level's pixels: (its place, the picture)."""
    h, w = rgba.shape[:2]
    x0, y0, x1, y1 = x // 2, y // 2, (x + w + 1) // 2, (y + h + 1) // 2
    f = np.zeros(((y1 - y0) * 2, (x1 - x0) * 2, 4))
    f[y - 2 * y0:y - 2 * y0 + h, x - 2 * x0:x - 2 * x0 + w] = rgba
    f = f.reshape(y1 - y0, 2, x1 - x0, 2, 4)
    a = f[..., 3:]
    rgb = (f[..., :3] * (a + 0.01)).sum((1, 3)) / (a + 0.01).sum((1, 3))
    return x0, y0, np.rint(np.concatenate([rgb, a.mean((1, 3))], -1)).astype(np.uint8)


def fonts(blob, p, art, variant):
    """Each picture in its glyph's own box: the fonts' tables stay as they are."""
    ops = []
    res = {r[4]: r for r in reversed(W.resources(p.data))}
    for name in FONTS:
        gpu, w, h, mips, fmt = W.xbox_texture(p.data, res[name + '_texture_0'][3])
        if fmt != 0x14 or mips not in (1, 2):
            raise SystemExit('%s: unexpected texture' % name)
        bw, bh = (w + 3) // 4, (h + 3) // 4
        mip = gpu + ((bw + 31) & ~31) * ((bh + 31) & ~31) * 16
        mp = 1 << (max(w, h) - 1).bit_length() - 3
        pictures, extra = dict(PICTURES), dict(GRID_PICTURES)
        for k, face in enumerate(FACES[variant]):
            pictures[0x300 + k] = pictures[0x31D + k] = 'button_' + face
        for _, g in W.glyphs(p.data, res[name]):
            picture = pictures.pop(g[5], None) or extra.pop(g[5], None)
            if not picture:
                continue
            x0, y0, x1, y1 = W.rect(g, w, h)
            turned = g[1] > g[3]
            size = (y1 - y0, x1 - x0) if turned else (x1 - x0, y1 - y0)
            im = art.solid(picture, *size)
            if turned:
                im = np.ascontiguousarray(np.rot90(im, -1))
            ops.append(blob.sprite(gpu, 16, bw, x0, y0, im))
            if mips == 2:
                x, y, im = halved(im, x0, y0)
                ops.append(blob.sprite(mip, 16, mp, x, y, im))
        if pictures:
            raise SystemExit('%s: no glyph for %s' % (name, sorted(map(hex, pictures))))
        print('%s: %d glyphs%s' % (name, len(PICTURES) + 8 + len(GRID_PICTURES) - len(extra),
                                   '' if mips == 2 else ' (one level)'))
    return ops


def disc(w, h, light, dark):
    """A plain oval shaded from light to dark."""
    s = 4
    m = Image.new('L', (w * s, h * s))
    ImageDraw.Draw(m).ellipse((0, 0, w * s - 1, h * s - 1), fill=255)
    out = np.zeros((h, w, 4), np.uint8)
    out[..., :3] = np.linspace(light, dark, h).astype(np.uint8)[:, None, None]
    out[..., 3] = np.asarray(m.resize((w, h), Image.LANCZOS))
    return out


# Common.pkz's controller pictures (the same in every language), measured on the Xbox ones: the face buttons (the Xbox's
# X A B Y) and their size, the guide button, back and start, and the top view's guide and face buttons.
CONTROLLERS = {
    0x20276B82: dict(  # the loading screen, 1280x720 BC1
        faces=((738, 352), (773, 382), (807, 354), (771, 323)), face=34,
        guide=(641, 353, 60, 56), home=36, back=(592, 354), start=(692, 354), small=(28, 20), sign=18,
        top_guide=(641, 226, 30, 13), top_faces=((691, 227), (709, 233), (728, 226), (713, 219)), top_face=(15, 10)),
    0xA3E36DF4: dict(  # Settings > Controls, 512x512 BC3
        faces=((356, 237), (391, 270), (424, 238), (390, 203)), face=34,
        guide=(261, 238, 60, 58), home=36, back=(213, 239), start=(309, 239), small=(26, 21), sign=18,
        top_guide=(254, 100, 42, 15), top_faces=((321, 101), (342, 109), (370, 100), (349, 91)), top_face=(22, 13)),
}
# The four 64x64 face buttons: the Xbox's A_Cross, B_Circle, X_Square, Y_Triangle, each its whole picture.
FACE_TEXTURES = {0x7A7FB3E1: 1, 0x09528843: 2, 0x112ACA85: 0, 0xD8CE2AEE: 3}  # -> index in the X A B Y order
BPB = {0x12: 8, 0x14: 16}  # DXT1, DXT4/5


def common(blob, p, art, variant):
    ops = []
    res = {}
    for r in W.resources(p.data):
        res.setdefault(r[0], r)
    for crc, spots in CONTROLLERS.items():
        gpu, w, h, _, fmt = W.xbox_texture(p.data, res[crc][3])
        bpb = BPB.get(fmt)
        if bpb is None or w % 4 or h % 4:
            raise SystemExit('%s: unexpected texture' % res[crc][4])
        pitch = w // 4

        def put(im, cx, cy):
            ops.append(blob.sprite(gpu, bpb, pitch, cx - im.shape[1] // 2, cy - im.shape[0] // 2, im, over=1))
        gx, gy, gw, gh = spots['guide']
        put(disc(gw, gh, 236, 214), gx, gy)
        put(art.solid('button_home', spots['home'], spots['home']), gx, gy)
        tx, ty, tw, th = spots['top_guide']
        put(disc(tw, th, 226, 206), tx, ty)
        for (x, y), face in zip(spots['faces'], FACES[variant]):
            put(art.solid('button_' + face, spots['face'], spots['face']), x, y)
        for x, y in spots['top_faces']:
            put(disc(*spots['top_face'], 70, 40), x, y)
        for (x, y), sign in ((spots['back'], 'minus'), (spots['start'], 'plus')):
            put(disc(*spots['small'], 232, 212), x, y)
            put(art.solid('button_' + sign, spots['sign'], spots['sign']), x, y)
        print('%s: %d pictures laid over' % (res[crc][4], 9 + len(spots['top_faces'])))
    for crc, k in FACE_TEXTURES.items():
        gpu, w, h, _, fmt = W.xbox_texture(p.data, res[crc][3])
        if (w, h, fmt) != (64, 64, 0x14):
            raise SystemExit('%s: unexpected texture' % res[crc][4])
        im = np.zeros((64, 64, 4), np.uint8)
        im[..., :3] = DARK
        im[2:62, 2:62] = art.solid('button_' + FACES[variant][k], 60, 60)
        ops.append(blob.sprite(gpu, 16, 16, 0, 0, im))
    return ops


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True, help="the disc's Data folder (read only)")
    ap.add_argument('--kenney', required=True, help="Kenney's Input Prompts zip (kenney.nl/assets/input-prompts)")
    ap.add_argument('--out', default=os.path.join(ROOT, 'app', 'src', 'tasm_prompts.bin'))
    a = ap.parse_args()
    art, blob = Kenney(a.kenney), Blob()
    for name in ('Main.pkz', 'Common.pkz', 'FrontScreen.pkz', 'Legal.pkz'):
        p = W.Package(os.path.join(a.data, name))
        texts = blob.texts(p, name)
        pictures = {'Main.pkz': fonts, 'Common.pkz': common}.get(name)
        for variant in (1, 2) if pictures else (0,):
            blob.file(name, variant, p.raw, (pictures(blob, p, art, variant) if pictures else []) + texts)
    blob.save(a.out)


if __name__ == '__main__':
    sys.exit(main())

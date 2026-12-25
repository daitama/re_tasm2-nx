#!/usr/bin/env python3
"""tasm2-nx (2026-12-13, from TASM1 tools/make_light_tomls.py, notes 80): the performance ladder for console tests, one
tasm2.toml a step, from the lightest the port can go (1) up to today's settings (6). Each step is the player's toml
(app/tasm_switch.toml) with its keys set above [input_p1] (make_katamari_tomls.apply), plus the SDK's sampling profiler
(logs/rex/rex_profile.log: which functions the frame's time goes to).

  python tools/make_light_tomls.py OUT_DIR [--base TOML] [--no-stacks]"""
import argparse
import os
import sys
import tomllib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_katamari_tomls import apply  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# As test 4's session 3: the render thread and the video workers may use core 3, Wwise below the game.
CORE3 = {'switch_thread_cores': '"AK::EventManage=0xF,@823DBAB8=0x1F,@82363708=0x1F,XMA Decoder=0x1F"',
         'switch_thread_priorities': '"Main XThread=0x3A,AK::EventManage=0x39"'}


def fixed(lines):
    return {f'banjo_renut_{k}_{m}': v for m in ('handheld', 'docked')
            for k, v in (('dynamic_resolution', 'false'), ('render_height', lines))}


def low(lines):
    return {f'banjo_renut_dynamic_{m}_low': lines for m in ('handheld', 'docked')}


def shadows(far, mid, keep):
    return {'tasm_shadow_far_interval': far, 'tasm_shadow_mid_interval': mid, 'tasm_shadow_keep_move': keep}


def effects(on):
    return {k: 'true' if k[5:] in on else 'false' for k in ('tasm_dof', 'tasm_motion_blur', 'tasm_ssao')}


# Bloom, DOF, motion blur, radial blur, heat haze, edge filter, halo, camera motion blur, bokeh, SSAO, god rays (fog and
# colour grading stay: without them the city's look changes, TASM1 notes 80).
ALL_FX = 1 | 2 | 4 | 8 | 64 | 2048 | 4096 | 8192 | 32768 | 65536 | 131072
STEPS = {
    1: ('paling ringan, resolusi tetap 360, tanpa batas fps', {
        'frame_cap': '"Off"', 'tasm_cull_small': 80, 'tasm_city_distance': 20, 'tasm_city_detail': 10,
        'tasm_city_density': 25, **shadows(120, 30, 60), **effects(()), 'tasm_post_fx_off': ALL_FX,
        'tasm_texture_lod_bias': 1.5, 'banjo_renut_smaa': 'false', 'banjo_renut_anisotropy_cap': 1, **fixed(360),
        **CORE3}),
    2: ('ringan, resolusi 360-720', {
        'tasm_cull_small': 60, 'tasm_city_distance': 40, 'tasm_city_detail': 20, 'tasm_city_density': 25,
        **shadows(120, 8, 60), **effects(()), 'tasm_post_fx_off': ALL_FX, 'tasm_texture_lod_bias': 1.0,
        'banjo_renut_smaa': 'false', 'banjo_renut_anisotropy_cap': 1, **low(360), **CORE3}),
    3: ('sedang, resolusi 432-720', {
        'tasm_city_detail': 40, 'tasm_city_density': 50, **shadows(60, 4, 40), **effects(()),
        'tasm_texture_lod_bias': 0.5, 'banjo_renut_smaa': 'false', **low(432), **CORE3}),
    4: ('mendekati normal, resolusi 486-720', {
        'tasm_city_detail': 0, 'tasm_city_density': 0, 'tasm_city_auto_floor': 1, **shadows(20, 2, 30),
        **effects(('dof', 'motion_blur')), **low(486), **CORE3}),
    5: ('setelan sekarang ditambah core 3 dan resolusi 486-720', {**low(486), **CORE3}),
    6: ('setelan sekarang (pembanding)', {}),
}
STACKS = {'switch_profile_stacks': 'true'}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--base', default=os.path.join(ROOT, 'app', 'tasm_switch.toml'))
    ap.add_argument('--no-stacks', action='store_true')
    a = ap.parse_args()
    with open(a.base, encoding='utf-8') as f:
        player = f.read()
    for n, (what, keys) in STEPS.items():
        keys = {'log_level': '"info"', **keys, **({} if a.no_stacks else STACKS)}
        text = f'# Uji konsol 4, tangga tingkat {n}: {what}. Hapus sesudah uji.\n' + apply(player, keys)
        got = tomllib.loads(text)
        missing = [k for k in keys if k not in got]
        if missing:
            raise SystemExit(f'make_light_tomls: step {n}: not at the top level: {missing}')
        d = os.path.join(a.out, f'tangga{n}')
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, 'tasm2.toml'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
        print(n, what, len(keys), 'keys')


if __name__ == '__main__':
    main()

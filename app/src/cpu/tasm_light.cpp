// tasm2-nx (2026-12-13, the user: "Kerjakan a, profil stack plus opsi dan tangga TASM 1"): from TASM1 830bdbe7
// (tasm-nx docs/tasm-notes.md 80), the options that take load away at the picture's cost, all off by default, for the
// console tests' ladder (tools/make_light_tomls.py). TASM1's tasm_cull_small is not taken: TASM2 has its own
// (src/cpu/tasm_cull.cpp, the camera's only, in pixels), and TASM1's took the far walls' panels away.
#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(tasm_city_distance, 0, "TASM",
                     "NOT exact: how far the city's tiles are drawn at all, in percent of the game's, taken when an area "
                     "is loaded (or the option changes). 0: the game's")
    .range(0, 100);
REXCVAR_DEFINE_INT32(tasm_shadow_mid_interval, 1, "TASM",
                     "NOT exact, with tasm_shadow_far_alternate: the sun's second shadow cascade is drawn once every this "
                     "many frames (1: every frame)")
    .range(1, 60);
REXCVAR_DEFINE_INT32(tasm_shadow_keep_move, 20, "TASM",
                     "How far the view may move before a kept shadow cascade is drawn again early, in percent of the "
                     "cascade's radius; higher: fewer redraws while swinging, shadows missing at the far edge for a moment")
    .range(5, 90);
// The bits of the camera's post effect word (TASM1 notes 66, from the Wii U build's PostFxSet* setters; the same engine:
// TASM2's DOF, motion blur, camera motion blur, bokeh, SSAO and FXAA bits are TASM1's).
REXCVAR_DEFINE_INT32(tasm_post_fx_off, 0, "TASM",
                     "NOT exact: the game's post effects left out, as a sum of: 1 bloom, 2 depth of field, 4 motion blur, 8 "
                     "radial blur, 16 fog, 64 heat haze, 256 colour grading, 2048 edge filter, 4096 halo, 8192 camera "
                     "motion blur, 32768 bokeh, 65536 SSAO, 131072 god rays, 262144 the game's FXAA")
    .range(0, 0x7FFFF);
REXCVAR_DEFINE_DOUBLE(tasm_texture_lod_bias, 0.0, "TASM",
                      "NOT exact: textures read this many mip levels lower (1: half the size, 2: a quarter): blurrier, less "
                      "memory traffic. Read at start")
    .range(0.0, 4.0)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

uint32_t TasmLightPostFxOff() { return uint32_t(REXCVAR_GET(tasm_post_fx_off)); }  // src/cpu/tasm_gpu_test.cpp
uint32_t TasmShadowMid() { return uint32_t(REXCVAR_GET(tasm_shadow_mid_interval)); }  // src/cpu/tasm_shadows.cpp
float TasmShadowKeep() { return float(REXCVAR_GET(tasm_shadow_keep_move)) * 0.01f; }
int TasmCityDistance() { return REXCVAR_GET(tasm_city_distance); }  // src/cpu/tasm_city_life.cpp
namespace renut::gpu {
float TasmLodBiasRead() {  // render/textures.cpp
  static const float bias = float(REXCVAR_GET(tasm_texture_lod_bias));
  return bias;
}
}  // namespace renut::gpu

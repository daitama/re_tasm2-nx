// tasm-nx (2026-12-08, the city's frame rate): the sun's two far shadow cascades drawn in turns, for
// tools/tasm_shadows.py. tasm2-nx (2026-12-09): TASM2's functions and offsets (below); whether a view is kept is in a host
// table: TASM2 writes bytes at +649/+650 of some objects, so the shadow block's padding is not taken. Of the city's 3700 draws a frame, 1820 are the sun's four shadow cascades, and 1650 of those the
// two far ones (each 1024x1024, in its own quarter of one 2048x2048 atlas). Every frame one of the two keeps the quarter
// drawn the frame before, together with the matrix it was drawn with: the shadows stay where they are in the world, and
// what is 60 m away moves in its shadow a frame later. The skipped one costs nothing: no culling, no commands, no draws.
//
// The game's parts (TASM2; TASM1's in brackets): sub_82919810 [82904C40] (Main, light r3, parameters r4) sets one light's
// cascades up (its views, at most 4, in light+8...; a view's shadow block is at +644 [+640]: light type, quarter (byte +4), bounding sphere +8, world to shadow +24, camera to shadow
// (transposed) +88, light direction +152, the atlas rectangle +280); sub_82AA73D8 [82A676A8] (Main) puts a view in the
// frame's command list (begin, what is in it: sub_829CB690 [829C6DC8], end), sub_829D6888 [827F6B98] and sub_829D6AF8
// [827F6458] run the begin and the end on the submitter thread. The camera's block is at +648 [+644]; the game's device
// pointer at 0x82DBBA2C [0x82DAE438].
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "renut_engine/gpu/banjo_renut_tuning.h"

// tasm2-nx (2026-12-23, console test 7; the user: "bayangan masih sedikit berkedip"): off by default, all four cascades
// every frame as on the Xbox 360. In a kept frame a moving car or person is lit by a map it has already left, and what
// the camera uncovers has no far shadow yet: a flicker at half the frame rate. The console's GPU spent 1.9 ms a frame on
// all 1024x1024 shadow draws with it on, and the render thread (23 of 39 ms) has the room.
REXCVAR_DEFINE_BOOL(tasm_shadow_far_alternate, false, "TASM",
                    "The sun's two far shadow cascades are drawn in turns, one a frame, each kept with its matrix for the "
                    "frame between: some 800 draws a frame less in the city (A/B target 256). Off: all four every frame");

// tasm2-nx (2026-12-11, from TASM1 6adad2dc / 33ba7a73; the user: "Kerjakan 1-3"): each far cascade drawn once every
// this many frames instead of every other one (the two in different frames), kept with its matrix in between; still
// drawn early when its cover moves (SamePlace). TASM1 Ryujinx: interval 6 against 2, about 15-20 % fewer draws a frame.
// 2026-12-16 (console test 4): back to 2 by default. Objects' shadows lagged and flickered between the redraws (the user),
// and the console's GPU, not the render thread, holds the frame: the 1024x1024 shadow draws were 1.6 of 66 ms a frame.
REXCVAR_DEFINE_INT32(tasm_shadow_far_interval, 2, "TASM",
                     "With tasm_shadow_far_alternate: each of the sun's two far shadow cascades is drawn once every this "
                     "many frames (2: every other frame; 6: some 15-20 % fewer draws a frame in the city)")
    .range(2, 8);

REXCVAR_DEFINE_BOOL(tasm_shadow_diag, false, "TASM/Diagnostics",
                    "Log how the camera block's cascade matrices and the views' camera-to-shadow matrices compare with "
                    "the world-to-shadow matrix (the far shadows' flicker, 2026-12-11)");

namespace {
constexpr uint32_t kShadow = 644, kShadowSize = 296;
constexpr uint32_t kMainShadows = 648;   // the camera view's block; the cascades' matrices (transposed) at +112
constexpr uint32_t kDevice = 0x82DBBA2Cu;
constexpr int kAbTarget = 256;

// As the generated code's REX_RAW_ADDR.
uint8_t *At(uint8_t *base, uint32_t at) {
#if defined(_WIN32)
  return base + at + (at >= 0xE0000000u ? 0x1000u : 0u);
#else
  return base + at;
#endif
}
uint32_t Word(const uint8_t *p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
float Float(const uint8_t *p) {
  const uint32_t v = Word(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
void PutFloat(uint8_t *p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

// One quarter of the atlas: what was last set up to be drawn there, and whether that is what is in it.
struct Quarter {
  uint8_t block[kShadowSize];
  uint32_t light = 0, camera = 0, cascade = 0;
  uint64_t setup = 0;  // of this block
  uint64_t drawn = 0;  // the setup whose draws went there last (0: something else's)
  uint32_t kept = 0;   // frames kept in a row since it was drawn
};
Quarter g_quarters[4];
uint64_t g_setups = 0;
uint32_t g_frames = 0;
std::atomic<uint32_t> g_kept{0}, g_drawn{0}, g_moved{0};
std::atomic<uint32_t> g_out_of_step{0};  // begins without a queued choice (TasmShadowDraws)
bool g_open_kept = false;  // the submitter's: the cascade it is in is a kept one

// The views not drawn this frame (at most the two far cascades); a view's entry goes when its light is set up again.
std::atomic<uint32_t> g_kept_views[4];
bool IsKept(uint32_t view) {
  for (auto &v : g_kept_views)
    if (v.load(std::memory_order_acquire) == view)
      return true;
  return false;
}
void SetKept(uint32_t view, bool kept) {
  for (auto &v : g_kept_views)
    if (v.load(std::memory_order_relaxed) == view) {
      if (!kept)
        v.store(0, std::memory_order_release);
      return;
    }
  if (!kept)
    return;
  for (auto &v : g_kept_views) {
    uint32_t empty = 0;
    if (v.compare_exchange_strong(empty, view, std::memory_order_release))
      return;
  }
}

// The sphere of the part of the view the cascade covers, then and now: a camera cut or a fast turn draws it again.
bool SamePlace(const uint8_t *then, const uint8_t *now, float keep) {
  const float radius = Float(then + 20);
  float d2 = 0;
  for (int i = 0; i < 3; ++i) {
    const float d = Float(then + 8 + i * 4) - Float(now + 8 + i * 4);
    d2 += d * d;
  }
  const float dot = Float(then + 152) * Float(now + 152) + Float(then + 156) * Float(now + 156) +
                    Float(then + 160) * Float(now + 160);
  return radius > 0 && d2 < radius * radius * (keep * keep) && std::fabs(Float(now + 20) - radius) < radius * 0.02f &&
         dot > 0.9999f && std::memcmp(then + 280, now + 280, 16) == 0;
}

void Report() {
  static auto next = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  const auto now = std::chrono::steady_clock::now();
  if (now < next)
    return;
  next = now + std::chrono::seconds(20);
  REXLOG_INFO("[tasm] far sun shadows, last 20 s: {} drawn, {} kept a frame, {} drawn early (camera moved), {} begins "
              "without a queued choice",
              g_drawn.exchange(0), g_kept.exchange(0), g_moved.exchange(0), g_out_of_step.exchange(0));
}
}  // namespace

// Diagnostics: the largest difference of the camera block's matrix of quarter q from the world to shadow matrix
// (as this file writes it: transposed), and of the view's camera to shadow from to_world x world_to_shadow.
struct Diag {
  float camera_max = 0, view_max = 0, kept_lost = 0;
  uint32_t samples = 0, lost = 0;
} g_diag;
float g_written[4][16];  // what a kept quarter's camera block matrix was given
bool g_written_valid[4] = {};
void Compare(uint8_t *base, uint32_t params, uint32_t camera, const uint8_t *block, uint32_t q) {
  const uint8_t *to_world = At(base, params + 8);
  const uint8_t *in_camera = At(base, camera + kMainShadows + 112 + q * 64);
  float cam = 0, view = 0;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) {
      const float b = Float(block + 24 + r * 16 + c * 4);
      cam = std::fmax(cam, std::fabs(Float(in_camera + c * 16 + r * 4) - b));
      float m = 0;
      for (int k = 0; k < 4; ++k)
        m += Float(to_world + r * 16 + k * 4) * Float(block + 24 + k * 16 + c * 4);
      view = std::fmax(view, std::fabs(Float(block + 88 + c * 16 + r * 4) - m));
    }
  g_diag.camera_max = std::fmax(g_diag.camera_max, cam);
  g_diag.view_max = std::fmax(g_diag.view_max, view);
  ++g_diag.samples;
  static uint32_t first = 0;
  if (first < 12) {
    ++first;
    REXLOG_WARN("[tasm] shadow diag: quarter {} camera block vs world-to-shadow {:.4g}, view camera-to-shadow vs "
                "computed {:.4g}", q, cam, view);
  }
}
// At a kept view's draw: is the camera block's matrix still what TasmShadowSetup gave it?
void CheckKept(uint8_t *base, uint32_t camera, uint32_t q) {
  if (!g_written_valid[q] || !camera)
    return;
  const uint8_t *in_camera = At(base, camera + kMainShadows + 112 + q * 64);
  float d = 0;
  for (int i = 0; i < 16; ++i)
    d = std::fmax(d, std::fabs(Float(in_camera + i * 4) - g_written[q][i]));
  g_diag.kept_lost = std::fmax(g_diag.kept_lost, d);
  if (d > 1e-4f)
    ++g_diag.lost;
}
void DiagReport() {
  static auto next = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  const auto now = std::chrono::steady_clock::now();
  if (now < next)
    return;
  next = now + std::chrono::seconds(20);
  REXLOG_WARN("[tasm] shadow diag, last 20 s: {} cascades, camera block off by up to {:.4g}, view matrix off by up to "
              "{:.4g}; kept quarters' camera matrix rewritten {} times (up to {:.4g})",
              g_diag.samples, g_diag.camera_max, g_diag.view_max, g_diag.lost, g_diag.kept_lost);
  g_diag = Diag{};
}
uint32_t g_last_camera = 0;

// The end of sub_82904C40: the light's views are set up, nothing of them is drawn yet.
uint32_t TasmShadowMid();  // src/cpu/tasm_light.cpp (TASM1 830bdbe7)
float TasmShadowKeep();
extern "C" void TasmShadowSetup(uint8_t *base, uint32_t light, uint32_t params) {
  const uint8_t *l = At(base, light);
  const uint32_t count = Word(l + 4);
  if (count > 4)
    return;
  const uint32_t camera = Word(At(base, params));
  const bool on = REXCVAR_GET(tasm_shadow_far_alternate) && count == 4 && l[48] != 0 &&
                  banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) != kAbTarget;
  static const uint32_t interval = uint32_t(REXCVAR_GET(tasm_shadow_far_interval));
  const uint32_t mid = TasmShadowMid();
  const float keep = TasmShadowKeep();
  if (count == 4 && l[48] != 0)  // the sun's frames only (a lamp's setup is not one)
    ++g_frames;
  g_last_camera = camera;
  for (int k = 0; k < 4; ++k)
    g_written_valid[k] = false;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t view_at = Word(l + 8 + i * 4);
    if (!view_at)
      continue;
    uint8_t *view = At(base, view_at);
    SetKept(view_at, false);
    const uint32_t q = view[kShadow + 4];
    if (q >= 4)
      continue;
    uint8_t *block = view + kShadow;
    Quarter &quarter = g_quarters[q];
    const uint32_t every = i == 1 ? mid : interval;  // cascade 1: tasm_shadow_mid_interval
    const bool same = quarter.setup && quarter.drawn == quarter.setup && quarter.light == light &&
                      quarter.camera == camera && quarter.cascade == i && quarter.kept + 1 < every;
    // Cascade 2 is drawn at frame 0 of every 'interval', cascade 3 halfway; at most interval - 1 kept in a row.
    const bool turn = (g_frames + (i == 3 ? interval / 2 : 0)) % every == 0;
    if (on && i >= (mid > 1 ? 1u : 2u) && same && !turn) {
      if (SamePlace(quarter.block, block, keep)) {
        std::memcpy(block, quarter.block, kShadowSize);
        // Camera to shadow: this frame's camera to world, then the world to shadow the quarter was drawn with.
        const uint8_t *to_world = At(base, params + 8);
        float a[4][4], b[4][4];
        for (int r = 0; r < 4; ++r)
          for (int c = 0; c < 4; ++c) {
            a[r][c] = Float(to_world + r * 16 + c * 4);
            b[r][c] = Float(block + 24 + r * 16 + c * 4);
          }
        uint8_t *in_camera = At(base, camera + kMainShadows + 112 + q * 64);
        for (int r = 0; r < 4; ++r)
          for (int c = 0; c < 4; ++c) {
            PutFloat(block + 88 + c * 16 + r * 4,
                     a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + a[r][3] * b[3][c]);
            PutFloat(in_camera + c * 16 + r * 4, b[r][c]);
            g_written[q][c * 4 + r] = b[r][c];
          }
        g_written_valid[q] = true;
        SetKept(view_at, true);
        ++quarter.kept;
        g_kept.fetch_add(1, std::memory_order_relaxed);
        continue;
      }
      g_moved.fetch_add(1, std::memory_order_relaxed);
    }
    if (REXCVAR_GET(tasm_shadow_diag))
      Compare(base, params, camera, block, q);
    std::memcpy(quarter.block, block, kShadowSize);
    quarter.light = light;
    quarter.camera = camera;
    quarter.cascade = i;
    quarter.setup = ++g_setups;
    quarter.drawn = 0;
    quarter.kept = 0;
    if (i >= 2)
      g_drawn.fetch_add(1, std::memory_order_relaxed);
  }
  Report();
  if (REXCVAR_GET(tasm_shadow_diag))
    DiagReport();
}

// tasm2-nx (2026-12-11, console test 1: the far shadows flickered; Ryujinx video 1.4 % of the pixels flipping a frame
// against 0.14 % with the option off). The begin node does not hold the view but a copy of it (sub_82AA7250 copies its
// 940 bytes), so the begin never found its view among the kept ones: a kept cascade, with no draws queued, was still
// begun and resolved, an empty EDRAM into its quarter, and the shadow was gone every other frame. Each sun cascade's
// choice now goes, in the order queued, to its begin by its quarter (one begin per queued sun view, same order).
namespace {
std::mutex g_decided_mutex;
std::deque<bool> g_decided[4];
void Decide(uint32_t quarter, bool kept) {
  std::lock_guard<std::mutex> lock(g_decided_mutex);
  auto &q = g_decided[quarter & 3];
  if (q.size() >= 8) {  // begins that never came (a list dropped): start again
    q.clear();
    g_out_of_step.fetch_add(1, std::memory_order_relaxed);
  }
  q.push_back(kept);
}
// The choice made when this cascade's commands were queued; none queued: drawn.
bool Decided(uint32_t quarter) {
  std::lock_guard<std::mutex> lock(g_decided_mutex);
  auto &q = g_decided[quarter & 3];
  if (q.empty()) {
    g_out_of_step.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  const bool kept = q.front();
  q.pop_front();
  return kept;
}
}  // namespace

// sub_82AA73D8, a shadow view going into the command list: false leaves out what is in it.
extern "C" bool TasmShadowDraws(uint8_t *base, uint32_t view_at) {
  const uint8_t *view = At(base, view_at);
  const uint8_t *block = view + kShadow;
  const bool sun = Word(block) == 0;
  const bool kept = sun && IsKept(view_at);
  if (sun && block[4] < 4)
    Decide(block[4], kept);
  if (kept) {
    if (REXCVAR_GET(tasm_shadow_diag) && block[4] < 4)
      CheckKept(base, g_last_camera, block[4]);
    return false;
  }
  // Which quarters it draws over (a lamp's shadow may use the sun's atlas too).
  const float x = Float(block + 280), y = Float(block + 284), w = Float(block + 288), h = Float(block + 292);
  for (uint32_t q = 0; q < 4; ++q) {
    if (sun && block[4] == q) {
      g_quarters[q].drawn = g_quarters[q].setup;
      continue;
    }
    const float qx = (q & 1) * 0.5f, qy = (q >> 1) * 0.5f;
    if (x < qx + 0.5f && x + w > qx && y < qy + 0.5f && y + h > qy)
      g_quarters[q].drawn = 0;
  }
  return true;
}

// The submitter at a shadow's begin. A kept cascade still goes through the game's begin and end, which set and put back
// the device's state (skipping them left the loading screen's "Press A to begin" deaf in Ryujinx, 2026-12-11); only the
// end's resolve into its atlas quarter is left out (TasmShadowResolveKept), so the quarter keeps last frame's map.
std::atomic<bool> g_skip_resolve{false};
// tasm2-nx (2026-12-23, tasm_shadow_atlas_direct in render/draw.cpp): the open sun cascade's quarter of the atlas for its
// clear, as bits 16-29 of the clear's flags: x, y and size - 1 in sixteenths of the atlas, kept (28), valid (29).
std::atomic<uint32_t> g_clear_tag{0};
uint32_t ClearTag(const uint8_t *block, bool kept) {
  const float x = Float(block + 280) * 16.0f, y = Float(block + 284) * 16.0f;
  const float w = Float(block + 288) * 16.0f, h = Float(block + 292) * 16.0f;
  const auto whole = [](float v) { return v == std::floor(v); };
  if (!(x >= 0.0f && y >= 0.0f && w >= 1.0f && x + w <= 16.0f && y + w <= 16.0f && w == h && whole(x) && whole(y) && whole(w)))
    return 0;
  return 1u << 29 | uint32_t(kept) << 28 | (uint32_t(w) - 1) << 24 | uint32_t(y) << 20 | uint32_t(x) << 16;
}
extern "C" bool TasmShadowBegin(uint8_t *base, uint32_t node) {
  const uint32_t view_at = Word(At(base, node + 12));
  const uint8_t *block = At(base, view_at) + kShadow;
  const bool sun = Word(block) == 0 && block[4] < 4;
  g_open_kept = sun && Decided(block[4]);
  g_clear_tag.store(sun ? ClearTag(block, g_open_kept) : 0, std::memory_order_relaxed);
  return false;
}

// And at its end (sub_829D6AF8): its resolve (sub_82146660, next) is a kept quarter's, not to be done.
extern "C" bool TasmShadowEnd() {
  g_skip_resolve.store(g_open_kept, std::memory_order_relaxed);
  g_open_kept = false;
  g_clear_tag.store(0, std::memory_order_relaxed);
  return false;
}
// The clear hook (gpu/d3d/hooks/draw.cpp): the tag of the cascade that begins, for its first depth clear.
uint32_t TasmShadowClearTag() { return g_clear_tag.exchange(0, std::memory_order_relaxed); }

// The resolve hook (gpu/d3d/hooks/draw.cpp): true for the kept quarter's, which the host leaves out.
bool TasmShadowResolveKept() { return g_skip_resolve.exchange(false, std::memory_order_relaxed); }

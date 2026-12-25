// tasm-nx (2026-12-08, the city's frame rate): the game's four culling tests with NEON, for tools/tasm_cull.py.
// Every object of the city is tested against the view's planes and then against up to 32 occluders (buildings), each a
// convex volume of some six planes. The game does it plane by plane in scalar code; half of the three job threads' time
// and a seventh of Main's in the city (Ryujinx) were in the box test alone. Here four planes at a time, and an occluder is
// left at the first four planes that show the box outside. The same products and sums in the same order as the game's.
//
//   sub_821A97F8  (box, occluders' mask, occluders): the first occluder the whole box is in, -1: none.
//   sub_821A94F0  (sphere, mask, occluders): the same for a sphere.
//   sub_821A3D80  (box, mask, mask out, occluders): the same, and of no occluder has it whole, which ones it touches.
//   sub_821828E0  (box, planes' mask, planes): 1 when the box is outside one of the view's planes.
// A box is its centre and half size (6 floats), a sphere its centre and radius, a plane 4 floats; an occluder is 108
// bytes: its planes' number, then the planes.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc.h>

#include <fmt/format.h>

#include "renut_engine/gpu/banjo_renut_tuning.h"

REXCVAR_DEFINE_BOOL(tasm_cull_native, true, "TASM",
                    "The game's culling tests (boxes and spheres against the view and the occluding buildings) four planes "
                    "at a time (A/B target 257). Off: the game's own code");
REXCVAR_DEFINE_BOOL(tasm_diag_cull_views, false, "TASM/Diagnostics",
                    "Log the view box tests by view every 20 s: how many boxes each lets through, by size");
REXCVAR_DEFINE_INT32(tasm_cull_small, 30, "TASM",
                     "Objects of the city smaller on the screen than this are not drawn: their radius in tenths of a pixel of a "
                     "picture 1120 wide (A/B target 258). 0: the game's own choice only")
    .range(0, 200);
REXCVAR_DEFINE_BOOL(tasm_cull_check, false, "TASM",
                    "With tasm_cull_native: every test by the game's own code too, and a log line for a different answer");

extern "C" void sub_821A97F8(PPCContext &ctx, uint8_t *base);
extern "C" void sub_821A94F0(PPCContext &ctx, uint8_t *base);
extern "C" void sub_821A3D80(PPCContext &ctx, uint8_t *base);
extern "C" void sub_821828E0(PPCContext &ctx, uint8_t *base);

namespace {
constexpr int kAbTarget = 257;
constexpr uint32_t kOccluder = 108;

uint8_t *At(uint8_t *base, uint32_t at) {  // as the generated code's REX_RAW_ADDR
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

#if defined(__aarch64__)
float32x4_t Load4(const uint8_t *p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }

// The planes' side of the box's centre (t) and the box's reach along their normals (r).
struct Box {
  float32x4_t a, b;  // a: cx cy cz ex, b: cz ex ey ez
  explicit Box(const uint8_t *p) : a(Load4(p)), b(Load4(p + 8)) {}
};
struct Planes {
  float32x4_t x, y, z, w;
  explicit Planes(const uint8_t *p) {
    const uint8x16x4_t v = vld4q_u8_words(p);
    x = vreinterpretq_f32_u8(vrev32q_u8(v.val[0]));
    y = vreinterpretq_f32_u8(vrev32q_u8(v.val[1]));
    z = vreinterpretq_f32_u8(vrev32q_u8(v.val[2]));
    w = vreinterpretq_f32_u8(vrev32q_u8(v.val[3]));
  }
  static uint8x16x4_t vld4q_u8_words(const uint8_t *p) {
    const uint32x4x4_t v = vld4q_u32(reinterpret_cast<const uint32_t *>(p));
    return {{vreinterpretq_u8_u32(v.val[0]), vreinterpretq_u8_u32(v.val[1]), vreinterpretq_u8_u32(v.val[2]),
             vreinterpretq_u8_u32(v.val[3])}};
  }
};
inline float32x4_t Reach(const Planes &p, const Box &box) {
  return vaddq_f32(vaddq_f32(vabsq_f32(vmulq_laneq_f32(p.x, box.a, 3)), vabsq_f32(vmulq_laneq_f32(p.y, box.b, 2))),
                   vabsq_f32(vmulq_laneq_f32(p.z, box.b, 3)));
}
inline bool Any(uint32x4_t v) { return vmaxvq_u32(v) != 0; }

// The last four planes again for the ones over a multiple of four: none of the answers minds a plane seen twice. An
// occluder of fewer than four planes: its last plane again in the missing places.
template <class F>
inline bool EachFour(const uint8_t *occluder, F &&outside) {  // true: 'outside' said so
  const uint32_t n = Word(occluder);
  const uint8_t *p = occluder + 4;
  if (n >= 4) [[likely]] {
    uint32_t i = 0;
    for (; i + 4 <= n; i += 4)
      if (outside(Planes(p + i * 16)))
        return true;
    return i != n && outside(Planes(p + (n - 4) * 16));
  }
  if (!n)
    return false;
  uint8_t four[64];
  for (uint32_t i = 0; i < 4; ++i)
    std::memcpy(four + i * 16, p + (i < n ? i : n - 1) * 16, 16);
  return outside(Planes(four));
}

int32_t BoxIn(uint8_t *base, uint32_t box_at, uint32_t mask, uint32_t list) {
  if (!mask)
    return -1;
  const Box box(At(base, box_at));
  const uint8_t *occluders = At(base, list);
  for (; mask; mask &= mask - 1) {
    const int i = __builtin_ctz(mask);
    if (!EachFour(occluders + i * kOccluder, [&](const Planes &p) {
          float32x4_t t = vfmaq_laneq_f32(vmulq_laneq_f32(p.z, box.a, 2), p.x, box.a, 0);
          t = vaddq_f32(vfmaq_laneq_f32(t, p.y, box.a, 1), p.w);
          return Any(vcgtzq_f32(vaddq_f32(Reach(p, box), t)));
        }))
      return i;
  }
  return -1;
}

int32_t SphereIn(uint8_t *base, uint32_t sphere_at, uint32_t mask, uint32_t list) {
  if (!mask)
    return -1;
  const float32x4_t s = Load4(At(base, sphere_at));
  const float32x4_t radius = vdupq_laneq_f32(s, 3);
  const uint8_t *occluders = At(base, list);
  for (; mask; mask &= mask - 1) {
    const int i = __builtin_ctz(mask);
    if (!EachFour(occluders + i * kOccluder, [&](const Planes &p) {
          float32x4_t t = vfmaq_laneq_f32(vmulq_laneq_f32(p.y, s, 1), p.x, s, 0);
          t = vaddq_f32(vfmaq_laneq_f32(t, p.z, s, 2), p.w);
          return Any(vcgtzq_f32(vaddq_f32(t, radius)));
        }))
      return i;
  }
  return -1;
}

int32_t BoxTouches(uint8_t *base, uint32_t box_at, uint32_t mask, uint32_t list, uint32_t &touched) {
  touched = mask;
  if (!mask)
    return -1;
  const Box box(At(base, box_at));
  const uint8_t *occluders = At(base, list);
  for (uint32_t left = mask; left; left &= left - 1) {
    const int i = __builtin_ctz(left);
    uint32x4_t far = vdupq_n_u32(0);
    // A plane the whole box is in front of (t > r): the box is outside this occluder, and not whole in it either.
    const bool apart = EachFour(occluders + i * kOccluder, [&](const Planes &p) {
      float32x4_t t = vfmaq_laneq_f32(vmulq_laneq_f32(p.y, box.a, 1), p.x, box.a, 0);
      t = vaddq_f32(vfmaq_laneq_f32(t, p.z, box.a, 2), p.w);
      const float32x4_t r = Reach(p, box);
      far = vorrq_u32(far, vcgtzq_f32(vaddq_f32(r, t)));
      return Any(vcgtzq_f32(vsubq_f32(t, r)));
    });
    if (apart)
      touched &= ~(1u << i);
    else if (!Any(far))
      return i;
  }
  return -1;
}

// The view's planes are in an array of their own: the four from a multiple of four are read only when one is asked for.
bool BoxOut(uint8_t *base, uint32_t box_at, uint32_t mask, uint32_t planes) {
  if (!mask)
    return false;
  const Box box(At(base, box_at));
  const uint8_t *p = At(base, planes);
  static const uint32_t kBits[4] = {1, 2, 4, 8};
  const uint32x4_t bits = vld1q_u32(kBits);
  for (; mask; mask >>= 4, p += 64) {
    if (!(mask & 15))
      continue;
    uint8_t few[64];
    const uint8_t *from = p;
    if (mask < 8) {  // the array may end before the fourth
      const uint32_t n = 32 - __builtin_clz(mask);
      for (uint32_t i = 0; i < 4; ++i)
        std::memcpy(few + i * 16, p + (i < n ? i : 0) * 16, 16);
      from = few;
    }
    const Planes q(from);
    float32x4_t t = vfmaq_laneq_f32(vmulq_laneq_f32(q.y, box.a, 1), q.z, box.a, 2);
    t = vaddq_f32(vfmaq_laneq_f32(t, q.x, box.a, 0), q.w);
    if (Any(vandq_u32(vcgtq_f32(t, Reach(q, box)), vtstq_u32(vdupq_n_u32(mask), bits))))
      return true;
  }
  return false;
}
#endif

// tasm2-nx (2026-12-13, the user: fewer draws): the camera's view also leaves out what is only a few pixels large. In the
// city 64-90 % of the draws are the camera's own picture, and up to 39 % of the boxes it lets through are under 1 m. The
// game has no such test for the camera (for the sun's shadows it does: hardly a caster under 4 m).
// A camera is told from a shadow's view by its planes (outward normals): plane 1 is the near one and the sides lean
// towards it by the sine of half the angle of view; a shadow's stand square to it. -(the near plane's value) is the depth. Half of the boxes come with no plane to test (the group they are in is whole inside); the planes are there.
constexpr int kAbSmall = 258;
float FloatAt(const uint8_t *p) {
  const uint32_t v = Word(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
// The box's radius over the smallest one to draw at 1 pixel, squared; < 0: not a camera's view, or at the camera itself.
float PixelsSquared(const uint8_t *box, const uint8_t *planes) {
  const float ex = FloatAt(box + 12), ey = FloatAt(box + 16), ez = FloatAt(box + 20);
  const float size = ex * ex + ey * ey + ez * ez;
  if (!(size < 64.0f * 64.0f))
    return -1.0f;
  const float nx = FloatAt(planes + 16), ny = FloatAt(planes + 20), nz = FloatAt(planes + 24);
  const float depth = -(nx * FloatAt(box) + ny * FloatAt(box + 4) + nz * FloatAt(box + 8) + FloatAt(planes + 28));
  if (!(depth > 1.0f))
    return -1.0f;
  const float s = nx * FloatAt(planes + 32) + ny * FloatAt(planes + 36) + nz * FloatAt(planes + 40);
  if (!(s > 0.1f && s < 0.99f))
    return -1.0f;
  return size * (560.0f * 560.0f) * (1.0f - s * s) / (depth * depth * s * s);
}
inline bool TooSmall(uint8_t *base, uint32_t box, uint32_t planes) {
  const int least = REXCVAR_GET(tasm_cull_small);  // tenths of a pixel; the menu changes it at once
  if (!least || !planes || banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) == kAbSmall)
    return false;
  const float size = PixelsSquared(At(base, box), At(base, planes));
  return size >= 0.0f && size * 100.0f < float(least * least);
}

// 1: native, 2: checked, 3: the game's code; 0: not looked yet.
int g_mode = 0;
[[gnu::cold, gnu::noinline]] int LookMode() {
#if defined(__aarch64__)
  g_mode = !REXCVAR_GET(tasm_cull_native) ? 3 : REXCVAR_GET(tasm_cull_check) ? 2 : 1;
#else
  g_mode = 3;
#endif
  return g_mode;
}
inline int Mode() {
  const int mode = g_mode ? g_mode : LookMode();
  return mode == 1 && banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) == kAbTarget ? 3 : mode;
}

thread_local bool t_checking = false;  // this thread runs the game's own code for the check
std::atomic<uint64_t> g_checked{0}, g_differ{0};
[[gnu::cold, gnu::noinline]] uint32_t Check(void (*game)(PPCContext &, uint8_t *), PPCContext &ctx, uint8_t *base, uint32_t ours,
                                            uint32_t which, uint32_t out_at, uint32_t out) {
  PPCContext copy = ctx;
  t_checking = true;
  game(copy, base);
  t_checking = false;
  const uint32_t theirs = copy.r3.u32;
  const bool differs = theirs != ours || (out_at && theirs == ~0u && Word(At(base, out_at)) != out);
  const uint64_t n = g_checked.fetch_add(1, std::memory_order_relaxed) + 1;
  if (differs) {
    const uint64_t d = g_differ.fetch_add(1, std::memory_order_relaxed) + 1;
    if (d <= 20 || (d & (d - 1)) == 0)
      REXLOG_WARN("[tasm] culling test {:08X}: {:08X}, the game's own {:08X} ({} of {} differ)", which, ours, theirs, d, n);
  } else if ((n & (n - 1)) == 0 && n >= 1024) {
    REXLOG_INFO("[tasm] culling tests checked: {}, {} differ", n, g_differ.load(std::memory_order_relaxed));
  }
  return theirs;
}
}  // namespace

#if defined(__aarch64__)
// tasm2-nx (2026-12-13): tasm_diag_cull_views: the box tests by the view's planes: what each view is and how large the
// boxes it lets through are, to see what a smallest size would leave out.
namespace {
struct ViewRow {
  uint32_t planes = 0, mask = 0;
  uint64_t tests = 0, in = 0, size[8] = {}, pixels[8] = {}, whole = 0;  // size: the box's radius under 0.25, 0.5, 1, 2, 4, 8, 16, more
  float p[6][4] = {};
};
std::mutex g_views_mutex;
std::vector<ViewRow> g_views;
auto g_views_last = std::chrono::steady_clock::now();
}  // namespace
[[gnu::cold, gnu::noinline]] static void ViewNote(uint8_t *base, uint32_t box, uint32_t mask, uint32_t planes, bool out) {
  std::lock_guard<std::mutex> lock(g_views_mutex);
  ViewRow *row = nullptr;
  for (ViewRow &r : g_views)
    if (r.planes == planes)
      row = &r;
  if (!row && g_views.size() < 400) {
    g_views.push_back({planes, mask});
    row = &g_views.back();
  }
  if (row) {
    row->mask |= mask;
    ++row->tests;
    const uint8_t *b = At(base, box);
    const float x = FloatAt(b + 12), y = FloatAt(b + 16), z = FloatAt(b + 20), r = std::sqrt(x * x + y * y + z * z);
    if (!out) {
      ++row->in;
      int k = 0;
      for (float s = 0.25f; k < 7 && r >= s; s *= 2)
        ++k;
      ++row->size[k];
      row->whole += !mask;
      const float px = PixelsSquared(b, At(base, planes));
      if (px >= 0.0f) {
        static constexpr float kPixels[7] = {1, 2, 3, 4, 6, 9, 14};
        for (k = 0; k < 7 && px >= kPixels[k] * kPixels[k];)
          ++k;
        ++row->pixels[k];
      }
    }
    for (int i = 0; i < 6; ++i)
      if (mask >> i & 1)
        for (int c = 0; c < 4; ++c)
          row->p[i][c] = FloatAt(At(base, planes) + i * 16 + c * 4);
  }
  const auto now = std::chrono::steady_clock::now();
  if (now - g_views_last < std::chrono::seconds(20))
    return;
  g_views_last = now;
  std::sort(g_views.begin(), g_views.end(), [](const ViewRow &a, const ViewRow &b) { return a.in > b.in; });
  uint64_t tests = 0, in = 0;
  for (const ViewRow &r : g_views)
    tests += r.tests, in += r.in;
  REXLOG_INFO("[tasm] cull views, 20 s: {} box tests of {} plane lists, {} in", tests, g_views.size(), in);
  for (size_t i = 0; i < g_views.size() && i < 12; ++i) {
    const ViewRow &r = g_views[i];
    std::string s;
    for (int k = 0; k < 8; ++k)
      s += fmt::format(" {}", r.size[k]);
    s += "; pixels <1 <2 <3 <4 <6 <9 <14 more:";
    for (int k = 0; k < 8; ++k)
      s += fmt::format(" {}", r.pixels[k]);
    s += fmt::format("; no plane {}; planes", r.whole);
    for (int k = 0; k < 6; ++k)
      if (r.mask >> k & 1)
        s += fmt::format(" ({:.2f} {:.2f} {:.2f} {:.1f})", r.p[k][0], r.p[k][1], r.p[k][2], r.p[k][3]);
    REXLOG_INFO("[tasm] view {:08X} mask {:X}: {} tests, {} in; radius <0.25 <0.5 <1 <2 <4 <8 <16 more:{}", r.planes,
                r.mask, r.tests, r.in, s);
  }
  g_views.clear();
}
#endif

// Each: false when the game's own code is to run, true with the answer in 'r3'.
#if defined(__aarch64__)
#define TASM_CULL(name, call, out_at, out)                       \
  const int mode = Mode();                                       \
  if (mode == 3 || (mode == 2 && t_checking)) [[unlikely]]       \
    return false;                                                \
  r3 = uint32_t(call);                                           \
  if (mode == 2) [[unlikely]] {                                  \
    ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c, ctx.r6.u64 = d; \
    r3 = Check(&sub_##name, ctx, base, r3, 0x##name##u, out_at, out); \
  }                                                              \
  return true;
#else
#define TASM_CULL(name, call, out_at, out) return false;
#endif

extern "C" bool TasmCull821A97F8(PPCContext &ctx, uint8_t *base, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t &r3) {
  TASM_CULL(821A97F8, BoxIn(base, a, b, c), 0, 0)
}
extern "C" bool TasmCull821A94F0(PPCContext &ctx, uint8_t *base, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t &r3) {
  TASM_CULL(821A94F0, SphereIn(base, a, b, c), 0, 0)
}
extern "C" bool TasmCull821828E0(PPCContext &ctx, uint8_t *base, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t &r3) {
#if defined(__aarch64__)
  static const bool views = REXCVAR_GET(tasm_diag_cull_views);
  if (views) [[unlikely]]
    ViewNote(base, a, b, c, BoxOut(base, a, b, c));
#endif
#if defined(__aarch64__)
  if (TooSmall(base, a, c)) {
    r3 = 1;
    return true;
  }
#endif
  TASM_CULL(821828E0, BoxOut(base, a, b, c), 0, 0)
}
// The mask out is written only when no occluder has the box whole, as the game does.
extern "C" bool TasmCull821A3D80(PPCContext &ctx, uint8_t *base, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t &r3) {
  uint32_t touched = 0;
#if defined(__aarch64__)
  const auto run = [&] {
    const int32_t in = BoxTouches(base, a, b, d, touched);
    if (in < 0 && Mode() != 2) {
      const uint32_t v = __builtin_bswap32(touched);
      std::memcpy(At(base, c), &v, 4);
    }
    return in;
  };
#endif
  TASM_CULL(821A3D80, run(), c, touched)
}

// tasm2-nx (2026-12-10, from TASM1's src/cpu/tasm_city_life.cpp; the user: "Lakukan sesuai urutan terbaik"): fewer
// people and cars in the city and a shorter detail distance of its tiles, while frames are slow (Auto, the defaults) or
// at a set share. TASM1's notes 60-61 say why: the game's main thread is the city's limit, and its time is spread over
// the engine's per-object code, so fewer city objects (and fewer tiles at high detail) is what takes it down.
//
// TASM2's part. The CityLifeManager's live limits are the globals at 0x82CED734 / 0x82CED738 (TASM1 0x82EFC63C): the
// game sets them from the manager's +504 / +508 (sub_827D1910, mode 2; TASM1 sub_823BA728, +500 / +504, mode 8) or to
// 50 / 100 (sub_827D1938), and its spawn queue (sub_827D25D8, TASM1 sub_823B88D8) refuses a new person or car of a kind
// whose count is over them. So a lower limit means no new ones, not that the visible ones vanish. TASM1 also scaled the
// pools when the manager is made (its constructor sub_823B2C78); TASM2's has no clear counterpart, so here a set share
// (75 / 50 %) is applied to the live limits too, at every frame, as Auto's lowest steps are.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>


REXCVAR_DEFINE_INT32(tasm_city_density, 0, "TASM",
                     "People and cars in the city, in percent of the game's own limits (100: as on the Xbox 360). "
                     "0: Auto, lowered (to tasm_city_auto_floor's floor) only while frames are slow")
    .range(0, 100);
REXCVAR_DEFINE_INT32(tasm_city_detail, 0, "TASM",
                     "The city's detail distance, in percent of the game's (100: as on the Xbox 360). 0: Auto, lowered "
                     "(to tasm_city_auto_floor's floor) only while frames are slow and the crowds are already at their lowest. "
                     "Under 10 is taken as 10")
    .range(0, 100);
// tasm2-nx (2026-12-11): how far the two Autos go. TASM1 6adad2dc took the detail to 50 % (was 60; Ryujinx cityd50:
// middle-distance buildings coarser, 16.2 -> 18.5 fps); option 6 (the user, "meski mengorbankan visual"): Low.
REXCVAR_DEFINE_INT32(tasm_city_auto_floor, 0, "TASM",
                     "How low the city's Autos go while frames are slow. 0 Normal: crowds and traffic to 50 %, detail "
                     "distance to 50 %. 1 Low: crowds to 25 %, detail to 40 %")
    .range(0, 1);

int TasmCityDistance();  // src/cpu/tasm_light.cpp
namespace {
std::atomic<uint8_t *> g_base{nullptr};  // the guest memory, as the generated call passes it (TasmCityDetail)
uint8_t *Base() { return g_base.load(std::memory_order_relaxed); }
// As the generated code's REX_RAW_ADDR.
uint8_t *At(uint8_t *base, uint32_t at) {
#if defined(_WIN32)
  return base + at + (at >= 0xE0000000u ? 0x1000u : 0u);
#else
  return base + at;
#endif
}
uint32_t Load(uint8_t *base, uint32_t at) {
  uint32_t v;
  std::memcpy(&v, At(base, at), 4);
  return __builtin_bswap32(v);
}
void Store(uint8_t *base, uint32_t at, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(At(base, at), &v, 4);
}
uint32_t Scaled(uint32_t v, int pct) {
  if (v == 0 || v > 0x10000u) return v;  // nothing there, or not a count
  const uint32_t s = uint32_t((uint64_t(v) * uint32_t(pct) + 50) / 100);
  return s ? s : 1;
}

constexpr uint32_t kLimits = 0x82CED734u;
using Clock = std::chrono::steady_clock;
struct Frames {  // the game's frame time, smoothed; the render thread's and the GPU's too
  double ema_ms = 33.3, render_ms = 0.0, gpu_ms = 0.0;
  Clock::time_point last{};
} g_frames;
// TASM1 f4ee7255 (its console test 17b, notes 69-70); tasm2-nx console test 1 (2026-12-11): Renut's recording thread
// the busiest. With fewer people the game thread is lighter but the port's render thread is not (its time follows the
// draws); a shorter detail distance (fewer tiles drawn in detail) is. So while the render thread is the slower of the two
// and over a frame's time, Auto lowers the detail first and the crowds only after it.
bool RenderBound() { return g_frames.render_ms > 32.0 && g_frames.render_ms > g_frames.gpu_ms + 1.0; }
// The detail Auto's scale, for DensityFrame; 0 while it cannot move (no area, or set by hand).
std::atomic<int> g_detail_scale{0};
int DetailLowest() { return REXCVAR_GET(tasm_city_auto_floor) ? 40 : 50; }
int DensityLowest() { return REXCVAR_GET(tasm_city_auto_floor) ? 25 : 50; }
std::atomic<bool> g_city{false};  // a city area has been loaded (its tiles copied: TasmCityDetail)

// The crowds. Auto: every half second the share steps 5 % down (to 50 %) while frames take over 36 ms, and 5 % up (to
// 100 %) while they take under 34.5 ms. A value the game writes itself (a mission, its own mode) is taken as the new one
// to scale, each of the two on its own.
struct Density {
  bool active = false;
  uint32_t wanted[2] = {}, written[2] = {};
  int scale = 100;
  Clock::time_point step{};
  uint32_t logged = 0;
} g_density;

void DensityFrame(uint8_t *base, Clock::time_point now, double ema) {
  Density &a = g_density;
  const int pct = REXCVAR_GET(tasm_city_density);
  if (pct >= 100) {
    if (a.active) {  // the game's own values back
      for (int i = 0; i < 2; ++i)
        if (Load(base, kLimits + 4 * i) == a.written[i]) Store(base, kLimits + 4 * i, a.wanted[i]);
      a.active = false;
    }
    return;
  }
  bool changed = false;
  for (int i = 0; i < 2; ++i) {
    const uint32_t v = Load(base, kLimits + 4 * i);
    if (!a.active || v != a.written[i]) {
      a.wanted[i] = v;
      changed = true;
    }
  }
  if (!a.active) {
    a.active = true;
    a.scale = 100;
    a.step = now;
  }
  const int before = a.scale;
  if (pct != 0) {
    a.scale = std::max(pct, 25);
  } else if (now - a.step >= std::chrono::milliseconds(500)) {
    a.step = now;
    // The render thread the limit: the crowds wait until the detail is as low as it goes (DetailFrame).
    const bool detail_first = RenderBound() && g_detail_scale.load(std::memory_order_relaxed) > DetailLowest();
    if (ema > 36.0 && !detail_first) a.scale = std::max(DensityLowest(), a.scale - 5);
    else if (ema < 34.5) a.scale = std::min(100, a.scale + 5);
  }
  if (a.scale != before) {
    changed = true;
    const uint32_t n = a.logged++;
    if (n < 24 || (n & 127) == 0)
      REXLOG_INFO("[tasm] city life{}: {} % (frames {:.1f} ms; render thread {:.1f}, GPU {:.1f}; limits {} / {})",
                  pct ? "" : " auto", a.scale, ema, g_frames.render_ms, g_frames.gpu_ms, a.wanted[0], a.wanted[1]);
  }
  if (!changed) return;
  for (int i = 0; i < 2; ++i) {
    const uint32_t v = Scaled(a.wanted[i], a.scale);
    a.written[i] = v;
    if (Load(base, kLimits + 4 * i) != v) Store(base, kLimits + 4 * i, v);
  }
}

// The city tiles' detail distances. sub_82937D50 (TASM1 sub_8298F2A0) picks each tile's detail by its squared distance
// (on the ground plane) from the view, against its entry's +40 (the tile at all), +44 and +48 (the finer details); the
// entries are 52 bytes, the tile manager's +484, their number its +444. sub_829378B8 (TASM1 sub_8298F190) fills them once
// per area load from the manager's three (+464, +468, +472), each replaced by the tile's own (+72, +76, +80 of its
// 408-byte record) when it has one; it calls TasmCityDetail between its loads and its copy. The two finer distances of
// every entry are scaled (squared, so by the share's square) from the frame after, from the values the copy wrote; the
// first stays the game's (whether a tile is there at all).
struct Detail {
  std::mutex lock;
  bool pending = false;  // an area load: the entries are read at the next frame
  bool valid = false;    // the entries are the ones the last area load made
  uint32_t manager = 0, entries = 0, count = 0;
  std::vector<float> game;     // per entry, its +40, +44 and +48 as the game wrote them
  uint32_t first_written[3] = {};  // the first entry's three, as stored now
  int scale = 100, applied = 100, applied_distance = 100;  // (tasm_city_distance, src/cpu/tasm_light.cpp: the +40)
  Clock::time_point step{};
  uint32_t logged = 0;
} g_detail;
constexpr uint32_t kEntrySize = 52, kEntryFirst = 40, kEntries = 484, kCount = 444;

int DistanceNow() { const int p = ::TasmCityDistance(); return p == 0 || p >= 100 ? 100 : std::max(p, 10); }

uint32_t Bits(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  return u;
}
float FloatOf(uint32_t u) {
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
float Scaled2(float squared, int pct) { return float(double(squared) * pct * pct / 10000.0); }

void WriteDetail(uint8_t *base, Detail &d, int pct) {
  if (Load(base, d.manager + kEntries) != d.entries || Load(base, d.manager + kCount) != d.count) {
    d.valid = false;  // the area is gone
    return;
  }
  for (uint32_t k = 0; k < 3; ++k)
    if (Load(base, d.entries + kEntryFirst + 4 * k) != d.first_written[k]) {
      d.valid = false;
      return;
    }
  const int distance = DistanceNow();
  for (uint32_t e = 0; e < d.count; ++e)
    for (uint32_t k = 0; k < 3; ++k)
      Store(base, d.entries + e * kEntrySize + kEntryFirst + 4 * k,
            Bits(Scaled2(d.game[e * 3 + k], k == 0 ? distance : std::min(pct, distance))));
  for (uint32_t k = 0; k < 3; ++k) d.first_written[k] = Load(base, d.entries + kEntryFirst + 4 * k);
  d.applied = pct;
  d.applied_distance = distance;
}

void DetailFrame(uint8_t *base, Clock::time_point now, double ema) {
  Detail &d = g_detail;
  std::lock_guard<std::mutex> hold(d.lock);
  const int pct = REXCVAR_GET(tasm_city_detail);
  if (d.pending) {  // the copy is done: what it wrote is the game's
    d.pending = false;
    d.entries = Load(base, d.manager + kEntries);
    d.count = Load(base, d.manager + kCount);
    d.valid = d.count != 0 && d.count < 0x10000u && d.entries >= 0x40000000u;
    if (d.valid) {
      d.game.resize(size_t(d.count) * 3);
      for (uint32_t e = 0; e < d.count; ++e)
        for (uint32_t k = 0; k < 3; ++k)
          d.game[e * 3 + k] = FloatOf(Load(base, d.entries + e * kEntrySize + kEntryFirst + 4 * k));
      for (uint32_t k = 0; k < 3; ++k) d.first_written[k] = Load(base, d.entries + kEntryFirst + 4 * k);
    }
    d.applied = 100;
    d.applied_distance = 100;
    d.step = now;
    if (d.valid && ((pct != 0 && pct < 100) || DistanceNow() < 100))
      WriteDetail(base, d, pct != 0 && pct < 100 ? std::max(pct, 10) : 100);
    return;
  }
  if (!d.valid || pct != 0) g_detail_scale.store(0, std::memory_order_relaxed);
  if (!d.valid) return;
  if (pct != 0) {  // a set share (or 100 %): written at the load; Auto left: back to it
    const int want = pct >= 100 ? 100 : std::max(pct, 10);  // TASM1 830bdbe7: down to 10 (was 40)
    if (d.applied != want || d.applied_distance != DistanceNow()) WriteDetail(base, d, want);
    d.scale = 100;
    return;
  }
  // Slower than the crowds (a tile's detail changing means streaming), and only once the crowds are as low as they go,
  // or first while the render thread is the limit (RenderBound): 10 % every 2 s, to DetailLowest; back up while frames are fast.
  if (now - d.step < std::chrono::seconds(2)) return;
  d.step = now;
  const bool crowds_low = REXCVAR_GET(tasm_city_density) != 0 || (g_density.active && g_density.scale <= DensityLowest()) ||
                         RenderBound();
  const int before = d.scale;
  if (ema > 36.0 && crowds_low) d.scale = std::max(DetailLowest(), d.scale - 10);
  else if (ema < 34.5) d.scale = std::min(100, d.scale + 10);
  g_detail_scale.store(d.scale, std::memory_order_relaxed);
  if (d.scale == d.applied && d.applied_distance == DistanceNow()) return;
  WriteDetail(base, d, d.scale);
  if (d.scale != before) {
    const uint32_t n = d.logged++;
    if (n < 24 || (n & 127) == 0)
      REXLOG_INFO("[tasm] city detail auto: {} % (frames {:.1f} ms; render thread {:.1f}, GPU {:.1f}){}", d.scale, ema,
                  g_frames.render_ms, g_frames.gpu_ms, d.valid ? "" : "; area gone");
  }
}

std::atomic<uint32_t> g_detail_calls{0};
}  // namespace

void TasmGpuFrame();
void TasmMenuButtonsFrame();  // src/cpu/tasm_menu_buttons.cpp

namespace renut::frame_stats {
void TasmRenderGpuMs(double &render, double &gpu);  // renut_engine/perf/frame_stats.cpp
// At every game frame (the Swap, renut_engine/perf/frame_stats.cpp).
void TasmCityLifeFrame() {
  TasmGpuFrame();  // src/cpu/tasm_gpu_test.cpp
  TasmMenuButtonsFrame();
  if (!g_city.load(std::memory_order_relaxed)) return;  // no city yet: the limits are not the city's
  uint8_t *const base = Base();
  if (!base) return;
  const auto now = Clock::now();
  Frames &f = g_frames;
  if (f.last != Clock::time_point{}) {
    const double ms = std::chrono::duration<double, std::milli>(now - f.last).count();
    if (ms < 500.0) {  // a load's pause is not a frame
      f.ema_ms += (ms - f.ema_ms) * 0.1;
      double render = 0.0, gpu = 0.0;
      TasmRenderGpuMs(render, gpu);
      f.render_ms += (render - f.render_ms) * 0.1;
      f.gpu_ms += (gpu - f.gpu_ms) * 0.1;
    }
  }
  f.last = now;
  DensityFrame(base, now, f.ema_ms);
  DetailFrame(base, now, f.ema_ms);
}
}  // namespace renut::frame_stats

// From sub_829378B8 (tools/tasm_city_life.py), before it copies the manager's distances to the tile entries.
extern "C" void TasmCityDetail(uint8_t *base, uint32_t manager, double *tile, double *medium, double *high) {
  g_base.store(base, std::memory_order_relaxed);
  const uint32_t n = g_detail_calls.fetch_add(1, std::memory_order_relaxed);
  if (n < 12 || (n & 1023) == 0)
    REXLOG_INFO("[tasm] city detail #{} (manager {:08X}): distances {:.0f} / {:.0f} / {:.0f} (tasm_city_detail {})", n,
                manager, std::sqrt(std::max(*tile, 0.0)), std::sqrt(std::max(*medium, 0.0)),
                std::sqrt(std::max(*high, 0.0)), REXCVAR_GET(tasm_city_detail));
  {
    Detail &d = g_detail;
    std::lock_guard<std::mutex> hold(d.lock);
    d.manager = manager;
    d.pending = true;
    d.valid = false;
  }
  g_city.store(true, std::memory_order_relaxed);
}

uint32_t TasmCityDetailCalls() { return g_detail_calls.load(std::memory_order_relaxed); }  // for src/cpu/tasm_gpu_test.cpp

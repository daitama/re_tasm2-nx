// tasm2-nx (2026-12-10, the user: menus with Nintendo's A = select, B = back, gameplay as it is): the game's input
// bindings, as TASM2's InputManager keeps them (read from sub_826BE2A0, the Wii U's AddBindingMultiInput by name, which
// the 360 build never calls: its ApplyInputMap sub_826BECD0 and the init sub_8246F918 do the same inline).
//   this + 4 * (4 * player + context + 1671) -> the context's logic inputs, 56 bytes each: up to 6 bindings of 8 bytes
//   (+0 a pointer to its HWInputData, +4 how many), their count at +55.
//   HWInputData, 28 bytes: +0 media (1 = the Xbox pad), +4 the button (0 A, 1 B, 2 X, 3 Y: the glyph table at
//   0x82099424 that sub_8246F810 reads).
// ApplyInputMap: r4 a table of 59 logic inputs (the ids at 0x820D8E28), 112 bytes each (4 HWInputData), r5 player,
// r6 the map (0/1).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include <rex/cvar.h>
#include <rex/platform.h>  // REX_PLATFORM_SWITCH
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

// tasm2-nx (2026-12-22): on TASM1's key, the game menu's one Button layout row (it was tasm_menu_nintendo_ab here). The PC
// build has neither key: Xbox buttons there.
#if REX_PLATFORM_SWITCH
REXCVAR_DECLARE(bool, input_xbox_layout);     // switch_input_driver.cpp
REXCVAR_DECLARE(bool, input_nintendo_menus);  // sdk/src/ui/window_switch.cpp
#endif
REXCVAR_DEFINE_BOOL(tasm_log_bindings, false, "TASM", "Log the game's input bindings as it makes them (a test)");

namespace {
// As the generated code's REX_RAW_ADDR (the manager lives at 0xF... on the 360's physical heap).
uint8_t* At(uint8_t* base, uint32_t at) {
#if defined(_WIN32)
  return base + at + (at >= 0xE0000000u ? 0x1000u : 0u);
#else
  return base + at;
#endif
}

uint32_t Word(uint8_t* base, uint32_t at) {
  uint32_t v;
  std::memcpy(&v, At(base, at), 4);
  return __builtin_bswap32(v);
}

bool Guest(uint32_t at) { return at >= 0x10000000u && at < 0xFFFF0000u; }

void Dump(uint8_t* base, uint32_t self, const char* why) {
  static std::mutex m;
  std::lock_guard<std::mutex> lock(m);
  REXLOG_INFO("[tasm] bindings ({}), manager {:08X}", why, self);
  for (uint32_t context = 0; context < 4; ++context) {
    const uint32_t list = Word(base, self + 4 * (context + 1671));
    if (!Guest(list)) continue;
    std::string line;
    for (uint32_t logic = 0; logic < 128; ++logic) {
      const uint32_t rec = list + logic * 56;
      const uint32_t count = *At(base, rec + 55);
      if (count == 0 || count > 6) continue;
      char text[64];
      std::snprintf(text, sizeof(text), " %u:", logic);
      line += text;
      for (uint32_t j = 0; j < count; ++j) {
        const uint32_t hw = Word(base, rec + 8 * j);
        const uint32_t n = *At(base, rec + 8 * j + 4);
        if (!Guest(hw)) continue;
        line += j ? "|" : "";
        for (uint32_t k = 0; k < n && k < 4; ++k) {
          std::snprintf(text, sizeof(text), "%s%u/%u", k ? "+" : "", Word(base, hw + 28 * k), Word(base, hw + 28 * k + 4));
          line += text;
        }
      }
    }
    REXLOG_INFO("[tasm] context {} ({:08X}):{}", context, list, line);
  }
}
}  // namespace

REX_EXTERN(__imp__sub_826BECD0);
REX_HOOK_RAW(sub_826BECD0) {
  const uint32_t self = ctx.r3.u32, player = ctx.r5.u32, map = ctx.r6.u32;
  __imp__sub_826BECD0(ctx, base);
  if (REXCVAR_GET(tasm_log_bindings) && player == 0) Dump(base, self, map ? "map 1" : "map 0");
}

// The menus' A and B. The game's own bindings (sub_8246F918, every context) give its logic inputs below 53 to the
// menus and the generic buttons, and the control presets (53-112, ApplyInputMap, 59 of them) to gameplay; the Wii U
// version did the same split and bound its menus' accept / back to the GamePad's A / B (right / bottom) while jump
// and the rest stayed by position. Here the logic inputs below 53 get the Xbox pad's A and B swapped: with the port's
// buttons by position (Switch A = Xbox B), Switch A selects and B goes back, and the prompts follow, since the game
// draws a logic input's glyph from its binding.
namespace {
// Every player's tables, and again about once a second (console test 1, 2026-12-11: the icons followed but the
// navigation did not; in Ryujinx only player 1's tables exist at the init, so another player's, or tables the game
// makes again later, were left as they were). Each Xbox A/B button of a menu binding is remembered with the value it
// was given: one that still holds it is left alone, one that the game wrote again (or a new one) is swapped.
std::mutex g_swap_mutex;
std::map<uint32_t, uint32_t> g_given;  // HWInputData +4 -> the button this file wrote there
uint8_t* g_base = nullptr;
std::atomic<uint32_t> g_manager{0};

uint32_t SwapMenuAB(uint8_t* base, uint32_t self, uint32_t* players) {
  std::lock_guard<std::mutex> lock(g_swap_mutex);
  uint32_t swapped = 0;
  std::set<uint32_t> lists, seen;
  for (uint32_t slot = 0; slot < 16; ++slot) {
    const uint32_t list = Word(base, self + 4 * (slot + 1671));
    if (!Guest(list) || !lists.insert(list).second) continue;
    *players |= 1u << (slot / 4);
    for (uint32_t logic = 0; logic < 53; ++logic) {
      const uint32_t rec = list + logic * 56;
      const uint32_t count = *At(base, rec + 55);
      if (count > 6) continue;
      for (uint32_t j = 0; j < count; ++j) {
        const uint32_t hw = Word(base, rec + 8 * j);
        const uint32_t n = *At(base, rec + 8 * j + 4);
        if (!Guest(hw)) continue;
        for (uint32_t k = 0; k < n && k < 4; ++k) {
          const uint32_t at = hw + 28 * k;
          const uint32_t button = Word(base, at + 4);
          if (Word(base, at) != 1 || button > 1 || !seen.insert(at).second) continue;
          const auto given = g_given.find(at);
          if (given != g_given.end() && given->second == button) continue;  // already ours
          const uint32_t other = button ^ 1u, big = __builtin_bswap32(other);
          std::memcpy(At(base, at + 4), &big, 4);
          g_given[at] = other;
          ++swapped;
        }
      }
    }
  }
  return swapped;
}

bool SwapOn() {
#if REX_PLATFORM_SWITCH
  // Read once: the game's menus take it at start, as the row says.
  static const bool on = REXCVAR_GET(input_nintendo_menus) && REXCVAR_GET(input_xbox_layout);
  return on;
#else
  return false;
#endif
}
}  // namespace

REX_EXTERN(__imp__sub_8246F918);
// tasm2-nx (2026-12-26, the user's clean install: "B Select, A Back" while A selected): the game keeps the menus' button
// texts made ahead, 100 of them (sub_826BE070, its InputManager's slot 124), and makes them when a control map is set:
// inside sub_8246F918, so before the swap below, and once more when it has read saved settings. Without a save nothing
// made them again, and the first session's menus showed the disc's A and B. They are made again after the swap.
REX_EXTERN(__imp__sub_826BE070);
REX_HOOK_RAW(sub_8246F918) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_8246F918(ctx, base);
  if (!Guest(self)) return;
  if (SwapOn()) {
    uint32_t players = 0;
    const uint32_t swapped = SwapMenuAB(base, self, &players);
    if (swapped) {
      const auto result = ctx.r3;
      ctx.r3.u64 = self;
      __imp__sub_826BE070(ctx, base);
      ctx.r3 = result;
    }
    g_base = base;
    g_manager.store(self, std::memory_order_release);
    // A warning, so that the console's release log (warnings only) shows it.
    REXLOG_WARN("[tasm] menus: A selects, B goes back ({} bindings swapped, players mask {:X})", swapped, players);
  } else {
    REXLOG_INFO("[tasm] menus: Xbox buttons");
  }
  if (REXCVAR_GET(tasm_log_bindings)) Dump(base, self, "sub_8246F918");
}

// At every game frame (src/cpu/tasm_city_life.cpp): every 30th, the menu bindings checked again.
void TasmMenuButtonsFrame() {
  static uint32_t frame = 0, logged = 0;
  const uint32_t self = g_manager.load(std::memory_order_acquire);
  if (!self || ++frame % 30 || !SwapOn()) return;
  uint32_t players = 0;
  const uint32_t swapped = SwapMenuAB(g_base, self, &players);
  if (swapped && logged < 32) {
    ++logged;
    REXLOG_WARN("[tasm] menus: {} bindings made again by the game, swapped (players mask {:X})", swapped, players);
  }
}

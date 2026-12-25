// tasm2-nx (2026-12-24, console test 12: the sound breaks up while frames drop). Wwise hands its mix to one XAudio2 voice
// in blocks of 256 samples (5.33 ms) and keeps two of them ahead. XAudio2 never waits for a voice: with both blocks
// played and the next not mixed yet (Wwise waiting for a core, or the engine catching up with several passes in a row)
// it mixes silence, and that hole then goes through the 64 ms queued behind it (audio_switch_frames_in_queue 12) unhealed.
// The profiler counted them: 247 to 970 silent blocks a session, more than the 89 to 303 requests that found no data.
//
// The engine's thread calls the voice's OnVoiceProcessingPassStart (sub_82311DF8) before it mixes; here it waits there
// until Wwise has a block ready, so the queue behind pays for the delay and nothing is lost. At most
// tasm_audio_sink_wait_ms, and after a wait that ran out not again before Wwise has delivered: with Wwise stopped (a
// suspended engine) the other voices play on.
//
// The callback's object lies 28 bytes into Wwise's sink: +36 is the count of blocks mixed and not yet played out
// (sub_82311CA8 / sub_82311D40 add one, OnBufferEnd takes one away).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>

REXCVAR_DEFINE_INT32(tasm_audio_sink_wait_ms, 52, "TASM/Audio",
                     "The sound engine's mixer waits up to this many ms for Wwise's next block when it has none, instead "
                     "of mixing silence; the frames queued before the output cover the wait. 0: silence, as the game")
    .range(0, 200);

namespace {
using Clock = std::chrono::steady_clock;

uint32_t BlocksReady(const uint8_t *base, uint32_t callback) {
  return __builtin_bswap32(
      reinterpret_cast<const std::atomic<uint32_t> *>(base + callback + 36)->load(std::memory_order_acquire));
}

// The engine's thread only.
struct Waits {
  uint64_t passes = 0, waited = 0, gave_up = 0, us = 0;
  uint32_t longest_us = 0;
  bool ran_out = false, fed = false;
  Clock::time_point report = Clock::now();
} g_waits;

void WaitForBlock(const uint8_t *base, uint32_t callback, int32_t most_ms) {
  Waits &w = g_waits;
  ++w.passes;
  if (BlocksReady(base, callback) != 0) [[likely]] {
    w.ran_out = false;
    w.fed = true;
  } else if (w.fed && !w.ran_out) {
    const auto start = Clock::now();
    const auto until = start + std::chrono::milliseconds(most_ms);
    auto now = start;
    do {
      std::this_thread::sleep_for(std::chrono::microseconds(200));
      now = Clock::now();
    } while (BlocksReady(base, callback) == 0 && now < until);
    const uint32_t us = uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(now - start).count());
    ++w.waited;
    w.us += us;
    w.longest_us = std::max(w.longest_us, us);
    if (BlocksReady(base, callback) == 0) {
      w.ran_out = true;
      ++w.gave_up;
    }
  }
  if ((w.passes & 255) == 0) {
    const auto now = Clock::now();
    if (now - w.report >= std::chrono::seconds(20)) {
      REXLOG_INFO("[tasm] sound: {} of {} mixer passes waited for Wwise, {:.1f} ms in all, the longest {:.1f} ms, {} ran out "
                  "({:.0f} s; tasm_audio_sink_wait_ms {})",
                  w.waited, w.passes, double(w.us) / 1000.0, double(w.longest_us) / 1000.0, w.gave_up,
                  std::chrono::duration<double>(now - w.report).count(), most_ms);
      w.passes = w.waited = w.gave_up = w.us = 0;
      w.longest_us = 0;
      w.report = now;
    }
  }
}
}  // namespace

REX_EXTERN(__imp__sub_82311DF8);
REX_HOOK_RAW(sub_82311DF8) {
  if (const int32_t most_ms = REXCVAR_GET(tasm_audio_sink_wait_ms); most_ms > 0)
    WaitForBlock(base, ctx.r3.u32, most_ms);
  __imp__sub_82311DF8(ctx, base);
}

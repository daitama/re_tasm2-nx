// tasm2-nx (2026-12-12): counts and checks the game's free-block searches, for tools/tasm_heap_bins.py --diag (which says
// how the lists work). Called by a test build only, with the heap's lock held, before the game's own search.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include <rex/logging.h>

#include <fmt/format.h>

namespace {
uint32_t Word(const uint8_t *base, uint32_t at) {
  uint32_t v;
  std::memcpy(&v, base + at, 4);
  return __builtin_bswap32(v);
}
struct Stats {
  uint64_t searches = 0, none = 0, skipped = 0, walked = 0, most = 0, wrong = 0, exact = 0;
  uint64_t in_bin[12] = {}, searches_bin[12] = {}, found_first = 0;
} g_stats[2];
std::mutex g_lock;
std::chrono::steady_clock::time_point g_last = std::chrono::steady_clock::now();
}  // namespace

extern "C" void TasmHeapDiag(uint8_t *base, uint32_t heap, uint32_t size, uint32_t start, uint32_t align, uint32_t front,
                             int kind) {
  const uint32_t next_at = kind ? 12 : 0, size_at = kind ? 24 : 12;
  const uint32_t first =
      std::max(start, std::min<uint32_t>(26u - uint32_t(__builtin_clz((size - (size != 0)) | 63u)), 11u));
  uint64_t skipped = 0, walked = 0, wrong = 0, per[12] = {};
  bool found = false, exact = false;
  uint32_t found_bin = 12;
  for (uint32_t b = start; b < 12 && !found; ++b) {
    uint32_t at = Word(base, Word(base, heap + 60 + 4 * b) + next_at), best = ~0u;
    for (; at; at = Word(base, at + next_at)) {
      const uint32_t have = Word(base, at + size_at) & (kind ? ~0u : 0x3FFFFFFFu);
      if (b < first) {
        ++skipped;
        wrong += have >= size;
        continue;
      }
      ++walked;
      ++per[b];
      if (have < size || have > best) continue;
      const uint32_t from = kind ? Word(base, at + 20) : at + 16;
      const uint32_t aligned = (from + align - 1) & ~(align - 1), gap = aligned - from;
      uint32_t need = size;
      if (front) need += gap < front ? (gap + align - 1 + front) & ~(align - 1) : 0;
      if (int32_t(have - gap) < int32_t(need)) continue;
      best = have;
      found = true;
      exact = have < size + 16;
      if (b <= 6) break;
    }
    if (found) found_bin = b;
  }
  std::lock_guard<std::mutex> hold(g_lock);
  Stats &s = g_stats[kind & 1];
  ++s.searches;
  s.none += !found;
  s.skipped += skipped;
  s.walked += walked;
  s.most = std::max(s.most, walked);
  s.wrong += wrong;
  s.exact += exact;
  s.found_first += found_bin == first;
  ++s.searches_bin[first];
  for (int b = 0; b < 12; ++b) s.in_bin[b] += per[b];
  const auto now = std::chrono::steady_clock::now();
  if (now - g_last < std::chrono::seconds(20)) return;
  g_last = now;
  for (int k = 0; k < 2; ++k) {
    Stats &t = g_stats[k];
    std::string bins;
    for (int b = 0; b < 12; ++b) bins += fmt::format(" {}:{}/{}", b, t.searches_bin[b], t.in_bin[b]);
    REXLOG_INFO("[tasm] heap searches ({}), 20 s: {} ({} found nothing, {} in their first list, {} exact); blocks walked {} "
                "(most {}), skipped lists held {} ({} large enough: must be 0); list:searches/blocks{}",
                k ? "textures" : "main", t.searches, t.none, t.found_first, t.exact, t.walked, t.most, t.skipped, t.wrong, bins);
    t = {};
  }
}

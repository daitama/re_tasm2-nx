// tasm2-nx (2026-12-13, the user: "thread utama game di kota"). The game's own memcpy (sub_823DDA70, the XDK's: a byte
// head to 8-byte alignment, then 128-byte blocks with dcbt/dcbtst, then a byte tail; r3 kept) and memset (sub_823DB0C0:
// bytes to 4-byte alignment, 16-byte blocks of the low byte repeated, then words and bytes; r3 kept) were 3-4 % and 3 % of
// the main thread's samples in the city (Ryujinx t2_main1, -Stacks), run as translated PowerPC a byte or a word at a time.
// Here they are the host's (NEON) copy and fill, from their heads (tools/tasm_memops.py, a step of post_codegen.py),
// with the store cards marked after the bytes as the translated stores do (REX_STORE_*_C, rex/system/xmemory.h).
// The physical views from 0xE0000000 are where the generated code puts them (rex::memory::detail::PhysicalHostOffset:
// 4 KB further on under Windows, none on the Switch; a fixed 4 KB here hung the game at its first locks, t2_main3).
// Most of the game's heaps are there (t2_main2 sent them all to the game's code, 4 % of the thread in the fallback's
// log). Left to the game's code: a range that wraps or crosses 0xE0000000, and a copy onto an overlapping higher range (the
// game's forward copy is not a memmove there). Onto a lower one (t2_main4: 4 bytes down, up to 150 KB) every byte is
// read before it is written over, as in a memmove.
// The registers the game's code would leave changed (r4-r12, ctr, cr) are volatile in the calling convention.
#include <atomic>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/xmemory.h>

REXCVAR_DEFINE_BOOL(tasm_memops_native, true, "TASM",
                    "The game's memcpy and memset as the host's (off: the game's own code, translated)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" uint32_t TasmTlsOwner(uint32_t lo, uint32_t hi, uint32_t *slot);  // sdk/src/system/xthread.cpp
extern "C" uint32_t TasmCurrentHandle();

namespace {
std::atomic<int8_t> g_on{-1};
std::atomic<uint32_t> g_fallback{0};

inline bool On() {
  int8_t v = g_on.load(std::memory_order_relaxed);
  if (v < 0) [[unlikely]] {
    v = REXCVAR_GET(tasm_memops_native) ? 1 : 0;
    g_on.store(v, std::memory_order_relaxed);
    REXLOG_INFO("[tasm] memcpy / memset: {}", v ? "the host's" : "the game's code");
  }
  return v != 0;
}

// One run of host bytes (not wrapping, not crossing 0xE0000000): as REX_RAW_ADDR, else null.
inline uint8_t *Host(uint8_t *base, uint32_t at, uint32_t n) {
  if (at < 0xE0000000u) return n <= 0xE0000000u - at ? base + at : nullptr;
  return n <= 0xFFFFFFFFu - at + 1 ? base + at + rex::memory::detail::PhysicalHostOffset(at) : nullptr;
}

// The cards are the guest window's first MB: by its base, since the PC's runtime is a DLL (g_store_cards does not link).
inline void Cards(uint8_t *base, uint32_t at, uint32_t n) {
#if defined(__aarch64__)
  __asm__ volatile("dmb ishst" ::: "memory");  // the bytes before the cards (as the translated stores' order)
#else
  std::atomic_thread_fence(std::memory_order_release);
#endif
  rex::memory::MarkStoreCardsAt(base, at, n);
}

// tasm2-nx (console test 4's crash): a copy or fill over a live thread's TLS slots is logged (the bytes still go).
std::atomic<uint32_t> g_tls_hits{0};
inline void TlsCheck(const char *what, uint32_t dst, uint32_t other, uint32_t n) {
  if (dst >= 0xE0000000u) return;
  uint32_t slot = 0;
  const uint32_t owner = TasmTlsOwner(dst, dst + n, &slot);
  if (!owner) [[likely]] return;
  const uint32_t k = g_tls_hits.fetch_add(1, std::memory_order_relaxed);
  if (k < 32 || (k & 0x3FF) == 0)
    REXLOG_ERROR("[tasm] {} over the TLS of thread {:08X} (slot {}): {:08X} {:08X} {} bytes, on thread {:08X} (#{})",
                 what, owner, slot, dst, other, n, TasmCurrentHandle(), k);
}

void Fallback(const char *what, uint32_t a, uint32_t b, uint32_t n) {
  const uint32_t k = g_fallback.fetch_add(1, std::memory_order_relaxed);
  if (k < 8 || (k & 0xFFFF) == 0)
    REXLOG_INFO("[tasm] {} left to the game's code (#{}): {:08X} {:08X} {}", what, k, a, b, n);
}
}  // namespace

extern "C" bool TasmMemcpy(uint8_t *base, uint32_t dst, uint32_t src, uint32_t n) {
  if (!On()) return false;
  if (n == 0) return true;
  uint8_t *d = Host(base, dst, n);
  const uint8_t *s = Host(base, src, n);
  if (!d || !s || (dst > src && dst - src < n)) {
    Fallback("memcpy", dst, src, n);
    return false;
  }
  TlsCheck("memcpy", dst, src, n);
  if (dst < src && src - dst < n) std::memmove(d, s, n);
  else if (dst != src) std::memcpy(d, s, n);
  Cards(base, dst, n);
  return true;
}

extern "C" bool TasmMemset(uint8_t *base, uint32_t dst, uint32_t value, uint32_t n) {
  if (!On()) return false;
  if (n == 0) return true;
  uint8_t *d = Host(base, dst, n);
  if (!d) {
    Fallback("memset", dst, value, n);
    return false;
  }
  TlsCheck("memset", dst, value, n);
  std::memset(d, int(value & 0xFFu), n);
  Cards(base, dst, n);
  return true;
}

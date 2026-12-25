// tasm2-nx (2026-12-13, the user: "Kerjakan juga dekoder suara yang belum dioptimasi"): the symbols of Wwise's Vorbis
// (Tremor with packed codebooks), called by tools/tasm_vorbis.py's lines at the head of the game's functions.
//
//   sub_82354B98 (book, bits): one symbol. The game walks the book's tree bit by bit, with a branch per bit that no
//                predictor knows. Here a table of the next 8 bits gives the symbol and its length at once, or for a longer
//                code the node to walk on from as the game does. Its places are filled when first used.
//   sub_82354F48 (book, int *out, bits, n, point): symbols as vectors, added to 'out' (residue types 0 and 1).
//   sub_823550F8 (book, int **out, offset, bits, n, point): the same for two interleaved channels (type 2).
//   sub_823543E8: the game reads a book from a stream's header: every table made so far is dropped (a book's memory may be
//                a new book's). No one decodes with a book that is still being read.
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc.h>

REXCVAR_DEFINE_BOOL(tasm_vorbis_native, true, "TASM",
                    "The sound decoder's symbols by table, in native code. Off: the game's own code");
REXCVAR_DEFINE_BOOL(tasm_vorbis_check, false, "TASM",
                    "With tasm_vorbis_native: every call by the game's own code too, and a log line for a different answer");

extern "C" void sub_82354B98(PPCContext &ctx, uint8_t *base);
extern "C" void sub_82354F48(PPCContext &ctx, uint8_t *base);
extern "C" void sub_823550F8(PPCContext &ctx, uint8_t *base);

namespace {
constexpr int kBits = 8;
constexpr uint32_t kMostDim = 24;  // the game's own vector on its stack has room for 24

uint32_t Word(const uint8_t *p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
uint32_t Half(const uint8_t *p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}
void Put(uint8_t *p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

struct Symbol {
  uint32_t entry, length;
};
// The game's walk (Tremor's decode_packed_entry_number) from the node 'at' (0: the root) over the bits 'w', 'most' of them.
// length > most: no leaf there, and 'entry' is the node reached.
Symbol Walk(const uint8_t *base, uint32_t table, uint32_t node, uint32_t leaf, int most, uint32_t w, uint32_t at = 0) {
  const auto b1 = [&](uint32_t i) { return uint32_t(base[uint32_t(table + i)]); };
  const auto b2 = [&](uint32_t i) { return Half(base + uint32_t(table + i * 2)); };
  int i = 0;
  if (node == 1 && leaf == 1) {
    for (; i < most; ++i, w >>= 1)
      if ((at = b1(at * 2 + (w & 1))) & 0x80)
        break;
    at &= 0x7F;
  } else if (node == 1) {
    for (; i < most; ++i, w >>= 1) {
      const uint32_t bit = w & 1, next = b1(at + bit);
      if (next & 0x80) {
        at = next << 8 | b1(at + bit + 1 + (!bit || (b1(at) & 0x80)));
        break;
      }
      at = next;
    }
    at &= 0x7FFF;
  } else if (node == 2 && leaf == 1) {
    for (; i < most; ++i, w >>= 1)
      if ((at = b2(at * 2 + (w & 1))) & 0x8000)
        break;
    at &= 0x7FFF;
  } else if (node == 2) {
    for (; i < most; ++i, w >>= 1) {
      const uint32_t bit = w & 1, next = b2(at + bit);
      if (next & 0x8000) {
        at = next << 16 | b2(at + bit + 1 + (!bit || (b2(at) & 0x8000)));
        break;
      }
      at = next;
    }
    at &= 0x7FFFFFFF;
  } else {
    for (; i < most; ++i, w >>= 1)
      if ((at = Word(base + uint32_t(table + (at * 2 + (w & 1)) * 4))) & 0x80000000u)
        break;
    at &= 0x7FFFFFFF;
  }
  return {at, uint32_t(i) + 1};
}

std::atomic<uint32_t> g_books{1};  // counts the books read
std::atomic<uint64_t> g_made{0};
constexpr uint32_t kOn = 15, kWhole = 14;
// The tables of one thread. A book's table is at its hash or up to kNear - 1 places on, so that two books in use at once do
// not keep taking each other's.
constexpr uint32_t kTables = 256, kNear = 8;
struct Tables {
  struct Tag {
    uint32_t at = 0, form = 0, books = 0;
  } tag[kTables];
  // The low four bits: 1-8 = the code's length, under its entry; kOn = longer, under the node to walk on from;
  // kWhole = to be walked from the root each time; 0 = not used yet.
  uint32_t symbol[kTables][1 << kBits];
};
thread_local std::unique_ptr<Tables> t_tables;

[[gnu::noinline]] uint32_t *Find(Tables &t, uint32_t home, uint32_t at, uint32_t form, uint32_t books) {
  uint32_t to = home;
  bool free = t.tag[home].books != books;
  for (uint32_t i = 1; i < kNear; ++i) {
    const uint32_t here = (home + i) % kTables;
    const Tables::Tag &g = t.tag[here];
    if (g.at == at && g.form == form && g.books == books)
      return t.symbol[here];
    if (!free && g.books != books)
      to = here, free = true;
  }
  std::memset(t.symbol[to], 0, sizeof(t.symbol[to]));
  t.tag[to] = {at, form, books};
  g_made.fetch_add(1, std::memory_order_relaxed);
  return t.symbol[to];
}

// A book's decoding fields, and the reader of the bits: {bit in the byte, the byte, bytes left}.
class Reader {
 public:
  Reader(uint8_t *base, uint32_t book, uint32_t bits) : base_(base), state_(base + bits) {
    const uint8_t *b = base + book;
    most_ = int32_t(Word(b + 12));
    at_ = Word(b + 16);
    node_ = Word(b + 20);
    leaf_ = Word(b + 24);
    ok_ = most_ > 0 && most_ <= 32 && node_ < 256 && leaf_ < 256;
    if (!ok_)
      return;
    bit_ = Word(state_);
    byte_ = Word(state_ + 4);
    left_ = Word(state_ + 8);
    ok_ = bit_ < 8;
    if (!t_tables) [[unlikely]]
      t_tables = std::make_unique<Tables>();
    if (!ok_)
      return;
    const uint32_t books = g_books.load(std::memory_order_acquire), form = uint32_t(most_) << 16 | leaf_ << 8 | node_;
    const uint32_t home = at_ * 0x9E3779B1u >> 24;
    const Tables::Tag &g = t_tables->tag[home];
    symbol_ = g.at == at_ && g.form == form && g.books == books ? t_tables->symbol[home] : Find(*t_tables, home, at_, form, books);
  }
  bool ok() const { return ok_; }
  uint32_t Next() {
    const uint8_t *p = base_ + byte_;
    uint64_t v;
    if ((byte_ & 0xFFF) <= 0xFF8) [[likely]] {
      std::memcpy(&v, p, 8);
    } else {  // the stream may end with its page: only the bytes the game would read
      v = 0;
      for (uint32_t i = 0; i * 8 < bit_ + uint32_t(most_); ++i)
        v |= uint64_t(p[i]) << i * 8;
    }
    v >>= bit_;
    uint32_t entry, length;
    const uint32_t s = symbol_[v & ((1u << kBits) - 1)];
    if (s & 15 && (s & 15) <= uint32_t(kBits)) [[likely]] {
      entry = s >> 4, length = s & 15;
    } else {
      const Symbol found = Long(s, v);
      entry = found.entry, length = found.length;
    }
    bit_ += length;
    byte_ += bit_ >> 3;
    left_ -= bit_ >> 3;
    bit_ &= 7;
    return entry;
  }
  void Done() {
    Put(state_, bit_);
    Put(state_ + 4, byte_);
    Put(state_ + 8, left_);
  }

 private:
  [[gnu::noinline]] Symbol Long(uint32_t s, uint64_t v) {
    const uint32_t w = uint32_t(v) & (most_ == 32 ? ~0u : (1u << most_) - 1);
    if (!s) {  // the first time these bits come
      s = kWhole;
      const Symbol head = Walk(base_, at_, node_, leaf_, most_ < kBits ? most_ : kBits, w);
      if (head.entry < 1u << 28) {
        if (int(head.length) <= most_ && head.length <= uint32_t(kBits))
          s = head.entry << 4 | head.length;
        else if (most_ > kBits)
          s = head.entry << 4 | kOn;
      }
      symbol_[v & ((1u << kBits) - 1)] = s;
      if ((s & 15) <= uint32_t(kBits))
        return head;
    }
    if ((s & 15) == kWhole)
      return Walk(base_, at_, node_, leaf_, most_, w);
    const Symbol tail = Walk(base_, at_, node_, leaf_, most_ - kBits, w >> kBits, s >> 4);
    return {tail.entry, tail.length + kBits};
  }

  uint8_t *base_, *state_;
  uint32_t *symbol_ = nullptr;
  uint32_t at_, node_, leaf_, bit_ = 0, byte_ = 0, left_ = 0;
  int32_t most_;
  bool ok_;
};

// PowerPC's shifts: six bits of the count.
uint32_t Slw(uint32_t v, uint32_t n) { return n & 32 ? 0 : v << (n & 31); }
uint32_t Srw(uint32_t v, uint32_t n) { return n & 32 ? 0 : v >> (n & 31); }
uint32_t Sraw(uint32_t v, uint32_t n) { return uint32_t(int32_t(v) >> (n & 32 ? 31 : n & 31)); }

// A symbol's vector: its values are fields of the symbol itself or of a list, times 'times', shifted to 'point', plus 'add'.
class Values {
 public:
  Values(const uint8_t *base, uint32_t book, uint32_t point) {
    const uint8_t *b = base + book;
    dim_ = Word(b);
    plain_ = Word(b + 28) == 1;
    const uint32_t wide = Word(b + 48);
    step_ = plain_ ? wide : Word(b + 52);
    mask_ = Slw(1, step_) - 1;
    two_ = int32_t(wide) > 8;
    list_ = base + (plain_ ? 0 : Word(b + 56));
    const int32_t least = int32_t(point - Word(b + 36));
    add_ = least > 0 ? Sraw(Word(b + 32), uint32_t(least)) : Slw(Word(b + 32), uint32_t(-least));
    times_ = Word(b + 40);
    const int32_t by = int32_t(point - Word(b + 44));
    right_ = by > 0;
    by_ = uint32_t(right_ ? by : -by);
  }
  bool ok() const { return dim_ - 1 < kMostDim; }
  uint32_t dim() const { return dim_; }
  uint32_t Take(uint32_t &symbol) const {
    uint32_t v = symbol & mask_;
    symbol = Srw(symbol, step_);
    if (!plain_)
      v = two_ ? Half(list_ + size_t(v) * 2) : list_[v];
    v *= times_;
    return (right_ ? Sraw(v, by_) : Slw(v, by_)) + add_;
  }

 private:
  const uint8_t *list_;
  uint32_t dim_, step_, mask_, add_, times_, by_;
  bool plain_, two_, right_;
};

bool Entry(uint8_t *base, uint32_t book, uint32_t bits, uint32_t &entry) {
  Reader in(base, book, bits);
  if (!in.ok()) [[unlikely]]
    return false;
  entry = in.Next();
  in.Done();
  return true;
}
bool Add(uint8_t *base, uint32_t book, uint32_t out, uint32_t bits, int32_t n, uint32_t point) {
  if (n <= 0)
    return true;
  const Values values(base, book, point);
  Reader in(base, book, bits);
  if (!in.ok() || !values.ok()) [[unlikely]]
    return false;
  uint8_t *p = base + out;
  for (int32_t i = 0; i < n; i += int32_t(values.dim())) {
    uint32_t symbol = in.Next();
    for (uint32_t k = values.dim(); k; --k, p += 4)
      Put(p, Word(p) + values.Take(symbol));
  }
  in.Done();
  return true;
}
bool AddTwo(uint8_t *base, uint32_t book, uint32_t outs, uint32_t offset, uint32_t bits, int32_t n, uint32_t point) {
  if (n <= 0)
    return true;
  const Values values(base, book, point);
  Reader in(base, book, bits);
  if (!in.ok() || !values.ok()) [[unlikely]]
    return false;
  uint8_t *const out[2] = {base + Word(base + outs), base + Word(base + outs + 4)};
  const int32_t end = int32_t(offset) + n;
  uint32_t side = 0;
  for (int32_t i = int32_t(offset); i < end;) {
    uint32_t symbol = in.Next();
    for (uint32_t k = values.dim(); k; --k) {
      uint8_t *p = out[side] + int64_t(i) * 4;
      Put(p, Word(p) + values.Take(symbol));
      i += int32_t(side);
      side ^= 1;
    }
  }
  in.Done();
  return true;
}

// 1: native, 2: checked, 3: the game's code; 0: not looked yet.
int g_mode = 0;
[[gnu::cold, gnu::noinline]] int LookMode() {
  return g_mode = !REXCVAR_GET(tasm_vorbis_native) ? 3 : REXCVAR_GET(tasm_vorbis_check) ? 2 : 1;
}
inline int Mode() { return g_mode ? g_mode : LookMode(); }
thread_local bool t_checking = false;

// The native's answer (memory and r3) against the game's, whose own is kept.
struct Part {
  uint32_t at, bytes;
};
template <class F>
[[gnu::cold, gnu::noinline]] uint32_t Check(int which, PPCContext &ctx, uint8_t *base, uint32_t r1, const uint32_t (&r)[6],
                                            void (*game)(PPCContext &, uint8_t *), const std::vector<Part> &parts, F &&native) {
  static constexpr const char *kNames[3] = {"symbol", "add", "add to two"};
  static std::atomic<uint64_t> runs[3], bad[3], left[3];
  std::vector<std::vector<uint8_t>> was, ours;
  for (const Part &p : parts)
    was.emplace_back(base + p.at, base + p.at + p.bytes);
  uint32_t r3 = 0;
  const bool done = native(r3);
  for (size_t i = 0; i < parts.size(); ++i) {
    ours.emplace_back(base + parts[i].at, base + parts[i].at + parts[i].bytes);
    std::memcpy(base + parts[i].at, was[i].data(), parts[i].bytes);
  }
  PPCContext copy = ctx;
  copy.r1.u64 = r1;
  copy.r3.u64 = r[0], copy.r4.u64 = r[1], copy.r5.u64 = r[2], copy.r6.u64 = r[3], copy.r7.u64 = r[4], copy.r8.u64 = r[5];
  t_checking = true;
  game(copy, base);
  t_checking = false;
  bool differs = which == 0 && copy.r3.u32 != r3;
  for (size_t i = 0; i < parts.size(); ++i)
    differs |= std::memcmp(base + parts[i].at, ours[i].data(), parts[i].bytes) != 0;
  const uint64_t n = ++runs[which];
  left[which] += !done;
  if (done && differs) {
    const uint64_t d = ++bad[which];
    if ((d & (d - 1)) == 0)
      REXLOG_WARN("[tasm] vorbis {}: {} of {} differ (r3 {:X} {:X}, book {:08X})", kNames[which], d, n, r3, copy.r3.u32, r[0]);
  } else if ((n & (n - 1)) == 0 && n >= 1024) {
    REXLOG_INFO("[tasm] vorbis {}: {} checked, {} differ, {} left to the game; {} tables made, {} books read", kNames[which], n,
                bad[which].load(), left[which].load(), g_made.load(), g_books.load() - 1);
  }
  return copy.r3.u32;
}
}  // namespace

extern "C" void TasmVorbisBook() { g_books.fetch_add(1, std::memory_order_acq_rel); }

// Each: false when the game's own code is to run, true with r3 in 'out'.
extern "C" bool TasmVorbis(PPCContext &ctx, uint8_t *base, int which, uint32_t r1, uint32_t a, uint32_t b, uint32_t c,
                           uint32_t d, uint32_t e, uint32_t f, uint32_t &out) {
  const int mode = Mode();
  if (mode == 3 || (mode == 2 && t_checking)) [[unlikely]]
    return false;
  if (mode == 1) [[likely]] {
    switch (which) {
      case 0: return Entry(base, a, b, out);
      case 1: return Add(base, a, b, c, int32_t(d), e);
      default: return AddTwo(base, a, b, c, d, int32_t(e), f);
    }
  }
  const uint32_t r[6] = {a, b, c, d, e, f}, dim = Word(base + a);
  if (which == 0) {
    out = Check(0, ctx, base, r1, r, &sub_82354B98, {{b, 12}}, [&](uint32_t &r3) { return Entry(base, a, b, r3); });
  } else if (which == 1) {
    const uint32_t bytes = int32_t(d) > 0 ? (d + dim) * 4 : 0;
    out = Check(1, ctx, base, r1, r, &sub_82354F48, {{c, 12}, {b, bytes}},
                [&](uint32_t &) { return Add(base, a, b, c, int32_t(d), e); });
  } else {
    const uint32_t bytes = int32_t(e) > 0 ? (e + dim) * 4 : 0;
    out = Check(2, ctx, base, r1, r, &sub_823550F8, {{d, 12}, {Word(base + b) + c * 4, bytes}, {Word(base + b + 4) + c * 4, bytes}},
                [&](uint32_t &) { return AddTwo(base, a, b, c, d, int32_t(e), f); });
  }
  return true;
}

// tasm2-nx (2026-12-13, the user's option 4): the sample loop of Wwise's peak limiter (sub_8226D430, 15 % of the audio
// thread) with the state in host registers. Called by tools/tasm_audio.py's line in the generated function, for a run of
// samples in which neither the buffer nor the delay ring wraps; false: the game's own loop runs.
//
// A sample: it goes into the delay ring and the one it replaces comes out times 2^(gain * ratio). 'gain' follows a target
// (the log of the highest sample seen in the last 'window', over the threshold) by one of two coefficients. The same sums
// in the same order as the game's loop, so the same bits; while the gain and its target are both 0 (nothing over the
// threshold, nearly always) the factor is exactly 1 and four samples go at a time.
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

#include <rex/logging.h>

#if defined(__aarch64__)
#include "renut_pch.h"

namespace {
constexpr int kLane = 3;  // the guest's element 0 in a host register

float32x4_t Load4(const uint8_t *p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }
void Store4(uint8_t *p, float32x4_t v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v))); }
// The recompiler's vexptefp.
inline float32x4_t Exp2(float32x4_t x) {
  const float32x4_t n = vrndmq_f32(x), f = vsubq_f32(x, n);
  float32x4_t p = vdupq_n_f32(1.8775767e-3f);
  p = vfmaq_f32(vdupq_n_f32(8.9893397e-3f), p, f);
  p = vfmaq_f32(vdupq_n_f32(5.5826318e-2f), p, f);
  p = vfmaq_f32(vdupq_n_f32(2.4015361e-1f), p, f);
  p = vfmaq_f32(vdupq_n_f32(6.9315308e-1f), p, f);
  p = vfmaq_f32(vdupq_n_f32(1.0f), p, f);
  return vmulq_f32(p, vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(vcvtq_s32_f32(n), vdupq_n_s32(127)), 23)));
}

struct Run {
  uint32_t left;        // samples until the peak is forgotten
  float peak, target, gain;
};
void Limit(uint8_t *in, uint8_t *delay, uint32_t n, Run &s, uint32_t window, float scale, float threshold, float ratio,
           float release, float attack) {
  uint32_t left = s.left;
  float peak = s.peak, target = s.target, gain = s.gain;
  for (uint32_t i = 0; i < n;) {
    if (gain == 0.0f && target == 0.0f) {
      const float32x4_t most = vdupq_n_f32(peak);
      while (left >= 4 && n - i >= 4) {
        const uint8x16_t x = vld1q_u8(in + i * 4);
        if (vmaxvq_u32(vcagtq_f32(vreinterpretq_f32_u8(vrev32q_u8(x)), most)))
          break;
        const uint8x16_t y = vld1q_u8(delay + i * 4);
        vst1q_u8(delay + i * 4, x);
        vst1q_u8(in + i * 4, y);
        left -= 4;
        i += 4;
      }
      if (i == n)
        break;
    }
    const uint32_t some = n - i < 4 ? n - i : 4;
    alignas(16) uint8_t few_in[16] = {}, few_delay[16] = {};
    uint8_t *at_in = in + i * 4, *at_delay = delay + i * 4;
    if (some < 4) {
      std::memcpy(few_in, at_in, some * 4);
      std::memcpy(few_delay, at_delay, some * 4);
    }
    const float32x4_t x = Load4(some < 4 ? few_in : at_in), y = Load4(some < 4 ? few_delay : at_delay);
    alignas(16) float size[4], gains[4] = {};
    vst1q_f32(size, vabsq_f32(x));
    for (uint32_t k = 0; k < some; ++k) {
      if (left && !(size[k] > peak)) {
        --left;
      } else {
        peak = size[k];
        left = window;
        const float32x4_t log = simde__m128_to_neon_f32(rex_vlogefp_fast_(simde__m128_from_neon_f32(vdupq_n_f32(peak))));
        const float over = vgetq_lane_f32(log, 0) * scale - threshold;
        target = over > 0.0f ? over : 0.0f;
      }
      gain = __builtin_fmaf(target - gain >= 0.0f ? attack : release, gain - target, target);
      gains[k] = gain;
    }
    const float32x4_t out = vmulq_f32(Exp2(vmulq_n_f32(vld1q_f32(gains), ratio)), y);
    if (some == 4) {
      vst1q_u8(at_delay, vld1q_u8(at_in));
      Store4(at_in, out);
    } else {
      std::memcpy(at_delay, few_in, some * 4);
      Store4(few_in, out);
      std::memcpy(at_in, few_in, some * 4);
    }
    i += some;
  }
  s = {left, peak, target, gain};
}

// tools/tasm_audio.py --diag: the native's run on copies, then the game's own, compared.
struct Pending {
  bool on = false;
  std::vector<uint8_t> in, delay;
  uint32_t in_at = 0, delay_at = 0;
  Run run;
};
thread_local Pending t_pending;
}  // namespace
#endif

extern "C" bool TasmLimiter(uint8_t *base, uint32_t n, uint32_t in, uint32_t delay, uint32_t *left, uint32_t window,
                            double *peak, float *target, float *gain, const float *scale, const float *threshold,
                            const float *ratio, const float *release, const float *attack, bool check) {
#if defined(__aarch64__)
  Run s{*left, float(*peak), target[kLane], gain[kLane]};
  if (check) [[unlikely]] {
    Pending &p = t_pending;
    p.in.assign(base + in, base + in + n * 4);
    p.delay.assign(base + delay, base + delay + n * 4);
    Limit(p.in.data(), p.delay.data(), n, s, window, scale[kLane], threshold[kLane], ratio[kLane], release[kLane],
          attack[kLane]);
    p.in_at = in, p.delay_at = delay, p.run = s, p.on = true;
    return false;
  }
  Limit(base + in, base + delay, n, s, window, scale[kLane], threshold[kLane], ratio[kLane], release[kLane], attack[kLane]);
  *left = s.left;
  *peak = s.peak;
  target[kLane] = s.target;
  gain[kLane] = s.gain;
  return true;
#else
  return false;
#endif
}

extern "C" void TasmLimiterCheck(uint8_t *base, uint32_t left, double peak, const float *target, const float *gain) {
#if defined(__aarch64__)
  Pending &p = t_pending;
  if (!p.on)
    return;
  p.on = false;
  static std::atomic<uint64_t> runs{0}, bad{0}, loud{0};
  uint32_t differ = 0;
  for (size_t i = 0; i < p.in.size(); i += 4)
    differ += std::memcmp(p.in.data() + i, base + p.in_at + i, 4) != 0 || std::memcmp(p.delay.data() + i, base + p.delay_at + i, 4) != 0;
  const bool state = p.run.left != left || p.run.peak != float(peak) || p.run.target != target[kLane] || p.run.gain != gain[kLane];
  loud += p.run.gain != 0.0f;
  const uint64_t n = ++runs;
  if (differ || state) {
    const uint64_t b = ++bad;
    if ((b & (b - 1)) == 0)
      REXLOG_WARN("[tasm] limiter: {} of {} samples differ, state {} (left {} {}, peak {} {}, target {} {}, gain {} {}); {} of {} runs",
                  differ, p.in.size() / 4, state, p.run.left, left, p.run.peak, peak, p.run.target, target[kLane], p.run.gain,
                  gain[kLane], b, n);
  } else if ((n & (n - 1)) == 0 && n >= 1024) {
    REXLOG_INFO("[tasm] limiter: {} runs checked, {} with a gain, {} differ", n, loud.load(), bad.load());
  }
#endif
}

// The reverb's loop (sub_822C4EB8, 13 % of the thread): four delay lines, each with a one-pole filter, mixed into three
// outputs and fed back. Four samples a step; the recompiled form loads, shuffles and stores every guest register in
// memory and steps the lines' places there. All but the last step are done here: the game's own loop does that one, so
// every register it leaves is its own.
//   pole: the filters' state, v13; keep: v0, the filter's own part; take: v63, the line's part; back: v8.
#if defined(__aarch64__)
namespace {
float32x4_t Reversed(const float *v) {  // a guest register as elements 0..3
  const float32x4_t x = vrev64q_f32(vld1q_f32(v));
  return vextq_f32(x, x, 2);
}
uint32_t GuestWord(const uint8_t *p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
void PutWord(uint8_t *p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}
void Transpose(float32x4_t &a, float32x4_t &b, float32x4_t &c, float32x4_t &d) {
  const float32x4x2_t ab = vtrnq_f32(a, b), cd = vtrnq_f32(c, d);
  a = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0]));
  b = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1]));
  c = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
  d = vcombine_f32(vget_high_f32(ab.val[1]), vget_high_f32(cd.val[1]));
}
}  // namespace
#endif

// 'at': the three outputs, the input, then each line's place and its buffer's pointer.
extern "C" uint32_t TasmReverb(uint8_t *base, uint32_t steps, const uint32_t *at, float *pole, const float *keep,
                               const float *take, const float *back) {
#if defined(__aarch64__)
  if (steps < 2)
    return 0;
  const uint32_t n = steps - 1;
  uint8_t *out0 = base + at[0], *out1 = base + at[1], *out2 = base + at[2];
  const uint8_t *in = base + at[3];
  uint8_t *line[4], *place[4];
  uint32_t from[4];
  for (int i = 0; i < 4; ++i) {
    place[i] = base + at[4 + i * 2];
    from[i] = GuestWord(place[i]);
    line[i] = base + uint32_t(GuestWord(base + at[5 + i * 2]) + (from[i] << 2));
  }
  uint8_t *l0 = line[0], *l1 = line[1], *l2 = line[2], *l3 = line[3];
  const float32x4_t k = Reversed(keep), g = Reversed(take), f = Reversed(back);
  float32x4_t p = Reversed(pole);
  for (uint32_t i = 0; i < n; ++i) {
    float32x4_t a = Load4(l0), b = Load4(l1), c = Load4(l2), d = Load4(l3);
    Transpose(a, b, c, d);  // a: the four lines' first samples, ...
    a = vfmaq_f32(vmulq_f32(a, g), p, k);
    b = vfmaq_f32(vmulq_f32(b, g), a, k);
    c = vfmaq_f32(vmulq_f32(c, g), b, k);
    p = d = vfmaq_f32(vmulq_f32(d, g), c, k);
    Transpose(a, b, c, d);  // a: the first line's four samples, ...
    const float32x4_t ab = vaddq_f32(a, b);
    Store4(out0, vsubq_f32(vaddq_f32(Load4(out0), vaddq_f32(a, c)), vaddq_f32(b, d)));
    Store4(out1, vsubq_f32(vaddq_f32(Load4(out1), ab), vaddq_f32(c, d)));
    Store4(out2, vsubq_f32(vaddq_f32(Load4(out2), vaddq_f32(a, d)), vaddq_f32(b, c)));
    const float32x4_t x = vfmaq_f32(Load4(in), vaddq_f32(vaddq_f32(ab, c), d), f);
    Store4(l0, vaddq_f32(x, b));
    Store4(l1, vaddq_f32(x, c));
    Store4(l2, vaddq_f32(x, d));
    Store4(l3, vaddq_f32(x, a));
    out0 += 16, out1 += 16, out2 += 16, in += 16, l0 += 16, l1 += 16, l2 += 16, l3 += 16;
  }
  for (int i = 0; i < 4; ++i)
    PutWord(place[i], from[i] + n * 4);
  const float32x4_t r = vrev64q_f32(p);
  vst1q_f32(pole, vextq_f32(r, r, 2));
  return n;
#else
  return 0;
#endif
}

// tools/tasm_audio.py --diag: the native's steps, then everything it wrote put back, the game's own loop, compared.
namespace {
struct ReverbCheck {
  uint32_t steps = 0;
  uint32_t at[7] = {};
  std::vector<uint8_t> ours[7];
};
thread_local ReverbCheck t_reverb;
}  // namespace
extern "C" void TasmReverbTry(uint8_t *base, uint32_t steps, const uint32_t *at, const float *pole, const float *keep,
                              const float *take, const float *back) {
#if defined(__aarch64__)
  ReverbCheck &c = t_reverb;
  c.steps = 0;
  if (steps < 2)
    return;
  const uint32_t bytes = (steps - 1) * 16;
  uint32_t words[4];
  std::vector<uint8_t> was[7];
  for (int i = 0; i < 7; ++i) {
    if (i >= 3)
      words[i - 3] = GuestWord(base + at[4 + (i - 3) * 2]);
    c.at[i] = i < 3 ? at[i] : GuestWord(base + at[5 + (i - 3) * 2]) + (words[i - 3] << 2);
    was[i].assign(base + c.at[i], base + c.at[i] + bytes);
  }
  alignas(16) float state[4];
  std::memcpy(state, pole, 16);
  TasmReverb(base, steps, at, state, keep, take, back);
  for (int i = 0; i < 7; ++i) {
    c.ours[i].assign(base + c.at[i], base + c.at[i] + bytes);
    std::memcpy(base + c.at[i], was[i].data(), bytes);
    if (i >= 3)
      PutWord(base + at[4 + (i - 3) * 2], words[i - 3]);
  }
  c.steps = steps - 1;
#endif
}
extern "C" void TasmReverbCheck(uint8_t *base) {
#if defined(__aarch64__)
  ReverbCheck &c = t_reverb;
  if (!c.steps)
    return;
  c.steps = 0;
  static std::atomic<uint64_t> runs{0}, bad{0}, sound{0};
  uint32_t differ = 0;
  bool any = false;
  for (int i = 0; i < 7; ++i)
    for (size_t k = 0; k < c.ours[i].size(); k += 4) {
      const uint32_t theirs = GuestWord(base + c.at[i] + k);
      any |= (theirs & 0x7FFFFFFFu) != 0;
      differ += theirs != GuestWord(c.ours[i].data() + k);
    }
  sound += any;
  const uint64_t n = ++runs;
  if (differ) {
    const uint64_t b = ++bad;
    if ((b & (b - 1)) == 0)
      REXLOG_WARN("[tasm] reverb: {} samples differ; {} of {} runs", differ, b, n);
  } else if ((n & (n - 1)) == 0 && n >= 1024) {
    REXLOG_INFO("[tasm] reverb: {} runs checked, {} with sound, {} differ", n, sound.load(), bad.load());
  }
#endif
}

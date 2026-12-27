// SPDX-License-Identifier: Apache-2.0
#define KOME_INNER_LOOPS 1
#include "optimize.h"
#include "vocoder.h"
#include "fastmath.h"
#include <algorithm>
#include <math.h>

namespace kome_kyoro {
namespace {
constexpr int kRing = 1024, kTwiddles = 384;
#if defined(KOME_TTS_TINY)
constexpr int kWindow = 0;
#else
constexpr int kWindow = 512;  // behind the twiddles
#endif
constexpr float kPulse = 1024, kNoise = 8192;  // steps of the 16-bit rings per unit

KOME_HOT inline int16_t narrow(float x) { return x >= 32767 ? 32767 : x <= -32767 ? -32767 : (int16_t)(x + (x < 0 ? -0.5f : 0.5f)); }

/// Inverse normal distribution at (i + 0.5) / 1024, for i < 512, in 1 / 8192.
constexpr int16_t kNormal[512] = {
    27011,24371,23058,22157,21464,20898,20416,19996,19623,19287,18980,18698,18437,18192,17964,17748,17544,17350,17166,16990,16821,16659,16504,16354,
    16209,16070,15935,15804,15677,15553,15433,15317,15203,15092,14984,14879,14775,14674,14576,14479,14385,14292,14201,14112,14024,13938,13853,13770,
    13689,13608,13529,13451,13375,13299,13225,13152,13079,13008,12938,12869,12800,12733,12666,12600,12535,12471,12407,12345,12282,12221,12160,12100,
    12041,11982,11924,11867,11810,11753,11697,11642,11587,11533,11479,11426,11373,11321,11269,11217,11167,11116,11066,11016,10967,10918,10869,10821,
    10773,10726,10679,10632,10586,10540,10494,10449,10403,10359,10314,10270,10226,10183,10139,10096,10054,10011,9969,9927,9885,9844,9803,9762,
    9721,9681,9641,9601,9561,9521,9482,9443,9404,9366,9327,9289,9251,9213,9175,9138,9101,9064,9027,8990,8953,8917,8881,8845,
    8809,8773,8738,8703,8667,8632,8598,8563,8528,8494,8460,8426,8392,8358,8324,8291,8257,8224,8191,8158,8125,8092,8060,8027,
    7995,7963,7930,7898,7867,7835,7803,7772,7740,7709,7678,7647,7616,7585,7554,7524,7493,7463,7432,7402,7372,7342,7312,7282,
    7253,7223,7193,7164,7135,7105,7076,7047,7018,6989,6961,6932,6903,6875,6846,6818,6789,6761,6733,6705,6677,6649,6621,6593,
    6566,6538,6511,6483,6456,6428,6401,6374,6347,6320,6293,6266,6239,6212,6186,6159,6132,6106,6080,6053,6027,6001,5974,5948,
    5922,5896,5870,5844,5819,5793,5767,5741,5716,5690,5665,5639,5614,5589,5563,5538,5513,5488,5463,5438,5413,5388,5363,5338,
    5313,5289,5264,5239,5215,5190,5166,5141,5117,5092,5068,5044,5020,4996,4971,4947,4923,4899,4875,4851,4827,4804,4780,4756,
    4732,4709,4685,4661,4638,4614,4591,4567,4544,4521,4497,4474,4451,4428,4404,4381,4358,4335,4312,4289,4266,4243,4220,4197,
    4174,4152,4129,4106,4083,4061,4038,4015,3993,3970,3948,3925,3903,3880,3858,3835,3813,3791,3768,3746,3724,3702,3679,3657,
    3635,3613,3591,3569,3547,3525,3503,3481,3459,3437,3415,3393,3371,3350,3328,3306,3284,3263,3241,3219,3198,3176,3154,3133,
    3111,3090,3068,3047,3025,3004,2982,2961,2939,2918,2897,2875,2854,2833,2812,2790,2769,2748,2727,2705,2684,2663,2642,2621,
    2600,2579,2558,2537,2516,2495,2474,2453,2432,2411,2390,2369,2348,2327,2306,2285,2264,2244,2223,2202,2181,2160,2140,2119,
    2098,2077,2057,2036,2015,1995,1974,1953,1933,1912,1892,1871,1850,1830,1809,1789,1768,1748,1727,1707,1686,1666,1645,1625,
    1604,1584,1564,1543,1523,1502,1482,1462,1441,1421,1400,1380,1360,1339,1319,1299,1279,1258,1238,1218,1197,1177,1157,1137,
    1116,1096,1076,1056,1035,1015,995,975,955,934,914,894,874,854,834,813,793,773,753,733,713,693,673,652,
    632,612,592,572,552,532,512,492,472,451,431,411,391,371,351,331,311,291,271,251,231,211,191,170,
    150,130,110,90,70,50,30,10,
};

struct Cx { float r, i; };

/// Forward FFT of n = 2^k points in place. w holds exp(-2 pi i j / 512).
KOME_HOT void fft(Cx *x, int n, const Cx *w, const uint16_t *rev, int rev_n) {
  const int skip = rev_n / n;  // bit reversal of n points from the table for rev_n
  int shift = 0; while (1 << shift < skip) shift++;
  for (int i = 0; i < n; i++) { const int j = rev[i] >> shift; if (j > i) std::swap(x[i], x[j]); }
  int h = 1, log = 0; while (1 << log < n) log++;
  if (log & 1) { for (int i = 0; i < n; i += 2) { const Cx a = x[i], b = x[i + 1]; x[i] = {a.r + b.r, a.i + b.i}; x[i + 1] = {a.r - b.r, a.i - b.i}; } h = 2; }
  for (; h < n; h *= 4) {
    const int st = 512 / (4 * h);
    for (int i = 0; i < n; i += 4 * h) {
      Cx *p0 = x + i, *p1 = p0 + h, *p2 = p1 + h, *p3 = p2 + h;
      {
        const Cx a = *p0, t1 = *p1, t2 = *p2, t3 = *p3;
        const float ar = a.r + t1.r, ai = a.i + t1.i, br = a.r - t1.r, bi = a.i - t1.i, cr = t2.r + t3.r, ci = t2.i + t3.i, dr = t2.r - t3.r, di = t2.i - t3.i;
        *p0++ = {ar + cr, ai + ci}; *p2++ = {ar - cr, ai - ci}; *p1++ = {br + di, bi - dr}; *p3++ = {br - di, bi + dr};
      }
      const Cx *w2 = w + st, *w1 = w + 2 * st, *w3 = w + 3 * st;
      for (int j = 1; j < h; j++, w2 += st, w1 += 2 * st, w3 += 3 * st) {
        const Cx a = *p0, b = *p1, c = *p2, d = *p3;
        const float t1r = b.r * w1->r - b.i * w1->i, t1i = b.r * w1->i + b.i * w1->r;
        const float t2r = c.r * w2->r - c.i * w2->i, t2i = c.r * w2->i + c.i * w2->r;
        const float t3r = d.r * w3->r - d.i * w3->i, t3i = d.r * w3->i + d.i * w3->r;
        const float ar = a.r + t1r, ai = a.i + t1i, br = a.r - t1r, bi = a.i - t1i, cr = t2r + t3r, ci = t2i + t3i, dr = t2r - t3r, di = t2i - t3i;
        *p0++ = {ar + cr, ai + ci}; *p2++ = {ar - cr, ai - ci}; *p1++ = {br + di, bi - dr}; *p3++ = {br - di, bi + dr};
      }
    }
  }
}
}  // namespace

bool Vocoder::init() {
  if (!fast_.empty()) return true;
  const size_t sizes[] = {4 * kParams, 512, 256, 3 * kRing / 2, 1024, 2 * kTwiddles + kWindow, kBlock};
  float *rings;
  float **parts[] = {&v_, &acc_h_, &acc_z_, &rings, &work_, &twiddle_, &block_};
  size_t total = 0; for (size_t n : sizes) total += (n + 3) & ~3u;
  if (!fast_.exact(total)) return false;
  float *p = fast_.data();
  for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) { *parts[i] = p; p += (sizes[i] + 3) & ~3u; }
  pulse_ = (int16_t *)(void *)rings; noise_ = pulse_ + kRing; over_ = noise_ + kRing;
  for (int i = 0; i < kTwiddles; i++) { twiddle_[2 * i] = cosf(kTurn * 4294967296.0f * i / 512); twiddle_[2 * i + 1] = -sinf(kTurn * 4294967296.0f * i / 512); }
  for (int i = 0; i < kWindow; i++) twiddle_[2 * kTwiddles + i] = .5f - .5f * twiddle_[2 * (i > 256 ? 512 - i : i)];
  for (int i = 0; i < 256; i++) { int r = 0; for (int b = 0; b < 8; b++) r |= (i >> b & 1) << (7 - b); rev_[i] = (uint16_t)r; }
  for (int i = 0; i < 80; i++) lift_h_[i] = i ? 1.0f / (1 + i / 4.0f) : 2.0f;
  for (int i = 0; i < 16; i++) lift_a_[i] = 1.0f / (1 + (i + 1) / 4.0f);
  for (int i = 0; i < 32; i++) lift_n_[i] = i ? 1.0f / (1 + i / 4.0f) : 2.0f;
  return true;
}

void Vocoder::reset(uint32_t seed, FixedNoise fixed) {
  memset(fast_.data(), 0, (size_t)(work_ - fast_.data()) * sizeof(float));  // rings and overlaps
  fixed_ = fixed; seed_ = seed ? seed : 1;
  frames_ = h_ = z_ = 0; phase_ = 0;
}

inline int16_t Vocoder::random() {
  seed_ ^= seed_ << 13; seed_ ^= seed_ >> 17; seed_ ^= seed_ << 5;
  const int16_t v = kNormal[seed_ >> 8 & 511];
  return seed_ >> 31 ? (int16_t)-v : v;
}

void Vocoder::add(const float *v) { memcpy(v_ + (frames_ & 3) * kParams, v, kParams * sizeof(float)); frames_++; }

/// One frame of pulses and noise.
KOME_HOT void Vocoder::excite(int t, bool last) {
  auto log_f0 = [&](int i) { return logf(std::min(1100.0f, std::max(50.0f, 200.0f * expf(frame(i)[0])))); };
  const float a = log_f0(t), b = last ? a : log_f0(t + 1), step = (b - a) / kHop;
  // f, 1 / f and sqrt(f) follow the same exponential.
  float f = expf(a), inv = 1.0f / f, root = sqrtf(f * (2.0f / (.47f * kRate)));
  const float up = expm1f(step), down = expm1f(-step), up_half = expm1f(step / 2), to_phase = 4294967296.0f / kRate;
  int16_t *o = pulse_ + (t * kHop & (kRing - 1)), *z = noise_ + (t * kHop & (kRing - 1));
  uint32_t c = phase_;
  for (int i = 0; i < kHop; i++) {
    c += (uint32_t)(f * to_phase + 0.5f);
    const float h = (.47f * kRate) * inv;
    const uint32_t n = (uint32_t)h;
    const float d = 2.0f * sin_poly((float)(int32_t)c * (kTurn * 0.5f) * 0.5f);  // sin of a quarter of the angle ...
    const float e = cos_poly((float)(int32_t)c * (kTurn * 0.5f) * 0.5f), s = d * e * 2.0f;  // ... doubled: 2 sin(th / 2)
    const float sum = fabsf(s) < 1e-6f ? (float)n : sin_turns(n * c + (c >> 1) + (c & 0x80000000u)) / s - .5f;
    o[i] = narrow((sum + (h - (float)n) * cos_turns((n + 1) * c)) * root * kPulse);
    f += f * up; inv += inv * down; root += root * up_half;
  }
  phase_ = c;
  if (fixed_.noise) for (int i = 0; i < kHop; i++) z[i] = narrow(fixed_.noise[(size_t)t * kHop + i] * kNoise);
  else for (int i = 0; i < kHop; i++) z[i] = random();
}

namespace {
/// The Hann window of 512 / st points. A tiny build takes it from the table for the transform.
#if defined(KOME_TTS_TINY)
KOME_HOT inline float hann(const Cx *w, int st, int i) { i *= st; return .5f - .5f * w[i > 256 ? 512 - i : i].r; }
#else
KOME_HOT inline float hann(const Cx *w, int st, int i) { return ((const float *)(w + kTwiddles))[i * st]; }
#endif

/// z = cepstrum + i * windowed source -> filtered source times the window, added to acc.
KOME_HOT void shape(Cx *z, int n, const Cx *w, const uint16_t *rev, float *acc) {
  const int half = n / 2, st = 512 / n;
  // n = 512 is one step past the reversal table: split it into two transforms of 256.
  if (n == 512) {
    Cx *e = z, *o = z + 256;
    static_assert(sizeof(Cx) == 8, "");
    // Decimation in frequency: sums hold the even bins, differences the odd bins.
    for (int i = 0; i < 256; i++) {
      const Cx a = e[i], b = o[i]; const float dr = a.r - b.r, di = a.i - b.i;
      e[i] = {a.r + b.r, a.i + b.i}; o[i] = {dr * w[i].r - di * w[i].i, dr * w[i].i + di * w[i].r};
    }
    fft(e, 256, w, rev, 256); fft(o, 256, w, rev, 256);
  } else fft(z, n, w, rev, 256);
  auto bin = [&](int k) -> const Cx & { return n == 512 ? z[(k & 1) << 8 | k >> 1] : z[k]; };
  Cx y[257];
  for (int k = 0; k <= half; k++) {
    const Cx p = bin(k), q = bin((n - k) & (n - 1));
    const float ar = .5f * (p.r + q.r), ai = .5f * (p.i - q.i), xr = .5f * (p.i + q.i), xi = .5f * (q.r - p.r);
    const float g = fast_exp(std::min(6.0f, std::max(-14.0f, ar)));
    float s, c;
    sincos_fast(ai, s, c);
    y[k] = {g * (xr * c - xi * s), g * (xr * s + xi * c)};
  }
  y[0].i = y[half].i = 0;
  // Real inverse transform of n points as a complex one of n / 2 points.
  for (int k = 0; k < half; k++) {
    const Cx a = y[k], b = {y[half - k].r, -y[half - k].i};
    const float er = a.r + b.r, ei = a.i + b.i, dr = a.r - b.r, di = a.i - b.i, wr = w[k * st].r, wi = -w[k * st].i;
    const float od_r = dr * wr - di * wi, od_i = dr * wi + di * wr;
    z[k] = {er - od_i, -(ei + od_r)};
  }
  fft(z, half, w, rev, 256);
  const float scale = 1.0f / (float)n;
  // Both halves of the window have the same values.
  for (int k = 0; k < half; k++) { acc[2 * k] += z[k].r * scale * hann(w, st, 2 * k); acc[2 * k + 1] -= z[k].i * scale * hann(w, st, 2 * k + 1); }
}

/// The first hop of the overlap is settled. Squared windows add up to 1.5, except in
/// the first block that is written, where the window before the start is missing.
KOME_HOT void settle(float *acc, int n, int hop, const Cx *w, bool first, float *out) {
  if (first) for (int i = 0; i < hop; i++) { const float v = hann(w, 512 / n, i + n - hop); out[i] = acc[i] / (1.5f - v * v); }
  else for (int i = 0; i < hop; i++) out[i] = acc[i] * (1.0f / 1.5f);
  memmove(acc, acc + hop, (n - hop) * sizeof(float));
  memset(acc + n - hop, 0, hop * sizeof(float));
}
}  // namespace

KOME_HOT void Vocoder::noise_step(bool end) {
  const int j = z_++, s = end ? std::min(j, 4 * frames_ - 1) : j, at = j * 64 - 128, stop = end ? frames_ * kHop : 1 << 30;
  const float *v = frame(s >> 2);
  Cx *z = (Cx *)work_; const Cx *w = (const Cx *)twiddle_;
  for (int i = 0; i < 256; i++) { const int p = at + i; z[i] = {0, p >= 0 && p < stop ? (float)noise_[p & (kRing - 1)] * (1 / kNoise) * hann(w, 2, i) : 0}; }
  for (int i = 0; i < 32; i++) z[i].r = v[99 + i] * lift_n_[i];
  z[0].r += v[131 + (s & 3)];
  shape(z, 256, w, rev_, acc_z_);
  float out[64];
  settle(acc_z_, 256, 64, w, j == 2, out);
  if (at >= 0 && at < stop) for (int i = 0; i < 64; i++) over_[(at & (kRing - 1)) + i] = narrow(out[i] * kNoise);
}

KOME_HOT void Vocoder::voiced_step(bool end, float *out) {
  const int j = h_++, s = end ? std::min(j, 2 * frames_ - 1) : j, at = j * 128 - 256, stop = end ? frames_ * kHop : 1 << 30;
  const float *p = frame(s >> 1), *q = frame(end ? std::min((s + 1) >> 1, frames_ - 1) : (s + 1) >> 1);
  Cx *z = (Cx *)work_; const Cx *w = (const Cx *)twiddle_;
  for (int i = 0; i < 512; i++) { const int k = at + i; z[i] = {0, k >= 0 && k < stop ? (float)pulse_[k & (kRing - 1)] * (1 / kPulse) * hann(w, 1, i) : 0}; }
  for (int i = 0; i < 80; i++) z[i].r = .5f * (p[1 + i] + q[1 + i]) * lift_h_[i];
  for (int i = 0; i < 16; i++) z[511 - i].r = .5f * (p[81 + i] + q[81 + i]) * lift_a_[i];
  z[0].r += p[97 + (s & 1)];
  shape(z, 512, w, rev_, acc_h_);
  settle(acc_h_, 512, 128, w, j == 2, out);
  if (at >= 0) { const int16_t *n = over_ + (at & (kRing - 1)); for (int i = 0; i < 128; i++) out[i] += (float)n[i] * (1 / kNoise); }
}
}  // namespace kome_kyoro

// SPDX-License-Identifier: Apache-2.0
// The loudness of the voice. Ported from level() in ios/engine/src/lib.rs of kome-tts
// (by satorunet, Apache-2.0), for sound that comes in small pieces.
#pragma once
#include "vocoder.h"

namespace kome_kyoro {

/// Makes everything louder by one factor and turns it down only around the peaks that
/// would clip: from 5 ms ahead of them, and back within about 60 ms. The sound comes
/// out kAhead samples later than it goes in.
class Leveler {
 public:
  static constexpr int kAhead = 120;
  void reset(float gain) { gain_ = gain; in_ = out_ = 0; head_ = tail_ = 0; now_ = 1; sum_ = kAhead; flat_ = kAhead; for (float &h : hold_) h = 1; }
  /// n <= kBlock samples in, up to n samples out. Returns how many.
  int push(const float *x, int n, float *out) {
    int m = 0;
    for (int i = 0; i < n; i++) { take(x[i] * gain_); if (in_ > kAhead) out[m++] = give(); }
    return m;
  }
  /// The rest, up to kAhead samples.
  int finish(float *out) { int m = 0; while (out_ < in_) out[m++] = give(); return m; }

 private:
  static constexpr float kTop = 0.97f;
  static constexpr int kRing = 128;
  struct Need { int32_t at; float v; };
  void take(float x) {
    ring_[in_ & (kRing - 1)] = x;
    const float a = x < 0 ? -x : x;
    if (a > kTop) {  // only the peaks are remembered, the lowest need first
      const float v = kTop / a;
      while (tail_ != head_ && need_[(tail_ - 1) & (kRing - 1)].v >= v) tail_--;
      need_[tail_++ & (kRing - 1)] = {in_, v};
    }
    in_++;
  }
  float give() {
    const int at = out_++;
    while (head_ != tail_ && need_[head_ & (kRing - 1)].at < at) head_++;
    float mean = 1;
    if (head_ != tail_ || flat_ < kAhead) {
      const float low = head_ != tail_ ? need_[head_ & (kRing - 1)].v : 1.0f, up = now_ + (1 - now_) * 0.0015f;
      now_ = low < up ? low : up;
      if (now_ > 0.99999f) now_ = 1;
      flat_ = now_ == 1 ? flat_ + 1 : 0;
      float &h = hold_[at % kAhead];
      sum_ += now_ - h; h = now_;
      if (flat_ >= kAhead) sum_ = kAhead;  // no rounding errors stay
      mean = sum_ * (1.0f / kAhead);
    }
    const float y = ring_[at & (kRing - 1)] * mean;
    return y > 0.99f ? 0.99f : y < -0.99f ? -0.99f : y;
  }
  float gain_ = 1, now_ = 1, sum_ = kAhead;
  int32_t in_ = 0, out_ = 0; uint32_t head_ = 0, tail_ = 0;
  int flat_ = kAhead;
  float ring_[kRing], hold_[kAhead];
  Need need_[kRing];
};
}  // namespace kome_kyoro

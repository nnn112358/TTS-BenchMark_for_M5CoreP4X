// SPDX-License-Identifier: Apache-2.0
// Source-filter vocoder: a band-limited pulse train and white noise, each shaped
// by a cepstral filter. The method comes from chibi-tts and tiny-voca by way of
// mame-tts and kome-tts (see NOTICE). It is written here for single precision and streaming.
#pragma once
#include "port.h"

namespace kome_kyoro {

constexpr int kRate = 24000, kHop = 256, kParams = 135, kBlock = 128;

/// Fixed random numbers for tests. Null: use the generator.
struct FixedNoise { const float *noise = nullptr; };

class Vocoder {
 public:
  explicit Vocoder(Heap &h) : fast_(h, Mem::Fast) {}
  bool init();
  void release() { fast_.free(); }
  void reset(uint32_t seed, FixedNoise fixed = {});
  /// Takes one frame of kParams values. sink(const float *, int) gets kBlock samples at a time.
  template <class Sink> void push(const float *v, Sink &&sink) { add(v); run(false, sink); }
  template <class Sink> void finish(Sink &&sink) { if (frames_) { run(true, sink); } }

 private:
  void add(const float *v);
  void excite(int t, bool last);
  void noise_step(bool end);
  void voiced_step(bool end, float *out);
  template <class Sink> void run(bool end, Sink &&sink) {
    if (end) excite(frames_ - 1, true); else if (frames_ > 1) excite(frames_ - 2, false);
    const int ready = end ? 0 : (frames_ - 1) * kHop;
    while (end ? z_ < 4 * frames_ + 2 : z_ * 64 + 128 <= ready) noise_step(end);
    while (end ? h_ < 2 * frames_ + 2 : h_ * 128 + 256 <= ready) {
      const bool emits = h_ >= 2;
      voiced_step(end, block_);
      if (emits) sink((const float *)block_, kBlock);
    }
  }
  const float *frame(int t) const { return v_ + (t & 3) * kParams; }
  int16_t random();

  Vec<float> fast_;
  float *v_ = nullptr;                                          // the last four frames
  int16_t *pulse_ = nullptr, *noise_ = nullptr, *over_ = nullptr;  // rings
  float *acc_h_ = nullptr, *acc_z_ = nullptr, *work_ = nullptr, *twiddle_ = nullptr, *block_ = nullptr;
  uint16_t rev_[256];
  float lift_h_[80], lift_a_[16], lift_n_[32];
  int frames_ = 0, h_ = 0, z_ = 0;
  uint32_t phase_ = 0, seed_ = 1;
  FixedNoise fixed_;
};
}  // namespace kome_kyoro

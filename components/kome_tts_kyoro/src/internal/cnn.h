// SPDX-License-Identifier: Apache-2.0
// The looped CNN shared by the voices and mame-yomi, run a few rows at a time. The
// result is the same however the rows are split.
#pragma once
#include "kernels.h"
#include "optimize.h"

namespace kome_kyoro {

struct CnnSpec {
  int d = 0, hidden = 0, blocks = 0, loops = 0;
  bool dilated = false;               // 1, 2, 4, 1, 2, 4, ... per loop
  Packed dw[2], w1[2], w2[2];         // one set per block, used in every loop
  const uint8_t *g = nullptr, *b = nullptr;  // float16 [blocks * loops, d]
  int layers() const { return blocks * loops; }
  int dilation(int t) const { return dilated ? 1 << (t / blocks % 3) : 1; }
};

/// Working memory for the inner loops, shared by all models of an engine.
struct Scratch {
  explicit Scratch(Heap &h) : norm(h, Mem::Fast), wide(h, Mem::Fast), q(h, Mem::Fast), tile(h, Mem::Fast), dw(h, Mem::Fast), affine(h, Mem::Fast) {}
  bool fit(const CnnSpec &s, int chunk);  // grows to what s needs
  void release() { norm.free(); wide.free(); q.free(); tile.free(); dw.free(); affine.free(); }
  Vec<float> norm, wide;
  Vec<int16_t> q;
  Vec<Tile> tile;
  Vec<float> dw, affine;
  float scale[32];
};

class CnnStream {
 public:
  CnnStream(Heap &h) : layers_(h), hist_(h, Mem::Fast), scale_(h, Mem::Fast) {}
  /// limit: the most rows that will ever be pushed, if that is small.
  bool init(const CnnSpec &spec, int chunk, int limit = 1 << 30);
  void reset();
  void release() { layers_.free(); hist_.free(); scale_.free(); }
  int chunk() const { return chunk_; }
  /// Takes n <= chunk rows. Writes the rows that are settled to out, which has
  /// room for chunk rows, and returns how many.
  int push(Scratch &s, const float *h, int n, float *out);
  /// After the last push: call until it returns 0.
  int finish(Scratch &s, float *out);

 private:
  struct Layer { int dilation, at, have, end, done; };  // rows [end - have, end) are in hist_
  int step(Scratch &s, int t, const float *h, int n, bool flush, float *out);
  int forward(Scratch &s, int from, int n, float *out);
  CnnSpec spec_;
  int chunk_ = 0, flushed_ = 0;
  Vec<Layer> layers_;
#if defined(KOME_TTS_TINY)
  using Kept = int16_t;  // times a scale for each row
#else
  using Kept = float;
#endif
  Vec<Kept> hist_;
  Vec<float> scale_;
};
}  // namespace kome_kyoro

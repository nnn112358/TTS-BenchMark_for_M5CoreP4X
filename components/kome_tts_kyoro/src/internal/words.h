// SPDX-License-Identifier: Apache-2.0
// English words and units in Japanese text -> kana.
#pragma once
#include "text.h"

namespace kome_kyoro {

/// The list of words made by tools/pack_words.py, looked up where it is.
class Words {
 public:
  explicit Words(Heap &h) : keys_(h) {}
  bool load(const void *data, size_t size);
  /// t, normalized text, with its English words and units in kana.
  bool replace(View t, Str &out);

 private:
  struct Codes { uint16_t count[16]; uint8_t symbol[92]; };
  struct Bits;
  bool codes(const uint8_t *lengths, int n, Codes &c) const;
  /// The kana of a word or phrase, appended to out. key: lower case, one space between words.
  bool find(const char *key, int n, Str &out) const;
  static constexpr int kKey = 40, kBlock = 32;
  const uint8_t *starts_ = nullptr, *data_ = nullptr, *end_ = nullptr;
  int words_ = 0, blocks_ = 0;
  Codes shared_, letters_, kana_;
  struct Key { char c[4]; };
  Vec<Key> keys_;  // the first letters of each block, to decode fewer of them
};
}  // namespace kome_kyoro

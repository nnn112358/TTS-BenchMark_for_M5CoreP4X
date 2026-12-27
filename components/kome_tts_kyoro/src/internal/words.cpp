// SPDX-License-Identifier: Apache-2.0
// The rules are ported from crates/yomi/src/words.rs of chibi-runtime (simulacra-inc,
// Apache-2.0), as kome-tts uses it. The packed list is of this project.
#include "optimize.h"
#include "words.h"
#include <algorithm>

namespace kome_kyoro {
namespace {
constexpr int kEnd = 27, kShared = 24, kLetters = 28, kKana = 92;

/// Read in place of the letters right after a number.
constexpr struct { const char *unit; const char16_t *kana; } kUnits[] = {
    {"ft", u"フィート"}, {"yd", u"ヤード"}, {"oz", u"オンス"}, {"lb", u"ポンド"}, {"lbs", u"ポンド"}, {"kL", u"キロリットル"}, {"ms", u"ミリ秒"}, {"sec", u"秒"}, {"min", u"分"}, {"mph", u"マイル毎時"},
    {"kV", u"キロボルト"}, {"mA", u"ミリアンペア"}, {"Wh", u"ワットアワー"}, {"mAh", u"ミリアンペアアワー"}, {"mH", u"ミリヘンリー"}, {"kPa", u"キロパスカル"}, {"MPa", u"メガパスカル"}, {"GPa", u"ギガパスカル"},
    {"atm", u"気圧"}, {"bar", u"バール"}, {"kB", u"キロバイト"}, {"bps", u"ビーピーエス"}, {"kbps", u"キロビーピーエス"}, {"Mbps", u"メガビーピーエス"}, {"Gbps", u"ギガビーピーエス"}, {"kJ", u"キロジュール"},
    {"MJ", u"メガジュール"}, {"cal", u"カロリー"}, {"eV", u"エレクトロンボルト"}, {"keV", u"キロエレクトロンボルト"}, {"MeV", u"メガエレクトロンボルト"}, {"GeV", u"ギガエレクトロンボルト"},
    {"TeV", u"テラエレクトロンボルト"}, {"Da", u"ダルトン"}, {"kDa", u"キロダルトン"}, {"lx", u"ルクス"}, {"lm", u"ルーメン"}, {"px", u"ピクセル"}, {"pt", u"ポイント"}, {"Gy", u"グレイ"}, {"mGy", u"ミリグレイ"},
    {"Sv", u"シーベルト"}, {"mSv", u"ミリシーベルト"}, {"Bq", u"ベクレル"}, {"kBq", u"キロベクレル"}, {"kN", u"キロニュートン"}};

bool other_latin(char16_t c) { return (c >= 0xc0 && c <= 0x24f && c != 0xd7 && c != 0xf7) || (c >= 0x1e00 && c <= 0x1eff) || (c >= 0x300 && c <= 0x36f); }
bool latin(char16_t c) { return is_alpha(c) || other_latin(c); }

/// The end of the run of Latin letters at i if it is one of ASCII letters only, or i.
int ascii_run(View t, int i) {
  if (!latin(t[i]) || latin(t[i - 1])) return i;
  int e = i; bool ascii = true;
  while (latin(t[e])) ascii &= is_alpha(t[e++]);
  return ascii ? e : i;
}
}  // namespace

struct Words::Bits {
  const uint8_t *p, *end; int bit = 0;
  /// The next symbol, or -1.
  int next(const Codes &c) {
    int code = 0, first = 0, at = 0;
    for (int n = 1; n < 16 && p < end; n++) {
      code = code << 1 | (*p >> (7 - bit) & 1);
      if (++bit == 8) { bit = 0; p++; }
      if (code - first < c.count[n]) return c.symbol[at + code - first];
      at += c.count[n]; first = (first + c.count[n]) << 1;
    }
    return -1;
  }
};

bool Words::codes(const uint8_t *lengths, int n, Codes &c) const {
  memset(&c, 0, sizeof c);
  for (int i = 0; i < n; i++) { if (lengths[i] > 15) return false; if (lengths[i]) c.count[lengths[i]]++; }
  int at = 0;
  for (int b = 1; b < 16; b++) for (int i = 0; i < n; i++) if (lengths[i] == b) c.symbol[at++] = (uint8_t)i;
  int left = 1;
  for (int b = 1; b < 16; b++) { left = 2 * left - c.count[b]; if (left < 0) return false; }
  return at > 0;
}

bool Words::load(const void *data, size_t size) {
  const uint8_t *p = (const uint8_t *)data;
  constexpr size_t kHead = 8 + kShared + kLetters + kKana;
  if (!p || size < kHead || memcmp(p, "KWD1", 4)) return false;
  words_ = p[4] | p[5] << 8; blocks_ = p[6] | p[7] << 8;
  if (!words_ || blocks_ != (words_ + kBlock - 1) / kBlock || size < kHead + 2 * (size_t)blocks_) return false;
  if (!codes(p + 8, kShared, shared_) || !codes(p + 8 + kShared, kLetters, letters_) || !codes(p + 8 + kShared + kLetters, kKana, kana_)) return false;
  starts_ = p + kHead; data_ = starts_ + 2 * blocks_; end_ = p + size;
  if (!keys_.exact(blocks_)) return false;
  for (int i = 0; i < blocks_; i++) {
    const size_t at = 2 * (size_t)(starts_[2 * i] | starts_[2 * i + 1] << 8);
    if (at >= (size_t)(end_ - data_)) return false;
    Bits b{data_ + at, end_};
    Key k = {{0, 0, 0, 0}};
    if (b.next(shared_) != 0) return false;
    for (int j = 0; j < 4; j++) { const int c = b.next(letters_); if (c < 0) return false; if (c == kEnd) break; k.c[j] = c ? (char)(c + 96) : ' '; }
    keys_[i] = k;
  }
  return true;
}

bool Words::find(const char *key, int n, Str &out) const {
  if (n > kKey - 1) return false;
  // The last block whose first four letters are smaller, then on from there.
  char head[4] = {0, 0, 0, 0}; memcpy(head, key, std::min(n, 4));
  int lo = 0, hi = blocks_;
  while (lo < hi) { const int m = (lo + hi) / 2; if (memcmp(keys_[m].c, head, 4) < 0) lo = m + 1; else hi = m; }
  for (int k = lo ? lo - 1 : 0; k < blocks_ && memcmp(keys_[k].c, head, 4) <= 0; k++) {
    Bits b{data_ + 2 * (size_t)(starts_[2 * k] | starts_[2 * k + 1] << 8), end_};
    char w[kKey]; int len = 0;
    for (int i = k * kBlock; i < std::min(words_, (k + 1) * kBlock); i++) {
      const int shared = b.next(shared_);
      if (shared < 0 || shared > len) return false;
      len = shared;
      for (int c; (c = b.next(letters_)) != kEnd;) { if (c < 0 || len >= kKey - 1) return false; w[len++] = c ? (char)(c + 96) : ' '; }
      const int order = memcmp(w, key, std::min(len, n));
      const bool match = !order && len == n;
      if (order > 0 || (!order && len > n)) return false;  // past it
      for (int c; (c = b.next(kana_)) != 0;) { if (c < 0) return false; if (match) out.push(c == 91 ? u'ー' : (char16_t)(0x30a0 + c)); }
      if (match) return true;
    }
  }
  return false;
}

bool Words::replace(View t, Str &out) {
  for (int i = 0; i < t.n;) {
    // A unit takes the one space between it and its number with it.
    const int start = t[i] == ' ' && is_digit(t[i - 1]) ? i + 1 : i, e = ascii_run(t, start);
    if (e > start && !is_digit(t[e]) && is_digit(t[i - 1])) {
      const char16_t *kana = nullptr;
      for (const auto &u : kUnits) if ((int)strlen(u.unit) == e - start && t.has(start, u.unit)) { kana = u.kana; break; }
      if (kana) { put(out, kana); i = e; continue; }
    }
    if (start > i || e == i) { out.push(t[i++]); continue; }
    // The longest phrase that starts here, or this word.
    char key[kKey]; int n = 0, ends[8], stops[8], count = 0;
    for (int a = i, b = e; count < 8;) {
      if (n + b - a + 1 >= kKey) break;
      if (count) key[n++] = ' ';
      while (a < b) key[n++] = (char)lower(t[a++]);
      ends[count] = n; stops[count++] = b;
      while (t[a] == ' ') a++;
      if ((b = ascii_run(t, a)) == a) break;
    }
    bool found = false;
    while (count-- && !found) if ((count || ends[0] >= 4) && find(key, ends[count], out)) { i = stops[count]; found = true; }
    if (!found) { out.append(t.s + i, e - i); i = e; }
  }
  return !out.heap().failed;
}
}  // namespace kome_kyoro

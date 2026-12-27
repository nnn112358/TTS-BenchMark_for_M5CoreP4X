// SPDX-License-Identifier: Apache-2.0
// Text to phonemes, by the rules of kome-tts (by satorunet, Apache-2.0):
// sentences and whispered vowels from ios/engine/src/front.rs, polite endings from
// accent.rs, long vowels from standalone/index.js, pitch from layer1.rs of chibi-runtime
// (simulacra-inc, Apache-2.0). They came there from chibi-tts and mame-tts.
#include "optimize.h"
#include "reader.h"
#include <algorithm>

namespace kome_kyoro {
namespace {
// Symbols of the acoustic model.
enum : uint8_t { kBos = 1, kEos = 2, kSpace = 3, kPause = 5, kAsk = 6, kCry = 7 };
constexpr const char *kSymbolNames[] = {"<pad>", "<bos>", "<eos>", "<sp>", "<unk>", "_", "?", "!", "a", "i", "u", "e", "o", "A", "I", "U", "E", "O", "k", "g", "s", "z", "t", "d", "n", "h", "b", "p", "m", "y", "r", "w", "f", "j", "v", "N", "cl", "sh", "ch", "ts",
                                  "ky", "gy", "hy", "by", "py", "my", "ny", "ry", "fy", "ty", "dy", "kw", "gw"};
constexpr bool equal(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
constexpr uint8_t id(const char *s) { for (int i = 0; i < 53; i++) if (equal(kSymbolNames[i], s)) return (uint8_t)i; return 255; }
constexpr uint8_t kA = id("a"), kI = id("i"), kU = id("u"), kE = id("e"), kO = id("o"), kN = id("N"), kS = id("s");
inline bool vowel(uint8_t p) { return p >= kA && p <= kO; }

struct Sound { uint8_t consonant, vowel; };  // consonant 0: none; vowel 0: none

/// One kana.
struct Ones {
  Sound v[92] = {};
  constexpr Ones() {
    const struct { char16_t kana[6]; uint8_t c; } rows[] = {
        {u"アイウエオ", 0}, {u"カキクケコ", id("k")}, {u"ガギグゲゴ", id("g")}, {u"サ_スセソ", id("s")}, {u"ザ_ズゼゾ", id("z")}, {u"タ__テト", id("t")}, {u"ダ__デド", id("d")}, {u"ナニヌネノ", id("n")}, {u"ハヒ_ヘホ", id("h")}, {u"バビブベボ", id("b")},
        {u"パピプペポ", id("p")}, {u"マミムメモ", id("m")}, {u"ヤ_ユ_ヨ", id("y")}, {u"ラリルレロ", id("r")}, {u"ワ____", id("w")}, {u"ヷヸヴヹヺ", id("v")}, {u"ァィゥェォ", 0}, {u"ャ_ュ_ョ", id("y")}, {u"ヮ____", id("w")}, {u"_シ___", id("sh")}, {u"_ジ___", id("j")},
        {u"_ヂ___", id("j")}, {u"_チ___", id("ch")}, {u"__ツ__", id("ts")}, {u"__ヅ__", id("z")}, {u"__フ__", id("f")}, {u"_ヰ_ヱヲ", 0}};
    for (const auto &r : rows) for (int i = 0; i < 5; i++) if (r.kana[i] != u'_') v[r.kana[i] - 0x30a0] = {r.c, (uint8_t)(kA + i)};
    v[u'ン' - 0x30a0] = {kN, 0};
    v[u'ッ' - 0x30a0] = {id("cl"), 0};
  }
};
constexpr Ones kOne;

/// Two kana, like キャ.
bool two(uint8_t first, uint8_t second, Sound &o) {
  static constexpr struct { char16_t first; uint8_t c; char16_t small[6]; uint8_t v[6]; } kTwo[] = {
#define YA {u"ャュョェ"}, {kA, kU, kO, kE}
      {u'キ', id("ky"), YA}, {u'ギ', id("gy"), YA}, {u'シ', id("sh"), YA}, {u'ジ', id("j"), YA}, {u'チ', id("ch"), YA}, {u'ニ', id("ny"), YA}, {u'ヒ', id("hy"), YA}, {u'ビ', id("by"), YA}, {u'ピ', id("py"), YA}, {u'ミ', id("my"), YA}, {u'リ', id("ry"), YA}, {u'ヂ', id("j"), YA},
#undef YA
      {u'フ', id("f"), u"ァィェォ", {kA, kI, kE, kO}}, {u'フ', id("fy"), u"ュャョ", {kU, kA, kO}}, {u'テ', id("t"), u"ィ", {kI}}, {u'デ', id("d"), u"ィ", {kI}}, {u'ト', id("t"), u"ゥ", {kU}}, {u'ド', id("d"), u"ゥ", {kU}},
      {u'テ', id("ty"), u"ュャョ", {kU, kA, kO}}, {u'デ', id("dy"), u"ュャョ", {kU, kA, kO}}, {u'ウ', id("w"), u"ィェォ", {kI, kE, kO}}, {u'ヴ', id("v"), u"ァィェォ", {kA, kI, kE, kO}}, {u'ツ', id("ts"), u"ァィェォ", {kA, kI, kE, kO}},
      {u'ス', id("s"), u"ィ", {kI}}, {u'ズ', id("z"), u"ィ", {kI}}, {u'イ', id("y"), u"ェ", {kE}}, {u'ク', id("kw"), u"ァィェォヮ", {kA, kI, kE, kO, kA}}, {u'グ', id("gw"), u"ァィェォヮ", {kA, kI, kE, kO, kA}}};
  const char16_t a = kana_char(first), b = kana_char(second);
  for (const auto &t : kTwo) if (t.first == a) for (int i = 0; t.small[i]; i++) if (t.small[i] == b) { o = {t.c, t.v[i]}; return true; }
  return false;
}

template <class... T> constexpr uint64_t set_of(T... names) { return ((1ull << id(names)) | ...); }
constexpr uint64_t kVoiceless = set_of("k", "s", "t", "h", "p", "f", "sh", "ch", "ts", "ky", "hy", "py", "fy", "ty", "kw"), kFricative = set_of("s", "sh", "h", "f", "hy", "fy");

// The marks as people write them; most become others when a sentence is normalized.
bool ends(char16_t c) { return one_of(c, u"。！？!?｡‼⁇⁈⁉"); }
bool opening(char16_t c) { return one_of(c, u"「『（(【〈《“‘｢"); }
bool closing(char16_t c) { return one_of(c, u"」』）)】〉》\"'”’｣"); }
bool small(uint8_t k) { return one_of(kana_char(k), u"ァィゥェォャュョヮ"); }

/// Where the pitch falls in a phrase that ends politely, counted in kana, or -1. at(i): its
/// i-th of n kana.
template <class At> int polite(At &&at, int n) {
  static constexpr struct { const char16_t *before, *after[4]; int lead; } kRules[] = {{u"マショ", {u"ウ"}, 2}, {u"マセ", {u"ン", u"ンデシタ"}, 2}, {u"マ", {u"ス", u"シタ", u"シテ"}, 2}};
  static constexpr const char16_t *kTails[] = {u"", u"カ", u"ガ", u"ネ", u"ヨ", u"ヨネ", u"カネ", u"カラ", u"ノデ", u"ケド", u"ケレド", u"ト", u"シ"};
  auto drop = [&](int end, const char16_t *s) {  // the position before s, or -1
    int k = 0; while (s[k]) k++;
    if (end < k) return -1;
    for (int i = 0; i < k; i++) if (at(end - k + i) != s[i]) return -1;
    return end - k;
  };
  for (const auto &rule : kRules) {
    int best = -1;
    for (const char16_t *tail : kTails) {
      const int e = drop(n, tail);
      if (e >= 0) for (const char16_t *after : rule.after) {
        if (!after) break;
        const int fall = drop(e, after), head = fall < 0 ? -1 : drop(fall, rule.before);
        if (head >= rule.lead && (best < 0 || fall < best)) best = fall;
      }
    }
    if (best >= 0) return best;
  }
  return -1;
}
}  // namespace

bool Reader::start(const char *utf8, size_t n) {
  text_.clear(); rest_ = {0, 0, false}; at_ = from_ = to_ = 0;
  return from_utf8(utf8, n, text_);
}

/// Whether a normalized text has something to say for c: ℃ and ㈱ hold letters, too.
bool Reader::spoken(uint32_t c) const {
  if (is_letter_or_number(c)) return true;
  if (!((c >= 0x2000 && c < 0x3000) || (c >= 0x3200 && c < 0x3400) || (c >= 0x1f100 && c < 0x1f300))) return false;
  Str one(heap_), o(heap_);
  if (c > 0xffff) { one.push((char16_t)(0xd800 + ((c - 0x10000) >> 10))); one.push((char16_t)(0xdc00 + (c & 0x3ff))); } else one.push((char16_t)c);
  nfkc(one.data(), one.size(), o);
  for (const char16_t x : o) if (is_letter_or_number(x)) return true;
  return false;
}

/// The next part up to an end mark or the end of the line, brackets in one piece.
bool Reader::part(int &at, Piece &p) const {
  const View v(text_);
  while (at < v.n && is_space(v[at])) at++;
  if (at >= v.n) return false;
  p.from = at; p.letters = false;
  for (int depth = 0; at < v.n && v[at] != '\n' && v[at] != '\r';) {
    const char16_t c = v[at++];
    p.letters = p.letters || spoken(v.code(at - 1));
    if (opening(c)) depth++;
    else if (closing(c) && depth) depth--;
    else if (ends(c) && !depth) { while (closing(v[at]) || ends(v[at])) at++; break; }
  }
  p.to = at;
  return true;
}

/// A place to cut a piece that is too long: after the comma nearest to the middle, or the middle.
int Reader::middle(const Piece &p) const {
  const View t = View(text_).sub(p.from, p.to);
  int best = 0;
  for (int i = 1; i < t.n; i++) if (one_of(t[i - 1], u"、,，､") && !(is_digit(t[i - 2]) && is_digit(t[i])) && abs(2 * i - t.n) < abs(2 * best - t.n)) best = i;
  if (best) return best;
  best = t.n / 2;
  return best + ((t[best] & 0xfc00) == 0xdc00);  // not inside a pair
}

bool Reader::replace_words(Str &t) {
  if (words_.empty()) return false;
  Str o(heap_); bool any = false; const View v(t);
  for (int i = 0; i < v.n;) {
    int best = -1; uint32_t len = 1;
    for (size_t k = 0; k < words_.size(); k++) {
      const UserWord &w = words_[k]; const char16_t *p = &word_text_[w.surface];
      if (w.surface_len < len || (int)w.surface_len > v.n - i || memcmp(p, v.s + i, w.surface_len * sizeof *p)) continue;
      if ((is_alpha(p[0]) && is_alpha(v[i - 1])) || (is_alpha(p[w.surface_len - 1]) && is_alpha(v[i + w.surface_len]))) continue;
      best = (int)k; len = w.surface_len;
    }
    if (best >= 0) { o.push((char16_t)(kWord + best)); i += len; any = true; }
    else { o.push(v[i] >= kPoint && v[i] < 0xf900 ? u' ' : v[i]); i++; }
  }
  if (any) t.swap(o);
  return any;
}

/// Reads one sentence of text_[p]. False if there is nothing to say. last: the end of the whole text.
bool Reader::read(const Piece &p, bool last, Sequence &out) {
  Str a(heap_), t(heap_);
  if (!nfkc(text_.data() + p.from, p.to - p.from, a)) return false;
  replace_words(a);
  if (has_words_) { if (!list_.replace(a, t)) return false; a.swap(t); t.clear(); }
  bool gap = false;  // one space for each run of them
  for (const char16_t c : a) { if (is_space(c)) { gap = !t.empty(); continue; } if (gap) t.push(u' '); gap = false; t.push(c); }
  if (last && !t.empty()) {  // a text without a mark at its end gets one
    size_t e = t.size(); while (e && closing(t[e - 1])) e--;
    if (e && !ends(t[e - 1]) && !one_of(t[e - 1], u"、，,")) t.push(u'。');
  }
  uint8_t stop = 0;  // from the marks after the last word
  const View v(t);
  for (int i = v.n - 1; i >= 0; i--) {
    const bool low = (v[i] & 0xfc00) == 0xdc00;
    if (is_letter_or_number(v.code(i - low)) || v[i] == '_') break;
    i -= low;
    if (v[i] == '?') { stop = kAsk; break; }
    if (v[i] == '!') stop = kCry; else if (!stop && !is_space(v[i])) stop = kPause;
  }
  if (!yomi_.read(scratch_, t, reading_, &words_, &word_kana_)) return false;
  stretch();
  return encode(stop, out);
}

bool Reader::next(Sequence &out) {
  while (!heap_.failed) {
    Piece p = rest_;
    if (p.from < p.to) rest_ = {0, 0, false};
    else {
      if (!part(at_, p)) return false;
      if (!p.letters) continue;
      // Marks alone belong to the sentence before them.
      Piece q;
      for (int at = at_; part(at, q) && !q.letters;) { p.to = q.to; at_ = at; }
    }
    bool last = true;
    if (p.to - p.from > kLongest) { const int m = p.from + middle(p); rest_ = {m, p.to, true}; p.to = m; last = false; }
    else for (int i = p.to; i < (int)text_.size(); i++) if (!is_space(text_[i])) { last = false; break; }
    from_ = p.from; to_ = p.to;
    while (to_ > from_ && is_space(text_[to_ - 1])) to_--;
    if (read(p, last, out)) return !heap_.failed;
  }
  return false;
}

/// おう and えい become long vowels where one word holds them, and polite endings get their fall.
void Reader::stretch() {
  auto is_kana = [](char16_t c) { return (c >= 0x3041 && c <= 0x30fa) || c == u'ー'; };
  for (Phrase &p : reading_.phrases) {
    uint8_t before = 0;
    for (uint32_t i = p.from; i < p.to; i++) {
      uint8_t &k = reading_.kana[i]; const uint8_t raw = k; const char16_t c = kana_char(k), b = kana_char(before);
      if (before && (c == u'ウ' || c == u'イ') && !(i + 1 < p.to && small(reading_.kana[i + 1]))) {
        const bool o = c == u'ウ' && one_of(b, u"オコゴソゾトドノホボポモヨロヲョォ");
        if (o || (c == u'イ' && one_of(b, u"エケゲセゼテデネヘベペメレェ"))) {
          const uint16_t x = reading_.source[i - 1], y = reading_.source[i]; const char16_t cx = reading_.letters[x].c, cy = reading_.letters[y].c;
          if (x == y || (o && ((is_kana(cx) && is_kana(cy) && cx != u'の') || cy == u'日' || cy == u'除'))) k = kLong;
        }
      }
      before = raw;
    }
    if (p.fall < 0) p.fall = polite([&](int i) { return kana_char(reading_.kana[p.from + i]); }, (int)(p.to - p.from));
  }
}

/// One phrase to moras.
void Reader::split_moras(const Phrase &ph) {
  const uint32_t first = (uint32_t)moras_.size();
  auto vowel_of = [](const Mora &m) -> uint8_t { return m.n && vowel(m.p[m.n - 1]) ? m.p[m.n - 1] : 0; };
  for (uint32_t i = ph.from; i < ph.to;) {
    const uint8_t k = reading_.kana[i];
    Sound s{0, 0}; int width = 1;
    Mora m{{0, 0}, 0, 0, 0, i, 0};
    if (k == kLong) {  // the vowel before it, or another ン
      if (moras_.size() > first && moras_.back().n == 1 && moras_.back().p[0] == kN) s = {kN, 0};
      else for (size_t j = moras_.size(); j--;) if (const uint8_t w = vowel_of(moras_[j])) { s.vowel = w; break; }
    } else if (i + 1 < ph.to && two(k, reading_.kana[i + 1], s)) width = 2;
    else s = kOne.v[k];
    i += width;
    if (s.consonant || s.vowel) {
      if (s.consonant) m.p[m.n++] = s.consonant;
      if (s.vowel) m.p[m.n++] = s.vowel;
      m.end = i;
      moras_.push(m);
    } else if (moras_.size() > first) moras_.back().end = i;
  }
}

/// reading_ -> ids and pitch marks. False if there is nothing to say.
bool Reader::encode(uint8_t stop, Sequence &out) {
  moras_.clear(); accents_.clear(); out.clear(); stop_ = stop;
  for (uint32_t k = 0; k < reading_.phrases.size(); k++) {
    const Phrase &q = reading_.phrases[k];
    if (!accents_.empty()) accents_.back().pause = q.pause;
    const uint32_t from = (uint32_t)moras_.size();
    split_moras(q);
    const uint32_t to = (uint32_t)moras_.size();
    if (from == to) continue;
    int accent = 0;
    if (q.fall > 0) for (uint32_t j = from; j < to; j++) if ((int)(moras_[j].end - q.from) >= q.fall) { accent = (int)(j - from) + 1; break; }
    accents_.push({from, to, accent, false});
  }
  if (heap_.failed || accents_.empty()) return false;
  for (size_t k = 0; k < accents_.size(); k++) {
    const Accent &a = accents_[k]; const int len = (int)(a.to - a.from), n = a.accent;
    auto high = [&](int j) { return n == 1 && len > 1 ? j == 0 : j > 0 && (!n || j < n || n == len); };
    for (int j = 0; j < len; j++) {
      Mora &m = moras_[a.from + j];
      m.mark = j + 1 == len && n == len ? 3 : !high(j) ? 1 : j + 1 < len && !high(j + 1) ? 3 : 2;
      m.stop = j + 1 < len ? (uint8_t)0 : k + 1 == accents_.size() ? stop : (uint8_t)(a.pause ? kPause : kSpace);
    }
  }
  // Whispered vowels: i and u between voiceless consonants.
  const int count = (int)moras_.size();
  auto last = [&](int k) { return moras_[k].stop && moras_[k].stop != kSpace; };
  auto candidate = [&](int k) { const Mora &m = moras_[k]; return m.n > 1 && (m.p[1] == kI || m.p[1] == kU) && (kVoiceless >> m.p[0] & 1); };
  auto can = [&](int k) {
    const Mora &m = moras_[k];
    if (last(k) || k + 1 >= count) return m.p[0] == kS && m.p[1] == kU;
    const Mora &n = moras_[k + 1];
    return m.mark != 3 && n.n > 1 && (kVoiceless >> n.p[0] & 1);
  };
  constexpr uint8_t kWhisper = id("A") - id("a");
  int done = -2;
  for (int k = 0; k < count; k++) {
    if (!candidate(k) || done == k - 1 || !can(k)) continue;
    if (k + 1 < count && !last(k) && (kFricative >> moras_[k + 1].p[0] & 1) && candidate(k + 1) && can(k + 1)) k++;
    done = k;
    moras_[k].p[1] += kWhisper;
  }
  out.add(kBos, 0);
  for (const Mora &m : moras_) {
    for (int i = 0; i < m.n; i++) out.add(m.p[i], m.mark);
    if (m.stop) out.add(m.stop, 0);
  }
  out.add(kEos, 0);
  return !heap_.failed;
}

void Reader::notation(Str &o) const {
  for (size_t k = 0; k < accents_.size(); k++) {
    const Accent &a = accents_[k];
    for (uint32_t j = a.from; j < a.to; j++) {
      const Mora &m = moras_[j];
      for (uint32_t i = m.from; i < m.end; i++) o.push(kana_char(reading_.kana[i]));
      if ((int)(j - a.from) + 1 == a.accent) o.push(u'\'');
    }
    if (k + 1 < accents_.size()) o.push(a.pause ? u'、' : u'/');
  }
  o.push(stop_ == kAsk ? u'？' : stop_ == kCry ? u'！' : stop_ ? u'。' : u'\n');
}

int Reader::next_kana(View v, int &at, Sequence &out) {
  reading_.clear();
  bool fresh = true, gap = false; uint8_t stop = kPause;
  for (; at < v.n; at++) {
    char16_t c = v[at];
    if (c >= 0x3041 && c <= 0x3096) c += 96;
    if (const uint8_t k = kana_code(c)) {
      if (fresh) { const uint32_t n = (uint32_t)reading_.kana.size(); if (!reading_.phrases.push({n, n, -1, gap})) return -1; }
      fresh = gap = false;
      reading_.kana.push(k); reading_.phrases.back().to++;
    } else if (c == '\'' || c == u'’') { if (!fresh) { Phrase &p = reading_.phrases.back(); if (p.fall < 0) p.fall = (int)(p.to - p.from); } }
    else if (c == '\n') { if (!reading_.phrases.empty()) { stop = 0; at++; break; } }
    else if (c == '/' || is_space(c)) fresh = true;
    else if (one_of(c, u"_、,")) fresh = gap = true;
    else if (one_of(c, u"。.!?")) {
      if (reading_.phrases.empty()) continue;
      stop = c == '?' ? kAsk : c == '!' ? kCry : kPause; at++;
      break;
    } else return -1;
  }
  if (reading_.phrases.empty()) return 0;
  return encode(stop, out) ? 1 : 0;
}

bool Reader::add_word(const char *surface, const char *kana) {
  Str a(heap_), s(heap_), k(heap_);
  if (!from_utf8(surface, strlen(surface), a) || !nfkc(a.data(), a.size(), s)) return false;
  a.clear();
  if (!from_utf8(kana, strlen(kana), a) || !nfkc(a.data(), a.size(), k)) return false;
  UserWord w{(uint32_t)word_text_.size(), (uint32_t)s.size(), (uint32_t)word_kana_.size(), 0, 0};
  uint32_t n = 0;
  for (char16_t c : k) {
    if (c >= 0x3041 && c <= 0x3096) c += 96;
    if (c == '\'') { w.fall = (uint8_t)n; w.has_accent = 1; continue; }
    if (!kana_code(c) || ++n > 60) { word_kana_.resize(w.kana); return false; }
    word_kana_.push(kana_code(c));
  }
  if (s.empty() || !n || words_.size() >= 2000) { word_kana_.resize(w.kana); return false; }
  word_kana_.push(0);
  return word_text_.append(s.data(), s.size()) && words_.push(w);
}
}  // namespace kome_kyoro

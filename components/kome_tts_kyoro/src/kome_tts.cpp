// SPDX-License-Identifier: Apache-2.0
#include "internal/optimize.h"
#include "kome_tts_kyoro.h"
#include <atomic>
#include <math.h>
#include <new>
#include <stdlib.h>
#include <string.h>
#include "internal/level.h"
#include "internal/reader.h"

using namespace kome_kyoro;

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
/// A copy in PSRAM of a model in flash, or null: not in flash, no room, or no PSRAM.
static void *copy_to_psram(const kome_tts_blob_t &b) {
  if (!b.data || esp_ptr_internal(b.data) || !heap_caps_get_total_size(MALLOC_CAP_SPIRAM)) return nullptr;
#if CONFIG_SPIRAM
  if (esp_ptr_external_ram(b.data)) return nullptr;
#endif
  void *p = heap_caps_aligned_alloc(64, b.size + 16, MALLOC_CAP_SPIRAM);
  if (p) memcpy(p, b.data, b.size);
  return p;
}
static void free_copy(void *p) { heap_caps_free(p); }
#else
static void *copy_to_psram(const kome_tts_blob_t &) { return nullptr; }
static void free_copy(void *) {}
#endif

struct kome_tts {
  void *copies[3] = {};
  ~kome_tts() { for (void *p : copies) free_copy(p); }
  Heap heap;
  Scratch scratch{heap};
  VoiceModel voice{heap};
  Reader reader{heap, scratch};
  Sequence sequence{heap};
  Vec<char> text{heap};
  Leveler level;
  float gain = 1;
  bool has_yomi = false, low_memory = false;
  std::atomic<bool> busy{false}, stop{false};
  kome_tts_stats_t stats{};
};

namespace {
/// Holds the engine for one call.
struct Guard {
  kome_tts *t; bool ok;
  explicit Guard(kome_tts *tts) : t(tts), ok(!tts->busy.exchange(true)) { if (ok) { t->heap.failed = false; } }
  ~Guard() { if (ok) t->busy = false; }
};

/// How much louder each voice gets, by its width. kome-tts measures every finished
/// sentence and brings it to -18 dB. Sound that is played while it is made cannot wait
/// for that, so this is the middle of what kome-tts chooses for the sentences in tools/lines.txt (test_voice -g).
float gain_of(int width) { return width <= 48 ? 1.10f : width <= 76 ? 0.78f : 0.84f; }

struct Speech {
  kome_tts *t; const kome_tts_options_t *o; kome_tts_write_t write; void *user; int64_t start;
  /// Gives n <= kBlock samples to the user.
  bool send(const float *x, int n) {
    int16_t pcm[kBlock];
    const float volume = o->volume * 32767.0f;
    for (int i = 0; i < n; i++) { const float y = x[i] * volume; pcm[i] = (int16_t)(y + (y < 0 ? -0.5f : 0.5f)); }
    return give(pcm, n);
  }
  bool silence(int n) {
    int16_t pcm[kBlock] = {0};
    for (; n > 0; n -= kBlock) if (!give(pcm, n < kBlock ? n : kBlock)) return false;
    return true;
  }
  bool go(const float *x, int n) { float y[kBlock]; n = t->level.push(x, n, y); return !n || send(y, n); }
  bool finish() { float y[kBlock]; const int n = t->level.finish(y); return !n || send(y, n); }

 private:
  bool give(const int16_t *pcm, int n) {
    if (t->stop) return false;
    const int64_t now = now_us();
    if (!t->stats.samples) t->stats.first_audio_us = now - start;
    const bool more = write(user, pcm, (size_t)n);
    t->stats.samples += (uint32_t)n;
    t->stats.write_us += now_us() - now;
    return more && !t->stop;
  }
};

bool finite_in(float v, float lo, float hi) { return v >= lo && v <= hi; }
bool valid(const kome_tts_options_t &o) {
  return finite_in(o.speed, 0.25f, 4) && finite_in(o.pitch, -24, 24) && finite_in(o.intonation, 0, 4) && finite_in(o.volume, 0, 1) && o.gap_ms >= 0 && o.gap_ms <= 10000;
}
constexpr float kSemitone = 0.05776226504666f;  // ln(2) / 12

kome_tts_err_t say(Speech &s, const Sequence &q, View piece) {
  kome_tts *t = s.t;
  if (t->stop) return KOME_TTS_CANCELLED;
  if (s.o->on_sentence) {
    t->text.clear();
    if (!to_utf8(piece.s, piece.n, t->text) || !t->text.push(0)) return KOME_TTS_ERR_MEMORY;
    const kome_tts_sentence_t e{t->text.data(), q.ids.data(), q.pitch.data(), q.ids.size()};
    s.o->on_sentence(s.o->user, &e);
  }
  if (!t->voice.prepare(t->scratch)) return KOME_TTS_ERR_MEMORY;
  VoiceOptions v;
  v.speed = s.o->speed; v.shift = s.o->pitch * kSemitone; v.range = s.o->intonation;
  v.lead = t->stats.sentences || s.o->full_lead ? -1 : 5;  // about 50 ms before the first word
  if (t->stats.sentences && !s.silence(s.o->gap_ms * kRate / 1000)) return KOME_TTS_CANCELLED;
  t->level.reset(t->gain);
  v.seed = s.o->seed + t->stats.sentences * 7919;
  Timing time;
  const int64_t wrote = t->stats.write_us;
  const bool done = t->voice.run(t->scratch, q, v, {[](void *self, const float *x, int n) { return ((Speech *)self)->go(x, n); }, &s}, &time) && s.finish();
  if (t->low_memory) { t->voice.release(); t->scratch.release(); }
  t->stats.sentences++; t->stats.symbols += (uint32_t)q.ids.size();
  t->stats.encoder_us += time.encoder; t->stats.decoder_us += time.decoder; t->stats.vocoder_us += time.vocoder - (t->stats.write_us - wrote);
  if (t->heap.failed) return KOME_TTS_ERR_MEMORY;
  return done ? KOME_TTS_OK : KOME_TTS_CANCELLED;
}

/// Runs body(speech) with the bookkeeping every speak function needs.
template <class F> kome_tts_err_t speak(kome_tts *t, const kome_tts_options_t *options, kome_tts_write_t write, void *user, F &&body) {
  static const kome_tts_options_t kDefault = KOME_TTS_OPTIONS_DEFAULT();
  if (!options) options = &kDefault;
  if (!t || !write || !valid(*options)) return KOME_TTS_ERR_ARG;
  Guard guard(t);
  if (!guard.ok) return KOME_TTS_ERR_BUSY;
  t->stop = false;
  t->stats = {};
  t->heap.peak = t->heap.now;
  Speech s{t, options, write, user, now_us()};
  kome_tts_err_t e = body(s);
  if (t->heap.failed) e = KOME_TTS_ERR_MEMORY;
  else if (e == KOME_TTS_OK && !t->stats.sentences) e = KOME_TTS_ERR_EMPTY;
  t->stats.total_us = now_us() - s.start;
  t->stats.memory_now = t->heap.now; t->stats.memory_peak = t->heap.peak;
  return e;
}

[[maybe_unused]] int give(kome_tts *t, const Str &s, char *out, size_t size) {
  Vec<char> u(t->heap);
  if (!to_utf8(s.data(), s.size(), u) || t->heap.failed) return KOME_TTS_ERR_MEMORY;
  if (size && out) {
    size_t n = u.size() < size - 1 ? u.size() : size - 1;
    while (n && n < u.size() && ((uint8_t)u[n] & 0xc0) == 0x80) n--;  // whole characters only
    if (n) memcpy(out, u.data(), n);
    out[n] = 0;
  }
  return (int)u.size();
}
}  // namespace

extern "C" {

kome_tts_err_t kome_tts_create(const kome_tts_config_t *config, kome_tts_t **out) {
  if (!out) return KOME_TTS_ERR_ARG;
  *out = nullptr;
  if (!config || !config->voice.data) return KOME_TTS_ERR_ARG;
  kome_tts_config_t copy = *config; const kome_tts_config_t *c = &copy;
  kome_tts *t = new (std::nothrow) kome_tts;
  if (!t) return KOME_TTS_ERR_MEMORY;
  t->heap.prefer_internal = c->internal_ram_only;
  t->heap.limit = c->memory_limit;
  t->heap.now = t->heap.peak = sizeof *t;
  t->low_memory = c->low_memory;
  if (!c->models_in_flash && !c->internal_ram_only) {
    kome_tts_blob_t *b[] = {&copy.voice, &copy.yomi, &copy.words};
    for (int i = 0; i < 3; i++) if ((t->copies[i] = copy_to_psram(*b[i]))) b[i]->data = t->copies[i];
  }
  bool ok = t->voice.load(c->voice.data, c->voice.size);
#if !defined(KOME_TTS_KANA_ONLY)  // the linker then leaves out what only these need
  if (ok && c->yomi.data) ok = t->has_yomi = t->reader.load_japanese(c->yomi.data, c->yomi.size);
  if (ok && c->words.data) ok = t->reader.load_words(c->words.data, c->words.size);
#endif
  t->gain = gain_of(t->voice.width());
  if (ok) ok = t->voice.prepare(t->scratch);
  if (ok && t->low_memory) { t->voice.release(); t->scratch.release(); }
  if (!ok) {
    const bool memory = t->heap.failed;
    delete t;
    return memory ? KOME_TTS_ERR_MEMORY : KOME_TTS_ERR_MODEL;
  }
  *out = t;
  return KOME_TTS_OK;
}

void kome_tts_destroy(kome_tts_t *t) { delete t; }

kome_tts_err_t kome_tts_speak(kome_tts_t *t, const char *text, const kome_tts_options_t *options, kome_tts_write_t write, void *user) {
  if (!text || !t || !t->has_yomi) return KOME_TTS_ERR_ARG;
#if defined(KOME_TTS_KANA_ONLY)
  (void)options; (void)write; (void)user;
  return KOME_TTS_ERR_ARG;
#else
  return speak(t, options, write, user, [&](Speech &s) {
    int64_t t0 = now_us();
    if (!t->reader.start(text, strlen(text))) return t->heap.failed ? KOME_TTS_ERR_MEMORY : KOME_TTS_ERR_TEXT;
    while (!t->stop && t->reader.next(t->sequence)) {
      t->stats.text_us += now_us() - t0;
      const kome_tts_err_t e = say(s, t->sequence, t->reader.piece());
      if (e) return e;
      t0 = now_us();
    }
    return t->stop ? KOME_TTS_CANCELLED : KOME_TTS_OK;
  });
#endif
}

kome_tts_err_t kome_tts_speak_kana(kome_tts_t *t, const char *kana, const kome_tts_options_t *options, kome_tts_write_t write, void *user) {
  if (!kana) return KOME_TTS_ERR_ARG;
  return speak(t, options, write, user, [&](Speech &s) {
    Str a(t->heap), k(t->heap);
    if (!from_utf8(kana, strlen(kana), a) || !nfkc(a.data(), a.size(), k)) return KOME_TTS_ERR_TEXT;
    // Look at all of it first: say everything or nothing.
    for (int at = 0, r = 1; r;) { r = t->reader.next_kana(k, at, t->sequence); if (r < 0) return KOME_TTS_ERR_TEXT; }
    for (int at = 0; !t->stop;) {
      const int from = at;
      if (!t->reader.next_kana(k, at, t->sequence)) break;
      const kome_tts_err_t e = say(s, t->sequence, View(k).sub(from, at));
      if (e) return e;
    }
    return t->stop ? KOME_TTS_CANCELLED : KOME_TTS_OK;
  });
}

kome_tts_err_t kome_tts_speak_symbols(kome_tts_t *t, const uint8_t *ids, const uint8_t *pitch, const float *length, const float *bend, size_t count,
                                      const kome_tts_options_t *options, kome_tts_write_t write, void *user) {
  if (!ids || !pitch || !count || count > 4096) return KOME_TTS_ERR_ARG;
  for (size_t i = 0; i < count; i++) if (ids[i] >= kSymbols || pitch[i] > 3 || (length && !finite_in(length[i], 0, 100))) return KOME_TTS_ERR_ARG;
  for (size_t i = 0; bend && i < 3 * count; i++) if (!finite_in(bend[i], -48, 48)) return KOME_TTS_ERR_ARG;
  return speak(t, options, write, user, [&](Speech &s) {
    Sequence q(t->heap);
    q.ids.append(ids, count); q.pitch.append(pitch, count);
    if (length) q.length.append(length, count);
    if (bend) { q.bend.append(bend, 3 * count); for (float &b : q.bend) b *= kSemitone; }
    return t->heap.failed ? KOME_TTS_ERR_MEMORY : say(s, q, View());
  });
}

void kome_tts_stop(kome_tts_t *t) { if (t) t->stop = true; }

int kome_tts_reading(kome_tts_t *t, const char *text, char *out, size_t size) {
  if (!t || !text || !t->has_yomi) return KOME_TTS_ERR_ARG;
#if defined(KOME_TTS_KANA_ONLY)
  (void)out; (void)size;
  return KOME_TTS_ERR_ARG;
#else
  Guard guard(t);
  if (!guard.ok) return KOME_TTS_ERR_BUSY;
  Str o(t->heap);
  if (!t->reader.start(text, strlen(text))) return t->heap.failed ? KOME_TTS_ERR_MEMORY : KOME_TTS_ERR_TEXT;
  while (t->reader.next(t->sequence)) t->reader.notation(o);
  return t->heap.failed ? (int)KOME_TTS_ERR_MEMORY : give(t, o, out, size);
#endif
}

kome_tts_err_t kome_tts_add_word(kome_tts_t *t, const char *word, const char *kana) {
  if (!t || !word || !kana) return KOME_TTS_ERR_ARG;
#if defined(KOME_TTS_KANA_ONLY)
  return KOME_TTS_ERR_ARG;
#else
  Guard guard(t);
  if (!guard.ok) return KOME_TTS_ERR_BUSY;
  if (t->reader.add_word(word, kana)) return KOME_TTS_OK;
  return t->heap.failed ? KOME_TTS_ERR_MEMORY : KOME_TTS_ERR_TEXT;
#endif
}

void kome_tts_clear_words(kome_tts_t *t) { if (!t) return; Guard guard(t); if (guard.ok) t->reader.clear_words(); }

void kome_tts_get_stats(const kome_tts_t *t, kome_tts_stats_t *out) { if (out) *out = t ? t->stats : kome_tts_stats_t{}; }

const char *kome_tts_error_name(kome_tts_err_t e) {
  switch (e) {
    case KOME_TTS_OK: return "ok"; case KOME_TTS_ERR_ARG: return "bad argument"; case KOME_TTS_ERR_MEMORY: return "out of memory"; case KOME_TTS_ERR_MODEL: return "bad model";
    case KOME_TTS_ERR_TEXT: return "bad text"; case KOME_TTS_ERR_EMPTY: return "nothing to read"; case KOME_TTS_ERR_BUSY: return "busy"; case KOME_TTS_CANCELLED: return "cancelled";
  }
  return "unknown";
}
const char *kome_tts_kernel_name(void) { return kernel_name(); }
}

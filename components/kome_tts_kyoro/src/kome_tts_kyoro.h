// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Kyosuke Inoue
//
// kome-tts-esp32: Japanese text to speech for ESP32-S3 and ESP32-P4.
// An unofficial C++ port of kome-tts (https://github.com/satoru-net/kome-tts), which stands
// on mame-tts (https://github.com/shunmoridev/mame-tts) and chibi-tts.
//
// Mono, 24000 samples per second, signed 16 bit.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KOME_TTS_VERSION "1.0.0"
#define KOME_TTS_SAMPLE_RATE 24000

typedef struct kome_tts kome_tts_t;

typedef enum {
  KOME_TTS_OK = 0,
  KOME_TTS_ERR_ARG = -1,      // an argument or option is out of range
  KOME_TTS_ERR_MEMORY = -2,   // not enough RAM
  KOME_TTS_ERR_MODEL = -3,    // a model file is damaged or of another version
  KOME_TTS_ERR_TEXT = -4,     // not in the kana notation
  KOME_TTS_ERR_EMPTY = -5,    // nothing in the text can be read
  KOME_TTS_ERR_BUSY = -6,     // this engine is already speaking
  KOME_TTS_CANCELLED = -7,    // kome_tts_stop(), or the write function asked to stop
} kome_tts_err_t;

/// A model file in memory. It must stay there while the engine exists.
typedef struct { const void *data; size_t size; } kome_tts_blob_t;

typedef struct {
  kome_tts_blob_t voice;    // kome.bin, kome-30k.bin or kome-min.bin, required
  kome_tts_blob_t yomi;     // mame-yomi.bin: reads Japanese text. Not needed for kana
  kome_tts_blob_t words;    // words.bin: English words in kana. Without it, letters are spelled out
  bool internal_ram_only;   // do not use PSRAM even if there is some
  bool models_in_flash;     // do not copy the models to PSRAM. The copy is faster to read
  bool low_memory;          // free the voice's buffers whenever it does not speak: 36 KB are kept instead of up to 216. The most in use is 10 KB less
  size_t memory_limit;      // bytes this engine may allocate, 0 for no limit
} kome_tts_config_t;

/// The models linked into the firmware. Only the ones you call are linked.
kome_tts_blob_t kome_tts_model_voice(void);       // kome.tts, 64 KB: the best sound
kome_tts_blob_t kome_tts_model_voice_30k(void);   // kome-30k.tts, 33 KB
kome_tts_blob_t kome_tts_model_voice_min(void);   // kome-min.tts, 18 KB: the smallest
kome_tts_blob_t kome_tts_model_yomi(void);        // 253 KB
kome_tts_blob_t kome_tts_model_words(void);       // 53 KB
/// kome.tts and the readings, without English words.
#define KOME_TTS_CONFIG_DEFAULT() { kome_tts_model_voice(), kome_tts_model_yomi(), { 0, 0 }, false, false, false, 0 }
/// The smallest: kome-min.tts and kana only, models read from flash, no PSRAM. Build with
/// KOME_TTS_TINY and KOME_TTS_KANA_ONLY to leave out the code for everything else, too.
#define KOME_TTS_CONFIG_SMALLEST() { kome_tts_model_voice_min(), { 0, 0 }, { 0, 0 }, true, true, true, 0 }

/// One sentence, just before it is spoken. The pointers are valid during the call only.
typedef struct {
  const char *text;       // this part of the text; empty for symbols
  const uint8_t *ids;     // symbols of the acoustic model
  const uint8_t *pitch;   // 0 none, 1 low, 2 high, 3 falling
  size_t count;
} kome_tts_sentence_t;

typedef struct {
  float speed;             // 0.25 to 4
  float pitch;             // semitones, -24 to 24
  float intonation;        // 0 is flat, 1 is normal, up to 4
  float volume;            // 0 to 1
  int gap_ms;              // silence between sentences, up to 10000
  bool full_lead;          // keep the silence of 0.14 s before the first word, like kome-tts
  uint32_t seed;           // of the noise in the voice; the same seed gives the same samples
  void (*on_sentence)(void *user, const kome_tts_sentence_t *sentence);  // may be null
  void *user;              // for on_sentence
} kome_tts_options_t;

#define KOME_TTS_OPTIONS_DEFAULT() { 1.0f, 0.0f, 1.0f, 1.0f, 200, false, 1, NULL, NULL }

/// Takes samples as they are made, 1 to 128 at a time. Return false to stop.
typedef bool (*kome_tts_write_t)(void *user, const int16_t *pcm, size_t samples);

typedef struct {
  uint32_t samples, sentences, symbols;
  int64_t first_audio_us;                            // from the call to the first write
  int64_t total_us;                                  // whole call, including the write function
  int64_t text_us, encoder_us, decoder_us, vocoder_us, write_us;
  size_t memory_now, memory_peak;                    // bytes allocated by this engine, without copies of models
} kome_tts_stats_t;

/// Creates an engine. On error *out is null.
kome_tts_err_t kome_tts_create(const kome_tts_config_t *config, kome_tts_t **out);
void kome_tts_destroy(kome_tts_t *tts);

/// Speaks UTF-8 text, sentence by sentence. Broken bytes are skipped.
/// options may be null. Returns when the last sample is written.
kome_tts_err_t kome_tts_speak(kome_tts_t *tts, const char *text, const kome_tts_options_t *options, kome_tts_write_t write, void *user);

/// Speaks kana with accents, for example "ハシ'ノ/ハシデ、ハ'シヲ/ヒロッタ。"
///   '  the pitch falls after this kana     /  or a space: next accent phrase
///   、 a pause (also , and _)              。 ？ ！  end of a sentence
/// Write long vowels with ー and particles as they sound (ワ, エ, オ). Hiragana works too.
kome_tts_err_t kome_tts_speak_kana(kome_tts_t *tts, const char *kana, const kome_tts_options_t *options, kome_tts_write_t write, void *user);

/// Speaks symbols of the acoustic model, as given to on_sentence. length (a factor
/// for each symbol) and bend (three pitch shifts in semitones for each symbol: start,
/// middle, end) may be null.
kome_tts_err_t kome_tts_speak_symbols(kome_tts_t *tts, const uint8_t *ids, const uint8_t *pitch, const float *length, const float *bend, size_t count,
                                      const kome_tts_options_t *options, kome_tts_write_t write, void *user);

/// Stops the current call soon. May be called from another task or from the write function.
void kome_tts_stop(kome_tts_t *tts);

/// Text to the notation of kome_tts_speak_kana(). Like snprintf: returns the length
/// without the final zero even if it did not fit, or a negative kome_tts_err_t.
int kome_tts_reading(kome_tts_t *tts, const char *text, char *out, size_t size);

/// Sets the reading of a word, for example ("米音声", "コメオ'ンセー"). Without ' the
/// model chooses the accent. A later word with the same spelling replaces it.
kome_tts_err_t kome_tts_add_word(kome_tts_t *tts, const char *word, const char *kana);
void kome_tts_clear_words(kome_tts_t *tts);

/// Numbers of the last call to a speak function.
void kome_tts_get_stats(const kome_tts_t *tts, kome_tts_stats_t *out);

const char *kome_tts_error_name(kome_tts_err_t err);
const char *kome_tts_kernel_name(void);  // which matrix kernel is in use

#ifdef __cplusplus
}
#endif

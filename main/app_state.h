// TTS-BenchMark for M5CoreP4X: shared application state
// Engines: sanoTTS-jp | nonkiTTS | chibi-tts | Koyori-TTS-Nano | mame-tts | kome-tts
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace corep4x {

enum EngineId : int {
    ENG_SANO   = 0,  // sanoTTS-jp (559K, 22.05 kHz, OpenJTalk+k1-dict)
    ENG_NONKI  = 1,  // nonkiTTS (1.2MB v5 + GRU F0 + G_EXCITE, 22.05 kHz)
    ENG_CHIBI  = 2,  // chibi-tts (4.5M+10.3M Q4, 24 kHz, chibi-yomi)
    ENG_KOYORI = 3,  // Koyori-TTS-Nano (A34+DDSP, 24 kHz, kana-c-mini)
    ENG_MAME   = 4,  // mame-tts (380K+630K, 24 kHz, mame-yomi)
    ENG_KOME   = 5,  // kome-tts (30K-136K, 24 kHz, mame-yomi standalone)
    ENG_COUNT  = 6,
};

inline const char *engine_slug(EngineId id) {
    switch (id) {
        case ENG_SANO:   return "sano";
        case ENG_NONKI:  return "nonki";
        case ENG_CHIBI:  return "chibi";
        case ENG_KOYORI: return "koyori";
        case ENG_MAME:   return "mame";
        case ENG_KOME:   return "kome";
        default:         return "unknown";
    }
}

inline const char *engine_display(EngineId id) {
    switch (id) {
        case ENG_SANO:   return "sanoTTS-jp";
        case ENG_NONKI:  return "nonkiTTS";
        case ENG_CHIBI:  return "chibi-tts";
        case ENG_KOYORI: return "Koyori-Nano";
        case ENG_MAME:   return "mame-tts";
        case ENG_KOME:   return "kome-tts";
        default:         return "?";
    }
}

inline const char *engine_tab_label(EngineId id) {
    switch (id) {
        case ENG_SANO:   return "sano";
        case ENG_NONKI:  return "nonki";
        case ENG_CHIBI:  return "chibi";
        case ENG_KOYORI: return "koyori";
        case ENG_MAME:   return "mame";
        case ENG_KOME:   return "kome";
        default:         return "?";
    }
}

inline uint32_t engine_color(EngineId id) {
    switch (id) {
        case ENG_SANO:   return 0xDC2626u;  // crimson
        case ENG_NONKI:  return 0x0891B2u;  // cyan
        case ENG_CHIBI:  return 0x2563EBu;  // royal blue
        case ENG_KOYORI: return 0x9333EAu;  // purple
        case ENG_MAME:   return 0x16A34Au;  // emerald
        case ENG_KOME:   return 0xD97706u;  // amber
        default:         return 0x475569u;
    }
}

inline bool parse_engine(const std::string &s, EngineId &out) {
    if (s == "sano" || s == "sanotts" || s == "sanoTTS-jp" || s == "0") { out = ENG_SANO; return true; }
    if (s == "nonki" || s == "nonkitts" || s == "nonkiTTS" || s == "1") { out = ENG_NONKI; return true; }
    if (s == "chibi" || s == "chibi-tts" || s == "2") { out = ENG_CHIBI; return true; }
    if (s == "koyori" || s == "Koyori-TTS-Nano" || s == "3") { out = ENG_KOYORI; return true; }
    if (s == "mame" || s == "mame-tts" || s == "4") { out = ENG_MAME; return true; }
    if (s == "kome" || s == "kome-tts" || s == "5") { out = ENG_KOME; return true; }
    return false;
}

inline constexpr const char *PRESETS[] = {
    "今日はとてもいい天気ですね。",
    "橋の端で、箸を拾った。",
    "駅の近くに新しいパン屋ができました。",
    "明日の会議は午後三時から始まります。",
    "窓を開けると、涼しい風が入ってきた。",
    "冷たい水を一杯いただけますか？",
};
inline constexpr int NUM_PRESETS = sizeof(PRESETS) / sizeof(PRESETS[0]);

struct EngineMeta {
    bool loaded = false;
    double load_ms = 0;
    size_t flash_bytes = 0;
    size_t psram_bytes = 0;
    size_t sram_bytes = 0;
    std::string default_variant;
    std::vector<std::string> variants;
    std::string error;
};

struct SynthResult {
    bool ok = false;
    EngineId engine = ENG_CHIBI;
    std::string variant;
    std::string error;
    int sample_rate = 24000;
    double g2p_ms = 0;
    double synth_ms = 0;
    double ttfa_ms = 0;
    double total_ms = 0;
    double audio_s = 0;
    double rtf = 0;
    size_t work_psram = 0;
    size_t work_sram = 0;
    size_t min_int = 0;
    size_t min_psram = 0;
    size_t free_int_after = 0;
    size_t free_psram_after = 0;
    std::vector<int16_t> pcm;
};

struct CompareSummary {
    bool valid = false;
    double rtf = 0;
    double total_ms = 0;
    double ttfa_ms = 0;
    double audio_s = 0;
    std::string variant;
};

struct SpeakRequest {
    bool compare_all = false;
    EngineId engine = ENG_CHIBI;
    std::string variant;
    std::string text;
    bool play = false;
    bool dump_wav = false;
    bool from_serial = false;
    bool keep_pcm_out = false;
    SynthResult *sync_res = nullptr;
    SemaphoreHandle_t sync_done = nullptr;
};

class EngineSuite;

struct AppState {
    std::unique_ptr<EngineSuite> suite;
    bool chibi_pie_ok = false;
    bool sano_pie_ok = false;
    bool spk_enabled = true;   // Speaker ON by default (gentle low volume)
    int volume = 80;           // ~31% default volume (adjustable 0..255 via UI V-/V+ or VOL cmd)

    EngineId active_engine = ENG_CHIBI;
    std::array<std::string, ENG_COUNT> active_variant = {
        "tsukuyomi",
        "female2",
        "fast:yamato",
        "koyori-q8",
        "yamato",
        "kome-q8",
    };
    std::array<CompareSummary, ENG_COUNT> last_summary{};

    std::string status = "起動中...";
    std::string cur_text;
    std::string cur_headline;
    std::string cur_detail;
    int selected_preset = -1;

    std::mutex ui_mtx;
    std::mutex tts_mtx;
    std::atomic<bool> ui_dirty{false};
    QueueHandle_t req_queue = nullptr;
};

AppState &app_state();

}  // namespace corep4x

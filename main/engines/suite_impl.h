// SPDX-License-Identifier: Apache-2.0
// Shared state and helpers for the engine implementations (private to main/engines)
#pragma once

#include "tts_engines.h"

#include "asset_pack.h"
#include "chibi/chibi.h"
#include "kana_c.h"
#include "kome_tts.h"
#include "mame_tts.h"

extern "C" {
#include "jdict.h"
#include "nk_jdict.h"
#include "nonkitts.h"
#include "saanotts.h"
}

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace corep4x {

inline constexpr const char *TAG = "tts_suite";

// Measures load time and the PSRAM / internal SRAM an engine keeps while idle
struct LoadProbe {
    int64_t t0 = esp_timer_get_time();
    size_t psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t sram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);

    void finish(EngineMeta &m) const {
        size_t psram_after = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        size_t sram_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        m.psram_bytes = (psram_before > psram_after) ? (psram_before - psram_after) : 0;
        m.sram_bytes = (sram_before > sram_after) ? (sram_before - sram_after) : 0;
        m.load_ms = (esp_timer_get_time() - t0) / 1000.0;
    }
};

// 16-byte aligned buffer in internal SRAM, falling back to PSRAM when it does not fit
inline void *alloc_internal_first(size_t bytes) {
    void *p = heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

inline int16_t f32_to_s16(float v) {
    if (v > 1.0f) v = 1.0f;
    else if (v < -1.0f) v = -1.0f;
    return (int16_t)std::lrintf(v * 32767.0f);
}

// Write callback shared by mame-tts and both kome-tts ports
struct PcmSinkCtx {
    std::vector<int16_t> *pcm = nullptr;
    bool keep_pcm = true;
    size_t samples = 0;
};

inline bool pcm_sink_cb(void *user, const int16_t *pcm, size_t count) {
    auto *ctx = static_cast<PcmSinkCtx *>(user);
    ctx->samples += count;
    if (ctx->keep_pcm && ctx->pcm && count > 0) {
        ctx->pcm->insert(ctx->pcm->end(), pcm, pcm + count);
    }
    return true;
}

// Bit-exactness check of the PIE kernels against scalar code (sano.cpp)
bool sano_pie_self_test();

struct EngineSuite::Impl {
    assets::AssetPack pack;
    bool pack_ok = false;

    // 1. chibi-tts
    std::unique_ptr<chibi::ChibiTTS> chibi_tts;

    // 2. sanoTTS-jp (model & dict resident in PSRAM; arena allocated on-demand in internal SRAM)
    assets::Blob sano_model_blob;
    assets::Blob sano_dict_blob;
    saan_weights sano_weights{};
    jdict_t sano_dict{};

    // 2b. nonkiTTS (model in PSRAM, shares K1D1 dict; arena/head_ext/pred allocated on-demand)
    assets::Blob nonki_model_blob;
    nonki_weights nonki_w{};
    nk_jdict_t nonki_dict{};

    // 3. Koyori-TTS-Nano + kana-c-mini (dict in PSRAM; H/T & workspaces allocated on-demand)
    assets::Blob kana_dict_blob;
    kana_reader_t kana_reader{};

    // 4. mame-tts (blobs in PSRAM; internal SRAM working buffers released between utterances)
    assets::Blob mame_voice_blob;
    assets::Blob mame_yomi_blob;
    assets::Blob mame_en_blob;
    mame_tts_t *mame = nullptr;

    // 5. kome-tts (3 variants in PSRAM; Q8 internal SRAM staging allocated on-demand)
    //    Also keep raw blobs (~113 KB PSRAM) for kyoro/kome-tts-esp32 on-demand runs.
    assets::Blob kome_full_blob;
    assets::Blob kome_30k_blob;
    assets::Blob kome_min_blob;
    kome::Voice kome_full;
    kome::Voice kome_30k;
    kome::Voice kome_min;

    ~Impl() {
        if (mame) mame_tts_destroy(mame);
    }
};

}  // namespace corep4x

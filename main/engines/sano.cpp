// SPDX-License-Identifier: Apache-2.0
// sanoTTS-jp
#include "suite_impl.h"

extern "C" {
#include "g2p.h"
#include "saan_kanji.h"
#include "saanotts_int8.h"
#include "saanotts_stream.h"
#include "split.h"
}

namespace corep4x {
namespace {

// Helper context for sanoTTS-jp sentence splitting
struct SanoSplitCtx {
    const jdict_t *dict = nullptr;
    const saan_weights *weights = nullptr;
    uint8_t *arena_buf = nullptr;
    size_t arena_size = 0;
    bool keep_pcm = true;
    std::vector<int16_t> *pcm = nullptr;
    size_t samples = 0;
    int64_t t_start = 0;
    int64_t t_first = 0;
    double g2p_ms = 0;
    double synth_ms = 0;
    std::string err;
};

int sano_speak_piece(const char *piece, size_t len, void *user) {
    auto *ctx = static_cast<SanoSplitCtx *>(user);
    if (!piece || len == 0) return 0;

    std::vector<int32_t> ids(1024);
    int32_t n_ids = 0;
    int n_tok = 0;

    int64_t tg0 = esp_timer_get_time();
    saan_g2p_status why = SAAN_G2P_OK;
    saan_g2p_route route = saan_g2p_classify(piece, len, &why, nullptr);
    if (route == SAAN_G2P_ROUTE_KANA) {
        saan_g2p_status gs = saan_g2p(piece, len, ids.data(), (int32_t)ids.size(), &n_ids, nullptr);
        if (gs != SAAN_G2P_OK) {
            ctx->err = std::string("sano g2p: ") + saan_g2p_strerror(gs);
            return -1;
        }
    } else if (route == SAAN_G2P_ROUTE_DICT) {
        saan_kanji_status ks = saan_kanji_to_ids(
            ctx->dict, piece, len, ctx->arena_buf, ctx->arena_size,
            ids.data(), (int32_t)ids.size(), &n_ids, &n_tok);
        if (ks != SAAN_KANJI_OK) {
            ctx->err = std::string("sano kanji: ") + saan_kanji_strerror(ks);
            return -1;
        }
    } else {
        ctx->err = "sano g2p rejected input";
        return -1;
    }
    int64_t tg1 = esp_timer_get_time();
    ctx->g2p_ms += (tg1 - tg0) / 1000.0;

    if (n_ids <= 2) return 0;

    int64_t ts0 = esp_timer_get_time();
    saan_arena arena;
    saan_arena_init(&arena, ctx->arena_buf, ctx->arena_size);
    saan_stream st;
    saan_status ss = saan_stream_init(&st, ctx->weights, &arena, ids.data(), n_ids, SAAN_S_V);
    if (ss != SAAN_OK) {
        ctx->err = std::string("sano stream_init: ") + saan_strerror(ss);
        return -1;
    }

    while (true) {
        const float *pcm_f = nullptr;
        int32_t n_out = 0;
        ss = saan_stream_pull_ptr(&st, &pcm_f, &n_out);
        if (ss != SAAN_OK) {
            ctx->err = std::string("sano stream_pull: ") + saan_strerror(ss);
            return -1;
        }
        if (n_out <= 0) break;
        const size_t n_samp = (size_t)n_out * (size_t)SAAN_HOP;
        if (ctx->t_first == 0) ctx->t_first = esp_timer_get_time();
        ctx->samples += n_samp;
        if (ctx->keep_pcm && ctx->pcm) {
            size_t base = ctx->pcm->size();
            ctx->pcm->resize(base + n_samp);
            for (size_t i = 0; i < n_samp; i++) {
                (*ctx->pcm)[base + i] = f32_to_s16(pcm_f[i]);
            }
        }
    }
    int64_t ts1 = esp_timer_get_time();
    ctx->synth_ms += (ts1 - ts0) / 1000.0;
    return 0;
}

}  // namespace

// Bit-exactness self-test for our ESP32-P4 PIE int8 dot-product kernels in sanoTTS-jp
bool sano_pie_self_test() {
#if defined(__riscv) && defined(ESP_PLATFORM) && defined(SAAN_PIE) && SAAN_PIE
    alignas(16) int8_t w[304];
    alignas(16) int8_t a[8 * 304];
    for (int i = 0; i < 304; i++) w[i] = (int8_t)((i * 37 - 121) & 0xFF);
    for (int i = 0; i < 8 * 304; i++) a[i] = (int8_t)((i * 53 + 19) & 0xFF);

    const int sizes[] = {16, 32, 48, 64, 80, 304};
    for (int cinp : sizes) {
        int32_t ref[8] = {};
        for (int r = 0; r < 8; r++) {
            int32_t acc = 0;
            for (int j = 0; j < cinp; j++) acc += (int32_t)w[j] * (int32_t)a[r * cinp + j];
            ref[r] = acc;
        }
        for (int r = 0; r < 8; r++) {
            int32_t got = saan_dot_i8_pie(w, a + r * cinp, cinp);
            if (got != ref[r]) {
                ESP_LOGE(TAG, "sano PIE dot mismatch cinp=%d r=%d: got=%ld ref=%ld",
                         cinp, r, (long)got, (long)ref[r]);
                return false;
            }
        }
        int32_t rows_out[8] = {};
        int handled = saan_dot_rows_i8_pie_p4(rows_out, w, a, cinp, 8);
        if (cinp <= 80) {
            if (!handled) {
                ESP_LOGE(TAG, "sano PIE rows did not handle cinp=%d", cinp);
                return false;
            }
            for (int r = 0; r < 8; r++) {
                if (rows_out[r] != ref[r]) {
                    ESP_LOGE(TAG, "sano PIE rows mismatch cinp=%d r=%d: got=%ld ref=%ld",
                             cinp, r, (long)rows_out[r], (long)ref[r]);
                    return false;
                }
            }
        } else if (handled) {
            ESP_LOGE(TAG, "sano PIE rows unexpectedly handled cinp=%d", cinp);
            return false;
        }
    }
    ESP_LOGI(TAG, "sanoTTS-jp ESP32-P4 PIE self-test PASS (cinp=16,32,48,64,80,304)");
    return true;
#else
    return false;
#endif
}

void EngineSuite::init_sano() {
    auto &m = meta_[ENG_SANO];
    m.variants = {"tsukuyomi", "tsukuyomi-scalar"};
    m.default_variant = "tsukuyomi";
    if (!impl_->pack_ok) {
        m.error = "assets partition missing";
        return;
    }

    const LoadProbe probe;
    std::string err;
    if (!impl_->pack.load_entry("sano_model", impl_->sano_model_blob, &err) ||
        !impl_->pack.load_entry("sano_dict", impl_->sano_dict_blob, &err)) {
        m.error = err;
        ESP_LOGE(TAG, "sano asset load failed: %s", err.c_str());
        return;
    }
    m.flash_bytes = impl_->sano_model_blob.compressed_size + impl_->sano_dict_blob.compressed_size;

    saan_status ws = saan_weights_open(&impl_->sano_weights, impl_->sano_model_blob.data, impl_->sano_model_blob.size);
    if (ws != SAAN_OK) {
        m.error = std::string("saan_weights_open: ") + saan_strerror(ws);
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }
    int dr = jdict_open(&impl_->sano_dict, impl_->sano_dict_blob.data, impl_->sano_dict_blob.size);
    if (dr != 0) {
        m.error = "jdict_open failed (" + std::to_string(dr) + ")";
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }
    if (!saan_kanji_init()) {
        m.error = "saan_kanji_init failed";
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }

    m.loaded = true;
    probe.finish(m);
    ESP_LOGI(TAG, "sanoTTS-jp: ok=1 load=%.0fms psram=%uKB sram=%uKB (dict=%uKB model=%uKB)",
             m.load_ms, (unsigned)(m.psram_bytes / 1024), (unsigned)(m.sram_bytes / 1024),
             (unsigned)(impl_->sano_dict_blob.size / 1024),
             (unsigned)(impl_->sano_model_blob.size / 1024));
}

void EngineSuite::run_sano(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res) {
    res.sample_rate = SAAN_SR;
#if defined(__riscv) && defined(ESP_PLATFORM) && defined(SAAN_PIE) && SAAN_PIE
    g_saan_pie_enable = (variant.find("scalar") == std::string::npos) ? 1 : 0;
#endif

    // On-demand internal SRAM arena (zero idle SRAM, zero-wait internal SRAM during inference; PSRAM fallback)
    const size_t arena_size = (std::max<size_t>(saan_kanji_workbytes(), saan_stream_arena_peak(256)) + 4096u + 15u) & ~15u;
    auto *arena_buf = static_cast<uint8_t *>(alloc_internal_first(arena_size));
    if (!arena_buf) {
        res.error = "sano arena OOM";
        return;
    }

    SanoSplitCtx ctx;
    ctx.dict = &impl_->sano_dict;
    ctx.weights = &impl_->sano_weights;
    ctx.arena_buf = arena_buf;
    ctx.arena_size = arena_size;
    ctx.keep_pcm = keep_pcm;
    ctx.pcm = &res.pcm;
    ctx.t_start = esp_timer_get_time();

    size_t pos = 0;
    saan_span span{};
    int32_t err_byte = 0;
    int rc = 0;
    while (saan_split_next(text.c_str(), text.size(), &pos, &span, &err_byte) == SAAN_SPLIT_OK) {
        rc = sano_speak_piece(text.c_str() + span.off, (size_t)span.len, &ctx);
        if (rc != 0) break;
    }
    int64_t t_end = esp_timer_get_time();
    heap_caps_free(arena_buf);

    if (rc != 0 || ctx.samples == 0) {
        res.error = ctx.err.empty() ? "sano synthesis failed" : ctx.err;
        return;
    }

    res.g2p_ms = ctx.g2p_ms;
    res.synth_ms = ctx.synth_ms;
    res.total_ms = (t_end - ctx.t_start) / 1000.0;
    res.ttfa_ms = ctx.t_first > 0 ? (ctx.t_first - ctx.t_start) / 1000.0 : res.total_ms;
    res.audio_s = (double)ctx.samples / (double)SAAN_SR;
    res.ok = true;
}

}  // namespace corep4x

// SPDX-License-Identifier: Apache-2.0
// Koyori-TTS-Nano (floating-point, W8A8 and fixed-point paths) with kana-c-mini
#include "suite_impl.h"

#include "koyori.h"
#include "frontend/reading.h"

namespace corep4x {
namespace {

// Sink callback state (koyori::Sink is a plain function pointer)
struct KoyoriSinkCtx {
    std::vector<int16_t> *pcm = nullptr;
    bool keep_pcm = true;
    size_t samples = 0;
    int64_t t_start = 0;
    int64_t t_first = 0;
};
KoyoriSinkCtx *g_koyori_ctx = nullptr;

bool koyori_sink_cb(const int16_t *blk, int count) {
    auto *ctx = g_koyori_ctx;
    if (!ctx) return false;
    if (ctx->t_first == 0 && count > 0) ctx->t_first = esp_timer_get_time();
    ctx->samples += (size_t)count;
    if (ctx->keep_pcm && ctx->pcm && count > 0) {
        ctx->pcm->insert(ctx->pcm->end(), blk, blk + count);
    }
    return true;
}

}  // namespace

void EngineSuite::init_koyori() {
    auto &m = meta_[ENG_KOYORI];
    m.variants = {"koyori-q8", "koyori", "koyori-kyoro", "koyori-fixed"};
    m.default_variant = "koyori-q8";
    if (!impl_->pack_ok) {
        m.error = "assets partition missing";
        return;
    }

    const LoadProbe probe;
    std::string err;
    if (!impl_->pack.load_entry("kana_dict", impl_->kana_dict_blob, &err)) {
        m.error = err;
        ESP_LOGE(TAG, "kana-c-mini dict load failed: %s", err.c_str());
        return;
    }
    // Koyori A34 weights (~120KB in app flash) + kana-c-mini dict
    m.flash_bytes = 120 * 1024 + impl_->kana_dict_blob.compressed_size;

    int rc = kana_open(&impl_->kana_reader, impl_->kana_dict_blob.data, impl_->kana_dict_blob.size);
    if (rc != KANA_OK) {
        m.error = "kana_open failed (" + std::to_string(rc) + ")";
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }

    m.loaded = true;
    probe.finish(m);
    ESP_LOGI(TAG, "Koyori-TTS-Nano: ok=1 load=%.0fms psram=%uKB sram=%uKB",
             m.load_ms, (unsigned)(m.psram_bytes / 1024), (unsigned)(m.sram_bytes / 1024));
}

void EngineSuite::run_koyori(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res) {
    res.sample_rate = koyori::sampleRate;
    const bool use_fixed = (variant.find("fixed") != std::string::npos);
    const bool use_kyoro_v200 = (variant.find("kyoro") != std::string::npos);
    koyori::setPieQuant(!use_fixed && !use_kyoro_v200 &&
                        (variant.find("q8") != std::string::npos || variant.find("pie") != std::string::npos));
    koyori::setAllocMaxPhones(use_kyoro_v200 ? 96 : koyori::maxPhones);

    auto *kana_work = static_cast<kana_workspace_t *>(
        heap_caps_malloc(sizeof(kana_workspace_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    auto *koyori_feats = static_cast<float *>(
        heap_caps_malloc(112 * 18 * sizeof(float), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!koyori_feats) {
        koyori_feats = static_cast<float *>(
            heap_caps_malloc(112 * 18 * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (!kana_work || !koyori_feats) {
        if (kana_work) heap_caps_free(kana_work);
        if (koyori_feats) heap_caps_free(koyori_feats);
        res.error = "koyori workspace OOM";
        return;
    }

    int64_t t_start = esp_timer_get_time();
    char kana_buf[1024];
    int krc = kana_koyori_prepare(&impl_->kana_reader, kana_work,
                                  text.c_str(), kana_buf, sizeof(kana_buf));
    heap_caps_free(kana_work);
    if (krc < 0) {
        heap_caps_free(koyori_feats);
        res.error = "kana_koyori_prepare err=" + std::to_string(krc);
        return;
    }

    KoyoriSinkCtx ctx;
    ctx.pcm = &res.pcm;
    ctx.keep_pcm = keep_pcm;
    ctx.t_start = t_start;
    g_koyori_ctx = &ctx;

    double g2p_us = (double)(esp_timer_get_time() - t_start);
    double synth_us = 0.0;

    const char *p = kana_buf;
    while (*p) {
        // Skip leading whitespace
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;

        // Chunk to <= 78 bytes UTF-8 (~26 kana, safely under koyori::maxPhones = 64)
        size_t chunk_len = kana_chunk(p, 78);
        if (chunk_len == 0) break;

        std::string chunk(p, chunk_len);
        std::string out_kana, out_seq, out_err;
        int64_t tf0 = esp_timer_get_time();
        int n_phones = reading::convertRaw(chunk, koyori_feats, out_kana, out_seq, out_err);

        // If still > maxPhones (64), split shorter
        if (n_phones > koyori::maxPhones && chunk_len > 24) {
            chunk_len = kana_chunk(p, chunk_len / 2);
            chunk.assign(p, chunk_len);
            n_phones = reading::convertRaw(chunk, koyori_feats, out_kana, out_seq, out_err);
        }
        int64_t tf1 = esp_timer_get_time();
        g2p_us += (double)(tf1 - tf0);

        if (n_phones > 0) {
            if (n_phones > koyori::maxPhones) n_phones = koyori::maxPhones;
            koyori::Input inp{koyori_feats, n_phones};
            koyori::Controls ctrl;
            ctrl.speed = 1.0f;
            ctrl.pitch = 1.0f;
            ctrl.gain = 1.0f;
            int64_t ts0 = esp_timer_get_time();
            bool ok = use_fixed
                          ? koyori::renderFixed(inp, koyori_sink_cb, ctrl)
                          : koyori::renderControlled(inp, koyori_sink_cb, ctrl);
            int64_t ts1 = esp_timer_get_time();
            synth_us += (double)(ts1 - ts0);
            if (!ok) {
                g_koyori_ctx = nullptr;
                heap_caps_free(koyori_feats);
                res.error = "koyori renderControlled failed";
                return;
            }
        }
        p += chunk_len;
    }
    g_koyori_ctx = nullptr;
    heap_caps_free(koyori_feats);

    int64_t t_end = esp_timer_get_time();
    if (ctx.samples == 0) {
        res.error = "koyori empty output";
        return;
    }

    res.g2p_ms = g2p_us / 1000.0;
    res.synth_ms = synth_us / 1000.0;
    res.total_ms = (t_end - t_start) / 1000.0;
    res.ttfa_ms = ctx.t_first > 0 ? (ctx.t_first - t_start) / 1000.0 : res.total_ms;
    res.audio_s = (double)ctx.samples / (double)koyori::sampleRate;
    res.ok = true;
}

}  // namespace corep4x

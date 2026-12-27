// SPDX-License-Identifier: Apache-2.0
// nonkiTTS (shares the K1D1 dictionary and sentence splitter with sanoTTS-jp)
#include "suite_impl.h"

extern "C" {
#include "mora_f0.h"
#include "nonki_g2p.h"
#include "nonki_kanji.h"
#include "nonki_pcm.h"
#include "nonkitts_int8.h"
#include "nonkitts_stream.h"
#include "pred_feats.h"
#include "split.h"
}

namespace corep4x {
namespace {

// Helper context for nonkiTTS sentence synthesis
struct NonkiSplitCtx {
    const nk_jdict_t *dict = nullptr;
    const nonki_weights *weights = nullptr;
    uint8_t *arena_buf = nullptr;
    size_t arena_size = 0;
    uint8_t *pf_buf = nullptr;
    bool keep_pcm = true;
    std::vector<int16_t> *pcm = nullptr;
    size_t samples = 0;
    int64_t t_start = 0;
    int64_t t_first = 0;
    double g2p_ms = 0;
    double synth_ms = 0;
    std::string err;
};

int nonki_speak_piece(const char *piece, size_t len, void *user) {
    auto *ctx = static_cast<NonkiSplitCtx *>(user);
    if (!piece || len == 0) return 0;

    std::string piece_nul(piece, len);
    std::vector<int32_t> ids(1024);
    int32_t n_ids = 0;
    int n_tok = 0;
    const int use_pf = nonki_mora_f0_gru(ctx->weights);
    int pf_ok = 0;
    int pitch_ok = 0;

    int64_t tg0 = esp_timer_get_time();
    nonki_g2p_status why = NONKI_G2P_OK;
    nonki_g2p_route route = nonki_g2p_classify(piece_nul.c_str(), len, &why, nullptr);
    if (route == NONKI_G2P_ROUTE_KANA) {
        nonki_g2p_status gs = nonki_g2p(piece_nul.c_str(), len, ids.data(), (int32_t)ids.size(), &n_ids, nullptr);
        if (gs != NONKI_G2P_OK) {
            ctx->err = std::string("nonki g2p: ") + nonki_g2p_strerror(gs);
            return -1;
        }
    } else if (route == NONKI_G2P_ROUTE_DICT) {
        const unsigned opts = nonki_kanji_opts_for_vocab(nonki_weights_vocab(ctx->weights));
        nonki_pf_vocab pf_vocab{};
        if (use_pf) (void)nonki_mora_f0_vocab(ctx->weights, &pf_vocab);
        nonki_kanji_status ks = nonki_kanji_to_ids_pfp(
            ctx->dict, nullptr, piece_nul.c_str(), len,
            ctx->arena_buf, ctx->arena_size,
            ids.data(), (int32_t)ids.size(), &n_ids, &n_tok, opts,
            use_pf ? &pf_vocab : nullptr, use_pf ? ctx->pf_buf : nullptr, &pf_ok,
            nullptr, &pitch_ok);
        if (ks != NONKI_KANJI_OK) {
            ctx->err = std::string("nonki kanji: ") + nonki_kanji_strerror(ks);
            return -1;
        }
    } else {
        ctx->err = "nonki g2p rejected input";
        return -1;
    }
    int64_t tg1 = esp_timer_get_time();
    ctx->g2p_ms += (tg1 - tg0) / 1000.0;

    if (n_ids <= 3) return 0;
    if (n_ids > 350) n_ids = 350;

    int64_t ts0 = esp_timer_get_time();
    nonki_pcm_reset();
    nonki_mora_f0_set_shift(0.0f);
    nonki_pcm_set_gain(1.0f);
    if (use_pf && pf_ok) nonki_mora_f0_set_feats(ctx->pf_buf, (int)n_ids);
    else nonki_mora_f0_set_feats(nullptr, 0);
    nonki_mora_f0_set_pitch(nullptr, 0);

    nonki_arena arena;
    nonki_arena_init(&arena, ctx->arena_buf, ctx->arena_size);
    nonki_stream st;
    nonki_status ss = nonki_stream_init_bf(&st, ctx->weights, &arena, ids.data(), n_ids, (float)NONKI_S_V, nullptr);
    if (ss != NONKI_OK) {
        ctx->err = std::string("nonki stream_init: ") + nonki_strerror(ss);
        return -1;
    }
    const nonki_qrise qr = {4.0f, 1, 1.0f, 7.0f};
    (void)nonki_stream_set_qrise(&st, &qr);

    while (true) {
        const float *pcm_f = nullptr;
        int32_t n_out = 0;
        ss = nonki_stream_pull_ptr(&st, &pcm_f, &n_out);
        if (ss != NONKI_OK) {
            ctx->err = std::string("nonki stream_pull: ") + nonki_strerror(ss);
            return -1;
        }
        if (n_out <= 0) break;
        const size_t n_samp = (size_t)n_out * (size_t)NONKI_HOP;
        if (ctx->t_first == 0) ctx->t_first = esp_timer_get_time();
        ctx->samples += n_samp;
        if (ctx->keep_pcm && ctx->pcm) {
            size_t base = ctx->pcm->size();
            ctx->pcm->resize(base + n_samp);
            for (size_t i = 0; i < n_samp; i++) {
                (*ctx->pcm)[base + i] = nonki_f32_to_i16(pcm_f[i]);
            }
        }
    }
    int64_t ts1 = esp_timer_get_time();
    ctx->synth_ms += (ts1 - ts0) / 1000.0;
    return 0;
}

}  // namespace

void EngineSuite::init_nonki() {
    auto &m = meta_[ENG_NONKI];
    m.variants = {"female2", "female2-scalar"};
    m.default_variant = "female2";
    if (!impl_->pack_ok || !impl_->sano_dict_blob.data) {
        m.error = "assets or shared K1D1 dict missing";
        return;
    }

    const LoadProbe probe;

    std::string err;
    if (!impl_->pack.load_entry("nonki_model", impl_->nonki_model_blob, &err)) {
        m.error = err;
        ESP_LOGE(TAG, "nonki asset load failed: %s", err.c_str());
        return;
    }
    m.flash_bytes = impl_->nonki_model_blob.compressed_size + impl_->sano_dict_blob.compressed_size;

    nonki_status ws = nonki_weights_open(&impl_->nonki_w, impl_->nonki_model_blob.data, impl_->nonki_model_blob.size);
    if (ws != NONKI_OK) {
        m.error = std::string("nonki_weights_open: ") + nonki_strerror(ws);
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }
    int dr = nk_jdict_open(&impl_->nonki_dict, impl_->sano_dict_blob.data, impl_->sano_dict_blob.size);
    if (dr != 0) {
        m.error = "nk_jdict_open failed (" + std::to_string(dr) + ")";
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }
    if (!nonki_kanji_init()) {
        m.error = "nonki_kanji_init failed";
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }

    m.loaded = true;
    probe.finish(m);
    ESP_LOGI(TAG, "nonkiTTS: ok=1 load=%.0fms psram=%uKB sram=%uKB (model=%uKB, on-demand arena/ext/pred)",
             m.load_ms, (unsigned)(m.psram_bytes / 1024), (unsigned)(m.sram_bytes / 1024),
             (unsigned)(impl_->nonki_model_blob.size / 1024));
}

void EngineSuite::run_nonki(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res) {
    res.sample_rate = NONKI_SR;
#if defined(__riscv) && defined(ESP_PLATFORM) && defined(NONKI_PIE) && NONKI_PIE
    g_nonki_pie_enable = (variant.find("scalar") == std::string::npos) ? 1 : 0;
#endif

    // On-demand internal SRAM for hot head_ext (48KB) + try internal SRAM for arena (fallback PSRAM)
    const size_t hb = nonki_stream_head_ext_bytes();
    const size_t hb_al = (hb + 15u) & ~15u;
    const size_t pn = nonki_mora_f0_scratch_bytes(350, 1);
    const size_t pn_al = (pn + 15u) & ~15u;
    const size_t arena_size = NONKI_ARENA_BYTES;

    auto *head_ext = static_cast<float *>(alloc_internal_first(hb_al));
    auto *arena_buf = static_cast<uint8_t *>(alloc_internal_first(arena_size));
    void *pred_scratch = heap_caps_aligned_alloc(16, pn_al, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto *pf_buf = static_cast<uint8_t *>(
        heap_caps_malloc(1024 * NONKI_PF_NCOL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    if (!head_ext || !arena_buf || !pred_scratch || !pf_buf) {
        if (head_ext) heap_caps_free(head_ext);
        if (arena_buf) heap_caps_free(arena_buf);
        if (pred_scratch) heap_caps_free(pred_scratch);
        if (pf_buf) heap_caps_free(pf_buf);
        res.error = "nonki on-demand OOM";
        return;
    }

    nonki_stream_set_head_ext(head_ext, hb);
    nonki_mora_f0_set_scratch(pred_scratch, pn);

    NonkiSplitCtx ctx;
    ctx.dict = &impl_->nonki_dict;
    ctx.weights = &impl_->nonki_w;
    ctx.arena_buf = arena_buf;
    ctx.arena_size = arena_size;
    ctx.pf_buf = pf_buf;
    ctx.keep_pcm = keep_pcm;
    ctx.pcm = &res.pcm;
    ctx.t_start = esp_timer_get_time();

    size_t pos = 0;
    saan_span span{};
    int32_t err_byte = 0;
    int rc = 0;
    while (saan_split_next(text.c_str(), text.size(), &pos, &span, &err_byte) == SAAN_SPLIT_OK) {
        rc = nonki_speak_piece(text.c_str() + span.off, (size_t)span.len, &ctx);
        if (rc != 0) break;
    }
    int64_t t_end = esp_timer_get_time();

    nonki_stream_set_head_ext(nullptr, 0);
    nonki_mora_f0_set_scratch(nullptr, 0);
    heap_caps_free(head_ext);
    heap_caps_free(arena_buf);
    heap_caps_free(pred_scratch);
    heap_caps_free(pf_buf);

    if (rc != 0 || ctx.samples == 0) {
        res.error = ctx.err.empty() ? "nonki synthesis failed" : ctx.err;
        return;
    }

    res.g2p_ms = ctx.g2p_ms;
    res.synth_ms = ctx.synth_ms;
    res.total_ms = (t_end - ctx.t_start) / 1000.0;
    res.ttfa_ms = ctx.t_first > 0 ? (ctx.t_first - ctx.t_start) / 1000.0 : res.total_ms;
    res.audio_s = (double)ctx.samples / (double)NONKI_SR;
    res.ok = true;
}

}  // namespace corep4x

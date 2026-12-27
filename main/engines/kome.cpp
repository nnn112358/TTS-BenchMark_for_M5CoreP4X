// SPDX-License-Identifier: Apache-2.0
// kome-tts (our Q8 path and the kome-tts-esp32 port); text reading uses mame-yomi
#include "suite_impl.h"

#include "kome_tts_kyoro.h"

namespace corep4x {

void EngineSuite::init_kome() {
    auto &m = meta_[ENG_KOME];
    m.variants = {"kome-q8", "kome", "kome-30k-q8", "kome-30k", "kome-min-q8", "kome-min",
                  "kome-kyoro", "kome-kyoro-30k", "kome-kyoro-min"};
    m.default_variant = "kome-q8";
    if (!impl_->pack_ok || !impl_->mame) {
        m.error = "assets or mame-yomi missing";
        return;
    }

    const LoadProbe probe;
    std::string err;
    if (!impl_->pack.load_entry("kome_voice", impl_->kome_full_blob, &err) ||
        !impl_->pack.load_entry("kome_30k", impl_->kome_30k_blob, &err) ||
        !impl_->pack.load_entry("kome_min", impl_->kome_min_blob, &err)) {
        m.error = err;
        ESP_LOGE(TAG, "kome asset load failed: %s", err.c_str());
        return;
    }
    m.flash_bytes = impl_->kome_full_blob.compressed_size +
                    impl_->kome_30k_blob.compressed_size +
                    impl_->kome_min_blob.compressed_size;

    if (!impl_->kome_full.open(impl_->kome_full_blob.data, impl_->kome_full_blob.size, &err) ||
        !impl_->kome_30k.open(impl_->kome_30k_blob.data, impl_->kome_30k_blob.size, &err) ||
        !impl_->kome_min.open(impl_->kome_min_blob.data, impl_->kome_min_blob.size, &err)) {
        m.error = err;
        ESP_LOGE(TAG, "kome open failed: %s", err.c_str());
        return;
    }

    m.loaded = true;
    probe.finish(m);
    ESP_LOGI(TAG, "kome-tts: ok=1 (kome/30k/min fp32+q8) load=%.0fms psram=%uKB sram=%uKB (full fp32=%uKB q8=%uKB)",
             m.load_ms, (unsigned)(m.psram_bytes / 1024), (unsigned)(m.sram_bytes / 1024),
             (unsigned)(impl_->kome_full.ram_bytes_fp32() / 1024),
             (unsigned)(impl_->kome_full.ram_bytes_q8() / 1024));
}

void EngineSuite::run_kome(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res) {
    res.sample_rate = kome::SAMPLE_RATE;

    // kyoro/kome-tts-esp32 path (on-demand create/destroy so idle SRAM remains 0 KB)
    if (variant.find("kyoro") != std::string::npos) {
        const assets::Blob *vb = &impl_->kome_full_blob;
        if (variant.find("30k") != std::string::npos) vb = &impl_->kome_30k_blob;
        else if (variant.find("min") != std::string::npos || variant.find("16k") != std::string::npos) vb = &impl_->kome_min_blob;

        kome_tts_config_t cfg{};
        cfg.voice = {vb->data, vb->size};
        cfg.yomi = {impl_->mame_yomi_blob.data, impl_->mame_yomi_blob.size};
        cfg.words = {nullptr, 0};
        cfg.internal_ram_only = false;
        cfg.models_in_flash = true;
        cfg.low_memory = true;
        cfg.memory_limit = 0;

        kome_tts_t *kt = nullptr;
        kome_tts_err_t crc = kome_tts_create(&cfg, &kt);
        if (crc != KOME_TTS_OK || !kt) {
            res.error = std::string("kome_tts_create: ") + kome_tts_error_name(crc);
            return;
        }

        PcmSinkCtx ctx;
        ctx.pcm = &res.pcm;
        ctx.keep_pcm = keep_pcm;
        kome_tts_options_t opt = KOME_TTS_OPTIONS_DEFAULT();
        int64_t t_start = esp_timer_get_time();
        kome_tts_err_t rc = kome_tts_speak(kt, text.c_str(), &opt, pcm_sink_cb, &ctx);
        int64_t t_end = esp_timer_get_time();

        kome_tts_stats_t st{};
        kome_tts_get_stats(kt, &st);
        kome_tts_destroy(kt);

        if (rc != KOME_TTS_OK || ctx.samples == 0) {
            res.error = std::string("kome_tts_speak: ") + kome_tts_error_name(rc);
            return;
        }
        res.g2p_ms = st.text_us / 1000.0;
        res.synth_ms = (st.encoder_us + st.decoder_us + st.vocoder_us) / 1000.0;
        res.ttfa_ms = st.first_audio_us / 1000.0;
        res.total_ms = (t_end - t_start) / 1000.0;
        res.audio_s = (double)ctx.samples / (double)KOME_TTS_SAMPLE_RATE;
        res.ok = true;
        return;
    }

    const bool use_q8 = (variant.find("q8") != std::string::npos);
    const kome::Voice *v = &impl_->kome_full;
    if (variant.find("30k") != std::string::npos) v = &impl_->kome_30k;
    else if (variant.find("min") != std::string::npos || variant.find("16k") != std::string::npos) v = &impl_->kome_min;

    std::vector<float> wave;
    kome::Timings t;
    std::string err;

    int64_t t_start = esp_timer_get_time();
    bool ok = v->speak(text, impl_->mame, 1.0f, 0, use_q8, wave, &t, &err);
    int64_t t_end = esp_timer_get_time();

    if (!ok || wave.empty()) {
        res.error = err.empty() ? "kome synthesis failed" : err;
        return;
    }

    if (keep_pcm) {
        res.pcm.resize(wave.size());
        for (size_t i = 0; i < wave.size(); i++) res.pcm[i] = f32_to_s16(wave[i]);
    }

    res.g2p_ms = t.g2p_ms;
    res.synth_ms = t.enc_ms + t.dec_ms + t.voc_ms;
    res.total_ms = (t_end - t_start) / 1000.0;
    res.ttfa_ms = res.total_ms;  // kome synthesizes whole sentence before leveling
    res.audio_s = (double)wave.size() / (double)kome::SAMPLE_RATE;
    res.ok = true;
}

}  // namespace corep4x

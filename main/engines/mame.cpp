// SPDX-License-Identifier: Apache-2.0
// mame-tts (PIE port and scalar reference)
#include "suite_impl.h"

namespace corep4x {

void EngineSuite::init_mame() {
    auto &m = meta_[ENG_MAME];
    m.variants = {"yamato", "mio", "yamato-scalar", "mio-scalar", "heart", "michael"};
    m.default_variant = "yamato";
    if (!impl_->pack_ok) {
        m.error = "assets partition missing";
        return;
    }

    const LoadProbe probe;
    std::string err;
    if (!impl_->pack.load_entry("mame_voice", impl_->mame_voice_blob, &err) ||
        !impl_->pack.load_entry("mame_yomi", impl_->mame_yomi_blob, &err) ||
        !impl_->pack.load_entry("mame_en", impl_->mame_en_blob, &err)) {
        m.error = err;
        ESP_LOGE(TAG, "mame asset load failed: %s", err.c_str());
        return;
    }
    m.flash_bytes = impl_->mame_voice_blob.compressed_size +
                    impl_->mame_yomi_blob.compressed_size +
                    impl_->mame_en_blob.compressed_size;

    mame_tts_config_t cfg{};
    cfg.voice = {impl_->mame_voice_blob.data, impl_->mame_voice_blob.size};
    cfg.yomi = {impl_->mame_yomi_blob.data, impl_->mame_yomi_blob.size};
    cfg.english = {impl_->mame_en_blob.data, impl_->mame_en_blob.size};
    cfg.internal_ram_only = false;
    cfg.models_in_flash = true;  // Blobs are already in PSRAM; no need to copy them again
    cfg.low_memory = true;       // Release ~198KB internal SRAM working buffers between utterances
    cfg.memory_limit = 0;

    mame_tts_err_t rc = mame_tts_create(&cfg, &impl_->mame);
    if (rc != MAME_TTS_OK || !impl_->mame) {
        m.error = std::string("mame_tts_create: ") + mame_tts_error_name(rc);
        ESP_LOGE(TAG, "%s", m.error.c_str());
        return;
    }

    m.loaded = true;
    probe.finish(m);
    ESP_LOGI(TAG, "mame-tts: ok=1 kernel=%s load=%.0fms psram=%uKB sram=%uKB",
             mame_tts_kernel_name(), m.load_ms, (unsigned)(m.psram_bytes / 1024), (unsigned)(m.sram_bytes / 1024));
}

extern "C" volatile int g_mame_simd_enable;

void EngineSuite::run_mame(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res) {
    res.sample_rate = MAME_TTS_SAMPLE_RATE;

    const bool use_scalar = (variant.find("scalar") != std::string::npos);
    g_mame_simd_enable = use_scalar ? 0 : 1;

    mame_tts_options_t opt = MAME_TTS_OPTIONS_DEFAULT();
    if (variant.rfind("mio", 0) == 0) opt.voice = MAME_TTS_MIO;
    else if (variant.rfind("heart", 0) == 0) opt.voice = MAME_TTS_HEART;
    else if (variant.rfind("michael", 0) == 0) opt.voice = MAME_TTS_MICHAEL;
    else opt.voice = MAME_TTS_YAMATO;

    PcmSinkCtx ctx;
    ctx.pcm = &res.pcm;
    ctx.keep_pcm = keep_pcm;

    int64_t t_start = esp_timer_get_time();
    mame_tts_err_t rc = mame_tts_speak(impl_->mame, text.c_str(), &opt, pcm_sink_cb, &ctx);
    int64_t t_end = esp_timer_get_time();
    g_mame_simd_enable = 1;

    if (rc != MAME_TTS_OK || ctx.samples == 0) {
        res.error = std::string("mame_tts_speak: ") + mame_tts_error_name(rc);
        return;
    }

    mame_tts_stats_t st{};
    mame_tts_get_stats(impl_->mame, &st);
    res.g2p_ms = st.text_us / 1000.0;
    res.synth_ms = (st.encoder_us + st.decoder_us + st.vocoder_us) / 1000.0;
    res.ttfa_ms = st.first_audio_us / 1000.0;
    res.total_ms = (t_end - t_start) / 1000.0;
    res.audio_s = (double)ctx.samples / (double)MAME_TTS_SAMPLE_RATE;
    res.ok = true;
}

}  // namespace corep4x

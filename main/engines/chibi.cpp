// SPDX-License-Identifier: Apache-2.0
// chibi-tts
#include "suite_impl.h"

#include "chibi/kernels.h"

namespace corep4x {

void EngineSuite::init_chibi() {
    auto &m = meta_[ENG_CHIBI];
    m.variants = {"fast:yamato", "fast:mio", "fast_eco:yamato", "fast_eco:mio", "normal:yamato", "normal:mio"};
    m.default_variant = "fast:yamato";

    const LoadProbe probe;
    try {
        auto buf = chibi::load_model_partition("chibi");
        m.flash_bytes = 8946205;  // Q4 packed model.bin (fits alongside all 6 engines in 16MB Flash)
        // Pre-warm Core 1 parallel worker in HP SRAM so 2-core PIE is active from the very first call
        chibi::parallel_pair([]{}, []{});
        // Configure 64 KB on-demand internal SRAM staging (leaves >100 KB SRAM for Core1 worker + Ethernet)
        // Start in low_mem=true (0 KB staging when idle)
        impl_->chibi_tts = std::make_unique<chibi::ChibiTTS>(std::move(buf), 64 * 1024, true);
        m.loaded = true;
    } catch (const std::exception &e) {
        m.error = e.what();
        ESP_LOGE(TAG, "chibi init failed: %s", e.what());
    }
    probe.finish(m);
    ESP_LOGI(TAG, "chibi-tts: ok=%d load=%.0fms psram=%uKB sram=%uKB",
             m.loaded, m.load_ms, (unsigned)(m.psram_bytes / 1024), (unsigned)(m.sram_bytes / 1024));
}

void EngineSuite::run_chibi(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res) {
    res.sample_rate = chibi::RATE;
    bool fast_mode = true;
    bool low_mem = true;
    std::string voice = "yamato";

    auto colon = variant.find(':');
    if (colon != std::string::npos) {
        std::string mode_s = variant.substr(0, colon);
        voice = variant.substr(colon + 1);
        fast_mode = (mode_s == "fast" || mode_s == "fast_eco");
        low_mem = (mode_s == "eco" || mode_s == "fast_eco");
    } else if (variant == "yamato" || variant == "mio") {
        voice = variant;
    } else if (variant == "normal") {
        fast_mode = false;
        low_mem = true;  // keep ECO SRAM headroom
    }

    impl_->chibi_tts->set_low_memory(low_mem);

    chibi::Options opt;
    opt.voice = voice;
    opt.fast_mode = fast_mode;
    opt.seed = 0;

    int64_t t_start = esp_timer_get_time();
    int64_t t_first = 0;
    size_t total_samples = 0;
    chibi::Timings timings;

    try {
        impl_->chibi_tts->speak_stream(text, opt, [&](const float *blk, int sz) {
            if (t_first == 0 && sz > 0) t_first = esp_timer_get_time();
            total_samples += (size_t)sz;
            if (keep_pcm && sz > 0) {
                size_t base = res.pcm.size();
                res.pcm.resize(base + (size_t)sz);
                for (int i = 0; i < sz; i++) res.pcm[base + (size_t)i] = f32_to_s16(blk[i]);
            }
        }, &timings);
    } catch (const std::exception &e) {
        if (!low_mem) impl_->chibi_tts->set_low_memory(true);
        res.error = e.what();
        return;
    }
    if (!low_mem) impl_->chibi_tts->set_low_memory(true);

    int64_t t_end = esp_timer_get_time();
    if (total_samples == 0) {
        res.error = "chibi empty output";
        return;
    }

    res.g2p_ms = timings.yomi_ms();
    res.synth_ms = timings.voice_ms();
    res.total_ms = (t_end - t_start) / 1000.0;
    res.ttfa_ms = t_first > 0 ? (t_first - t_start) / 1000.0 : res.total_ms;
    res.audio_s = (double)total_samples / (double)chibi::RATE;
    res.ok = true;
}

}  // namespace corep4x

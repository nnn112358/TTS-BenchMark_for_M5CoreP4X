// SPDX-License-Identifier: Apache-2.0
// EngineSuite: loads the engines, runs one synthesis, and measures its peak memory
#include "suite_impl.h"

#include "chibi/kernels.h"

#include <atomic>

namespace corep4x {
namespace {

// Continuous 1 ms SRAM & PSRAM peak monitor during synthesis
struct HeapPeakMonitor {
    std::atomic<size_t> min_int{0};
    std::atomic<size_t> min_psram{0};
    esp_timer_handle_t timer = nullptr;

    static void sample_cb(void *arg) {
        auto *self = static_cast<HeapPeakMonitor *>(arg);
        size_t fi = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        size_t fp = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        size_t cur_i = self->min_int.load(std::memory_order_relaxed);
        while (fi < cur_i && !self->min_int.compare_exchange_weak(cur_i, fi, std::memory_order_relaxed)) {}
        size_t cur_p = self->min_psram.load(std::memory_order_relaxed);
        while (fp < cur_p && !self->min_psram.compare_exchange_weak(cur_p, fp, std::memory_order_relaxed)) {}
    }

    void start() {
        min_int.store(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), std::memory_order_relaxed);
        min_psram.store(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), std::memory_order_relaxed);
        esp_timer_create_args_t args{};
        args.callback = &HeapPeakMonitor::sample_cb;
        args.arg = this;
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "heap_mon";
        if (esp_timer_create(&args, &timer) == ESP_OK) {
            esp_timer_start_periodic(timer, 1000);  // 1 ms
        }
    }

    void stop() {
        sample_cb(this);
        if (timer) {
            esp_timer_stop(timer);
            esp_timer_delete(timer);
            timer = nullptr;
        }
    }
};

}  // namespace

EngineSuite::EngineSuite() : impl_(std::make_unique<Impl>()) {}
EngineSuite::~EngineSuite() = default;

void EngineSuite::init_all(bool &chibi_pie_ok, bool &sano_pie_ok) {
    chibi_pie_ok = chibi::pie_self_test(true);
    sano_pie_ok = sano_pie_self_test();

    std::string perr;
    impl_->pack_ok = impl_->pack.open_partition("assets", &perr);
    if (!impl_->pack_ok) {
        ESP_LOGE(TAG, "Failed to open 'assets' partition: %s", perr.c_str());
    }

    init_chibi();
    init_sano();
    init_nonki();
    init_koyori();
    init_mame();
    init_kome();
}

std::string EngineSuite::next_variant(EngineId id, const std::string &current) const {
    const auto &vs = meta_[id].variants;
    if (vs.empty()) return current;
    for (size_t i = 0; i < vs.size(); i++) {
        if (vs[i] == current) return vs[(i + 1) % vs.size()];
    }
    return vs[0];
}

void EngineSuite::synthesize(EngineId id, const std::string &variant, const std::string &text,
                             bool keep_pcm, SynthResult &res) {
    res = SynthResult{};
    res.engine = id;
    res.variant = variant.empty() ? meta_[id].default_variant : variant;

    if (!meta_[id].loaded) {
        res.error = meta_[id].error.empty() ? "engine not loaded" : meta_[id].error;
        return;
    }

    size_t psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t sram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    chibi::mem_reset_peak();
    HeapPeakMonitor mon;
    mon.start();

    switch (id) {
        case ENG_SANO:   run_sano(res.variant, text, keep_pcm, res); break;
        case ENG_NONKI:  run_nonki(res.variant, text, keep_pcm, res); break;
        case ENG_CHIBI:  run_chibi(res.variant, text, keep_pcm, res); break;
        case ENG_KOYORI: run_koyori(res.variant, text, keep_pcm, res); break;
        case ENG_MAME:   run_mame(res.variant, text, keep_pcm, res); break;
        case ENG_KOME:   run_kome(res.variant, text, keep_pcm, res); break;
        default: res.error = "invalid engine"; break;
    }

    mon.stop();
    chibi::mem_sample_peak();
    size_t min_psram = std::min(chibi::mem_min_free_psram(), mon.min_psram.load());
    size_t min_int = std::min(chibi::mem_min_free_internal(), mon.min_int.load());
    res.min_psram = min_psram;
    res.min_int = min_int;
    res.work_psram = (psram_before > min_psram) ? (psram_before - min_psram) : 0;
    res.work_sram = (sram_before > min_int) ? (sram_before - min_int) : 0;
    res.free_int_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    res.free_psram_after = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    res.rtf = (res.audio_s > 0.0) ? (res.total_ms / 1000.0 / res.audio_s) : 0.0;
}

}  // namespace corep4x

// TTS-BenchMark for M5CoreP4X: boot and synthesis task
// Engines: sanoTTS-jp | nonkiTTS | chibi-tts | Koyori-TTS-Nano | mame-tts | kome-tts
// SPDX-License-Identifier: Apache-2.0
#include "app_state.h"
#include "net_http.h"
#include "serial_proto.h"
#include "tts_engines.h"
#include "ui.h"

#include <M5Unified.h>
#include <driver/usb_serial_jtag.h>
#include <esp_chip_info.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_psram.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace corep4x {

static const char *TAG = "corep4x_cmp";

AppState &app_state() {
    static AppState st;
    return st;
}

namespace {

void print_time_line(const SynthResult &r) {
    if (!r.ok) {
        std::printf("@ERR engine=%s variant=%s msg=%s\n",
                    engine_slug(r.engine), r.variant.c_str(), r.error.c_str());
    } else {
        std::printf("@TIME engine=%s variant=%s g2p_ms=%.2f synth_ms=%.2f ttfa_ms=%.2f total_ms=%.2f audio_s=%.3f rtf=%.4f sr=%d samples=%zu work_psram=%u work_sram=%u min_int=%u min_psram=%u free_int=%u free_psram=%u\n",
                    engine_slug(r.engine), r.variant.c_str(),
                    r.g2p_ms, r.synth_ms, r.ttfa_ms, r.total_ms,
                    r.audio_s, r.rtf, r.sample_rate,
                    (size_t)(r.audio_s * r.sample_rate + 0.5),
                    (unsigned)r.work_psram,
                    (unsigned)r.work_sram,
                    (unsigned)r.min_int,
                    (unsigned)r.min_psram,
                    (unsigned)r.free_int_after,
                    (unsigned)r.free_psram_after);
    }
    std::fflush(stdout);
}

void stop_speaker_safe() {
    if (M5.Speaker.isPlaying(0)) {
        M5.Speaker.stop(0);
        for (int i = 0; i < 40 && M5.Speaker.isPlaying(0); i++) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

void play_pcm_blocking(const std::vector<int16_t> &pcm, int sample_rate, std::vector<int16_t> &play_buf) {
    if (pcm.empty()) return;
    stop_speaker_safe();
    play_buf = pcm;
    M5.Speaker.playRaw(play_buf.data(), play_buf.size(), (uint32_t)sample_rate, false, 1, 0, true);
    while (M5.Speaker.isPlaying(0)) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

void run_one(EngineId id, const std::string &variant, const std::string &text,
             bool play, bool dump_wav, bool from_serial,
             std::vector<int16_t> &play_buf, bool blocking_play,
             bool keep_pcm_out = false, SynthResult *sync_res = nullptr) {
    auto &st = app_state();
    {
        std::lock_guard<std::mutex> lk(st.ui_mtx);
        st.active_engine = id;
        st.cur_text = text;
        st.status = std::string("合成中: ") + engine_display(id) + " (" + variant + ")";
    }
    draw_ui();

    SynthResult r;
    const bool keep_pcm = play || dump_wav || keep_pcm_out;
    {
        std::lock_guard<std::mutex> tts_lk(st.tts_mtx);
        st.suite->synthesize(id, variant, text, keep_pcm, r);
    }

    if (r.ok) {
        if (dump_wav && !r.pcm.empty()) {
            std::printf("@WAV_BEGIN %zu %d s16\n", r.pcm.size(), r.sample_rate);
            std::fflush(stdout);
            send_base64(reinterpret_cast<const uint8_t *>(r.pcm.data()), r.pcm.size() * sizeof(int16_t));
            std::printf("@WAV_END\n");
            std::fflush(stdout);
        }
        if (play && !r.pcm.empty()) {
            if (blocking_play) {
                play_pcm_blocking(r.pcm, r.sample_rate, play_buf);
            } else {
                stop_speaker_safe();
                if (sync_res) {
                    play_buf = r.pcm;
                } else {
                    play_buf = std::move(r.pcm);
                }
                M5.Speaker.playRaw(play_buf.data(), play_buf.size(), (uint32_t)r.sample_rate, false, 1, 0, true);
            }
        }
        char sbuf[96];
        std::snprintf(sbuf, sizeof(sbuf), "完了 [%s / %s]", engine_slug(id), r.variant.c_str());
        update_result_ui(r, sbuf);
    } else {
        std::lock_guard<std::mutex> lk(st.ui_mtx);
        st.status = std::string("エラー [") + engine_slug(id) + "]: " + r.error;
    }
    draw_ui();

    if (from_serial) {
        print_time_line(r);
    }
    if (sync_res) {
        *sync_res = std::move(r);
    }
}

void tts_worker_task(void *) {
    auto &st = app_state();
    std::vector<int16_t> play_buf;

    while (true) {
        SpeakRequest *req = nullptr;
        if (xQueueReceive(st.req_queue, &req, portMAX_DELAY) != pdTRUE || !req) continue;
        std::unique_ptr<SpeakRequest> guard(req);

        if (!st.suite) {
            if (req->from_serial) {
                std::printf("@ERR suite not initialized\n");
                std::fflush(stdout);
            }
            continue;
        }

        if (req->compare_all) {
            for (int i = 0; i < ENG_COUNT; i++) {
                auto id = static_cast<EngineId>(i);
                run_one(id, st.active_variant[id], req->text, req->play, false, req->from_serial, play_buf, true);
            }
            if (req->from_serial) {
                std::printf("@COMPARE_DONE\n");
                std::fflush(stdout);
            }
            {
                std::lock_guard<std::mutex> lk(st.ui_mtx);
                st.status = "6エンジン比較完了 (下部に各RTF表示)";
            }
            draw_ui();
        } else {
            run_one(req->engine, req->variant, req->text, req->play, req->dump_wav, req->from_serial,
                    play_buf, false, req->keep_pcm_out, req->sync_res);
            if (req->sync_done) {
                xSemaphoreGive(req->sync_done);
            }
        }
    }
}

}  // namespace
}  // namespace corep4x

extern "C" void app_main() {
    using namespace corep4x;
    auto &st = app_state();

    usb_serial_jtag_driver_config_t usj_cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usj_cfg.rx_buffer_size = 2048;
    usj_cfg.tx_buffer_size = 2048;
    usb_serial_jtag_driver_install(&usj_cfg);

    auto cfg = M5.config();
    cfg.internal_spk = true;
    M5.begin(cfg);
    M5.Display.setRotation(0);
    M5.Display.setBrightness(200);
    M5.Speaker.setVolume(st.volume);
    st.spk_enabled = true;

    esp_chip_info_t ci;
    esp_chip_info(&ci);
    ESP_LOGI(TAG, "=== CoreP4X 6-Engine TTS Comparison Boot ===");
    ESP_LOGI(TAG, "Chip rev=%d cores=%d PSRAM=%u bytes", ci.revision, ci.cores, (unsigned)esp_psram_get_size());
    ESP_LOGI(TAG, "Display: board=%d %dx%d bright=%u spk=%d free_int=%u",
             (int)M5.getBoard(), M5.Display.width(), M5.Display.height(),
             (unsigned)M5.Display.getBrightness(), M5.Speaker.isEnabled() ? 1 : 0,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    st.status = "6エンジン読み込み中 (Flash -> PSRAM)...";
    draw_ui();

    st.suite = std::make_unique<EngineSuite>();
    st.suite->init_all(st.chibi_pie_ok, st.sano_pie_ok);

    int loaded_cnt = 0;
    for (int i = 0; i < ENG_COUNT; i++) {
        if (st.suite->is_loaded(static_cast<EngineId>(i))) loaded_cnt++;
    }
    char head[128], det[128];
    std::snprintf(head, sizeof(head), "%d / %d エンジン準備完了", loaded_cnt, ENG_COUNT);
    std::snprintf(det, sizeof(det), "PSRAM 空き %.1f MB | SRAM %u KB",
                  heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1e6,
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    st.cur_headline = head;
    st.cur_detail = det;
    st.status = (loaded_cnt == ENG_COUNT) ? "待機中 (タブ選択 or ALL 6)" : "一部ロード失敗 (INFOで確認)";
    draw_ui();

    st.req_queue = xQueueCreate(8, sizeof(SpeakRequest *));
    BaseType_t ok1 = xTaskCreatePinnedToCore(tts_worker_task, "tts_cmp", 28672, nullptr, 5, nullptr, 0);
    BaseType_t ok2 = xTaskCreatePinnedToCore(serial_task, "tts_ser", 8192, nullptr, 4, nullptr, 0);
    bool net_ok = net_http_begin();
    ESP_LOGI(TAG, "Tasks created: worker=%d serial=%d eth=%d free_int=%u free_psram=%u",
             (int)ok1, (int)ok2, net_ok ? 1 : 0,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    while (true) {
        M5.update();
        if (st.ui_dirty.exchange(false)) {
            draw_ui();
        }
        auto t = M5.Touch.getDetail();
        if (t.wasClicked()) {
            handle_touch(t.x, t.y);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

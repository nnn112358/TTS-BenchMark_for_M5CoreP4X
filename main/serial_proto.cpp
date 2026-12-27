// SPDX-License-Identifier: Apache-2.0
#include "serial_proto.h"
#include "app_state.h"
#include "net_http.h"
#include "tts_engines.h"
#include "ui.h"

#include <M5Unified.h>
#include <driver/usb_serial_jtag.h>
#include <esp_chip_info.h>
#include <esp_heap_caps.h>
#include <esp_psram.h>

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>

namespace corep4x {

void send_base64(const uint8_t *data, size_t len) {
    static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char line[1024];
    size_t pos = 0;
    while (pos < len) {
        size_t chunk = std::min<size_t>(576, len - pos);
        size_t out = 0;
        for (size_t i = 0; i < chunk; i += 3) {
            uint32_t v = ((uint32_t)data[pos + i]) << 16;
            if (i + 1 < chunk) v |= ((uint32_t)data[pos + i + 1]) << 8;
            if (i + 2 < chunk) v |= (uint32_t)data[pos + i + 2];
            line[out++] = B64[(v >> 18) & 63];
            line[out++] = B64[(v >> 12) & 63];
            line[out++] = (i + 1 < chunk) ? B64[(v >> 6) & 63] : '=';
            line[out++] = (i + 2 < chunk) ? B64[v & 63] : '=';
        }
        line[out] = '\0';
        std::printf("@WAV_DATA %s\n", line);
        std::fflush(stdout);
        pos += chunk;
    }
}

namespace {

void handle_serial_line(const std::string &line) {
    if (line.empty()) return;
    auto &st = app_state();
    std::istringstream iss(line);
    std::string cmd;
    iss >> cmd;

    if (cmd == "PING") {
        std::printf("@PONG\n");
    } else if (cmd == "INFO") {
        esp_chip_info_t ci;
        esp_chip_info(&ci);
        std::string ip = net_ip();
        std::printf("@INFO cores=%d rev=%d psram=%u ip=%s chibi_pie=%d sano_pie=%d spk=%d vol=%d active=%s variant=%s free_int=%u largest_int=%u free_psram=%u\n",
                    ci.cores, ci.revision, (unsigned)esp_psram_get_size(), ip.c_str(),
                    st.chibi_pie_ok ? 1 : 0, st.sano_pie_ok ? 1 : 0,
                    st.spk_enabled ? 1 : 0, st.volume,
                    engine_slug(st.active_engine),
                    st.active_variant[st.active_engine].c_str(),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        if (st.suite) {
            for (int i = 0; i < ENG_COUNT; i++) {
                auto id = static_cast<EngineId>(i);
                const auto &m = st.suite->meta(id);
                std::string vs;
                for (size_t k = 0; k < m.variants.size(); k++) {
                    if (k) vs += ',';
                    vs += m.variants[k];
                }
                std::printf("@ENGINE id=%s loaded=%d load_ms=%.1f flash=%u psram=%u sram=%u variants=%s err=%s\n",
                            engine_slug(id), m.loaded ? 1 : 0, m.load_ms,
                            (unsigned)m.flash_bytes, (unsigned)m.psram_bytes, (unsigned)m.sram_bytes,
                            vs.c_str(), m.error.empty() ? "-" : m.error.c_str());
            }
        }
        std::printf("@INFO_END\n");
    } else if (cmd == "SPK") {
        int en = 0;
        iss >> en;
        st.spk_enabled = (en != 0);
        if (!st.spk_enabled) M5.Speaker.stop();
        draw_ui();
        std::printf("@OK spk=%d vol=%d\n", st.spk_enabled ? 1 : 0, st.volume);
    } else if (cmd == "VOL") {
        int v = st.volume;
        iss >> v;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        st.volume = v;
        M5.Speaker.setVolume(st.volume);
        draw_ui();
        std::printf("@OK vol=%d pct=%d\n", st.volume, (st.volume * 100 + 127) / 255);
    } else if (cmd == "ENGINE") {
        std::string arg;
        iss >> arg;
        EngineId id;
        if (!parse_engine(arg, id)) {
            std::printf("@ERR unknown engine: %s\n", arg.c_str());
        } else {
            st.active_engine = id;
            draw_ui();
            std::printf("@OK engine=%s variant=%s\n", engine_slug(id), st.active_variant[id].c_str());
        }
    } else if (cmd == "VARIANT") {
        std::string arg;
        iss >> arg;
        if (arg.empty()) {
            std::printf("@ERR missing variant\n");
        } else {
            st.active_variant[st.active_engine] = arg;
            draw_ui();
            std::printf("@OK engine=%s variant=%s\n", engine_slug(st.active_engine), arg.c_str());
        }
    } else if (cmd == "SPEAK") {
        std::string eng_s, var_s;
        int play = 0, dump_wav = 0;
        std::string text;
        iss >> eng_s >> var_s >> play >> dump_wav;
        std::getline(iss >> std::ws, text);
        EngineId id;
        if (!parse_engine(eng_s, id)) {
            std::printf("@ERR unknown engine: %s\n", eng_s.c_str());
        } else {
            if (var_s == "-" || var_s == "default") var_s = st.active_variant[id];
            auto *req = new SpeakRequest{false, id, var_s, text, play != 0, dump_wav != 0, true};
            xQueueSend(st.req_queue, &req, portMAX_DELAY);
            return;
        }
    } else if (cmd == "COMPARE") {
        int play = 0;
        std::string text;
        iss >> play;
        std::getline(iss >> std::ws, text);
        auto *req = new SpeakRequest{true, st.active_engine, "", text, play != 0, false, true};
        xQueueSend(st.req_queue, &req, portMAX_DELAY);
        return;
    } else if (cmd == "SAY") {
        std::string text;
        std::getline(iss >> std::ws, text);
        auto *req = new SpeakRequest{
            false, st.active_engine, st.active_variant[st.active_engine],
            text, st.spk_enabled, false, true
        };
        xQueueSend(st.req_queue, &req, portMAX_DELAY);
        return;
    } else {
        std::printf("@ERR unknown cmd: %s\n", cmd.c_str());
    }
    std::fflush(stdout);
}

}  // namespace

void serial_task(void *) {
    std::string line;
    uint8_t ch = 0;
    while (true) {
        int n = usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(50));
        if (n > 0) {
            if (ch == '\n' || ch == '\r') {
                if (!line.empty()) {
                    handle_serial_line(line);
                    line.clear();
                }
            } else {
                line.push_back((char)ch);
            }
        }
    }
}

}  // namespace corep4x

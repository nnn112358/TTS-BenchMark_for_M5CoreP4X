// SPDX-License-Identifier: Apache-2.0
#include "ui.h"
#include "net_http.h"
#include "tts_engines.h"

#include <M5Unified.h>
#include <lgfx/v1/lgfx_fonts.hpp>

#include <algorithm>
#include <cstdio>

namespace corep4x {
namespace {

constexpr int W = 480;
constexpr uint32_t COL_BG       = 0x0F172Au;
constexpr uint32_t COL_HEADER   = 0x161E31u;
constexpr uint32_t COL_CARD     = 0x1E293Bu;
constexpr uint32_t COL_CARD_ACT = 0x283B5Bu;
constexpr uint32_t COL_PILL_BG  = 0x0F172Au;
constexpr uint32_t COL_ACCENT   = 0x3B82F6u;
constexpr uint32_t COL_OK       = 0x22C55Eu;
constexpr uint32_t COL_WARN     = 0xFBBF24u;
constexpr uint32_t COL_ERR      = 0xEF4444u;
constexpr uint32_t COL_TEXT     = 0xF8FAFCu;
constexpr uint32_t COL_SUB      = 0x94A3B8u;

}  // namespace

void draw_ui() {
    auto &st = app_state();
    std::lock_guard<std::mutex> lk(st.ui_mtx);
    auto &d = M5.Display;
    d.startWrite();
    d.fillScreen(COL_BG);

    // Header (y: 0..46)
    d.fillRect(0, 0, W, 46, COL_HEADER);
    d.setFont(&fonts::Font2);
    d.setTextColor(COL_TEXT);
    d.setTextDatum(middle_left);
    d.drawString("TTS", 8, 23);

    d.setTextDatum(middle_center);
    // 1. ALL 6 button (x: 48..112)
    d.fillRoundRect(48, 6, 64, 34, 7, 0x0EA5E9u);
    d.setTextColor(COL_TEXT);
    d.drawString("ALL 6", 80, 23);

    // 2. SPK ON/OFF button (x: 116..182)
    d.fillRoundRect(116, 6, 66, 34, 7, st.spk_enabled ? 0x15803Du : 0x334155u);
    d.setTextColor(st.spk_enabled ? COL_TEXT : COL_SUB);
    d.drawString(st.spk_enabled ? "SPK" : "MUTE", 149, 23);

    // 3. Volume controls: V- (x: 186..220), level (x: 222..276), V+ (x: 278..312)
    d.fillRoundRect(186, 6, 34, 34, 7, 0x334155u);
    d.setTextColor(COL_TEXT);
    d.drawString("-", 203, 23);

    char vbuf[16];
    std::snprintf(vbuf, sizeof(vbuf), "%d%%", (st.volume * 100 + 127) / 255);
    d.fillRoundRect(222, 6, 54, 34, 7, COL_PILL_BG);
    d.setTextColor(st.spk_enabled ? COL_WARN : COL_SUB);
    d.drawString(vbuf, 249, 23);

    d.fillRoundRect(278, 6, 34, 34, 7, 0x334155u);
    d.setTextColor(COL_TEXT);
    d.drawString("+", 295, 23);

    // 4. Variant cycle button (x: 318..474)
    d.fillRoundRect(318, 6, 156, 34, 7, engine_color(st.active_engine));
    d.setTextColor(COL_TEXT);
    d.setClipRect(320, 6, 152, 34);
    d.drawString(st.active_variant[st.active_engine].c_str(), 396, 23);
    d.clearClipRect();

    // Engine selector tabs (y: 50..86) -- 6 engines across 480px
    for (int i = 0; i < ENG_COUNT; i++) {
        auto id = static_cast<EngineId>(i);
        int x = 6 + i * 78;
        bool active = (id == st.active_engine);
        bool loaded = st.suite && st.suite->is_loaded(id);
        uint32_t bg = active ? engine_color(id) : COL_CARD;
        d.fillRoundRect(x, 52, 74, 34, 6, bg);
        if (active) {
            d.drawRoundRect(x, 52, 74, 34, 6, COL_TEXT);
        }
        d.fillCircle(x + 9, 69, 3, loaded ? COL_OK : COL_ERR);
        d.setTextColor(active ? COL_TEXT : COL_SUB);
        d.drawString(engine_tab_label(id), x + 42, 69);
    }
    d.setTextDatum(top_left);

    // Main result & comparison card (y: 92..254)
    d.fillRoundRect(8, 92, W - 16, 162, 10, COL_CARD);

    d.setFont(&fonts::lgfxJapanGothic_16);
    bool active_ok = st.suite && st.suite->is_loaded(st.active_engine);
    d.setTextColor(active_ok ? COL_OK : COL_WARN);
    d.setClipRect(18, 98, W - 160, 20);
    d.setCursor(18, 99);
    d.print(st.status.c_str());
    d.clearClipRect();

    // Ethernet IP badge at top-right of card
    std::string ip = net_ip();
    d.setFont(&fonts::Font2);
    d.setTextDatum(top_right);
    d.setTextColor(ip != "-" ? 0x38BDF8u : COL_SUB);
    d.drawString(ip != "-" ? ("LAN " + ip).c_str() : "LAN --", W - 18, 100);
    d.setTextDatum(top_left);

    if (!st.cur_text.empty()) {
        d.setFont(&fonts::lgfxJapanGothic_16);
        d.setTextColor(COL_TEXT);
        d.setClipRect(18, 122, W - 36, 22);
        d.setCursor(18, 123);
        d.print(st.cur_text.c_str());
        d.clearClipRect();
    }

    if (!st.cur_headline.empty()) {
        d.setFont(&fonts::lgfxJapanGothic_20);
        d.setTextColor(COL_WARN);
        d.setClipRect(18, 148, W - 36, 24);
        d.setCursor(18, 149);
        d.print(st.cur_headline.c_str());
        d.clearClipRect();
    }

    if (!st.cur_detail.empty()) {
        d.setFont(&fonts::lgfxJapanGothic_16);
        d.setTextColor(COL_SUB);
        d.setClipRect(18, 178, W - 36, 20);
        d.setCursor(18, 179);
        d.print(st.cur_detail.c_str());
        d.clearClipRect();
    }

    // 6-engine live RTF comparison strip (y: 204..246)
    d.setFont(&fonts::Font2);
    d.setTextDatum(middle_center);
    for (int i = 0; i < ENG_COUNT; i++) {
        auto id = static_cast<EngineId>(i);
        int x = 14 + i * 76;
        d.fillRoundRect(x, 204, 72, 42, 6, COL_PILL_BG);
        d.drawRoundRect(x, 204, 72, 42, 6, engine_color(id));
        d.setTextColor(COL_SUB);
        d.drawString(engine_tab_label(id), x + 36, 215);
        const auto &sum = st.last_summary[i];
        char rbuf[24];
        if (sum.valid) {
            std::snprintf(rbuf, sizeof(rbuf), "%.2f", sum.rtf);
            d.setTextColor(sum.rtf < 1.0 ? COL_OK : COL_ERR);
        } else {
            std::snprintf(rbuf, sizeof(rbuf), "--");
            d.setTextColor(COL_SUB);
        }
        d.drawString(rbuf, x + 36, 234);
    }
    d.setTextDatum(top_left);

    // 6 preset sentence buttons (y: 260..476)
    d.setFont(&fonts::lgfxJapanGothic_16);
    for (int i = 0; i < NUM_PRESETS; i++) {
        int y = 260 + i * 36;
        uint32_t bg = (i == st.selected_preset) ? COL_CARD_ACT : COL_CARD;
        d.fillRoundRect(8, y, W - 16, 32, 7, bg);
        if (i == st.selected_preset) {
            d.drawRoundRect(8, y, W - 16, 32, 7, engine_color(st.active_engine));
        }
        d.setTextColor(COL_TEXT);
        d.setClipRect(18, y + 6, W - 36, 22);
        d.setCursor(18, y + 7);
        d.print(PRESETS[i]);
        d.clearClipRect();
    }

    d.endWrite();
}

void update_result_ui(const SynthResult &r, const std::string &status) {
    char head[128], det[128];
    double xrt = (r.rtf > 0.0) ? (1.0 / r.rtf) : 0.0;
    std::snprintf(head, sizeof(head), "計 %.0f ms / %.2f s  RTF %.2f (%.1fx)",
                  r.total_ms, r.audio_s, r.rtf, xrt);
    std::snprintf(det, sizeof(det), "G2P %.0f + 合成 %.0f ms | TTFA %.0f ms | %dkHz",
                  r.g2p_ms, r.synth_ms, r.ttfa_ms, r.sample_rate / 1000);
    auto &st = app_state();
    std::lock_guard<std::mutex> lk(st.ui_mtx);
    st.status = status;
    st.cur_headline = head;
    st.cur_detail = det;
    if (r.ok && r.engine >= 0 && r.engine < ENG_COUNT) {
        auto &s = st.last_summary[r.engine];
        s.valid = true;
        s.rtf = r.rtf;
        s.total_ms = r.total_ms;
        s.ttfa_ms = r.ttfa_ms;
        s.audio_s = r.audio_s;
        s.variant = r.variant;
    }
}

void handle_touch(int tx, int ty) {
    auto &st = app_state();
    if (ty < 48) {
        if (tx >= 46 && tx < 114) {
            // ALL 6 compare on selected (or first) preset
            int idx = (st.selected_preset >= 0 && st.selected_preset < NUM_PRESETS) ? st.selected_preset : 0;
            st.selected_preset = idx;
            auto *req = new SpeakRequest{true, st.active_engine, "", PRESETS[idx], st.spk_enabled, false, false};
            xQueueSend(st.req_queue, &req, 0);
            draw_ui();
        } else if (tx >= 114 && tx < 184) {
            st.spk_enabled = !st.spk_enabled;
            if (!st.spk_enabled) M5.Speaker.stop();
            draw_ui();
        } else if (tx >= 184 && tx < 236) {
            st.volume = std::max(0, st.volume - 16);
            M5.Speaker.setVolume(st.volume);
            draw_ui();
        } else if (tx >= 264 && tx < 316) {
            st.volume = std::min(255, st.volume + 16);
            M5.Speaker.setVolume(st.volume);
            draw_ui();
        } else if (tx >= 316) {
            if (st.suite) {
                st.active_variant[st.active_engine] =
                    st.suite->next_variant(st.active_engine, st.active_variant[st.active_engine]);
            }
            draw_ui();
        }
    } else if (ty >= 48 && ty < 90) {
        int idx = (tx - 6) / 78;
        if (idx >= 0 && idx < ENG_COUNT) {
            st.active_engine = static_cast<EngineId>(idx);
            {
                std::lock_guard<std::mutex> lk(st.ui_mtx);
                st.status = std::string("選択: ") + engine_display(st.active_engine) +
                            " (" + st.active_variant[st.active_engine] + ")";
            }
            draw_ui();
        }
    } else if (ty >= 260) {
        int idx = (ty - 260) / 36;
        if (idx >= 0 && idx < NUM_PRESETS) {
            st.selected_preset = idx;
            auto *req = new SpeakRequest{
                false, st.active_engine, st.active_variant[st.active_engine],
                PRESETS[idx], st.spk_enabled, false, false
            };
            xQueueSend(st.req_queue, &req, 0);
            draw_ui();
        }
    }
}

}  // namespace corep4x

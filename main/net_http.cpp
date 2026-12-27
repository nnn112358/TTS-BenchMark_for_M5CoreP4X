// SPDX-License-Identifier: Apache-2.0
// M5Stack CoreP4X built-in Ethernet (IP101GRI RMII) + HTTP WAV/Benchmark Server
#include "net_http.h"

#include "app_state.h"
#include "tts_engines.h"
#include "ui.h"

#include <M5Unified.h>
#include <driver/gpio.h>
#include <esp_chip_info.h>
#include <esp_eth.h>
#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_psram.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <utility/M5IOE1_Class.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace corep4x {
namespace {

const char *TAG = "net_http";

// CoreP4X Ethernet wiring (IP101GRI, PHY drives 50 MHz RMII clock)
constexpr int PIN_MDC = 31, PIN_MDIO = 36, PIN_REF_CLK = 32;
constexpr int PIN_CRS_DV = 28, PIN_RXD0 = 29, PIN_RXD1 = 30;
constexpr int PIN_TX_EN = 33, PIN_TXD0 = 41, PIN_TXD1 = 35;
constexpr int PIN_PHY_RST = 52;

std::mutex g_ip_mtx;
std::string g_ip = "-";

void set_ip(const std::string &ip) {
    {
        std::lock_guard<std::mutex> lk(g_ip_mtx);
        g_ip = ip;
    }
    app_state().ui_dirty = true;
}

void on_got_ip(void *, esp_event_base_t, int32_t, void *data) {
    const auto *ev = static_cast<ip_event_got_ip_t *>(data);
    char buf[32];
    std::snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ev->ip_info.ip));
    ESP_LOGI(TAG, "Ethernet GOT IP: http://%s/", buf);
    set_ip(buf);
}

void on_eth_event(void *, esp_event_base_t, int32_t id, void *) {
    if (id == ETHERNET_EVENT_DISCONNECTED) {
        ESP_LOGW(TAG, "Ethernet link down");
        set_ip("-");
    } else if (id == ETHERNET_EVENT_CONNECTED) {
        ESP_LOGI(TAG, "Ethernet link up");
    }
}

void on_lost_ip(void *, esp_event_base_t, int32_t, void *) {
    ESP_LOGW(TAG, "Ethernet IP lost");
    set_ip("-");
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string url_decode(const std::string &in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] == '+') {
            out.push_back(' ');
        } else if (in[i] == '%' && i + 2 < in.size()) {
            int hi = hex_val(in[i + 1]);
            int lo = hex_val(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back((char)((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(in[i]);
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

bool get_query_param(const std::string &query, const char *key, std::string &val) {
    size_t klen = std::strlen(key);
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        if (amp == std::string::npos) amp = query.size();
        size_t eq = query.find('=', pos);
        if (eq != std::string::npos && eq < amp && (eq - pos) == klen &&
            query.compare(pos, klen, key) == 0) {
            val = url_decode(query.substr(eq + 1, amp - (eq + 1)));
            return true;
        }
        pos = amp + 1;
    }
    return false;
}

std::string read_query_string(httpd_req_t *req) {
    size_t qlen = httpd_req_get_url_query_len(req);
    if (qlen == 0) return {};
    std::string q(qlen + 1, '\0');
    if (httpd_req_get_url_query_str(req, q.data(), q.size()) == ESP_OK) {
        q.resize(std::strlen(q.c_str()));
        return q;
    }
    return {};
}

// Run synthesis via tts_worker_task (uses tts_worker_task's 20KB stack + serialization)
bool run_sync_synth(EngineId id, const std::string &variant, const std::string &text,
                    bool play, bool keep_pcm, SynthResult &out_res) {
    auto &st = app_state();
    if (!st.req_queue || !st.suite) {
        out_res.error = "engine suite not ready";
        return false;
    }
    SemaphoreHandle_t sem = xSemaphoreCreateBinary();
    if (!sem) {
        out_res.error = "sem alloc failed";
        return false;
    }
    auto *req = new SpeakRequest{};
    req->compare_all = false;
    req->engine = id;
    req->variant = variant;
    req->text = text;
    req->play = play;
    req->dump_wav = false;
    req->from_serial = false;
    req->keep_pcm_out = keep_pcm;
    req->sync_res = &out_res;
    req->sync_done = sem;

    if (xQueueSend(st.req_queue, &req, pdMS_TO_TICKS(5000)) != pdTRUE) {
        delete req;
        vSemaphoreDelete(sem);
        out_res.error = "queue busy";
        return false;
    }
    BaseType_t got = xSemaphoreTake(sem, pdMS_TO_TICKS(180000));
    vSemaphoreDelete(sem);
    if (got != pdTRUE) {
        out_res.error = "synthesis timeout";
        return false;
    }
    return out_res.ok;
}

void write_wav_header(uint8_t hdr[44], uint32_t num_samples, uint32_t sample_rate) {
    uint32_t data_bytes = num_samples * 2u;
    uint32_t riff_size = 36u + data_bytes;
    uint32_t byte_rate = sample_rate * 2u;
    std::memcpy(hdr + 0, "RIFF", 4);
    std::memcpy(hdr + 4, &riff_size, 4);
    std::memcpy(hdr + 8, "WAVEfmt ", 8);
    uint32_t fmt_sz = 16;
    uint16_t audio_fmt = 1;  // PCM
    uint16_t channels = 1;
    uint16_t block_align = 2;
    uint16_t bits = 16;
    std::memcpy(hdr + 16, &fmt_sz, 4);
    std::memcpy(hdr + 20, &audio_fmt, 2);
    std::memcpy(hdr + 22, &channels, 2);
    std::memcpy(hdr + 24, &sample_rate, 4);
    std::memcpy(hdr + 28, &byte_rate, 4);
    std::memcpy(hdr + 32, &block_align, 2);
    std::memcpy(hdr + 34, &bits, 2);
    std::memcpy(hdr + 36, "data", 4);
    std::memcpy(hdr + 40, &data_bytes, 4);
}

esp_err_t h_index(httpd_req_t *req) {
    std::string ip = net_ip();
    std::string html =
        "<!doctype html><html><head><meta charset='utf-8'><title>CoreP4X 6-Engine TTS</title>"
        "<style>body{background:#0f172a;color:#f8fafc;font-family:sans-serif;max-width:760px;margin:24px auto;padding:0 16px}"
        "a{color:#38bdf8}pre{background:#1e293b;padding:12px;border-radius:8px;overflow:auto}</style></head><body>"
        "<h2>M5Stack CoreP4X 6-Engine Japanese TTS (LAN HTTP API)</h2>"
        "<p>IP: <b>" + ip + "</b> | Engines: sano / nonki / chibi / koyori / mame / kome</p>"
        "<ul>"
        "<li><a href='/api/info'>GET /api/info</a> (JSON engine &amp; memory info)</li>"
        "<li><code>GET /api/wav?engine=chibi&amp;variant=fast:yamato&amp;text=...</code> (Silent 16-bit PCM WAV download)</li>"
        "<li><code>GET /api/bench?engine=sano&amp;variant=tsukuyomi&amp;text=...</code> (Silent JSON benchmark)</li>"
        "<li><code>GET /api/vol?v=80</code> (Set volume 0..255)</li>"
        "</ul></body></html>";
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, html.c_str(), html.size());
}

esp_err_t h_info(httpd_req_t *req) {
    auto &st = app_state();
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    std::string ip = net_ip();
    char buf[512];
    std::string js;
    std::snprintf(buf, sizeof(buf),
                  "{\"cores\":%d,\"rev\":%d,\"psram\":%u,\"ip\":\"%s\",\"chibi_pie\":%d,\"sano_pie\":%d,"
                  "\"spk\":%d,\"vol\":%d,\"free_int\":%u,\"largest_int\":%u,\"free_psram\":%u,\"engines\":{",
                  ci.cores, ci.revision, (unsigned)esp_psram_get_size(), ip.c_str(),
                  st.chibi_pie_ok ? 1 : 0, st.sano_pie_ok ? 1 : 0,
                  st.spk_enabled ? 1 : 0, st.volume,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    js += buf;
    if (st.suite) {
        for (int i = 0; i < ENG_COUNT; i++) {
            auto id = static_cast<EngineId>(i);
            const auto &m = st.suite->meta(id);
            if (i) js += ",";
            std::snprintf(buf, sizeof(buf),
                          "\"%s\":{\"loaded\":%d,\"load_ms\":%.1f,\"flash\":%u,\"psram\":%u,\"sram\":%u,\"variants\":[",
                          engine_slug(id), m.loaded ? 1 : 0, m.load_ms,
                          (unsigned)m.flash_bytes, (unsigned)m.psram_bytes, (unsigned)m.sram_bytes);
            js += buf;
            for (size_t k = 0; k < m.variants.size(); k++) {
                if (k) js += ",";
                js += "\"" + m.variants[k] + "\"";
            }
            js += "]}";
        }
    }
    js += "}}";
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, js.c_str(), js.size());
}

esp_err_t h_vol(httpd_req_t *req) {
    auto &st = app_state();
    std::string q = read_query_string(req);
    std::string vs;
    if (get_query_param(q, "v", vs)) {
        int v = std::atoi(vs.c_str());
        st.volume = std::max(0, std::min(255, v));
        M5.Speaker.setVolume(st.volume);
        st.ui_dirty = true;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "{\"vol\":%d,\"pct\":%d}", st.volume, (st.volume * 100 + 127) / 255);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, std::strlen(buf));
}

esp_err_t h_bench_or_wav(httpd_req_t *req, bool want_wav) {
    std::string q = read_query_string(req);
    std::string eng_s = "chibi", var_s = "-", text = "今日はとてもいい天気ですね。", play_s = "0";
    get_query_param(q, "engine", eng_s);
    get_query_param(q, "variant", var_s);
    get_query_param(q, "text", text);
    get_query_param(q, "play", play_s);

    EngineId id;
    if (!parse_engine(eng_s, id)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "unknown engine");
    }
    if (var_s == "-" || var_s == "default" || var_s.empty()) {
        var_s = app_state().active_variant[id];
    }
    const bool play = (play_s == "1" || play_s == "true");

    SynthResult r;
    if (!run_sync_synth(id, var_s, text, play, want_wav, r)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        std::string msg = "error: " + r.error;
        return httpd_resp_send(req, msg.c_str(), msg.size());
    }

    char stats_hdr[384];
    std::snprintf(stats_hdr, sizeof(stats_hdr),
                  "engine=%s variant=%s g2p_ms=%.2f synth_ms=%.2f ttfa_ms=%.2f total_ms=%.2f "
                  "audio_s=%.3f rtf=%.4f sr=%d samples=%zu work_psram=%u work_sram=%u "
                  "min_int=%u min_psram=%u free_int=%u free_psram=%u",
                  engine_slug(r.engine), r.variant.c_str(),
                  r.g2p_ms, r.synth_ms, r.ttfa_ms, r.total_ms,
                  r.audio_s, r.rtf, r.sample_rate,
                  (size_t)(r.audio_s * r.sample_rate + 0.5),
                  (unsigned)r.work_psram, (unsigned)r.work_sram,
                  (unsigned)r.min_int, (unsigned)r.min_psram,
                  (unsigned)r.free_int_after, (unsigned)r.free_psram_after);

    if (!want_wav) {
        char js[512];
        std::snprintf(js, sizeof(js),
                      "{\"ok\":true,\"engine\":\"%s\",\"variant\":\"%s\",\"g2p_ms\":%.2f,\"synth_ms\":%.2f,"
                      "\"ttfa_ms\":%.2f,\"total_ms\":%.2f,\"audio_s\":%.3f,\"rtf\":%.4f,\"sr\":%d,\"samples\":%zu,"
                      "\"work_psram\":%u,\"work_sram\":%u,\"min_int\":%u,\"min_psram\":%u,"
                      "\"free_int\":%u,\"free_psram\":%u}",
                      engine_slug(r.engine), r.variant.c_str(),
                      r.g2p_ms, r.synth_ms, r.ttfa_ms, r.total_ms,
                      r.audio_s, r.rtf, r.sample_rate,
                      (size_t)(r.audio_s * r.sample_rate + 0.5),
                      (unsigned)r.work_psram, (unsigned)r.work_sram,
                      (unsigned)r.min_int, (unsigned)r.min_psram,
                      (unsigned)r.free_int_after, (unsigned)r.free_psram_after);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_send(req, js, std::strlen(js));
    }

    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-TTS-Stats", stats_hdr);

    uint8_t hdr[44];
    write_wav_header(hdr, (uint32_t)r.pcm.size(), (uint32_t)r.sample_rate);
    esp_err_t err = httpd_resp_send_chunk(req, reinterpret_cast<const char *>(hdr), sizeof(hdr));
    if (err != ESP_OK) return err;

    const char *raw = reinterpret_cast<const char *>(r.pcm.data());
    size_t total_bytes = r.pcm.size() * sizeof(int16_t);
    size_t off = 0;
    while (off < total_bytes) {
        size_t chunk = std::min<size_t>(16384, total_bytes - off);
        err = httpd_resp_send_chunk(req, raw + off, (ssize_t)chunk);
        if (err != ESP_OK) return err;
        off += chunk;
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t h_wav(httpd_req_t *req) { return h_bench_or_wav(req, true); }
esp_err_t h_bench(httpd_req_t *req) { return h_bench_or_wav(req, false); }

}  // namespace

std::string net_ip() {
    std::lock_guard<std::mutex> lk(g_ip_mtx);
    return g_ip;
}

bool net_http_begin() {
    // Power Ethernet PHY via M5IOE1 gpio12 (L3B rail)
    auto &ioe = M5.getIOExpander(0);
    ioe.setHighImpedance(m5::M5IOE1_Class::gpio12, false);
    ioe.setDirection(m5::M5IOE1_Class::gpio12, true);
    ioe.digitalWrite(m5::M5IOE1_Class::gpio12, true);

    // Release IP101GRI RESET_N so PHY outputs 50 MHz RMII clock
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << PIN_PHY_RST;
    io.mode = GPIO_MODE_OUTPUT;
    if (gpio_config(&io) != ESP_OK) return false;
    gpio_set_level((gpio_num_t)PIN_PHY_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level((gpio_num_t)PIN_PHY_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    if (esp_netif_init() != ESP_OK) return false;
    esp_err_t ev_err = esp_event_loop_create_default();
    if (ev_err != ESP_OK && ev_err != ESP_ERR_INVALID_STATE) return false;

    esp_netif_config_t ncfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&ncfg);
    if (!netif) return false;

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac.smi_gpio.mdc_num = PIN_MDC;
    emac.smi_gpio.mdio_num = PIN_MDIO;
    emac.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac.clock_config.rmii.clock_gpio = (emac_rmii_clock_gpio_t)PIN_REF_CLK;
    emac.emac_dataif_gpio.rmii.tx_en_num = PIN_TX_EN;
    emac.emac_dataif_gpio.rmii.txd0_num = PIN_TXD0;
    emac.emac_dataif_gpio.rmii.txd1_num = PIN_TXD1;
    emac.emac_dataif_gpio.rmii.crs_dv_num = PIN_CRS_DV;
    emac.emac_dataif_gpio.rmii.rxd0_num = PIN_RXD0;
    emac.emac_dataif_gpio.rmii.rxd1_num = PIN_RXD1;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac, &mac_cfg);

    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr = ESP_ETH_PHY_ADDR_AUTO;
    phy_cfg.reset_gpio_num = -1;
    esp_eth_phy_t *phy = esp_eth_phy_new_ip101(&phy_cfg);

    esp_eth_config_t ecfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth = nullptr;
    if (!mac || !phy || esp_eth_driver_install(&ecfg, &eth) != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet driver install failed");
        return false;
    }
    esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_got_ip, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_LOST_IP, on_lost_ip, nullptr);
    if (esp_eth_start(eth) != ESP_OK) {
        ESP_LOGE(TAG, "esp_eth_start failed");
        return false;
    }

    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.stack_size = 6144;
    hcfg.max_open_sockets = 4;
    hcfg.lru_purge_enable = true;
    hcfg.recv_wait_timeout = 10;
    hcfg.send_wait_timeout = 30;
    httpd_handle_t srv = nullptr;
    if (httpd_start(&srv, &hcfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return false;
    }

    static const httpd_uri_t u_idx   = {"/",          HTTP_GET, h_index, nullptr};
    static const httpd_uri_t u_info  = {"/api/info",  HTTP_GET, h_info,  nullptr};
    static const httpd_uri_t u_wav   = {"/api/wav",   HTTP_GET, h_wav,   nullptr};
    static const httpd_uri_t u_bench = {"/api/bench", HTTP_GET, h_bench, nullptr};
    static const httpd_uri_t u_vol   = {"/api/vol",   HTTP_GET, h_vol,   nullptr};
    httpd_register_uri_handler(srv, &u_idx);
    httpd_register_uri_handler(srv, &u_info);
    httpd_register_uri_handler(srv, &u_wav);
    httpd_register_uri_handler(srv, &u_bench);
    httpd_register_uri_handler(srv, &u_vol);

    ESP_LOGI(TAG, "Ethernet + HTTP WAV server started (port 80)");
    return true;
}

}  // namespace corep4x

// SPDX-License-Identifier: Apache-2.0
// Dedicated M5Stack CoreP4X Ethernet LAN silent benchmark harness for
// Corvelis/chibi-tts-esp32 (ailog: Distilled / Fast / Full)
#include "tts.h"
#include "yomi.h"

#include <M5Unified.h>
#include <driver/gpio.h>
#include <esp_chip_info.h>
#include <esp_eth.h>
#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_partition.h>
#include <esp_psram.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <utility/M5IOE1_Class.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" const uint8_t chibi_weights[];
extern "C" const uint8_t chibi_weights_end[];
#if CHIBI_DISTILL
extern "C" const int8_t chibi_decoder[];
#endif

namespace {

const char *TAG = "corvelis_bench";

// CoreP4X Ethernet wiring (IP101GRI, PHY drives 50 MHz RMII clock)
constexpr int PIN_MDC = 31, PIN_MDIO = 36, PIN_REF_CLK = 32;
constexpr int PIN_CRS_DV = 28, PIN_RXD0 = 29, PIN_RXD1 = 30;
constexpr int PIN_TX_EN = 33, PIN_TXD0 = 41, PIN_TXD1 = 35;
constexpr int PIN_PHY_RST = 52;

constexpr size_t kYomiBinBytes = 6822264;
constexpr size_t kDecoderBinBytes = 375104;

std::mutex g_ip_mtx;
std::string g_ip = "-";

bool g_loaded = false;
double g_load_ms = 0.0;
size_t g_flash_bytes = 0;
size_t g_psram_bytes = 0;
size_t g_sram_bytes = 0;
const esp_partition_t *g_yomi_part = nullptr;

// 1 kHz background heap monitor matching main/tts_engines.cpp
struct HeapPeakMonitor {
    esp_timer_handle_t timer = nullptr;
    std::atomic<size_t> min_int{SIZE_MAX};
    std::atomic<size_t> min_psram{SIZE_MAX};

    static void cb(void *arg) {
        auto *self = static_cast<HeapPeakMonitor *>(arg);
        size_t fi = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        size_t fp = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        size_t prev = self->min_int.load(std::memory_order_relaxed);
        while (fi < prev && !self->min_int.compare_exchange_weak(prev, fi, std::memory_order_relaxed)) {}
        prev = self->min_psram.load(std::memory_order_relaxed);
        while (fp < prev && !self->min_psram.compare_exchange_weak(prev, fp, std::memory_order_relaxed)) {}
    }

    void start() {
        min_int.store(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), std::memory_order_relaxed);
        min_psram.store(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), std::memory_order_relaxed);
        esp_timer_create_args_t args{};
        args.callback = &HeapPeakMonitor::cb;
        args.arg = this;
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "heap_mon";
        if (esp_timer_create(&args, &timer) == ESP_OK) {
            esp_timer_start_periodic(timer, 1000);
        }
    }

    void stop() {
        cb(this);
        if (timer) {
            esp_timer_stop(timer);
            esp_timer_delete(timer);
            timer = nullptr;
        }
    }
};

struct SynthOut {
    bool ok = false;
    std::string variant;
    std::string error;
    std::string phones;
    double g2p_ms = 0;
    double synth_ms = 0;
    double ttfa_ms = 0;
    double total_ms = 0;
    double encoder_ms = 0;
    double prosody_ms = 0;
    double acoustic_ms = 0;
    double vocoder_ms = 0;
    double audio_s = 0;
    double rtf = 0;
    int sr = chibi::Rate;
    size_t samples = 0;
    size_t work_psram = 0;
    size_t work_sram = 0;
    size_t min_int = 0;
    size_t min_psram = 0;
    size_t free_int = 0;
    size_t free_psram = 0;
    std::vector<int16_t> pcm;
};

struct Job {
    std::string variant;
    std::string text;
    bool keep_pcm = false;
    SynthOut *out = nullptr;
    SemaphoreHandle_t done = nullptr;
};

QueueHandle_t g_job_q = nullptr;

void draw_status() {
    std::string ip;
    {
        std::lock_guard<std::mutex> lk(g_ip_mtx);
        ip = g_ip;
    }
    auto &lcd = M5.Display;
    lcd.fillScreen(0x0f172aU);
    lcd.setTextColor(0xf8fafcU, 0x0f172aU);
    lcd.setTextDatum(middle_center);
    lcd.setTextSize(2);
    lcd.drawString("chibi-tts-esp32@Corvelis", 240, 140);
    lcd.drawString("LAN Silent Benchmark", 240, 180);
    char line[128];
    std::snprintf(line, sizeof(line), "Voice: %s  Ready: %s", CHIBI_VOICE, g_loaded ? "OK" : "INIT");
    lcd.drawString(line, 240, 230);
    std::snprintf(line, sizeof(line), "LAN: http://%s/", ip.c_str());
    lcd.setTextColor(0x38bdf8U, 0x0f172aU);
    lcd.drawString(line, 240, 280);
    std::snprintf(line, sizeof(line), "PSRAM: %.2f MB  SRAM: %.1f KB",
                  g_psram_bytes / (1024.0 * 1024.0), g_sram_bytes / 1024.0);
    lcd.setTextColor(0x94a3b8U, 0x0f172aU);
    lcd.drawString(line, 240, 330);
}

void set_ip(const std::string &ip) {
    {
        std::lock_guard<std::mutex> lk(g_ip_mtx);
        g_ip = ip;
    }
    draw_status();
}

std::string get_ip() {
    std::lock_guard<std::mutex> lk(g_ip_mtx);
    return g_ip;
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

void worker_task(void *) {
    for (;;) {
        Job *job = nullptr;
        if (xQueueReceive(g_job_q, &job, portMAX_DELAY) != pdTRUE || !job) continue;
        auto &o = *job->out;
        o = SynthOut{};
        o.variant = job->variant;

        if (!g_loaded) {
            o.error = "corvelis not loaded";
            xSemaphoreGive(job->done);
            continue;
        }

        bool fast = true;
        bool distilled = false;
        if (job->variant == "distill" || job->variant == "distilled") {
            fast = true;
            distilled = true;
        } else if (job->variant == "fast") {
            fast = true;
            distilled = false;
        } else if (job->variant == "full") {
            fast = false;
            distilled = false;
        } else {
            o.error = "unknown variant (use distill, fast, full)";
            xSemaphoreGive(job->done);
            continue;
        }

        size_t psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        size_t sram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        HeapPeakMonitor mon;
        mon.start();

        int64_t t0 = esp_timer_get_time();
        chibi::yomi::Reading reading{};
        bool direct = (job->text.size() >= 2 && job->text[0] == 'S' && job->text[1] == ' ');
        bool yomi_ok = direct || chibi::yomi::read(job->text.c_str(), reading, distilled);
        int64_t t1 = esp_timer_get_time();

        chibi::Result r{};
        if (yomi_ok) {
            r = chibi::speak(direct ? job->text.c_str() : reading.phones, fast, distilled);
        }
        int64_t t2 = esp_timer_get_time();

        mon.stop();

        if (!yomi_ok) {
            o.error = "yomi::read failed";
        } else if (r.samples <= 0 || !r.pcm) {
            o.error = "chibi::speak returned 0 samples";
        } else {
            o.ok = true;
            o.phones = direct ? job->text : std::string(reading.phones);
            o.g2p_ms = (t1 - t0) / 1000.0;
            o.synth_ms = (t2 - t1) / 1000.0;
            o.total_ms = (t2 - t0) / 1000.0;
            o.ttfa_ms = o.total_ms;  // batch (non-streaming) synthesis
            o.encoder_ms = r.encoder / 1000.0;
            o.prosody_ms = r.prosody / 1000.0;
            o.acoustic_ms = r.acoustic / 1000.0;
            o.vocoder_ms = r.vocoder / 1000.0;
            o.samples = static_cast<size_t>(r.samples);
            o.audio_s = static_cast<double>(r.samples) / static_cast<double>(chibi::Rate);
            o.rtf = (o.audio_s > 0.0) ? (o.total_ms / 1000.0 / o.audio_s) : 0.0;
            if (job->keep_pcm) {
                o.pcm.assign(r.pcm, r.pcm + r.samples);
            }
        }

        size_t min_psram = mon.min_psram.load();
        size_t min_int = mon.min_int.load();
        o.min_psram = min_psram;
        o.min_int = min_int;
        o.work_psram = (psram_before > min_psram) ? (psram_before - min_psram) : 0;
        o.work_sram = (sram_before > min_int) ? (sram_before - min_int) : 0;
        o.free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        o.free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

        ESP_LOGI(TAG, "[corvelis/%s] total=%.1fms (yomi=%.1f synth=%.1f enc=%.1f pros=%.1f aco=%.1f voc=%.1f) audio=%.2fs RTF=%.4f",
                 o.variant.c_str(), o.total_ms, o.g2p_ms, o.synth_ms,
                 o.encoder_ms, o.prosody_ms, o.acoustic_ms, o.vocoder_ms, o.audio_s, o.rtf);

        xSemaphoreGive(job->done);
    }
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
                out.push_back(static_cast<char>((hi << 4) | lo));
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

void write_wav_header(uint8_t hdr[44], uint32_t num_samples, uint32_t sample_rate) {
    uint32_t data_bytes = num_samples * 2u;
    uint32_t riff_size = 36u + data_bytes;
    uint32_t byte_rate = sample_rate * 2u;
    std::memcpy(hdr + 0, "RIFF", 4);
    std::memcpy(hdr + 4, &riff_size, 4);
    std::memcpy(hdr + 8, "WAVEfmt ", 8);
    uint32_t fmt_sz = 16;
    uint16_t audio_fmt = 1, channels = 1, block_align = 2, bits = 16;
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

bool run_sync(const std::string &variant, const std::string &text, bool keep_pcm, SynthOut &out) {
    if (!g_job_q || !g_loaded) {
        out.error = "corvelis not ready";
        return false;
    }
    SemaphoreHandle_t sem = xSemaphoreCreateBinary();
    if (!sem) {
        out.error = "sem alloc failed";
        return false;
    }
    auto *job = new Job{variant, text, keep_pcm, &out, sem};
    if (xQueueSend(g_job_q, &job, pdMS_TO_TICKS(5000)) != pdTRUE) {
        delete job;
        vSemaphoreDelete(sem);
        out.error = "queue busy";
        return false;
    }
    BaseType_t got = xSemaphoreTake(sem, pdMS_TO_TICKS(180000));
    vSemaphoreDelete(sem);
    delete job;
    if (got != pdTRUE) {
        out.error = "timeout";
        return false;
    }
    return out.ok;
}

esp_err_t h_info(httpd_req_t *req) {
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    std::string ip = get_ip();
    char buf[768];
    std::snprintf(buf, sizeof(buf),
                  "{\"cores\":%d,\"rev\":%d,\"psram\":%u,\"ip\":\"%s\",\"voice\":\"%s\","
                  "\"free_int\":%u,\"largest_int\":%u,\"free_psram\":%u,"
                  "\"engines\":{\"corvelis\":{\"loaded\":%d,\"load_ms\":%.1f,\"flash\":%u,"
                  "\"psram\":%u,\"sram\":%u,\"variants\":[\"distill\",\"fast\",\"full\"]}}}",
                  ci.cores, ci.revision, (unsigned)esp_psram_get_size(), ip.c_str(), CHIBI_VOICE,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  g_loaded ? 1 : 0, g_load_ms, (unsigned)g_flash_bytes,
                  (unsigned)g_psram_bytes, (unsigned)g_sram_bytes);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, std::strlen(buf));
}

esp_err_t h_bench_or_wav(httpd_req_t *req, bool want_wav) {
    std::string q = read_query_string(req);
    std::string var_s = "distill", text = "今日はとてもいい天気ですね。";
    get_query_param(q, "variant", var_s);
    get_query_param(q, "text", text);

    SynthOut r;
    if (!run_sync(var_s, text, want_wav, r)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        std::string msg = "error: " + r.error;
        return httpd_resp_send(req, msg.c_str(), msg.size());
    }

    char stats_hdr[512];
    std::snprintf(stats_hdr, sizeof(stats_hdr),
                  "engine=corvelis variant=%s g2p_ms=%.2f synth_ms=%.2f ttfa_ms=%.2f total_ms=%.2f "
                  "encoder_ms=%.2f prosody_ms=%.2f acoustic_ms=%.2f vocoder_ms=%.2f "
                  "audio_s=%.3f rtf=%.4f sr=%d samples=%zu work_psram=%u work_sram=%u "
                  "min_int=%u min_psram=%u free_int=%u free_psram=%u",
                  r.variant.c_str(), r.g2p_ms, r.synth_ms, r.ttfa_ms, r.total_ms,
                  r.encoder_ms, r.prosody_ms, r.acoustic_ms, r.vocoder_ms,
                  r.audio_s, r.rtf, r.sr, r.samples,
                  (unsigned)r.work_psram, (unsigned)r.work_sram,
                  (unsigned)r.min_int, (unsigned)r.min_psram,
                  (unsigned)r.free_int, (unsigned)r.free_psram);

    if (!want_wav) {
        char js[768];
        std::snprintf(js, sizeof(js),
                      "{\"ok\":true,\"engine\":\"corvelis\",\"variant\":\"%s\",\"g2p_ms\":%.2f,\"synth_ms\":%.2f,"
                      "\"ttfa_ms\":%.2f,\"total_ms\":%.2f,\"encoder_ms\":%.2f,\"prosody_ms\":%.2f,"
                      "\"acoustic_ms\":%.2f,\"vocoder_ms\":%.2f,\"audio_s\":%.3f,\"rtf\":%.4f,\"sr\":%d,\"samples\":%zu,"
                      "\"work_psram\":%u,\"work_sram\":%u,\"min_int\":%u,\"min_psram\":%u,"
                      "\"free_int\":%u,\"free_psram\":%u}",
                      r.variant.c_str(), r.g2p_ms, r.synth_ms, r.ttfa_ms, r.total_ms,
                      r.encoder_ms, r.prosody_ms, r.acoustic_ms, r.vocoder_ms,
                      r.audio_s, r.rtf, r.sr, r.samples,
                      (unsigned)r.work_psram, (unsigned)r.work_sram,
                      (unsigned)r.min_int, (unsigned)r.min_psram,
                      (unsigned)r.free_int, (unsigned)r.free_psram);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_send(req, js, std::strlen(js));
    }

    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-TTS-Stats", stats_hdr);

    uint8_t hdr[44];
    write_wav_header(hdr, static_cast<uint32_t>(r.pcm.size()), static_cast<uint32_t>(r.sr));
    esp_err_t err = httpd_resp_send_chunk(req, reinterpret_cast<const char *>(hdr), sizeof(hdr));
    if (err != ESP_OK) return err;

    const char *raw = reinterpret_cast<const char *>(r.pcm.data());
    size_t total_bytes = r.pcm.size() * sizeof(int16_t);
    size_t off = 0;
    while (off < total_bytes) {
        size_t chunk = std::min<size_t>(16384, total_bytes - off);
        err = httpd_resp_send_chunk(req, raw + off, static_cast<ssize_t>(chunk));
        if (err != ESP_OK) return err;
        off += chunk;
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t h_bench(httpd_req_t *req) { return h_bench_or_wav(req, false); }
esp_err_t h_wav(httpd_req_t *req) { return h_bench_or_wav(req, true); }

bool net_http_begin() {
    auto &ioe = M5.getIOExpander(0);
    ioe.setHighImpedance(m5::M5IOE1_Class::gpio12, false);
    ioe.setDirection(m5::M5IOE1_Class::gpio12, true);
    ioe.digitalWrite(m5::M5IOE1_Class::gpio12, true);

    gpio_config_t io{};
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
    if (!mac || !phy || esp_eth_driver_install(&ecfg, &eth) != ESP_OK) return false;
    esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_got_ip, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_LOST_IP, on_lost_ip, nullptr);
    if (esp_eth_start(eth) != ESP_OK) return false;

    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.stack_size = 6144;
    hcfg.max_open_sockets = 4;
    hcfg.lru_purge_enable = true;
    hcfg.recv_wait_timeout = 10;
    hcfg.send_wait_timeout = 30;
    httpd_handle_t srv = nullptr;
    if (httpd_start(&srv, &hcfg) != ESP_OK) return false;

    static const httpd_uri_t u_info  = {"/api/info",  HTTP_GET, h_info,  nullptr};
    static const httpd_uri_t u_bench = {"/api/bench", HTTP_GET, h_bench, nullptr};
    static const httpd_uri_t u_wav   = {"/api/wav",   HTTP_GET, h_wav,   nullptr};
    httpd_register_uri_handler(srv, &u_info);
    httpd_register_uri_handler(srv, &u_bench);
    httpd_register_uri_handler(srv, &u_wav);
    return true;
}

}  // namespace

extern "C" void app_main() {
    auto cfg = M5.config();
    cfg.internal_mic = false;
    cfg.internal_spk = false;  // 100% silent benchmark
    cfg.output_power = false;
    M5.begin(cfg);
    M5.Display.setBrightness(96);
    draw_status();

    g_job_q = xQueueCreate(2, sizeof(Job *));

    ESP_LOGI(TAG, "Starting Ethernet + HTTP server...");
    bool net_ok = net_http_begin();
    ESP_LOGI(TAG, "Ethernet init: %s (free_int=%u largest_int=%u free_psram=%u)",
             net_ok ? "OK" : "FAIL",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    g_yomi_part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x42), "corvelis_yomi");
    if (!g_yomi_part) {
        ESP_LOGE(TAG, "corvelis_yomi partition not found!");
        return;
    }

    size_t psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t sram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    int64_t t0 = esp_timer_get_time();

    bool ok_tts = chibi::init(chibi_weights);
    bool ok_yomi = ok_tts && chibi::yomi::init([](int offset, void *dst, int bytes) -> bool {
        if (!g_yomi_part || offset < 0 || bytes <= 0) return false;
        return esp_partition_read(g_yomi_part, static_cast<size_t>(offset), dst, static_cast<size_t>(bytes)) == ESP_OK;
    });

    int64_t t1 = esp_timer_get_time();
    size_t psram_after = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t sram_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);

    g_loaded = ok_tts && ok_yomi;
    g_load_ms = (t1 - t0) / 1000.0;
    g_flash_bytes = static_cast<size_t>(chibi_weights_end - chibi_weights) + kDecoderBinBytes + kYomiBinBytes;
    g_psram_bytes = (psram_before > psram_after) ? (psram_before - psram_after) : 0;
    g_sram_bytes = (sram_before > sram_after) ? (sram_before - sram_after) : 0;

    ESP_LOGI(TAG, "corvelis init: tts=%d yomi=%d load=%.1fms flash=%uKB psram=%uKB sram=%uKB (free_int=%u free_psram=%u)",
             ok_tts ? 1 : 0, ok_yomi ? 1 : 0, g_load_ms,
             (unsigned)(g_flash_bytes / 1024), (unsigned)(g_psram_bytes / 1024), (unsigned)(g_sram_bytes / 1024),
             (unsigned)sram_after, (unsigned)psram_after);

    draw_status();
    // Run synthesis jobs directly on app_main (Core 0, 28KB stack) to save internal SRAM
    worker_task(nullptr);
}

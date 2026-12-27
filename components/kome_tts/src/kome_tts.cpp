// SPDX-License-Identifier: Apache-2.0
// kome-tts C++17 port for ESP32-P4 (based on satoru-net/kome-tts ios/engine/src/voice.rs & lib.rs)
#include "kome_tts.h"

#include "chibi/chibi.h"
#include "chibi/kernels.h"
#include "mame_tts.h"

#include <esp_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string_view>

namespace kome {
namespace {

constexpr float PI_F = 3.14159265358979323846f;
constexpr float LN2_F = 0.69314718055994530942f;
constexpr float MID_MIO = 0.778f;  // MID[1] = mio

inline float fp16_to_f32(uint16_t h) {
    uint32_t sign = (uint32_t)(h >> 15) << 31;
    uint32_t exp = (h >> 10) & 31u;
    uint32_t mant = h & 1023u;
    uint32_t bits;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            float v = std::ldexp((float)mant, -24);
            return sign ? -v : v;
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

inline uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

inline uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Minimal JSON scanner for kome-tts binary model header
struct JsonScan {
    const char *p;
    const char *end;

    void ws() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    }
    bool eat(char c) {
        ws();
        if (p < end && *p == c) { p++; return true; }
        return false;
    }
    bool peek(char c) {
        ws();
        return p < end && *p == c;
    }
    bool string(std::string &out) {
        ws();
        if (p >= end || *p != '"') return false;
        p++;
        out.clear();
        while (p < end && *p != '"') {
            if (*p == '\\' && p + 1 < end) p++;
            out.push_back(*p++);
        }
        if (p >= end || *p != '"') return false;
        p++;
        return true;
    }
    bool number(double &out) {
        ws();
        if (p >= end) return false;
        char *next = nullptr;
        out = std::strtod(p, &next);
        if (next == p || next > end) return false;
        p = next;
        return true;
    }
    bool skip_value() {
        ws();
        if (p >= end) return false;
        if (*p == '"') {
            std::string tmp;
            return string(tmp);
        }
        if (*p == '{') {
            p++;
            while (!eat('}')) {
                std::string k;
                if (!string(k) || !eat(':') || !skip_value()) return false;
                eat(',');
            }
            return true;
        }
        if (*p == '[') {
            p++;
            while (!eat(']')) {
                if (!skip_value()) return false;
                eat(',');
            }
            return true;
        }
        if (std::strncmp(p, "true", 4) == 0) { p += 4; return true; }
        if (std::strncmp(p, "false", 5) == 0) { p += 5; return true; }
        if (std::strncmp(p, "null", 4) == 0) { p += 4; return true; }
        double num;
        return number(num);
    }
};

// RMSNorm in-place across rows of length d
void rms_norm_inplace(float *x, int rows, int d) {
    const float inv_d = 1.0f / (float)d;
    for (int r = 0; r < rows; r++) {
        float *row = x + (size_t)r * d;
        float ss = 0.0f;
        for (int j = 0; j < d; j++) ss += row[j] * row[j];
        float s = 1.0f / std::sqrt(ss * inv_d + 1.2e-7f);
        for (int j = 0; j < d; j++) row[j] *= s;
    }
}

// Fast (n, k) x (k, m) matrix multiply (4-row unrolled, sparse-skip for ReLU outputs)
void matmul_f32(const float *__restrict a, int n, int k,
                const float *__restrict b, int m,
                float *__restrict out) {
    std::memset(out, 0, (size_t)n * m * sizeof(float));
    for (int i = 0; i < n; i++) {
        const float *x = a + (size_t)i * k;
        float *y = out + (size_t)i * m;
        int j = 0;
        for (; j + 4 <= k; j += 4) {
            const float p = x[j], q = x[j + 1], r = x[j + 2], s = x[j + 3];
            if (p != 0.0f || q != 0.0f || r != 0.0f || s != 0.0f) {
                const float *b0 = b + (size_t)j * m;
                const float *b1 = b0 + m;
                const float *b2 = b1 + m;
                const float *b3 = b2 + m;
                for (int c = 0; c < m; c++) {
                    y[c] += p * b0[c] + q * b1[c] + r * b2[c] + s * b3[c];
                }
            }
        }
        for (; j < k; j++) {
            const float xj = x[j];
            if (xj != 0.0f) {
                const float *bj = b + (size_t)j * m;
                for (int c = 0; c < m; c++) y[c] += xj * bj[c];
            }
        }
    }
}

// kome-tts level() normalizer: -18 dB RMS with 5 ms lookahead soft limiter
void level_pcm(std::vector<float> &pcm) {
    if (pcm.size() < 480) return;
    constexpr float TARGET_DB = -18.0f;
    constexpr float TOP = 0.97f;
    constexpr size_t AHEAD = 120;

    std::vector<float> db;
    db.reserve(pcm.size() / 480);
    float top_db = -100.0f;
    for (size_t i = 0; i + 480 <= pcm.size(); i += 480) {
        float ss = 0.0f;
        for (size_t k = 0; k < 480; k++) ss += pcm[i + k] * pcm[i + k];
        float v = 10.0f * std::log10(ss / 480.0f + 1e-10f);
        if (v > top_db) top_db = v;
        db.push_back(v);
    }
    double sum_on = 0.0;
    size_t cnt_on = 0;
    for (float v : db) {
        if (v > top_db - 25.0f) {
            sum_on += v;
            cnt_on++;
        }
    }
    float mean_db = (float)(sum_on / (double)std::max<size_t>(cnt_on, 1));
    float gain = std::pow(10.0f, (TARGET_DB - mean_db) / 20.0f);
    gain = std::max(0.5f, std::min(2.5f, gain));

    const size_t n = pcm.size();
    std::vector<float> need(n);
    for (size_t i = 0; i < n; i++) {
        float denom = std::max(std::fabs(pcm[i]) * gain, TOP);
        need[i] = std::min(1.0f, TOP / denom);
    }

    std::vector<float> hold(n, 1.0f);
    std::deque<size_t> line;
    float now = 1.0f;
    for (size_t i = 0; i < n + AHEAD; i++) {
        if (i < n) {
            while (!line.empty() && need[line.back()] >= need[i]) line.pop_back();
            line.push_back(i);
        }
        if (i < AHEAD) continue;
        size_t at = i - AHEAD;
        while (!line.empty() && line.front() < at) line.pop_front();
        float low = line.empty() ? 1.0f : need[line.front()];
        now = std::min(low, now + (1.0f - now) * 0.0015f);
        hold[at] = now;
    }

    double sum = (double)AHEAD;
    for (size_t i = 0; i < n; i++) {
        sum += (double)hold[i] - (i >= AHEAD ? (double)hold[i - AHEAD] : 1.0);
        float g = gain * (float)(sum / (double)AHEAD);
        float v = pcm[i] * g;
        pcm[i] = std::max(-0.99f, std::min(0.99f, v));
    }
}

bool ends_with(std::string_view s, std::string_view suf) {
    return s.size() >= suf.size() && s.substr(s.size() - suf.size()) == suf;
}

size_t utf8_char_count(std::string_view s) {
    size_t c = 0;
    for (unsigned char ch : s) {
        if ((ch & 0xC0u) != 0x80u) c++;
    }
    return c;
}

}  // namespace

std::string apply_polite(const std::string &reading) {
    static const char *const TAILS[] = {
        "", "カ", "ガ", "ネ", "ヨ", "ヨネ", "カネ", "カラ", "ノデ", "ケド", "ケレド", "ト", "シ"
    };
    struct Rule {
        const char *before;
        const char *after[3];
        int n_after;
        size_t lead;
    };
    static const Rule RULES[] = {
        {"マショ", {"ウ", nullptr, nullptr}, 1, 2},
        {"マセ", {"ン", "ンデシタ", nullptr}, 2, 2},
        {"マ", {"ス", "シタ", "シテ"}, 3, 2},
    };

    std::string out;
    out.reserve(reading.size() + 16);
    size_t pos = 0;
    while (pos < reading.size()) {
        size_t sep = reading.find_first_of("/_", pos);
        size_t end = (sep == std::string::npos) ? reading.size() : sep;
        std::string_view body(reading.data() + pos, end - pos);
        char mark = (sep == std::string::npos) ? '\0' : reading[sep];

        bool done = false;
        if (body.find('\'') == std::string_view::npos) {
            for (const auto &r : RULES) {
                size_t best = std::string::npos;
                for (int ai = 0; ai < r.n_after; ai++) {
                    for (const char *tail : TAILS) {
                        std::string pat = std::string(r.before) + r.after[ai] + tail;
                        if (ends_with(body, pat)) {
                            size_t head_len = body.size() - pat.size();
                            size_t at = head_len + std::strlen(r.before);
                            if (utf8_char_count(body.substr(0, head_len)) >= r.lead) {
                                if (best == std::string::npos || at < best) best = at;
                            }
                        }
                    }
                }
                if (best != std::string::npos) {
                    out.append(body.data(), best);
                    out.push_back('\'');
                    out.append(body.data() + best, body.size() - best);
                    done = true;
                    break;
                }
            }
        }
        if (!done) out.append(body.data(), body.size());
        if (mark) out.push_back(mark);
        pos = (sep == std::string::npos) ? reading.size() : (sep + 1);
    }
    return out;
}

Q8Mat::~Q8Mat() {
    if (w_pack) chibi::free_aligned(w_pack);
    if (w_scale) chibi::free_aligned(w_scale);
    if (w_row_sum) chibi::free_aligned(w_row_sum);
}

Q8Mat::Q8Mat(Q8Mat &&o) noexcept
    : K(o.K), K_pad(o.K_pad), N(o.N), N_pad(o.N_pad),
      w_pack(o.w_pack), w_scale(o.w_scale), w_row_sum(o.w_row_sum), bytes(o.bytes) {
    o.w_pack = nullptr; o.w_scale = nullptr; o.w_row_sum = nullptr; o.bytes = 0;
}

Q8Mat &Q8Mat::operator=(Q8Mat &&o) noexcept {
    if (this != &o) {
        if (w_pack) chibi::free_aligned(w_pack);
        if (w_scale) chibi::free_aligned(w_scale);
        if (w_row_sum) chibi::free_aligned(w_row_sum);
        K = o.K; K_pad = o.K_pad; N = o.N; N_pad = o.N_pad;
        w_pack = o.w_pack; w_scale = o.w_scale; w_row_sum = o.w_row_sum; bytes = o.bytes;
        o.w_pack = nullptr; o.w_scale = nullptr; o.w_row_sum = nullptr; o.bytes = 0;
    }
    return *this;
}

void Voice::pack_q8_matrix(const std::string &name, int K, int M) {
    auto it = w_.find(name);
    if (it == w_.end()) return;
    const float *B = it->second.data();  // [K, M]
    Q8Mat qm;
    qm.K = K;
    qm.N = M;
    qm.K_pad = (K + 15) & ~15;
    qm.N_pad = (M + 15) & ~15;

    const size_t pack_bytes = (size_t)qm.N_pad * qm.K_pad;
    qm.w_pack = static_cast<int8_t *>(chibi::alloc_aligned(pack_bytes, false));
    qm.w_scale = static_cast<float *>(chibi::alloc_aligned((size_t)qm.N_pad * sizeof(float), false));
    qm.w_row_sum = static_cast<float *>(chibi::alloc_aligned((size_t)qm.N_pad * sizeof(float), false));
    std::memset(qm.w_pack, 0, pack_bytes);
    std::memset(qm.w_scale, 0, (size_t)qm.N_pad * sizeof(float));
    std::memset(qm.w_row_sum, 0, (size_t)qm.N_pad * sizeof(float));

    const size_t block_bytes = (size_t)qm.K_pad * 16;
    for (int n = 0; n < M; n++) {
        float ma = 0.0f;
        for (int k = 0; k < K; k++) {
            float a = std::fabs(B[(size_t)k * M + n]);
            if (a > ma) ma = a;
        }
        float sc = (ma > 1e-12f) ? (ma / 127.0f) : 1.0f;
        float inv = (ma > 1e-12f) ? (127.0f / ma) : 0.0f;
        qm.w_scale[n] = sc;

        int nb = n >> 4;
        int nl = n & 15;
        int8_t *blk = qm.w_pack + (size_t)nb * block_bytes;
        double rsum = 0.0;
        for (int k = 0; k < K; k++) {
            int v = (int)std::lrintf(B[(size_t)k * M + n] * inv);
            int8_t qv = (int8_t)(v > 127 ? 127 : (v < -127 ? -127 : v));
            blk[(size_t)k * 16 + nl] = qv;
            rsum += (double)qv * (double)sc;
        }
        qm.w_row_sum[n] = (float)rsum;
    }
    qm.bytes = pack_bytes + 2u * (size_t)qm.N_pad * sizeof(float);
    ram_bytes_q8_ += qm.bytes;
    q8_.emplace(name, std::move(qm));
}

bool Voice::open(const uint8_t *data, size_t size, std::string *err) {
    ready_ = false;
    w_.clear();
    q8_.clear();
    ram_bytes_fp32_ = 0;
    ram_bytes_q8_ = 0;

    if (!data || size < 4) {
        if (err) *err = "kome voice buffer too small";
        return false;
    }
    uint32_t hdr_len = read_u32_le(data);
    if (4u + hdr_len > size) {
        if (err) *err = "kome voice header out of bounds";
        return false;
    }

    struct TensorDesc {
        std::string name;
        std::vector<size_t> shape;
        int bits = 0;
        int axis = 0;
    };
    std::vector<TensorDesc> descs;
    double cfg_d = 0, cfg_ex = 0, cfg_eb = 0, cfg_el = 0, cfg_db = 0, cfg_dl = 0;

    JsonScan js{reinterpret_cast<const char *>(data + 4),
                reinterpret_cast<const char *>(data + 4 + hdr_len)};
    if (!js.eat('{')) {
        if (err) *err = "kome json invalid";
        return false;
    }
    while (!js.eat('}')) {
        std::string key;
        if (!js.string(key) || !js.eat(':')) {
            if (err) *err = "kome json key error";
            return false;
        }
        if (key == "cfg") {
            if (!js.eat('{')) return false;
            while (!js.eat('}')) {
                std::string ck;
                double cv = 0;
                if (!js.string(ck) || !js.eat(':') || !js.number(cv)) return false;
                if (ck == "d") cfg_d = cv;
                else if (ck == "ex") cfg_ex = cv;
                else if (ck == "eb") cfg_eb = cv;
                else if (ck == "el") cfg_el = cv;
                else if (ck == "db") cfg_db = cv;
                else if (ck == "dl") cfg_dl = cv;
                js.eat(',');
            }
        } else if (key == "t") {
            if (!js.eat('[')) return false;
            while (!js.eat(']')) {
                TensorDesc td;
                double bits_d = 0, ax_d = 0;
                if (!js.eat('[') || !js.string(td.name) || !js.eat(',') || !js.eat('[')) return false;
                while (!js.eat(']')) {
                    double dim_d = 0;
                    if (!js.number(dim_d)) return false;
                    td.shape.push_back((size_t)dim_d);
                    js.eat(',');
                }
                if (!js.eat(',') || !js.number(bits_d) || !js.eat(',') || !js.number(ax_d) || !js.eat(']'))
                    return false;
                td.bits = (int)bits_d;
                td.axis = (int)ax_d;
                descs.push_back(std::move(td));
                js.eat(',');
            }
        } else {
            if (!js.skip_value()) return false;
        }
        js.eat(',');
    }

    size_t at = 4u + hdr_len;
    for (const auto &td : descs) {
        size_t total = 1;
        for (size_t s : td.shape) total *= s;
        PsramFloatVec vals(total);

        if (td.bits == 16) {
            if (at + 2 * total > size) {
                if (err) *err = "kome fp16 truncated";
                return false;
            }
            for (size_t i = 0; i < total; i++) {
                vals[i] = fp16_to_f32(read_u16_le(data + at + 2 * i));
            }
            at += 2 * total;
        } else {
            if (td.axis < 0 || (size_t)td.axis >= td.shape.size() || td.shape[td.axis] == 0) {
                if (err) *err = "kome bad axis";
                return false;
            }
            size_t ns = total / td.shape[td.axis];
            size_t per = 1;
            for (size_t k = 1; k < td.shape.size(); k++) per *= td.shape[k];
            if (at + 2 * ns > size) {
                if (err) *err = "kome scales truncated";
                return false;
            }
            std::vector<float> scales(ns);
            for (size_t i = 0; i < ns; i++) scales[i] = fp16_to_f32(read_u16_le(data + at + 2 * i));
            at += 2 * ns;

            size_t raw_bytes = (total * (size_t)td.bits + 7u) / 8u;
            if (at + raw_bytes > size) {
                if (err) *err = "kome packed weights truncated";
                return false;
            }
            const uint8_t *raw = data + at;
            at += raw_bytes;

            const uint32_t mask = (1u << td.bits) - 1u;
            const float half_m = (float)mask * 0.5f;
            for (size_t i = 0; i < total; i++) {
                size_t p = i * (size_t)td.bits;
                size_t byte_idx = p >> 3;
                uint32_t word = (uint32_t)raw[byte_idx] |
                                ((byte_idx + 1 < raw_bytes ? (uint32_t)raw[byte_idx + 1] : 0u) << 8);
                uint32_t code = (word >> (p & 7u)) & mask;
                float sc = scales[td.axis > 0 ? (i / per) : (i % ns)];
                vals[i] = ((float)code - half_m) * sc;
            }
        }

        // Pre-transpose dw tensors from [d, 1, 7] or [d, 7] -> [7, d] for contiguous inner loop
        if (td.name.find(".dw.") != std::string::npos && td.shape.size() >= 2 && td.shape.back() == 7) {
            size_t d_dim = td.shape[0];
            PsramFloatVec turned(7 * d_dim);
            for (size_t k = 0; k < 7; k++) {
                for (size_t c = 0; c < d_dim; c++) {
                    turned[k * d_dim + c] = vals[c * 7 + k];
                }
            }
            vals = std::move(turned);
        }

        ram_bytes_fp32_ += vals.size() * sizeof(float);
        w_.emplace(td.name, std::move(vals));
    }

    d_ = (int)cfg_d;
    ex_ = (int)std::lrint(cfg_d * cfg_ex);
    enc_blocks_ = (int)cfg_eb;
    enc_loops_ = (int)cfg_el;
    dec_blocks_ = (int)cfg_db;
    dec_loops_ = (int)cfg_dl;

    static const char *const REQUIRED[] = {
        "tok", "pit", "v1", "v2", "pos", "dur", "durb", "out", "outb",
        "mean", "std", "enc.g", "enc.b", "dec.g", "dec.b"
    };
    for (const char *k : REQUIRED) {
        if (w_.find(k) == w_.end()) {
            if (err) *err = std::string("kome missing tensor: ") + k;
            return false;
        }
    }

    // Build Q8 packed weights (16-col PIE layout) for lossless 3-bit -> Q8 + ESP32-P4 PIE SIMD
    for (int b = 0; b < enc_blocks_; b++) {
        pack_q8_matrix("enc.w1." + std::to_string(b), d_, ex_);
        pack_q8_matrix("enc.w2." + std::to_string(b), ex_, d_);
    }
    for (int b = 0; b < dec_blocks_; b++) {
        pack_q8_matrix("dec.w1." + std::to_string(b), d_, ex_);
        pack_q8_matrix("dec.w2." + std::to_string(b), ex_, d_);
    }
    pack_q8_matrix("out", d_, OUT_DIM);

    ready_ = true;
    return true;
}

void Voice::flow_fp32(const char *name, int blocks, int loops, std::vector<float> &h, int n) const {
    const int d = d_;
    const auto &g = weight(std::string(name) + ".g");
    const auto &c = weight(std::string(name) + ".b");

    std::vector<float> r((size_t)n * d);
    std::vector<float> y((size_t)n * d);
    std::vector<float> a((size_t)n * ex_);
    std::vector<float> delta((size_t)n * d);

    const int steps = blocks * loops;
    for (int t = 0; t < steps; t++) {
        const int b = t % blocks;
        const int far = 1 << ((t / blocks) % 3);

        std::memcpy(r.data(), h.data(), (size_t)n * d * sizeof(float));
        rms_norm_inplace(r.data(), n, d);
        const float *gt = g.data() + (size_t)t * d;
        const float *ct = c.data() + (size_t)t * d;
        for (int i = 0; i < n; i++) {
            float *row = r.data() + (size_t)i * d;
            for (int j = 0; j < d; j++) row[j] = row[j] * gt[j] + ct[j];
        }

        const auto &dw = weight(std::string(name) + ".dw." + std::to_string(b));
        std::memset(y.data(), 0, (size_t)n * d * sizeof(float));
        for (int i = 0; i < n; i++) {
            float *to = y.data() + (size_t)i * d;
            for (int k = 0; k < 7; k++) {
                int s = i + (k - 3) * far;
                if (s < 0 || s >= n) continue;
                const float *src = r.data() + (size_t)s * d;
                const float *wk = dw.data() + (size_t)k * d;
                for (int j = 0; j < d; j++) to[j] += src[j] * wk[j];
            }
        }

        const auto &w1 = weight(std::string(name) + ".w1." + std::to_string(b));
        const auto &w2 = weight(std::string(name) + ".w2." + std::to_string(b));
        matmul_f32(y.data(), n, d, w1.data(), ex_, a.data());
        for (float &v : a) if (v < 0.0f) v = 0.0f;
        matmul_f32(a.data(), n, ex_, w2.data(), d, delta.data());
        for (size_t i = 0; i < h.size(); i++) h[i] += delta[i];
    }
    rms_norm_inplace(h.data(), n, d);
}

void Voice::flow_q8_pie(const char *name, int blocks, int loops, std::vector<float> &h, int n) const {
    const int d = d_;
    const int d_pad = (d + 15) & ~15;
    const int ex_pad = (ex_ + 15) & ~15;
    const auto &g = weight(std::string(name) + ".g");
    const auto &c = weight(std::string(name) + ".b");

    std::vector<float> r((size_t)n * d);
    std::vector<float> y((size_t)n * d);

    auto *yq = static_cast<int8_t *>(chibi::alloc_aligned((size_t)n * d_pad, false));
    auto *ys = static_cast<float *>(chibi::alloc_aligned((size_t)n * sizeof(float), false));
    auto *aq = static_cast<int8_t *>(chibi::alloc_aligned((size_t)n * ex_pad, false));
    auto *as = static_cast<float *>(chibi::alloc_aligned((size_t)n * sizeof(float), false));
    auto *am = static_cast<float *>(chibi::alloc_aligned((size_t)n * sizeof(float), false));

    // On-demand internal SRAM staging buffer for Q8 weights (freed immediately when done)
    size_t stg_bytes = 64 * 1024;
    auto *stg = static_cast<int8_t *>(chibi::alloc_internal_only(stg_bytes));
    if (!stg) {
        stg_bytes = 32 * 1024;
        stg = static_cast<int8_t *>(chibi::alloc_internal_only(stg_bytes));
    }
    if (!stg) stg_bytes = 0;

    const int steps = blocks * loops;
    for (int t = 0; t < steps; t++) {
        const int b = t % blocks;
        const int far = 1 << ((t / blocks) % 3);

        std::memcpy(r.data(), h.data(), (size_t)n * d * sizeof(float));
        rms_norm_inplace(r.data(), n, d);
        const float *gt = g.data() + (size_t)t * d;
        const float *ct = c.data() + (size_t)t * d;
        for (int i = 0; i < n; i++) {
            float *row = r.data() + (size_t)i * d;
            for (int j = 0; j < d; j++) row[j] = row[j] * gt[j] + ct[j];
        }

        const auto &dw = weight(std::string(name) + ".dw." + std::to_string(b));
        std::memset(y.data(), 0, (size_t)n * d * sizeof(float));
        for (int i = 0; i < n; i++) {
            float *to = y.data() + (size_t)i * d;
            for (int k = 0; k < 7; k++) {
                int s = i + (k - 3) * far;
                if (s < 0 || s >= n) continue;
                const float *src = r.data() + (size_t)s * d;
                const float *wk = dw.data() + (size_t)k * d;
                for (int j = 0; j < d; j++) to[j] += src[j] * wk[j];
            }
            ys[i] = chibi::quantize_row_s8(to, d, d_pad, yq + (size_t)i * d_pad);
        }

        const auto &qw1 = q8_.at(std::string(name) + ".w1." + std::to_string(b));
        const auto &qw2 = q8_.at(std::string(name) + ".w2." + std::to_string(b));

        // Fused W8A8 PIE MatMul + ReLU + Asymmetric Int8 Quantize (2-core + internal SRAM staging)
        chibi::matmul_q8_fused_act_quant(
            yq, ys, nullptr, n, d_pad,
            qw1.w_pack, qw1.w_scale, nullptr, nullptr,
            ex_pad, chibi::ACT_RELU,
            aq, as, am, stg, stg_bytes);

        // Fused W8A8 PIE MatMul + Residual Add directly into h (2-core + internal SRAM staging)
        chibi::matmul_q8_packed(
            aq, as, am, n, ex_pad,
            qw2.w_pack, qw2.w_scale, qw2.w_row_sum, nullptr,
            d, d_pad, h.data(), d, stg, stg_bytes, true);
    }

    if (stg) chibi::free_aligned(stg);
    chibi::free_aligned(yq);
    chibi::free_aligned(ys);
    chibi::free_aligned(aq);
    chibi::free_aligned(as);
    chibi::free_aligned(am);
    rms_norm_inplace(h.data(), n, d);
}

bool Voice::synthesize_ids(const std::vector<uint8_t> &ids,
                           const std::vector<uint8_t> &pitch,
                           float speed,
                           uint32_t seed,
                           bool use_q8_pie,
                           std::vector<float> &out_pcm,
                           Timings *timings,
                           std::string *err) const {
    if (!ready_) {
        if (err) *err = "kome voice not loaded";
        return false;
    }
    if (ids.empty() || ids.size() != pitch.size()) {
        if (err) *err = "kome empty or mismatched ids/pitch";
        return false;
    }
    const int n_tok = (int)ids.size();
    const int d = d_;
    const int voice_idx = 1;  // mio

    const auto &tok = weight("tok");
    const auto &pit = weight("pit");
    const auto &v1 = weight("v1");
    const auto &v2 = weight("v2");
    const auto &pos = weight("pos");
    const auto &dur = weight("dur");
    const auto &durb = weight("durb");
    const auto &out_w = weight("out");
    const auto &outb = weight("outb");
    const auto &mean = weight("mean");
    const auto &std_w = weight("std");

    const size_t n_vocab = tok.size() / (size_t)d;
    int64_t t0 = esp_timer_get_time();

    std::vector<float> h((size_t)n_tok * d);
    const float *v1_row = v1.data() + (size_t)voice_idx * d;
    for (int i = 0; i < n_tok; i++) {
        size_t tid = ids[i] < n_vocab ? ids[i] : 4u;
        size_t pid = pitch[i] <= 3u ? pitch[i] : 0u;
        const float *tr = tok.data() + tid * d;
        const float *pr = pit.data() + pid * d;
        float *dst = h.data() + (size_t)i * d;
        for (int j = 0; j < d; j++) dst[j] = tr[j] + pr[j] + v1_row[j];
    }
    rms_norm_inplace(h.data(), n_tok, d);
    if (use_q8_pie) flow_q8_pie("enc", enc_blocks_, enc_loops_, h, n_tok);
    else flow_fp32("enc", enc_blocks_, enc_loops_, h, n_tok);

    std::vector<float> u((size_t)n_tok * 2);
    matmul_f32(h.data(), n_tok, d, dur.data(), 2, u.data());

    std::vector<int> durs(n_tok, 0);
    int total_frames = 0;
    for (int i = 0; i < n_tok; i++) {
        uint8_t id = ids[i];
        bool on = (id == 1 || id == 2 || id == 4 || id >= 8) || (u[i * 2 + 1] + durb[1] > 0.0f);
        int t = 0;
        if (on) {
            float raw_d = std::max(0.0f, std::min(6.0f, u[i * 2] + durb[0]));
            t = std::max(1, (int)std::lrintf(std::expm1(raw_d) / speed));
        }
        durs[i] = t;
        total_frames += t;
    }
    if (total_frames <= 0) {
        if (err) *err = "kome zero frames";
        return false;
    }

    int64_t t1 = esp_timer_get_time();
    if (timings) timings->enc_ms += (t1 - t0) / 1000.0;

    // Upsample with 4-dim positional encoding
    std::vector<float> x((size_t)total_frames * d);
    const float *v2_row = v2.data() + (size_t)voice_idx * d;
    int frame_at = 0;
    for (int i = 0; i < n_tok; i++) {
        const int t = durs[i];
        if (t <= 0) continue;
        const float *ei = h.data() + (size_t)i * d;
        const float log_t = std::log1p((float)t) * 0.25f;
        for (int k = 0; k < t; k++) {
            const float r = ((float)k + 0.5f) / (float)t;
            const float f0 = r;
            const float f1 = 1.0f - r;
            const float f2 = log_t;
            const float f3 = (float)std::min(std::min(k, t - 1 - k), 8) * 0.125f;
            float *dst = x.data() + (size_t)(frame_at++) * d;
            const float *p0 = pos.data();
            const float *p1 = p0 + d;
            const float *p2 = p1 + d;
            const float *p3 = p2 + d;
            for (int j = 0; j < d; j++) {
                dst[j] = ei[j] + v2_row[j] + f0 * p0[j] + f1 * p1[j] + f2 * p2[j] + f3 * p3[j];
            }
        }
    }
    h.clear();
    h.shrink_to_fit();

    rms_norm_inplace(x.data(), total_frames, d);
    if (use_q8_pie) flow_q8_pie("dec", dec_blocks_, dec_loops_, x, total_frames);
    else flow_fp32("dec", dec_blocks_, dec_loops_, x, total_frames);

    std::vector<float> v((size_t)total_frames * OUT_DIM);
    if (use_q8_pie) {
        const auto &qo = q8_.at("out");
        auto *xq = static_cast<int8_t *>(chibi::alloc_aligned((size_t)total_frames * qo.K_pad, false));
        auto *xs = static_cast<float *>(chibi::alloc_aligned((size_t)total_frames * sizeof(float), false));
        for (int t = 0; t < total_frames; t++) {
            xs[t] = chibi::quantize_row_s8(x.data() + (size_t)t * d, d, qo.K_pad, xq + (size_t)t * qo.K_pad);
        }
        chibi::matmul_q8_packed(xq, xs, nullptr, total_frames, qo.K_pad,
                                qo.w_pack, qo.w_scale, nullptr, nullptr,
                                OUT_DIM, qo.N_pad, v.data(), OUT_DIM);
        chibi::free_aligned(xq);
        chibi::free_aligned(xs);
    } else {
        matmul_f32(x.data(), total_frames, d, out_w.data(), OUT_DIM, v.data());
    }
    x.clear();
    x.shrink_to_fit();

    std::vector<float> f0_hz(total_frames);
    std::vector<float> harmonic((size_t)total_frames * chibi::HARMONIC);
    std::vector<float> noise((size_t)total_frames * chibi::NOISE);

    for (int t = 0; t < total_frames; t++) {
        float *row = v.data() + (size_t)t * OUT_DIM;
        for (int k = 0; k < OUT_DIM; k++) {
            row[k] = (row[k] + outb[k]) * std_w[k] + mean[k];
        }
        // shift = 0, range = 1 -> row[0] unchanged
        float hz = 200.0f * std::exp(row[0]);
        f0_hz[t] = std::max(50.0f, std::min(1100.0f, hz));
        std::memcpy(harmonic.data() + (size_t)t * chibi::HARMONIC, row + 1, chibi::HARMONIC * sizeof(float));
        std::memcpy(noise.data() + (size_t)t * chibi::NOISE, row + 99, chibi::NOISE * sizeof(float));
    }
    v.clear();
    v.shrink_to_fit();

    int64_t t2 = esp_timer_get_time();
    if (timings) timings->dec_ms += (t2 - t1) / 1000.0;

    // Vocode via chibi's PIE-accelerated Source-Filter Vocoder (same algorithm as kome-tts)
    std::vector<float> raw_pcm;
    raw_pcm.reserve((size_t)total_frames * HOP);
    chibi::vocode(f0_hz.data(), harmonic.data(), noise.data(), total_frames,
                  seed, 0.0f, [&](const float *blk, int sz) {
                      raw_pcm.insert(raw_pcm.end(), blk, blk + sz);
                  }, false);

    // Edge cosine fade matching voice.rs
    const float a_fade = (float)(durs.front() * HOP) * 0.25f;
    const float b_fade = (float)(durs.back() * HOP) * 0.25f;
    const float total_s = (float)raw_pcm.size();
    auto fade = [](float z) {
        if (z <= 0.0f) return 0.0f;
        if (z >= 1.0f) return 1.0f;
        return 0.5f - 0.5f * std::cos(PI_F * z);
    };
    for (size_t i = 0; i < raw_pcm.size(); i++) {
        float g_lead = (a_fade > 0.0f) ? fade(((float)i - a_fade) / a_fade) : 1.0f;
        float g_trail = (b_fade > 0.0f) ? fade((total_s - b_fade - (float)i) / b_fade) : 1.0f;
        raw_pcm[i] *= g_lead * g_trail;
    }

    level_pcm(raw_pcm);

    int64_t t3 = esp_timer_get_time();
    if (timings) timings->voc_ms += (t3 - t2) / 1000.0;

    out_pcm.insert(out_pcm.end(), raw_pcm.begin(), raw_pcm.end());
    return true;
}

bool Voice::speak(const std::string &text,
                  mame_tts *mame_yomi,
                  float speed,
                  uint32_t seed,
                  bool use_q8_pie,
                  std::vector<float> &out_pcm,
                  Timings *timings,
                  std::string *err) const {
    if (!ready_ || !mame_yomi) {
        if (err) *err = "kome voice or mame-yomi not loaded";
        return false;
    }
    out_pcm.clear();

    auto pieces = chibi::sentences(chibi::finished(chibi::decode(text)));
    if (pieces.empty()) {
        if (err) *err = "nothing to read";
        return false;
    }

    constexpr size_t GAP_SAMPLES = 4800;  // 0.2 s between sentences (matches kome standalone/index.js)
    uint32_t cur_seed = seed;

    for (size_t pi = 0; pi < pieces.size(); pi++) {
        std::string sent_utf8 = chibi::encode(pieces[pi]);
        int64_t tg0 = esp_timer_get_time();

        // 1) G2P via mame-yomi (same as kome-tts standalone edition)
        char rbuf[1024];
        int rlen = mame_tts_reading(mame_yomi, sent_utf8.c_str(), rbuf, sizeof(rbuf));
        if (rlen <= 0) continue;

        // Normalize mame_tts_reading notation -> chibi::layer1 notation:
        //   '、' / ',' -> '_' (pause), strip sentence-ending punctuation '。？！?!' and spaces
        std::u32string r32 = chibi::decode(std::string(rbuf, std::min<size_t>((size_t)rlen, sizeof(rbuf) - 1)));
        std::u32string clean_r;
        for (char32_t ch : r32) {
            if (ch == U'、' || ch == U',' || ch == U'_') clean_r.push_back(U'_');
            else if (ch == U' ' || ch == U'\t' || ch == U'/') clean_r.push_back(U'/');
            else if (ch == U'\'' || ch == U'ー') clean_r.push_back(ch);
            else if (ch >= U'ぁ' && ch <= U'ゖ') clean_r.push_back(ch + 0x60);
            else if (ch >= U'ァ' && ch <= U'ヴ') clean_r.push_back(ch);
        }

        std::string polite_utf8 = apply_polite(chibi::encode(clean_r));
        std::u32string polite_u32 = chibi::decode(polite_utf8);

        // Count moras for layer1's long_vowel vector (mame-yomi already emits 'ー')
        std::u32string just_kana;
        for (char32_t ch : polite_u32) {
            if (ch != U'\'' && ch != U'/' && ch != U'_' && ch != U'？') just_kana.push_back(ch);
        }
        auto moras = chibi::split_moras(just_kana);
        std::vector<bool> long_v(moras.size(), false);

        chibi::Layer1 l1;
        std::vector<uint8_t> dev_ids;
        try {
            l1 = chibi::layer1(chibi::normalize(pieces[pi]), polite_u32, long_v);
            dev_ids = chibi::devoice(l1);
        } catch (const std::exception &e) {
            if (err) *err = std::string("kome layer1 failed: ") + e.what();
            return false;
        }

        int64_t tg1 = esp_timer_get_time();
        if (timings) timings->g2p_ms += (tg1 - tg0) / 1000.0;

        if (!out_pcm.empty()) {
            out_pcm.insert(out_pcm.end(), GAP_SAMPLES, 0.0f);
        }
        if (!synthesize_ids(dev_ids, l1.pitch, speed, cur_seed++, use_q8_pie, out_pcm, timings, err)) {
            return false;
        }
    }

    if (out_pcm.empty()) {
        if (err) *err = "kome produced empty audio";
        return false;
    }
    return true;
}

}  // namespace kome

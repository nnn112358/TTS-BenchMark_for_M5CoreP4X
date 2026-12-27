// SPDX-License-Identifier: Apache-2.0
// kome-tts C++17 port for ESP32-P4 (ported from satoru-net/kome-tts, Apache-2.0)
// Supports kome.tts (59 KB), kome-30k.tts (30 KB), and kome-min.tts (16 KB)
// Uses mame-yomi G2P (standalone mode) + kome Looped CNN (3-bit) + chibi Source-Filter Vocoder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

struct mame_tts;

namespace kome {

template <typename T>
struct PsramAllocator {
    using value_type = T;
    PsramAllocator() noexcept = default;
    template <typename U>
    PsramAllocator(const PsramAllocator<U> &) noexcept {}
    T *allocate(std::size_t n) {
        if (n == 0) return nullptr;
#ifdef ESP_PLATFORM
        void *p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!p) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);
#else
        void *p = ::operator new(n * sizeof(T), std::nothrow);
#endif
        if (!p) throw std::bad_alloc();
        return static_cast<T *>(p);
    }
    void deallocate(T *p, std::size_t) noexcept {
        if (!p) return;
#ifdef ESP_PLATFORM
        heap_caps_free(p);
#else
        ::operator delete(p);
#endif
    }
    template <typename U>
    bool operator==(const PsramAllocator<U> &) const noexcept { return true; }
    template <typename U>
    bool operator!=(const PsramAllocator<U> &) const noexcept { return false; }
};

using PsramFloatVec = std::vector<float, PsramAllocator<float>>;

constexpr int SAMPLE_RATE = 24000;
constexpr int HOP = 256;
constexpr int OUT_DIM = 135;

struct Timings {
    double g2p_ms = 0;
    double enc_ms = 0;
    double dec_ms = 0;
    double voc_ms = 0;
    double total_ms() const { return g2p_ms + enc_ms + dec_ms + voc_ms; }
};

struct Q8Mat {
    int K = 0, K_pad = 0;
    int N = 0, N_pad = 0;
    int8_t *w_pack = nullptr;     // 32B-aligned [N_pad/16][K_pad][16]
    float *w_scale = nullptr;     // [N_pad]
    float *w_row_sum = nullptr;   // [N_pad]
    size_t bytes = 0;
    Q8Mat() = default;
    ~Q8Mat();
    Q8Mat(const Q8Mat &) = delete;
    Q8Mat &operator=(const Q8Mat &) = delete;
    Q8Mat(Q8Mat &&o) noexcept;
    Q8Mat &operator=(Q8Mat &&o) noexcept;
};

class Voice {
public:
    bool open(const uint8_t *data, size_t size, std::string *err = nullptr);
    bool ready() const { return ready_; }
    size_t ram_bytes_fp32() const { return ram_bytes_fp32_; }
    size_t ram_bytes_q8() const { return ram_bytes_q8_; }
    int dim() const { return d_; }

    // Synthesize from ja-l1-1 symbol IDs & pitch (after devoicing).
    // use_q8_pie=true uses W8A8 packed weights + ESP32-P4 2-core PIE SIMD.
    bool synthesize_ids(const std::vector<uint8_t> &ids,
                        const std::vector<uint8_t> &pitch,
                        float speed,
                        uint32_t seed,
                        bool use_q8_pie,
                        std::vector<float> &out_pcm,
                        Timings *timings = nullptr,
                        std::string *err = nullptr) const;

    // Standalone end-to-end synthesis: UTF-8 Japanese text -> mame-yomi reading -> polite() -> layer1 -> voice.
    bool speak(const std::string &text,
               mame_tts *mame_yomi,
               float speed,
               uint32_t seed,
               bool use_q8_pie,
               std::vector<float> &out_pcm,
               Timings *timings = nullptr,
               std::string *err = nullptr) const;

private:
    bool ready_ = false;
    int d_ = 0;
    int ex_ = 0;
    int enc_blocks_ = 0, enc_loops_ = 0;
    int dec_blocks_ = 0, dec_loops_ = 0;
    size_t ram_bytes_fp32_ = 0;
    size_t ram_bytes_q8_ = 0;
    std::unordered_map<std::string, PsramFloatVec> w_;
    std::unordered_map<std::string, Q8Mat> q8_;

    const PsramFloatVec &weight(const std::string &name) const { return w_.at(name); }
    void pack_q8_matrix(const std::string &name, int K, int M);
    void flow_fp32(const char *name, int blocks, int loops, std::vector<float> &h, int n) const;
    void flow_q8_pie(const char *name, int blocks, int loops, std::vector<float> &h, int n) const;
};

// Apply kome-tts polite-ending accent rule ('マス', 'マシタ', 'マセン', 'マショウ', etc.)
std::string apply_polite(const std::string &reading_utf8);

}  // namespace kome

// SPDX-License-Identifier: Apache-2.0
#include "asset_pack.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_partition.h>
#include <miniz.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace assets {

static const char *TAG = "asset_pack";

uint32_t crc32_ieee(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

Blob::~Blob() {
    if (data) heap_caps_free(data);
}

Blob::Blob(Blob &&o) noexcept
    : data(o.data), size(o.size), compressed_size(o.compressed_size) {
    o.data = nullptr;
    o.size = 0;
    o.compressed_size = 0;
}

Blob &Blob::operator=(Blob &&o) noexcept {
    if (this != &o) {
        if (data) heap_caps_free(data);
        data = o.data;
        size = o.size;
        compressed_size = o.compressed_size;
        o.data = nullptr;
        o.size = 0;
        o.compressed_size = 0;
    }
    return *this;
}

bool AssetPack::open_partition(const char *label, std::string *err) {
    entries_.clear();
    const esp_partition_t *p = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
    if (!p) {
        if (err) *err = std::string("partition not found: ") + label;
        return false;
    }
    PackHeader hdr{};
    if (esp_partition_read(p, 0, &hdr, sizeof(hdr)) != ESP_OK) {
        if (err) *err = "failed to read asset pack header";
        return false;
    }
    if (hdr.magic != PACK_MAGIC || hdr.version != PACK_VERSION || hdr.num_entries > 64) {
        if (err) *err = "invalid asset pack magic/version";
        return false;
    }
    entries_.resize(hdr.num_entries);
    if (hdr.num_entries > 0) {
        if (esp_partition_read(p, sizeof(PackHeader), entries_.data(),
                               entries_.size() * sizeof(EntryDesc)) != ESP_OK) {
            entries_.clear();
            if (err) *err = "failed to read asset pack directory";
            return false;
        }
    }
    part_ = p;
    ESP_LOGI(TAG, "Opened partition '%s' (%u entries)", label, (unsigned)entries_.size());
    return true;
}

bool AssetPack::has_entry(const char *name) const {
    for (const auto &e : entries_) {
        if (std::strncmp(e.name, name, sizeof(e.name)) == 0) return true;
    }
    return false;
}

bool AssetPack::load_entry(const char *name, Blob &out, std::string *err) const {
    if (!part_) {
        if (err) *err = "asset pack not open";
        return false;
    }
    const EntryDesc *found = nullptr;
    for (const auto &e : entries_) {
        if (std::strncmp(e.name, name, sizeof(e.name)) == 0) {
            found = &e;
            break;
        }
    }
    if (!found) {
        if (err) *err = std::string("asset not found: ") + name;
        return false;
    }

    const esp_partition_t *p = static_cast<const esp_partition_t *>(part_);
    // 16-byte aligned PSRAM buffer (safe for SIMD / PIE & jdict 4B alignment)
    uint8_t *dst = static_cast<uint8_t *>(
        heap_caps_aligned_alloc(16, found->uncompressed_size + 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!dst) {
        if (err) *err = std::string("PSRAM OOM for ") + name;
        return false;
    }

    if ((found->flags & ENTRY_FLAG_ZLIB) == 0) {
        if (found->compressed_size != found->uncompressed_size ||
            esp_partition_read(p, found->offset, dst, found->uncompressed_size) != ESP_OK) {
            heap_caps_free(dst);
            if (err) *err = std::string("raw read failed: ") + name;
            return false;
        }
    } else {
        auto decomp = std::make_unique<tinfl_decompressor>();
        tinfl_init(decomp.get());
        constexpr size_t CHUNK = 32768;
        uint8_t *in_buf = static_cast<uint8_t *>(
            heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!in_buf) {
            heap_caps_free(dst);
            if (err) *err = "OOM for inflate buffer";
            return false;
        }

        size_t in_pos = 0, out_pos = 0;
        size_t in_avail = 0, in_off = 0;
        tinfl_status st = TINFL_STATUS_NEEDS_MORE_INPUT;
        bool ok = true;

        while (st > 0) {
            if (in_avail == 0 && in_pos < found->compressed_size) {
                size_t to_read = std::min<size_t>(CHUNK, found->compressed_size - in_pos);
                if (esp_partition_read(p, found->offset + in_pos, in_buf, to_read) != ESP_OK) {
                    ok = false;
                    break;
                }
                in_pos += to_read;
                in_avail = to_read;
                in_off = 0;
            }
            size_t in_bytes = in_avail;
            size_t out_bytes = found->uncompressed_size - out_pos;
            int flags = TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF;
            if (in_pos < found->compressed_size) flags |= TINFL_FLAG_HAS_MORE_INPUT;
            st = tinfl_decompress(decomp.get(), in_buf + in_off, &in_bytes,
                                  dst, dst + out_pos, &out_bytes, flags);
            in_off += in_bytes;
            in_avail -= in_bytes;
            out_pos += out_bytes;
        }
        heap_caps_free(in_buf);

        if (!ok || st != TINFL_STATUS_DONE || out_pos != found->uncompressed_size) {
            heap_caps_free(dst);
            if (err) *err = std::string("zlib inflate failed for ") + name;
            return false;
        }
    }

    uint32_t crc = crc32_ieee(dst, found->uncompressed_size);
    if (crc != found->crc32) {
        heap_caps_free(dst);
        if (err) *err = std::string("CRC32 mismatch for ") + name;
        return false;
    }

    Blob b;
    b.data = dst;
    b.size = found->uncompressed_size;
    b.compressed_size = found->compressed_size;
    out = std::move(b);
    ESP_LOGI(TAG, "Loaded '%s': %u B -> %u B PSRAM", name,
             (unsigned)found->compressed_size, (unsigned)found->uncompressed_size);
    return true;
}

}  // namespace assets

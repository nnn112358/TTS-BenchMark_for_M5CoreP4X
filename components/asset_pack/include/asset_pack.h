// SPDX-License-Identifier: Apache-2.0
// Packed zlib-compressed model/dictionary asset loader for ESP32-P4 (PSRAM)
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace assets {

constexpr uint32_t PACK_MAGIC = 0x53545445u;  // "ETTS" little-endian
constexpr uint32_t PACK_VERSION = 1;
constexpr uint32_t ENTRY_FLAG_ZLIB = 1u;

struct PackHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t num_entries;
    uint32_t reserved;
};

struct EntryDesc {
    char name[32];
    uint32_t offset;
    uint32_t compressed_size;
    uint32_t uncompressed_size;
    uint32_t crc32;
    uint32_t flags;
    uint32_t reserved;
};

struct Blob {
    uint8_t *data = nullptr;
    size_t size = 0;
    size_t compressed_size = 0;

    Blob() = default;
    ~Blob();
    Blob(const Blob &) = delete;
    Blob &operator=(const Blob &) = delete;
    Blob(Blob &&o) noexcept;
    Blob &operator=(Blob &&o) noexcept;
};

class AssetPack {
public:
    bool open_partition(const char *label, std::string *err = nullptr);
    bool load_entry(const char *name, Blob &out, std::string *err = nullptr) const;
    bool has_entry(const char *name) const;
    const std::vector<EntryDesc> &entries() const { return entries_; }

private:
    const void *part_ = nullptr;
    std::vector<EntryDesc> entries_;
};

uint32_t crc32_ieee(const uint8_t *data, size_t len);

}  // namespace assets

// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A PNG writer with no library: 8-bit RGB, stored (uncompressed) deflate blocks. For the preview's pictures.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace sample_preview {

inline uint32_t crc32(const uint8_t* data, size_t size, uint32_t crc = 0) {
    crc = ~crc;
    for (size_t n = 0; n < size; ++n) {
        crc ^= data[n];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// `pixels`: 0x00RRGGBB, `height` rows of `stride`. False when the file cannot be written.
inline bool write_png(const std::string& path, const uint32_t* pixels, unsigned width, unsigned height, unsigned stride) {
    std::vector<uint8_t> raw; // each row: filter 0, then RGB
    raw.reserve(size_t(height) * (1 + 3 * size_t(width)));
    for (unsigned y = 0; y < height; ++y) {
        raw.push_back(0);
        for (unsigned x = 0; x < width; ++x) {
            const uint32_t p = pixels[size_t(y) * stride + x];
            raw.push_back(uint8_t(p >> 16));
            raw.push_back(uint8_t(p >> 8));
            raw.push_back(uint8_t(p));
        }
    }
    std::vector<uint8_t> z {0x78, 0x01}; // zlib header, no compression
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
    for (size_t at = 0; at < raw.size() || at == 0;) {
        const size_t n = std::min<size_t>(raw.size() - at, 65535);
        const bool last = at + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(uint8_t(n)); z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n)); z.push_back(uint8_t(~n >> 8));
        z.insert(z.end(), raw.begin() + long(at), raw.begin() + long(at + n));
        at += n;
        if (last) break;
    }
    const uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) z.push_back(uint8_t(adler >> s));

    std::vector<uint8_t> out {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
        for (int s = 24; s >= 0; s -= 8) out.push_back(uint8_t(data.size() >> s));
        const size_t from = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), data.begin(), data.end());
        const uint32_t c = crc32(out.data() + from, out.size() - from);
        for (int s = 24; s >= 0; s -= 8) out.push_back(uint8_t(c >> s));
    };
    std::vector<uint8_t> header;
    for (uint32_t v : {width, height})
        for (int s = 24; s >= 0; s -= 8) header.push_back(uint8_t(v >> s));
    header.insert(header.end(), {8, 2, 0, 0, 0}); // 8-bit, RGB
    chunk("IHDR", header);
    chunk("IDAT", z);
    chunk("IEND", {});
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    return std::fclose(f) == 0 && ok;
}

} // namespace sample_preview

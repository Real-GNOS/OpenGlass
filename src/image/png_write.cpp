// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// PNG encoding for XJGUI (zlib-backed). Encodes an RGBA8 Pixmap to a PNG file
// so the desktop can be screenshotted headlessly (offscreen self-test).
// Public domain implementation style; depends only on zlib.

#include "xjgui/image.h"

#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <new>

namespace xjgui {

namespace {

uint32_t crc_table_[256];
bool crc_ready_ = false;

void make_crc_table() {
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        crc_table_[n] = c;
    }
    crc_ready_ = true;
}

uint32_t update_crc(uint32_t crc, const uint8_t* buf, size_t len) {
    if (!crc_ready_) make_crc_table();
    uint32_t c = crc;
    for (size_t n = 0; n < len; ++n) c = crc_table_[(c ^ buf[n]) & 0xff] ^ (c >> 8);
    return c;
}

void put_u32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xff);
    p[1] = (uint8_t)((v >> 16) & 0xff);
    p[2] = (uint8_t)((v >> 8) & 0xff);
    p[3] = (uint8_t)(v & 0xff);
}

// Write a complete chunk (length + type + data + CRC). `type` must be 4 bytes.
bool write_chunk(FILE* f, const char* type, const uint8_t* data, uint32_t len) {
    uint8_t hdr[8];
    put_u32(hdr, len);
    std::memcpy(hdr + 4, type, 4);
    if (std::fwrite(hdr, 1, 8, f) != 8) return false;

    uint32_t crc = 0xffffffffu;
    crc = update_crc(crc, (const uint8_t*)type, 4);
    if (len > 0) {
        if (std::fwrite(data, 1, len, f) != len) return false;
        crc = update_crc(crc, data, len);
    }
    crc ^= 0xffffffffu;

    uint8_t crcb[4];
    put_u32(crcb, crc);
    if (std::fwrite(crcb, 1, 4, f) != 4) return false;
    return true;
}

}  // namespace

bool write_png(const char* path, const Pixmap& src) {
    if (!path || src.width <= 0 || src.height <= 0 || !src.data) return false;
    if (src.format != PixelFormat::RGBA8888) return false;  // writer requires RGBA8

    FILE* f = std::fopen(path, "wb");
    if (!f) return false;

    // 8-byte PNG signature.
    static const uint8_t sig[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
    if (std::fwrite(sig, 1, 8, f) != 8) {
        std::fclose(f);
        return false;
    }

    // IHDR.
    uint8_t ihdr[13];
    put_u32(ihdr, (uint32_t)src.width);
    put_u32(ihdr + 4, (uint32_t)src.height);
    ihdr[8] = 8;    // bit depth
    ihdr[9] = 6;    // color type: RGBA
    ihdr[10] = 0;   // compression
    ihdr[11] = 0;   // filter
    ihdr[12] = 0;   // interlace
    if (!write_chunk(f, "IHDR", ihdr, 13)) {
        std::fclose(f);
        return false;
    }

    // IDAT: each scanline prefixed with filter byte 0, then raw RGBA bytes.
    size_t stride = (size_t)src.width * 4;
    size_t raw_size = ((size_t)src.height) * (stride + 1);
    uint8_t* raw = new (std::nothrow) uint8_t[raw_size];
    if (!raw) {
        std::fclose(f);
        return false;
    }
    for (int y = 0; y < src.height; ++y) {
        uint8_t* dst = raw + (size_t)y * (stride + 1);
        dst[0] = 0;  // filter: none
        const uint8_t* src_row = src.row(y);
        std::memcpy(dst + 1, src_row, stride);
    }

    // Compress with zlib raw-deflate (no zlib wrapper) for the IDAT payload.
    uLongf comp_cap = compressBound((uLong)raw_size);
    uint8_t* comp = new (std::nothrow) uint8_t[comp_cap];
    if (!comp) {
        delete[] raw;
        std::fclose(f);
        return false;
    }
    uLongf comp_len = comp_cap;
    int zr = compress2(comp, &comp_len, raw, (uLong)raw_size, Z_DEFAULT_COMPRESSION);
    delete[] raw;
    if (zr != Z_OK) {
        delete[] comp;
        std::fclose(f);
        return false;
    }

    bool ok = write_chunk(f, "IDAT", comp, (uint32_t)comp_len);
    delete[] comp;
    if (!ok) {
        std::fclose(f);
        return false;
    }

    // IEND.
    if (!write_chunk(f, "IEND", nullptr, 0)) {
        std::fclose(f);
        return false;
    }

    std::fclose(f);
    return true;
}

}  // namespace xjgui

// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <cstdint>
#include <cstddef>

namespace xjgui {

// Canonical in-memory pixel layout for RGBA/BGRA is: byte0=R/G, byte1=G/B,
// byte2=B/R, byte3=A. pack_rgba below always produces RGBA-ordered memory.
enum class PixelFormat { RGBA8888, BGRA8888, RGB888 };

inline int bytes_per_pixel(PixelFormat f) {
    switch (f) {
        case PixelFormat::RGBA8888:
        case PixelFormat::BGRA8888:
            return 4;
        case PixelFormat::RGB888:
            return 3;
    }
    return 4;
}

// Pack R,G,B,A into an RGBA-ordered 32-bit value (byte0=R).
inline uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
}

// CPU-side pixel buffer. This is the single drawing surface the portable core
// renders into; platform backends copy it to a real window (see platform.h).
struct Pixmap {
    int width = 0;
    int height = 0;
    int stride = 0;  // bytes per row
    PixelFormat format = PixelFormat::RGBA8888;
    uint8_t* data = nullptr;
    bool owned = false;

    Pixmap() = default;
    explicit Pixmap(int w, int h, PixelFormat fmt = PixelFormat::RGBA8888) { allocate(w, h, fmt); }
    ~Pixmap() {
        if (owned) delete[] data;
    }

    Pixmap(const Pixmap&) = delete;
    Pixmap& operator=(const Pixmap&) = delete;

    // Move semantics (the backing buffer is owned, so copying is disallowed but
    // moving is fine and used when managing desktop windows).
    Pixmap(Pixmap&& o) noexcept
        : width(o.width),
          height(o.height),
          stride(o.stride),
          format(o.format),
          data(o.data),
          owned(o.owned) {
        o.data = nullptr;
        o.owned = false;
    }
    Pixmap& operator=(Pixmap&& o) noexcept {
        if (this != &o) {
            if (owned) delete[] data;
            width = o.width;
            height = o.height;
            stride = o.stride;
            format = o.format;
            data = o.data;
            owned = o.owned;
            o.data = nullptr;
            o.owned = false;
        }
        return *this;
    }

    void allocate(int w, int h, PixelFormat fmt = PixelFormat::RGBA8888) {
        if (owned) delete[] data;
        width = w;
        height = h;
        format = fmt;
        stride = w * bytes_per_pixel(fmt);
        data = new uint8_t[(size_t)stride * h];
        owned = true;
    }

    // Borrow an external buffer (e.g. an mmap'd framebuffer). Non-owning.
    void wrap(uint8_t* ptr, int w, int h, int stride_bytes, PixelFormat fmt) {
        if (owned) delete[] data;
        data = ptr;
        width = w;
        height = h;
        stride = stride_bytes;
        format = fmt;
        owned = false;
    }

    int bpp() const { return bytes_per_pixel(format); }
    uint8_t* row(int y) { return data + (size_t)stride * y; }
    const uint8_t* row(int y) const { return data + (size_t)stride * y; }

    void set_pixel(int x, int y, uint32_t color) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        uint8_t* p = row(y) + (size_t)x * bpp();
        if (format == PixelFormat::RGB888) {
            p[0] = (color >> 0) & 0xFF;
            p[1] = (color >> 8) & 0xFF;
            p[2] = (color >> 16) & 0xFF;
        } else {
            p[0] = (color >> 0) & 0xFF;
            p[1] = (color >> 8) & 0xFF;
            p[2] = (color >> 16) & 0xFF;
            p[3] = (color >> 24) & 0xFF;
        }
    }

    uint32_t get_pixel(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return 0;
        const uint8_t* p = row(y) + (size_t)x * bpp();
        if (format == PixelFormat::RGB888) return pack_rgba(p[0], p[1], p[2], 255);
        return pack_rgba(p[0], p[1], p[2], p[3]);
    }

    void clear(uint32_t color) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) set_pixel(x, y, color);
    }
};

}  // namespace xjgui

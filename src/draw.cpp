// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#include "xjgui/draw.h"
#include "xjgui/simd.h"

#include <algorithm>

namespace xjgui {

static int iclamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void fill_rect(Pixmap& dst, int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    int x1 = iclamp(x, 0, dst.width);
    int y1 = iclamp(y, 0, dst.height);
    int x2 = iclamp(x + w, 0, dst.width);
    int y2 = iclamp(y + h, 0, dst.height);
    if (x2 <= x1 || y2 <= y1) return;
    if (dst.format != PixelFormat::RGBA8888) {
        for (int yy = y1; yy < y2; ++yy)
            for (int xx = x1; xx < x2; ++xx) dst.set_pixel(xx, yy, color);
        return;
    }
    // One 32-bit store per pixel: the row is contiguous in RGBA8888.
    const size_t n = (size_t)(x2 - x1);
    for (int yy = y1; yy < y2; ++yy) {
        uint32_t* row = reinterpret_cast<uint32_t*>(dst.row(yy)) + x1;
        for (size_t i = 0; i < n; ++i) row[i] = color;
    }
}

void kfill_rect(Pixmap& dst, int x1, int y1, int x2, int y2, uint32_t color) {
    if (x2 < x1) std::swap(x1, x2);
    if (y2 < y1) std::swap(y1, y2);
    fill_rect(dst, x1, y1, x2 - x1 + 1, y2 - y1 + 1, color);
}

void blend_rect(Pixmap& dst, int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    int sa = (color >> 24) & 0xFF;
    if (sa == 0) return;
    if (sa == 255) {
        fill_rect(dst, x, y, w, h, color);
        return;
    }
    int sr = color & 0xFF, sg = (color >> 8) & 0xFF, sb = (color >> 16) & 0xFF;
    int x1 = iclamp(x, 0, dst.width);
    int y1 = iclamp(y, 0, dst.height);
    int x2 = iclamp(x + w, 0, dst.width);
    int y2 = iclamp(y + h, 0, dst.height);
    if (x2 <= x1 || y2 <= y1) return;
    if (dst.format == PixelFormat::RGBA8888) {
        // The hot path: the glass bars, window chrome and hover rows are all
        // solid-colour blends, and they now run 8 pixels per instruction.
        for (int yy = y1; yy < y2; ++yy)
            simd::blend_solid_row(reinterpret_cast<uint32_t*>(dst.row(yy)) + x1, x2 - x1, color);
        return;
    }
    for (int yy = y1; yy < y2; ++yy) {
        for (int xx = x1; xx < x2; ++xx) {
            uint32_t d = dst.get_pixel(xx, yy);
            int dr = d & 0xFF, dg = (d >> 8) & 0xFF, db = (d >> 16) & 0xFF;
            int da = (d >> 24) & 0xFF;
            int oa = sa + da * (255 - sa) / 255;
            dst.set_pixel(xx, yy,
                          pack_rgba((uint8_t)((sr * sa + dr * (255 - sa)) / 255),
                                    (uint8_t)((sg * sa + dg * (255 - sa)) / 255),
                                    (uint8_t)((sb * sa + db * (255 - sa)) / 255),
                                    (uint8_t)(oa > 255 ? 255 : oa)));
        }
    }
}

void kblend_rect(Pixmap& dst, int x1, int y1, int x2, int y2, uint32_t color) {
    if (x2 < x1) std::swap(x1, x2);
    if (y2 < y1) std::swap(y1, y2);
    blend_rect(dst, x1, y1, x2 - x1 + 1, y2 - y1 + 1, color);
}

void kframe_rect(Pixmap& dst, int x1, int y1, int x2, int y2, uint32_t color) {
    if (x2 < x1) std::swap(x1, x2);
    if (y2 < y1) std::swap(y1, y2);
    hline(dst, x1, x2, y1, color);
    hline(dst, x1, x2, y2, color);
    vline(dst, y1, y2, x1, color);
    vline(dst, y1, y2, x2, color);
}

void rect(Pixmap& dst, int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    hline(dst, x, x + w - 1, y, color);
    hline(dst, x, x + w - 1, y + h - 1, color);
    vline(dst, y, y + h - 1, x, color);
    vline(dst, y, y + h - 1, x + w - 1, color);
}

void hline(Pixmap& dst, int x0, int x1, int y, uint32_t color) {
    if (y < 0 || y >= dst.height) return;
    if (x1 < x0) std::swap(x0, x1);
    x0 = iclamp(x0, 0, dst.width - 1);
    x1 = iclamp(x1, 0, dst.width - 1);
    for (int x = x0; x <= x1; ++x) dst.set_pixel(x, y, color);
}

void vline(Pixmap& dst, int y0, int y1, int x, uint32_t color) {
    if (x < 0 || x >= dst.width) return;
    if (y1 < y0) std::swap(y0, y1);
    y0 = iclamp(y0, 0, dst.height - 1);
    y1 = iclamp(y1, 0, dst.height - 1);
    for (int y = y0; y <= y1; ++y) dst.set_pixel(x, y, color);
}

void line(Pixmap& dst, int x0, int y0, int x1, int y1, uint32_t color) {
    int dx = x1 - x0, dy = y1 - y0;
    int steps = std::max(std::abs(dx), std::abs(dy));
    if (steps == 0) {
        dst.set_pixel(x0, y0, color);
        return;
    }
    for (int i = 0; i <= steps; ++i) {
        int x = x0 + (dx * i) / steps;
        int y = y0 + (dy * i) / steps;
        dst.set_pixel(x, y, color);
    }
}

void blit(Pixmap& dst, int dx, int dy, const Pixmap& src, int sx, int sy, int sw, int sh,
          uint32_t color_key) {
    for (int j = 0; j < sh; ++j) {
        int syy = sy + j;
        int dyy = dy + j;
        if (syy < 0 || syy >= src.height || dyy < 0 || dyy >= dst.height) continue;
        for (int i = 0; i < sw; ++i) {
            int sxx = sx + i;
            int dxx = dx + i;
            if (sxx < 0 || sxx >= src.width || dxx < 0 || dxx >= dst.width) continue;
            uint32_t p = src.get_pixel(sxx, syy);
            if (p == color_key) continue;
            dst.set_pixel(dxx, dyy, p);
        }
    }
}

}  // namespace xjgui

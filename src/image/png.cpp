// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// PNG/image loading, resizing and alpha compositing for XJGUI, backed by the
// vendored stb_image + stb_image_resize (public domain), mirroring the kernel's
// graphics/image/image.cpp (PrintPicture_blend / LoadPictureOgM).

#include "xjgui/image.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb/stb_image_resize.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xjgui {

bool load_png(const char* path, Pixmap& out) {
    if (!path) return false;
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        std::fclose(f);
        return false;
    }
    unsigned char* buf = (unsigned char*)std::malloc((size_t)sz);
    if (!buf) {
        std::fclose(f);
        return false;
    }
    if (std::fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        std::free(buf);
        std::fclose(f);
        return false;
    }
    std::fclose(f);

    int w = 0, h = 0, ch = 0;
    // Force 4 channels (RGBA8) so every image has a uniform layout.
    stbi_uc* data = stbi_load_from_memory(buf, (int)sz, &w, &h, &ch, 4);
    std::free(buf);
    if (!data) return false;

    out.allocate(w, h, PixelFormat::RGBA8888);
    std::memcpy(out.data, data, (size_t)(w * h * 4));
    stbi_image_free(data);
    return true;
}

Pixmap resize_png(const Pixmap& src, int w, int h) {
    Pixmap dst;
    if (w <= 0 || h <= 0 || src.width <= 0 || src.height <= 0) return dst;
    dst.allocate(w, h, PixelFormat::RGBA8888);
    stbir_resize_uint8(src.data, src.width, src.height, src.stride, dst.data, w, h, dst.stride,
                       4);
    return dst;
}

void blend_png(Pixmap& dst, int x, int y, const Pixmap& src, uint8_t global_alpha) {
    if (global_alpha == 0) return;
    for (int j = 0; j < src.height; ++j) {
        int dy = y + j;
        if (dy < 0 || dy >= dst.height) continue;
        for (int i = 0; i < src.width; ++i) {
            int dx = x + i;
            if (dx < 0 || dx >= dst.width) continue;
            uint32_t s = src.get_pixel(i, j);
            int sa = ((s >> 24) & 0xFF);
            if (sa == 0) continue;
            sa = (sa * global_alpha) / 255;
            uint32_t d = dst.get_pixel(dx, dy);
            int sr = (s >> 0) & 0xFF, sg = (s >> 8) & 0xFF, sb = (s >> 16) & 0xFF;
            int dr = (d >> 0) & 0xFF, dg = (d >> 8) & 0xFF, db = (d >> 16) & 0xFF;
            int oa = sa + (((d >> 24) & 0xFF) * (255 - sa)) / 255;
            uint8_t orr = (uint8_t)((sr * sa + dr * (255 - sa)) / 255);
            uint8_t og = (uint8_t)((sg * sa + dg * (255 - sa)) / 255);
            uint8_t ob = (uint8_t)((sb * sa + db * (255 - sa)) / 255);
            dst.set_pixel(dx, dy, pack_rgba(orr, og, ob, (uint8_t)(oa > 255 ? 255 : oa)));
        }
    }
}

}  // namespace xjgui

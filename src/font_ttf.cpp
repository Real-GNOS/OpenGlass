// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// TrueType font support for XJGUI, backed by the vendored stb_truetype (public
// domain). This lets the desktop render text with the OS's TrueType font
// (e.g. XJ380F.ttf / XJ380C.ttf) instead of only the bundled bitmap font.

#include "xjgui/font.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xjgui {

TTFont::TTFont() = default;

TTFont::~TTFont() {
    if (data_) std::free(data_);
    if (info_) delete info_;
}

bool TTFont::load(const char* path) {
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
    uint8_t* buf = (uint8_t*)std::malloc((size_t)sz);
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

    auto* info = new stbtt_fontinfo;
    if (!stbtt_InitFont(info, buf, 0)) {
        delete info;
        std::free(buf);
        return false;
    }
    if (data_) std::free(data_);
    if (info_) delete info_;
    data_ = buf;
    info_ = info;
    return true;
}

int TTFont::char_width(uint32_t cp, int size) const {
    if (!info_) return 0;
    // XJ380's TTF_PrintFont renders at pixels = size * 2; keep the same scale
    // so copied UI sizes (10/11/15) retain their original pixel dimensions.
    float scale = stbtt_ScaleForPixelHeight(info_, (size > 0 ? size : 16) * 2);
    if (stbtt_FindGlyphIndex(info_, cp) != 0) {
        int advance = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(info_, cp, &advance, &lsb);
        int w = (int)(advance * scale);
        if (w != 0) return w;
    }
    if (fallback_) return fallback_->char_width(cp, size);
    return 0;
}

void TTFont::render(Pixmap& dst, int x, int y, uint32_t cp, uint32_t color, int size) const {
    int px_size = (size > 0 ? size : 16) * 2;
    const stbtt_fontinfo* fi = info_;
    const TTFont* used = this;
    if (!fi) {
        if (fallback_) {
            fi = fallback_->info_;
            used = fallback_;
        } else {
            return;
        }
    }
    float scale = stbtt_ScaleForPixelHeight(fi, px_size);
    int ascent = 0, descent = 0, line_gap = 0;
    stbtt_GetFontVMetrics(fi, &ascent, &descent, &line_gap);

    int w = 0, h = 0, ox = 0, oy = 0;
    // stb_truetype returns the .notdef box for a missing codepoint, so an
    // empty bitmap alone is not enough to detect fallback opportunities.
    if (stbtt_FindGlyphIndex(fi, cp) == 0 && used->fallback_ && used->fallback_->info_) {
        fi = used->fallback_->info_;
        scale = stbtt_ScaleForPixelHeight(fi, px_size);
        stbtt_GetFontVMetrics(fi, &ascent, &descent, &line_gap);
    }
    unsigned char* bmp = stbtt_GetCodepointBitmap(fi, scale, scale, cp, &w, &h, &ox, &oy);
    if ((!bmp || w == 0 || h == 0) && used->fallback_ && used->fallback_->info_) {
        // Missing glyph: try the fallback font (e.g. CJK companion). The
        // fallback can have different metrics, so recompute scale/ascent.
        fi = used->fallback_->info_;
        std::free(bmp);
        scale = stbtt_ScaleForPixelHeight(fi, px_size);
        stbtt_GetFontVMetrics(fi, &ascent, &descent, &line_gap);
        bmp = stbtt_GetCodepointBitmap(fi, scale, scale, cp, &w, &h, &ox, &oy);
    }
    if (!bmp || w == 0 || h == 0) {
        if (bmp) std::free(bmp);
        return;
    }

    int baseline = y + (int)(ascent * scale);
    uint8_t fr = (color >> 0) & 0xFF, fg = (color >> 8) & 0xFF, fb = (color >> 16) & 0xFF;
    uint8_t fa = (color >> 24) & 0xFF;

    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            uint8_t cov = bmp[j * w + i];
            if (cov == 0) continue;
            int dx = x + ox + i;
            int dy = baseline + oy + j;
            uint32_t dstc = dst.get_pixel(dx, dy);
            uint8_t dr = (dstc >> 0) & 0xFF, dg = (dstc >> 8) & 0xFF, db = (dstc >> 16) & 0xFF;
            int da = (dstc >> 24) & 0xFF;
            int sa = (fa * cov) / 255;  // effective source alpha
            int oa = sa > da ? sa : da;
            uint8_t orr = (uint8_t)((fr * sa + dr * (255 - sa)) / 255);
            uint8_t og = (uint8_t)((fg * sa + dg * (255 - sa)) / 255);
            uint8_t ob = (uint8_t)((fb * sa + db * (255 - sa)) / 255);
            dst.set_pixel(dx, dy, pack_rgba(orr, og, ob, (uint8_t)oa));
        }
    }
    std::free(bmp);
}

Font* load_ttf_font(const char* path, const char* fallback_path) {
    auto* f = new TTFont;
    if (!f->load(path)) {
        delete f;
        return nullptr;
    }
    if (fallback_path) {
        auto* fb = new TTFont;
        if (fb->load(fallback_path))
            f->set_fallback(fb);
        else
            delete fb;  // missing fallback is non-fatal
    }
    return f;
}

}  // namespace xjgui

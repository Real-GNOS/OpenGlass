// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include <cstdint>

// Forward declaration of the type from the vendored stb_truetype.h (global
// namespace). Kept out of the xjgui namespace so TTFont's member resolves to
// the real stb type.
struct stbtt_fontinfo;

namespace xjgui {

// A renderable font. Implementations are fully portable: they only draw glyph
// bits into a Pixmap, so a new font never requires backend changes.
//
// The interface is size-aware. `size` uses the XJ380 logical font-size scale:
// XJ380's TTF renderer draws at 2x the supplied value (font/ttf/ttf.cpp uses
// `pixels = size * 2`), and TTFont preserves that behavior so the ported UI
// constants keep their original proportions. BitmapFont ignores `size`
// (fixed 8x16). All text in the framework ultimately flows through these
// methods, so the desktop can render with the OS's TrueType font.
class Font {
public:
    virtual ~Font() = default;
    virtual int height(int size = 0) const = 0;
    virtual int char_width(uint32_t codepoint, int size = 0) const = 0;
    virtual void render(Pixmap& dst, int x, int y, uint32_t codepoint, uint32_t color,
                        int size = 0) const = 0;

    // Width of `utf8` (length `len`, or NUL-terminated if len<0) in pixels.
    int measure(const char* utf8, int size = 0, int len = -1) const;
    // Draw `utf8` starting at (x,y). Returns the x just past the text.
    void render_text(Pixmap& dst, int x, int y, const char* utf8, uint32_t color,
                     int size = 0, int len = -1) const;
};

// Built-in 8x16 half-width bitmap font (bundled as fonts/hankaku.bin, embedded
// at build time into font_data.inc). No external dependency: this is what makes
// the framework self-contained and trivially portable.
class BitmapFont : public Font {
public:
    BitmapFont() = default;
    int height(int = 0) const override { return 16; }
    int char_width(uint32_t, int = 0) const override { return 8; }
    void render(Pixmap& dst, int x, int y, uint32_t codepoint, uint32_t color,
                int = 0) const override;

private:
    const uint8_t* glyph(uint32_t codepoint) const;
};

// Scalable TrueType font (uses vendored stb_truetype). Load from a .ttf file.
class TTFont : public Font {
public:
    TTFont();
    ~TTFont() override;
    bool load(const char* path);
    // Glyphs missing from this font fall back to `fb` (e.g. a CJK companion).
    void set_fallback(TTFont* fb) { fallback_ = fb; }
    int height(int size = 0) const override { return size > 0 ? size * 2 : 32; }
    int char_width(uint32_t cp, int size = 0) const override;
    void render(Pixmap& dst, int x, int y, uint32_t cp, uint32_t color,
                int size = 0) const override;

private:
    uint8_t* data_ = nullptr;
    struct stbtt_fontinfo* info_ = nullptr;
    TTFont* fallback_ = nullptr;
};

// Load a TrueType font from `path`. Returns nullptr on failure. `fallback_path`
// (optional) is used for codepoints missing from the primary font (e.g. CJK).
Font* load_ttf_font(const char* path, const char* fallback_path = nullptr);

// Process-wide default font instance (lazy-initialized bitmap font).
const Font* default_font();

}  // namespace xjgui

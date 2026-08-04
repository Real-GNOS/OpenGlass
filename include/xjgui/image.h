// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include <cstdint>

namespace xjgui {

// PNG / image support (vendored stb_image + stb_image_resize). All images are
// normalized to RGBA8 straight-alpha Pixmaps, matching the kernel's
// PrintPicture_blend behavior (see graphics/image/image.cpp).

// Load an image file as an RGBA8 Pixmap. Returns false on failure (out keeps
// width==0).
bool load_png(const char* path, Pixmap& out);

// Resize an RGBA8 Pixmap to (w,h) via high-quality resampling.
Pixmap resize_png(const Pixmap& src, int w, int h);

// Composite `src` onto `dst` at (x,y) using straight-alpha "over" blending with
// an extra global alpha multiplier [0..255] (255 = use source alpha as-is).
void blend_png(Pixmap& dst, int x, int y, const Pixmap& src, uint8_t global_alpha = 255);

// Encode an RGBA8 Pixmap to a PNG file (zlib). Used by the offscreen self-test
// so the desktop can be screenshotted on a headless host.
bool write_png(const char* path, const Pixmap& src);

}  // namespace xjgui

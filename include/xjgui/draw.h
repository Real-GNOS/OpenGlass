// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include "xjgui/font.h"
#include <cstdint>

namespace xjgui {

// 2D raster primitives. All of these operate purely on a Pixmap, so they work
// identically on every platform (the backend only ever sees the final Pixmap).

void fill_rect(Pixmap& dst, int x, int y, int w, int h, uint32_t color);
void rect(Pixmap& dst, int x, int y, int w, int h, uint32_t color);

// xapi_DrawRect-compatible variants: the corners are INCLUSIVE, exactly like
// the kernel's xapi_DrawRect(handle, x1, y1, x2, y2, color, fill). Ported UI
// code uses these so coordinates can be copied 1:1 out of the XJ380 sources.
void kfill_rect(Pixmap& dst, int x1, int y1, int x2, int y2, uint32_t color);
void kframe_rect(Pixmap& dst, int x1, int y1, int x2, int y2, uint32_t color);

// Alpha-compositing counterparts of fill_rect/kfill_rect: the alpha channel of
// `color` is honoured instead of overwriting the destination. The glass shell
// furniture (dock, top bar, start menu) needs these — a plain fill with a
// translucent colour just stores the colour and looks solid once the frame is
// presented on an opaque surface.
void blend_rect(Pixmap& dst, int x, int y, int w, int h, uint32_t color);
void kblend_rect(Pixmap& dst, int x1, int y1, int x2, int y2, uint32_t color);

void hline(Pixmap& dst, int x0, int x1, int y, uint32_t color);
void vline(Pixmap& dst, int y0, int y1, int x, uint32_t color);
void line(Pixmap& dst, int x0, int y0, int x1, int y1, uint32_t color);

// Copy a sub-rectangle of `src` onto `dst` at (dx,dy). `color_key` (default
// 0xFFFFFFFF) is skipped per-pixel when it matches the source pixel.
void blit(Pixmap& dst, int dx, int dy, const Pixmap& src, int sx, int sy, int sw, int sh,
          uint32_t color_key = 0xFFFFFFFF);

// Convenience text helper using the default font.
inline void draw_text(Pixmap& dst, int x, int y, const char* utf8, uint32_t color,
                      int len = -1) {
    default_font()->render_text(dst, x, y, utf8, color, len);
}

}  // namespace xjgui

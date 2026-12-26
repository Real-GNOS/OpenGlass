// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/xjgui.h"

// Tiny shared helpers for application content. Deliberately thin: the point is
// that ported XJ380 UI code reads like the original, with kernel color literals
// and xapi_DrawRect-style inclusive coordinates.

namespace xjapp {

using xjgui::Pixmap;
using xjgui::kcolor;

inline const xjgui::Font& fnt() { return *xjgui::xapp_font(); }

inline void tx(Pixmap& c, int x, int y, const char* s, uint32_t col, int size) {
    fnt().render_text(c, x, y, s, col, size);
}

inline int tw(const char* s, int size) { return fnt().measure(s, size); }

// xapi_DrawRect(handle, x1, y1, x2, y2, color, true)
inline void box(Pixmap& c, int x1, int y1, int x2, int y2, uint32_t col) {
    xjgui::kfill_rect(c, x1, y1, x2, y2, col);
}

// xapi_DrawRect(handle, x1, y1, x2, y2, color, false)
inline void outline(Pixmap& c, int x1, int y1, int x2, int y2, uint32_t col) {
    xjgui::kframe_rect(c, x1, y1, x2, y2, col);
}

// Draw `s` clipped to `max_w` pixels, appending an ellipsis when it overflows.
void tx_clip(Pixmap& c, int x, int y, const char* s, uint32_t col, int size, int max_w);

// Render a layout authored for (aw, ah) into a content rectangle of any size.
// The desktop scales window sizes from its 1280x768 baseline, so a ported
// fixed-pixel UI would otherwise be clipped or squashed; the finished canvas is
// resampled uniformly instead. Map clicks back with the same ratio the caller
// used (see the apps that remember their last painted size).
void draw_authored(Pixmap& dst, int aw, int ah, void (*paint)(Pixmap&));

// The kernel's vertical scroll bar widget (graphics/components/scroll_bar.cpp):
// 0xe7eef6ff track, 0x9eafc5ff border, 0xb8c7d9ff thumb, thumb inset 2px.
void scrollbar_v(Pixmap& c, int x1, int y1, int x2, int y2, int thumb_y1, int thumb_y2);

// Blend resources/icons/<name>.png at `size` x `size`. A missing asset is a
// no-op, so an incomplete resource tree never crashes an application.
void icon(Pixmap& c, int x, int y, const char* name, int size);

}  // namespace xjapp

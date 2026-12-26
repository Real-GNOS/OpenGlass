// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

// X11's X.h ships a pile of single-word macros in its "do not use" section, and
// `CursorShape` is one of them (`#define CursorShape 0`). Anything that includes
// Xlib before this header would otherwise turn the enum below into `enum class 0`.
// Undefine the few that collide; Xlib itself never reads them.
#ifdef CursorShape
#undef CursorShape
#endif

#include "xjgui/pixmap.h"

namespace xjgui {

// Software mouse cursor, replicated from the XJ380 kernel's bitmaps in
// include/graphics/mouse.hpp. Three shapes are supported; the kernel draws
// the standard arrow as 10x21 (top-left of the 11x22 array), the horizontal
// resize as 25x13, and the vertical resize as 13x25.
enum class CursorShape {
    Arrow,       // standard pointer
    Horizontal,  // left/right resize (mouse_horizontal[13][26])
    Vertical,    // up/down resize   (mouse_vertical[25][14])
};

// Draw the cursor at (x,y) (top-left hotspot at 0,0) onto `screen`. Color map
// matches the kernel: '@' = black outline, 'w' = white fill, '.' = transparent.
void draw_cursor(Pixmap& screen, int x, int y, CursorShape shape = CursorShape::Arrow);

// Width/height the cursor will occupy for a given shape (used by the desktop to
// know which pixels to restore beneath the cursor between frames).
int cursor_w(CursorShape shape);
int cursor_h(CursorShape shape);

}  // namespace xjgui

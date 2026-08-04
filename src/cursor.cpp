// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Software mouse cursor for XJGUI, copied verbatim from the XJ380 kernel's
// include/graphics/mouse.hpp bitmaps (mouse / mouse_horizontal / mouse_vertical)
// and the compositing in driver/ps2/mouse.cpp::redraw_mouse_cursor.
//   '@' = black outline, 'w' = white fill, '.' = transparent.

#include "xjgui/cursor.h"

namespace xjgui {

// Standard arrow: 22 rows x 11 cols. The kernel renders the top-left 10x21.
static const char kMouseArrow[22][11] = {
    "@.........",
    "@@........",
    "@w@.......",
    "@ww@......",
    "@www@.....",
    "@wwww@....",
    "@wwwww@...",
    "@wwwwww@..",
    "@wwwwwww@.",
    "@wwwwwwww@",
    "@wwww@@@@@",
    "@www@.....",
    "@ww@..@@@.",
    "@w@..@ww@.",
    "@@..@www@.",
    "@..@wwww@.",
    "....@wwww@",
    ".....@www@",
    "......@ww@",
    ".......@w@",
    "........@@"};

// Left/right resize: 13 rows x 26 cols -> drawn 25 wide x 13 tall.
static const char kMouseHorizontal[13][26] = {
    "......@@@...@...@@@......",
    ".....@w@...@w@...@w@.....",
    "....@w@...@www@...@w@....",
    "...@w@...@wwwww@...@w@...",
    "..@w@...@wwwwwww@...@w@..",
    ".@w@...@wwwwwwwww@...@w@.",
    "@w@...@wwwwwwwwwww@...@w@",
    ".@w@...@wwwwwwwww@...@w@.",
    "..@w@...@wwwwwww@...@w@..",
    "...@w@...@wwwww@...@w@...",
    "....@w@...@www@...@w@....",
    ".....@w@...@w@...@w@.....",
    "......@@@...@...@@@......"};

// Up/down resize: 25 rows x 14 cols -> drawn 13 wide x 25 tall.
static const char kMouseVertical[25][14] = {
    "......@......",
    ".....@w@.....",
    "....@w@w@....",
    "...@w@.@w@...",
    "..@w@...@w@..",
    ".@w@..@..@w@.",
    "@w@..@w@..@w@",
    "@@..@www@..@@",
    "@..@wwwww@..@",
    "..@wwwwwww@..",
    ".@wwwwwwwww@.",
    "@wwwwwwwwwww@",
    ".@wwwwwwwww@.",
    "..@wwwwwww@..",
    "@..@wwwww@..@",
    "@@..@www@..@@",
    "@w@..@w@..@w@",
    ".@w@..@..@w@.",
    "..@w@...@w@..",
    "...@w@.@w@...",
    "....@w@w@....",
    ".....@w@.....",
    "......@......"};

int cursor_w(CursorShape shape) {
    switch (shape) {
        case CursorShape::Horizontal: return 25;
        case CursorShape::Vertical:   return 13;
        case CursorShape::Arrow:
        default:                      return 10;
    }
}

int cursor_h(CursorShape shape) {
    switch (shape) {
        case CursorShape::Horizontal: return 13;
        case CursorShape::Vertical:   return 25;
        case CursorShape::Arrow:
        default:                      return 21;
    }
}

void draw_cursor(Pixmap& screen, int x, int y, CursorShape shape) {
    int w = cursor_w(shape);
    int h = cursor_h(shape);
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            char p = '.';
            if (shape == CursorShape::Horizontal)      p = kMouseHorizontal[j][i];
            else if (shape == CursorShape::Vertical)   p = kMouseVertical[j][i];
            else                                       p = kMouseArrow[j][i];
            if (p == '.') continue;
            uint32_t col = (p == 'w') ? pack_rgba(255, 255, 255, 255)   // white fill
                                      : pack_rgba(0, 0, 0, 255);         // black outline
            screen.set_pixel(x + i, y + j, col);
        }
    }
}

}  // namespace xjgui

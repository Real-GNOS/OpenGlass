// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 计算器 — port of XJ380's user/calc/calc.rs (Rust, x3api) to the XJGUI
// application contract.
//
// The port is deliberately mechanical: every coordinate, colour and the whole
// arithmetic state machine are the ones in the XJ380 source, drawn with
// kfill_rect/kframe_rect whose corners are inclusive exactly like
// xapi_DrawRect. What changes is only the plumbing:
//
//   xapi_CreateWindow / SetMsgPrcor / xapi_RefreshWindow
//       -> the AppContent draw/key/click callbacks (the shell owns the window)
//   MSG_LBUTTON(handle, x, y)   -> calc_click()
//   MSG_CHAR / MSG_SPCHAR       -> calc_key()
//   MSG_RESIZE                  -> the draw callback is simply handed a
//                                  differently sized Pixmap; the 380x480 block
//                                  is centred instead of redrawn in place
//
// The layout is authored for 380x480 (XJ380's default) and centred when the
// window is larger, which is what calc.rs's calc_origin_x/calc_origin_y do.

#include "../common/xjgui_app.h"
#include "../common/paint.h"
#include "xjgui/image.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xjapp {

using namespace xjgui;

namespace {

// -- palette (calc.rs: COLOR_*) --------------------------------------------
const uint32_t CC_BACKGROUND = kcolor(0xf5f7faff);
const uint32_t CC_DISPLAY_BG = kcolor(0xffffffff);
const uint32_t CC_DISPLAY_BORDER = kcolor(0xd1d9e6ff);
const uint32_t CC_NUMBER_BG = kcolor(0xe3e8f0ff);
const uint32_t CC_OPERATOR_BG = kcolor(0xa0aec0ff);
const uint32_t CC_EQUAL_BG = kcolor(0x4c6ef5ff);
const uint32_t CC_FUNCTION_BG = kcolor(0xf0b429ff);
const uint32_t CC_TEXT_DARK = kcolor(0x2d3748ff);
const uint32_t CC_TEXT_LIGHT = kcolor(0xffffffff);

// -- authored geometry (calc.rs: CALC_WINDOW_*) ----------------------------
const int CW = 380;
const int CH = 480;
const int BTN_W = 75;
const int BTN_H = 60;
const int BTN_STEP_X = 85;   // 20 -> 105 -> 190 -> 275
const int ROW_1 = 110;
const int ROW_2 = 180;
const int ROW_3 = 250;
const int ROW_4 = 320;
const int ROW_5 = 390;
const int WIDE_W = 160;

struct Calc {
    char display[32] = "0";
    long long operand1 = 0;
    long long operand2 = 0;
    long long result = 0;
    char operation = 0;
    bool new_operand = true;
};

Calc g_calc;

// Last content size painted. The click callback only gets content-local
// coordinates, so remembering the size painted in is what lets the centred
// layout map a click back to the authored 380x480 grid.
int g_last_w = CW, g_last_h = CH;

int disp_len() { return (int)std::strlen(g_calc.display); }

void set_display(const char* text) {
    std::memset(g_calc.display, 0, sizeof(g_calc.display));
    std::snprintf(g_calc.display, sizeof(g_calc.display), "%s", text);
}

void set_display_int(long long v) {
    std::snprintf(g_calc.display, sizeof(g_calc.display), "%lld", v);
}

long long display_int() { return std::strtoll(g_calc.display, nullptr, 10); }

void calc_reset() {
    set_display("0");
    g_calc.operand1 = g_calc.operand2 = g_calc.result = 0;
    g_calc.operation = 0;
    g_calc.new_operand = true;
}

void handle_number(int num) {
    if (g_calc.new_operand) {
        set_display("0");
        g_calc.new_operand = false;
    }
    // calc.rs caps the entry at 8 characters; keep it: the display box is
    // 310 px wide and 8 digits at size 24 is what fits.
    if (disp_len() >= 8) return;
    if (g_calc.display[0] == '0' && g_calc.display[1] == 0) {
        g_calc.display[0] = (char)('0' + num);
        g_calc.display[1] = 0;
        return;
    }
    int len = disp_len();
    if (len + 1 < (int)sizeof(g_calc.display)) {
        g_calc.display[len] = (char)('0' + num);
        g_calc.display[len + 1] = 0;
    }
}

void perform_calculation() {
    g_calc.operand2 = display_int();
    switch (g_calc.operation) {
        case '+': g_calc.result = g_calc.operand1 + g_calc.operand2; break;
        case '-': g_calc.result = g_calc.operand1 - g_calc.operand2; break;
        case '*': g_calc.result = g_calc.operand1 * g_calc.operand2; break;
        case '/':
            if (g_calc.operand2 == 0) {
                set_display("Error");
                g_calc.new_operand = true;
                return;
            }
            g_calc.result = g_calc.operand1 / g_calc.operand2;
            break;
        default: g_calc.result = g_calc.operand2; break;
    }
    set_display_int(g_calc.result);
    g_calc.new_operand = true;
    g_calc.operation = 0;
}

void handle_operator(char op) {
    if (g_calc.operation != 0 && !g_calc.new_operand) perform_calculation();
    g_calc.operand1 = display_int();
    g_calc.operation = op;
    g_calc.new_operand = true;
}

void handle_backspace() {
    if (g_calc.new_operand || (g_calc.display[0] == '0' && g_calc.display[1] == 0)) return;
    int len = disp_len();
    if (len <= 1) {
        set_display("0");
        g_calc.new_operand = true;
    } else {
        g_calc.display[len - 1] = 0;
    }
}

void handle_negate() {
    if (g_calc.display[0] == '0' && g_calc.display[1] == 0) return;
    set_display_int(-display_int());
    g_calc.new_operand = true;
}

// -- drawing (calc.rs: draw_*) --------------------------------------------

// The authored canvas is exactly 380x480; fitting to a differently sized
// content rectangle happens once, in calc_draw(), by resampling the finished
// grid. Doing it here instead would mean scaling every coordinate by hand.
const int ORIGIN_X = 0;
const int ORIGIN_Y = 0;

void draw_button(Pixmap& c, int ox, int oy, int x, int y, int w, const char* label, int size,
                 uint32_t bg, uint32_t fg) {
    int bx = ox + x, by = oy + y;
    box(c, bx, by, bx + w, by + BTN_H, bg);
    outline(c, bx, by, bx + w, by + BTN_H, CC_DISPLAY_BORDER);
    // Centred, which is what rust_text::draw_in_rect did inside the button.
    int tx_x = bx + (w - tw(label, size)) / 2;
    int tx_y = by + (BTN_H - fnt().height(size)) / 2;
    tx(c, tx_x, tx_y, label, fg, size);
}

// Paints the authored 380x480 layout with its origin at (0,0).
void calc_paint(Pixmap& c) {
    const int ox = ORIGIN_X, oy = ORIGIN_Y;

    box(c, 0, 0, CW - 1, CH - 1, CC_BACKGROUND);
    tx(c, ox + 120, oy + 10, "计算器", CC_TEXT_DARK, 20);

    // Display: 20,44 -> 340,100, right-aligned value.
    box(c, ox + 20, oy + 44, ox + 340, oy + 100, CC_DISPLAY_BG);
    outline(c, ox + 20, oy + 44, ox + 340, oy + 100, CC_DISPLAY_BORDER);
    {
        int w = tw(g_calc.display, 24);
        int x = ox + 330 - w;
        if (x < ox + 30) x = ox + 30;
        tx(c, x, oy + 44 + (56 - fnt().height(24)) / 2, g_calc.display, CC_TEXT_DARK, 24);
    }

    const int c0 = 20 + 0 * BTN_STEP_X;
    const int c1 = 20 + 1 * BTN_STEP_X;
    const int c2 = 20 + 2 * BTN_STEP_X;
    const int c3 = 20 + 3 * BTN_STEP_X;

    draw_button(c, ox, oy, c0, ROW_1, BTN_W, "C", 20, CC_FUNCTION_BG, CC_TEXT_LIGHT);
    draw_button(c, ox, oy, c1, ROW_1, BTN_W, "<-", 20, CC_FUNCTION_BG, CC_TEXT_LIGHT);
    draw_button(c, ox, oy, c2, ROW_1, BTN_W, "+/-", 20, CC_FUNCTION_BG, CC_TEXT_LIGHT);
    draw_button(c, ox, oy, c3, ROW_1, BTN_W, "/", 20, CC_OPERATOR_BG, CC_TEXT_LIGHT);

    draw_button(c, ox, oy, c0, ROW_2, BTN_W, "7", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c1, ROW_2, BTN_W, "8", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c2, ROW_2, BTN_W, "9", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c3, ROW_2, BTN_W, "*", 20, CC_OPERATOR_BG, CC_TEXT_LIGHT);

    draw_button(c, ox, oy, c0, ROW_3, BTN_W, "4", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c1, ROW_3, BTN_W, "5", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c2, ROW_3, BTN_W, "6", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c3, ROW_3, BTN_W, "-", 20, CC_OPERATOR_BG, CC_TEXT_LIGHT);

    draw_button(c, ox, oy, c0, ROW_4, BTN_W, "1", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c1, ROW_4, BTN_W, "2", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c2, ROW_4, BTN_W, "3", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c3, ROW_4, BTN_W, "+", 20, CC_OPERATOR_BG, CC_TEXT_LIGHT);

    draw_button(c, ox, oy, c0, ROW_5, WIDE_W, "0", 20, CC_NUMBER_BG, CC_TEXT_DARK);
    draw_button(c, ox, oy, c2, ROW_5, BTN_W, "=", 20, CC_EQUAL_BG, CC_TEXT_LIGHT);
}

// -- input (calc.rs: BUTTONS / button_id_at / process_button) --------------
struct Hit {
    int id, x, y, w, h;
};

const Hit kHits[] = {
    {300, 20, ROW_1, BTN_W, BTN_H},     {301, 105, ROW_1, BTN_W, BTN_H},
    {302, 190, ROW_1, BTN_W, BTN_H},    {203, 275, ROW_1, BTN_W, BTN_H},
    {107, 20, ROW_2, BTN_W, BTN_H},     {108, 105, ROW_2, BTN_W, BTN_H},
    {109, 190, ROW_2, BTN_W, BTN_H},    {202, 275, ROW_2, BTN_W, BTN_H},
    {104, 20, ROW_3, BTN_W, BTN_H},     {105, 105, ROW_3, BTN_W, BTN_H},
    {106, 190, ROW_3, BTN_W, BTN_H},    {201, 275, ROW_3, BTN_W, BTN_H},
    {101, 20, ROW_4, BTN_W, BTN_H},     {102, 105, ROW_4, BTN_W, BTN_H},
    {103, 190, ROW_4, BTN_W, BTN_H},    {200, 275, ROW_4, BTN_W, BTN_H},
    {100, 20, ROW_5, WIDE_W, BTN_H},    {204, 190, ROW_5, BTN_W, BTN_H},
};

void press(int id) {
    if (id >= 100 && id <= 109) {
        handle_number(id - 100);
        return;
    }
    switch (id) {
        case 200: handle_operator('+'); break;
        case 201: handle_operator('-'); break;
        case 202: handle_operator('*'); break;
        case 203: handle_operator('/'); break;
        case 204:
            if (g_calc.operation != 0) perform_calculation();
            break;
        case 300: calc_reset(); break;
        case 301: handle_backspace(); break;
        case 302: handle_negate(); break;
        default: break;
    }
}

}  // namespace

void calc_draw(Pixmap& c) {
    g_last_w = c.width;
    g_last_h = c.height;
    if (c.width == CW && c.height == CH) {
        calc_paint(c);
        return;
    }
    // 380x480 is XJ380's authored size. The desktop scales window sizes to the
    // screen, so the grid is rendered once at its own resolution and resampled
    // into whatever rectangle the shell handed us — uniformly, which keeps the
    // buttons square instead of squashing them.
    static Pixmap grid;
    if (grid.width != CW || grid.height != CH) grid.allocate(CW, CH, PixelFormat::RGBA8888);
    calc_paint(grid);
    Pixmap fitted = resize_png(grid, c.width, c.height);
    if (fitted.width == c.width && fitted.height == c.height) {
        for (int y = 0; y < c.height; ++y)
            std::memcpy(c.row(y), fitted.row(y), (size_t)c.width * 4);
    }
}

void calc_key(int key, int mods) {
    (void)mods;
    if (key >= '0' && key <= '9') {
        handle_number(key - '0');
        return;
    }
    switch (key) {
        case '+': case '-': case '*': case '/':
            handle_operator((char)key);
            break;
        case '=':
        case KEY_ENTER:
            if (g_calc.operation != 0) perform_calculation();
            break;
        case KEY_BACKSPACE:
            handle_backspace();
            break;
        case 'c': case 'C':
        case KEY_ESC:
            calc_reset();
            break;
        default:
            break;
    }
}

void calc_click(int x, int y, int button) {
    if (button != 0) return;  // left button only, like MSG_LBUTTON
    // Clicks arrive in content coordinates; the 380x480 block may be centred
    // inside a bigger content rectangle, so undo the offset the painter used.
    const int cx = g_last_w > 0 ? x * CW / g_last_w : x;
    const int cy = g_last_h > 0 ? y * CH / g_last_h : y;
    for (const Hit& h : kHits) {
        if (cx >= h.x && cx <= h.x + h.w && cy >= h.y && cy <= h.y + h.h) {
            press(h.id);
            return;
        }
    }
}

}  // namespace xjapp

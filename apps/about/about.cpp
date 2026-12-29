// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 关于 XJ380 — port of XJ380's user/xjver/xjver.rs (Rust, x3api).
//
// 520x360, the same header band, logo plate, label/value rows and OK button as
// the original. Two things had to be re-pointed rather than copied:
//
//   xapi_GetSystemVersion()      -> a string built here: the XJGUI port
//                                   identity plus the Linux kernel release
//   include_bytes!(kernel/...)   -> uname(2) through <sys/utsname.h>, since the
//                                   XJ380 kernel's build_settings.h does not
//                                   exist in this tree
//
// xapi_Button() drew the kernel's default button widget; this draws that look
// (76x28 rounded plate) with the plain raster primitives so it matches the rest
// of the ported UIs.

#include "../common/xjgui_app.h"
#include "../common/paint.h"

#include <sys/utsname.h>

#include <cstdio>
#include <cstring>

namespace xjapp {

using namespace xjgui;

namespace {

const int AW = 520;  // authored size, xjver.rs: WINDOW_WIDTH/HEIGHT
const int AH = 360;

const uint32_t AB_BG = kcolor(0xf5f9ffff);
const uint32_t AB_PANEL = kcolor(0xffffffff);
const uint32_t AB_BLUE = kcolor(0x0078d4ff);
const uint32_t AB_BLUE_DARK = kcolor(0x005a9eff);
const uint32_t AB_TEXT = kcolor(0x1f2937ff);
const uint32_t AB_MUTED = kcolor(0x526172ff);
const uint32_t AB_LINE = kcolor(0xd7e3f0ff);
const uint32_t AB_LOGO_BG = kcolor(0xe7f1fbff);
const uint32_t AB_WHITE = kcolor(0xffffffff);

// OK button plate (xapi_Button's default widget size, bottom right).
const int OK_X = 426, OK_Y = 312, OK_W = 76, OK_H = 28;

// Last content size painted; clicks arrive in content coordinates.
int g_paint_w = AW, g_paint_h = AH;

void fill(Pixmap& c, int x1, int y1, int x2, int y2, uint32_t col) { box(c, x1, y1, x2, y2, col); }

void text(Pixmap& c, int x, int y, const char* s, uint32_t col, int size) {
    tx(c, x, y, s, col, size);
}

// Product name shrinks until it fits 318 px, exactly like xjver.rs.
int fit_size(const char* s, int start, int floor, int max_w) {
    int size = start;
    while (size > floor && tw(s, size) > max_w) --size;
    return size;
}

void system_version(char* out, size_t n) {
    utsname u;
    std::memset(&u, 0, sizeof(u));
    // sysname 必须来自 uname(2)，不能写死 "Linux"：在 FreeBSD 上（或挂了
    // 身份 shim 的进程里）它会是 XSK，这台机器的身份层就体现在这一行。
    if (uname(&u) == 0)
        std::snprintf(out, n, "XJGUI 1.0 · %s %s", u.sysname, u.release);
    else
        std::snprintf(out, n, "XJGUI 1.0 · Linux x86-64");
}

void paint_about(Pixmap& c) {
    // Window background + the white card the info sits on.
    fill(c, 0, 0, AW - 1, AH - 1, AB_BG);
    fill(c, 18, 88, AW - 19, 296, AB_PANEL);

    // Header band.
    fill(c, 0, 0, AW - 1, 72, AB_BLUE);
    fill(c, 0, 68, AW - 1, 72, AB_BLUE_DARK);
    text(c, 24, 18, "关于 XJ380", AB_WHITE, 24);
    text(c, 26, 50, "星纪桌面系统", kcolor(0xeaf6ffff), 11);

    // Logo plate with the blue rules above and below it.
    fill(c, 30, 100, 137, 207, AB_LOGO_BG);
    fill(c, 30, 100, 137, 103, AB_BLUE);
    fill(c, 30, 204, 137, 207, AB_BLUE);
    icon(c, 46, 124, "xjver", 76);  // resources/icons/xjver.png (XJ380's logo)

    // Info block.
    const char* product = "XJ380 操作系统";
    text(c, 168, 98, product, AB_TEXT, fit_size(product, 22, 16, 486 - 168));

    char ver[96];
    system_version(ver, sizeof(ver));
    tx_clip(c, 170, 134, ver, AB_MUTED, 12, 306);

    fill(c, 168, 172, 476, 173, AB_LINE);

    const char* kernel_label = "内核版本";
    const char* system_label = "系统类型";
    int label_w = tw(kernel_label, 11) > tw(system_label, 11) ? tw(kernel_label, 11)
                                                             : tw(system_label, 11);
    int value_x = 252 > 170 + label_w + 16 ? 252 : 170 + label_w + 16;

    utsname u;
    std::memset(&u, 0, sizeof(u));
    const char* kernel_value = uname(&u) == 0 ? u.release : "Linux";

    text(c, 170, 194, kernel_label, AB_MUTED, 11);
    tx_clip(c, value_x, 194, kernel_value, AB_TEXT, 11, 476 - value_x);
    text(c, 170, 222, system_label, AB_MUTED, 11);
    text(c, value_x, 222, "64 位操作系统，x86_64 处理器", AB_TEXT, 11);

    text(c, 30, 250, "Copyright (C) XINGJI Interactive Software 2017 - 2026", AB_MUTED, 10);
    text(c, 30, 272, "按“原样”提供，用于 XJ380 桌面环境", AB_MUTED, 10);

    // OK button.
    fill(c, OK_X, OK_Y, OK_X + OK_W, OK_Y + OK_H, AB_BLUE);
    fill(c, OK_X + 1, OK_Y + 1, OK_X + OK_W - 1, OK_Y + OK_H - 1, kcolor(0x1a86e0ff));
    text(c, OK_X + (OK_W - tw("确定", 11)) / 2, OK_Y + (OK_H - fnt().height(11)) / 2, "确定",
         AB_WHITE, 11);
}

}  // namespace

void about_draw(Pixmap& c) {
    g_paint_w = c.width;
    g_paint_h = c.height;
    draw_authored(c, AW, AH, paint_about);
}

void about_key(int key, int mods) {
    (void)mods;
    if (key == KEY_ENTER || key == KEY_ESC) xapp_close(XAPP_ABOUT);
}

void about_click(int x, int y, int button) {
    if (button != 0) return;
    // Content -> authored canvas, the inverse of what draw_authored() did.
    const int ax = g_paint_w > 0 ? x * AW / g_paint_w : x;
    const int ay = g_paint_h > 0 ? y * AH / g_paint_h : y;
    if (ax >= OK_X && ax <= OK_X + OK_W && ay >= OK_Y && ay <= OK_Y + OK_H)
        xapp_close(XAPP_ABOUT);
}

}  // namespace xjapp

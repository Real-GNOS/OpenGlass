// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/xjgui.h"

// The XJGUI application bundle.
//
// Division of labour, mirroring XJ380 itself:
//   * the desktop environment (apps/desktop) decides WHERE a window goes and
//     paints the frame around it;
//   * an application owns everything inside the content rectangle and never
//     touches the frame.
//
// Every application therefore boils down to three optional callbacks operating
// on a content Pixmap whose size the shell chose. The same callbacks drive the
// standalone executables in apps/<name>/main.cpp, so an app behaves identically
// whether it is hosted by the XJGUI desktop or launched on its own under any
// other window manager.

namespace xjapp {

using xjgui::Pixmap;

struct AppContent {
    int id;                                  // xjgui::XApp
    void (*draw)(Pixmap& content);
    void (*key)(int key, int mods);
    void (*click)(int x, int y, int button); // content-local coordinates
};

const AppContent* content_for(int app);

// Install this bundle as the desktop's application opener.
void register_apps();

// Close the window that currently hosts `app` — the About box's 确定 button.
// Hosted by the desktop: the shell closes that window. Running standalone: the
// single-window loop exits. A no-op when the app is not open.
void xapp_close(int app);

// Standalone runner used by apps/<name>/main.cpp. Opens `app` in its own
// top-level window. Pass --frame to paint the XJ380 window chrome inside the
// window (useful when the host window manager is undecorated).
int run_standalone(int app, int argc, char** argv);

// Load the XJ380 desktop fonts (XJ380F + XJ380C fallback) and make them the
// default for both the shell and application content. Returns nullptr when the
// TTFs are missing, in which case the built-in bitmap font stays active.
const xjgui::Font* load_desktop_font();

// ---- per-application content ---------------------------------------------
// XJGUI provides six applications: 终端, 文本编辑器, 文件资源管理器, 系统设置,
// 计算器 (user/calc/calc.rs) and 关于 XJ380 (user/xjver/xjver.rs). The remaining XApp ids
// stay in the registry (they are real XJ380 programs and the launcher lists
// them), but this bundle declines to open them.
void terminal_draw(Pixmap& c);
void terminal_key(int key, int mods);
void terminal_click(int x, int y, int button);

void about_draw(Pixmap& c);
void about_key(int key, int mods);
void about_click(int x, int y, int button);

void calc_draw(Pixmap& c);
void calc_key(int key, int mods);
void calc_click(int x, int y, int button);

void texter_draw(Pixmap& c);
void texter_key(int key, int mods);
void texter_click(int x, int y, int button);
void texter_open(const char* path);

void filemanager_draw(Pixmap& c);
void filemanager_click(int x, int y, int button);
void filemanager_key(int key, int mods);
void filemanager_open(const char* path);

void settings_draw(Pixmap& c);
void settings_click(int x, int y, int button);
void settings_key(int key, int mods);
// Jump straight to a page: "wallpaper", "wallpaper-import", "display", "sound"
// or "about". This is what the desktop's open hint (xapp_take_open_hint) and
// the standalone --page flag feed, so 右键壁纸 -> 显示设置 opens on 显示.
void settings_open(const char* page);

}  // namespace xjapp

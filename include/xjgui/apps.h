// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/font.h"
#include <functional>
#include <vector>

namespace xjgui {

class Desktop;
struct Pixmap;

// The XJ380 application set, matching the ELFs the OS ships in /apps/system and
// /apps/builtin and the static entries of the kernel launcher
// (user/launcher/launcher.rs).
enum XApp {
    XAPP_FILE = 0,   // /apps/system/fmanager.elf   文件资源管理器
    XAPP_SETTINGS,   // /apps/system/ctrlmenu.elf   系统设置
    XAPP_TERMINAL,   // /apps/system/shell.elf      终端
    XAPP_PROCESS,    // /apps/system/taskmgr.elf    任务管理器
    XAPP_ABOUT,      // /apps/system/xjver.elf      关于 XJ380
    XAPP_TEXTER,     // /apps/builtin/texter.elf    文本编辑器
    XAPP_PICTURER,   // /apps/builtin/picturer.elf  图片查看器
    XAPP_CALC,       // /apps/builtin/calc.elf      计算器
    XAPP_BROWSER,    // /apps/builtin/browser.elf   浏览器
    XAPP_COUNT
};

// Static description of an application. The desktop environment uses only this
// metadata: it decides *where* the window goes and draws the frame; the
// application itself owns everything inside the content rectangle.
struct AppInfo {
    int id;
    const char* exe;    // ELF name in the OS image, e.g. "fmanager"
    const char* path;   // absolute path in the OS image
    const char* title;  // window title
    const char* icon;   // icon_pixmap() preference list, see theme.h
    int w, h;           // default CONTENT size, authored for XAPP_BASE_W/H
};

// The table is overlaid with the installed .desktop shortcuts on first use, so
// the icon name comes from the freedesktop entry when one exists.
const AppInfo* xapp_info(int app);

// Reverse lookup used to bind a shortcut's X-XJGUI-App key to an XApp id.
// Returns -1 when `exe` names no bundled application.
int xapp_for_exe(const char* exe);

// The AppInfo sizes are authored for the 1280x768 XJ380 desktop. Opened at
// those literal pixel sizes on a 1920x1080 or larger screen a window looks
// tiny, so scale them by the screen's ratio to that baseline and clamp so the
// framed window still fits. Returns false (outputs untouched) for unknown apps.
const int XAPP_BASE_W = 1280;
const int XAPP_BASE_H = 768;
bool xapp_default_size(int app, int screen_w, int screen_h, int* out_w, int* out_h);

// --- desktop environment <-> application boundary --------------------------
// libxjgui deliberately does not know how any application is drawn. An app
// bundle (see apps/) installs an opener; the desktop calls it when a start-menu
// entry, desktop icon or shortcut is activated.
using AppOpenFn = std::function<int(Desktop&, int)>;

void xapp_set_opener(AppOpenFn fn);
bool xapp_has_opener();

// Ask the installed opener to create the window for `app`; returns the new
// window id, or -1 when no opener is installed / the app is unknown.
int xapp_open(Desktop& d, int app);

// One-shot hint handed to the next application the opener starts, naming the
// screen it should come up on (e.g. the wallpaper context menu asks 系统设置
// for "display"). The opener consumes it; an application that does not
// understand the hint simply opens on its default page.
void xapp_set_open_hint(const char* hint);
const char* xapp_take_open_hint();

// The session's core applications: every installed shortcut carrying
// `X-XJGUI-Core=true`, sorted by app id. Falls back to the file manager and
// the terminal when no shortcuts are installed.
std::vector<int> xapp_core_apps();

// Start the core applications together and lay them out as one centred row in
// the work area. Called on desktop start-up and by the offscreen self-test, so
// a screenshot always shows them.
void open_core_apps(Desktop& d);

// Open a representative set of applications (used by the offscreen self-test so
// one rendered frame shows the whole desktop).
void open_all_apps(Desktop& d);

// Font used by application content (defaults to the built-in bitmap font; the
// shells set the OS TrueType font so Chinese renders).
void xapp_set_font(const Font* f);
const Font* xapp_font();

}  // namespace xjgui

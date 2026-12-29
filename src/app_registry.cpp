// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Application metadata + the desktop <-> application indirection.
//
// The table mirrors the static entries of the kernel launcher
// (user/launcher/launcher.rs) and the window sizes each app requests when it
// calls xapi_CreateWindow.

#include "xjgui/apps.h"
#include "xjgui/desktop.h"
#include "xjgui/desktop_entry.h"
#include "xjgui/theme.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace xjgui {

namespace {

// Built-in defaults. These are all bundled applications, so the icon column
// names XJGUI's own resources/icons artwork; the host icon theme is never
// consulted for them (see icon_pixmap).
const AppInfo kApps[] = {
    {XAPP_FILE,     "fmanager", "/apps/system/fmanager.elf",  "文件资源管理器", "folder",     800, 450},
    {XAPP_SETTINGS, "ctrlmenu", "/apps/system/ctrlmenu.elf",  "系统设置",       "settings",   1024, 768},
    {XAPP_TERMINAL, "shell",    "/apps/system/shell.elf",     "终端",           "terminal",   720, 405},
    {XAPP_PROCESS,  "taskmgr",  "/apps/system/taskmgr.elf",   "任务管理器",     "unknowexe",  860, 520},
    {XAPP_ABOUT,    "xjver",    "/apps/system/xjver.elf",     "关于 XJ380",     "xjver",      520, 360},
    {XAPP_TEXTER,   "texter",   "/apps/builtin/texter.elf",   "未命名 - 文本编辑器", "texter", 900, 620},
    {XAPP_PICTURER, "picturer", "/apps/builtin/picturer.elf", "图片查看器",     "picviewer",  800, 560},
    {XAPP_CALC,     "calc",     "/apps/builtin/calc.elf",     "计算器",         "calc",       320, 420},
    {XAPP_BROWSER,  "browser",  "/apps/builtin/browser.elf",  "浏览器",         "unknowexe", 1024, 640},
};
const size_t kAppCount = sizeof(kApps) / sizeof(kApps[0]);

AppOpenFn g_opener;
const Font* g_app_font = nullptr;
std::string g_open_hint;

// kApps with the installed .desktop shortcuts applied. Built once; the string
// pool keeps the overridden `const char*` fields alive for the process.
std::vector<AppInfo>* g_apps = nullptr;
std::vector<std::string>* g_strings = nullptr;

const char* intern(const std::string& s) {
    g_strings->push_back(s);
    return g_strings->back().c_str();
}

// The shortcuts are the source of truth for what an app is called and which
// icon it uses: an entry's Icon key is a freedesktop theme name, which is how
// the taskbar ends up showing the host desktop environment's artwork.
const std::vector<AppInfo>& apps() {
    if (g_apps) return *g_apps;
    // Reserve up front: interning must not reallocate the pool and invalidate
    // pointers handed out earlier.
    g_strings = new std::vector<std::string>();
    g_strings->reserve(kAppCount * 2);
    g_apps = new std::vector<AppInfo>(kApps, kApps + kAppCount);

    for (AppInfo& info : *g_apps) {
        const DesktopEntry* e = find_desktop_entry_for_app(info.exe);
        if (!e) continue;
        std::string spec = e->icon_spec();
        if (!spec.empty()) info.icon = intern(spec);
    }
    return *g_apps;
}

}  // namespace

const AppInfo* xapp_info(int app) {
    for (const AppInfo& info : apps())
        if (info.id == app) return &info;
    return nullptr;
}

int xapp_for_exe(const char* exe) {
    if (!exe || !*exe) return -1;
    for (const AppInfo& info : apps())
        if (std::string(info.exe) == exe) return info.id;
    return -1;
}

bool xapp_default_size(int app, int screen_w, int screen_h, int* out_w, int* out_h) {
    const AppInfo* info = xapp_info(app);
    if (!info) return false;

    int w = info->w;
    int h = info->h;
    if (screen_w > 0 && screen_h > 0) {
        // Uniform scale (the smaller axis ratio) keeps the authored aspect
        // ratio instead of stretching a window on an ultrawide screen.
        int num = std::min(screen_w * 100 / XAPP_BASE_W, screen_h * 100 / XAPP_BASE_H);
        num = std::max(100, num);  // never shrink below the authored size
        w = w * num / 100;
        h = h * num / 100;
        // Leave room for the chrome, the 24px top bar and the 48px dock.
        w = std::min(w, std::max(220, screen_w - XWM_PAD_X - 32));
        h = std::min(h, std::max(120, screen_h - XWM_PAD_Y - 24 - 48 - 32));
    }
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return true;
}

void xapp_set_opener(AppOpenFn fn) { g_opener = std::move(fn); }
bool xapp_has_opener() { return (bool)g_opener; }

int xapp_open(Desktop& d, int app) {
    if (!g_opener) return -1;
    if (!xapp_info(app)) return -1;
    return g_opener(d, app);
}

void xapp_set_open_hint(const char* hint) { g_open_hint = hint ? hint : ""; }

const char* xapp_take_open_hint() {
    if (g_open_hint.empty()) return nullptr;
    // Held in a second buffer so the caller keeps a valid pointer after the
    // pending hint is cleared.
    static std::string taken;
    taken = g_open_hint;
    g_open_hint.clear();
    return taken.c_str();
}

std::vector<int> xapp_core_apps() {
    std::vector<int> out;
    for (const DesktopEntry& e : desktop_entries()) {
        if (!e.xj_core) continue;
        int app = xapp_for_exe(e.xj_app.c_str());
        if (app >= 0 && std::find(out.begin(), out.end(), app) == out.end()) out.push_back(app);
    }
    // Sorting by app id makes the on-screen order deterministic regardless of
    // the order readdir() happened to return the shortcuts in.
    std::sort(out.begin(), out.end());
    if (out.empty()) out = {XAPP_FILE, XAPP_TERMINAL};  // shortcuts missing
    return out;
}

void open_core_apps(Desktop& d) {
    std::vector<int> ids;
    for (int app : xapp_core_apps()) {
        int id = xapp_open(d, app);
        if (id >= 0) ids.push_back(id);
    }
    if (ids.empty()) return;

    // Lay the session's core windows out as one centred row inside the work
    // area (below the 24px top bar, above the 48px dock) instead of letting
    // them cascade: they start together, so they should look placed, not piled.
    const int kGap = 24;
    const int top = 24, bottom = 48;
    int total = kGap * ((int)ids.size() - 1);
    for (int id : ids)
        if (DesktopWindow* w = d.window(id)) total += w->sheet_w();

    int x = std::max(8, (d.width() - total) / 2);
    for (int id : ids) {
        DesktopWindow* w = d.window(id);
        if (!w) continue;
        int avail = d.height() - top - bottom;
        w->x = x;
        w->y = top + std::max(0, (avail - w->sheet_h()) / 2);
        x += w->sheet_w() + kGap;
    }
}

void open_all_apps(Desktop& d) {
    open_core_apps(d);
    // The self-test frame also wants a non-core app on screen so one rendered
    // image exercises the whole shell.
    xapp_open(d, XAPP_TEXTER);
}

void xapp_set_font(const Font* f) { g_app_font = f; }
const Font* xapp_font() { return g_app_font ? g_app_font : default_font(); }

}  // namespace xjgui

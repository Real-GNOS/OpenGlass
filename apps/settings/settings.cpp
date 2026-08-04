// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 系统设置 — the desktop control panel.
//
// XJ380 ships this as /apps/system/ctrlmenu.elf; the port re-implements it on
// top of xjgui::settings so the shell and the panel share one record. Four
// pages: 桌面与壁纸, 显示, 声音, 关于.
//
// Everything the panel changes is pixel-side (see include/xjgui/settings.h) —
// no mixer, no backlight ioctl — which is what lets the headless --png
// self-test drive the same code the X11 session runs.

#include "../common/xjgui_app.h"
#include "../common/paint.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace xjapp {

using namespace xjgui;

namespace {

// -- palette ---------------------------------------------------------------
// The launcher colors of src/desktop.cpp, opaque: this is window content, so
// there is nothing behind it to show through.
const uint32_t ST_BG = 0xf6f8fbff;
const uint32_t ST_SIDEBAR = 0xe9eff7ff;
const uint32_t ST_CARD = 0xffffffff;
const uint32_t ST_ACCENT = 0x2878f0ff;
const uint32_t ST_TEXT = 0x152235ff;
const uint32_t ST_MUTED = 0x607085ff;
const uint32_t ST_LINE = 0xd8e0ebff;
const uint32_t ST_WHITE = 0xffffffff;
const uint32_t ST_OK = 0x1f8a53ff;
const uint32_t ST_ERR = 0xc0342bff;

// -- geometry --------------------------------------------------------------
const int SB_W = 176;        // sidebar width
const int SB_ROW_H = 38;
const int SB_TOP = 72;
const int PAGE_PAD = 24;     // inset of the page content from the sidebar
const int THUMB_W = 168;     // wallpaper tile
const int THUMB_H = 104;
const int THUMB_GAP = 16;
const int THUMB_TOP = 108;
const int BTN_H = 30;

enum Page {
    PAGE_WALLPAPER = 0,
    PAGE_DISPLAY,
    PAGE_SOUND,
    PAGE_ABOUT,
    PAGE_COUNT,
};

struct PageInfo {
    const char* title;
    const char* subtitle;
    const char* icon;
};

const PageInfo kPages[PAGE_COUNT] = {
    {"桌面与壁纸", "选择或上传桌面背景", "picviewer"},
    {"显示",       "亮度与程序坞",       "settings"},
    {"声音",       "音量与静音",         "settings"},
    {"关于",       "系统与框架信息",     "xjver"},
};

// A wallpaper tile plus its lazily built thumbnail. The Pixmap is kept because
// rescaling a 4K background on every frame would stall the 16ms loop.
struct Tile {
    std::string path;
    std::string name;
    Pixmap thumb;
    bool tried = false;
};

// -- modal file browser (上传壁纸) -----------------------------------------
// Same shape as the texter dialog: the framework has no shared modal-dialog
// primitive, so the panel renders its own. Both "." and ".." are skipped —
// leaving ".." in the list makes Enter on the top row navigate up instead of
// picking the highlighted file.
struct FsEntry {
    std::string name;
    bool is_dir = false;
};

struct FileDialog {
    bool open = false;
    std::string dir = ".";
    std::vector<FsEntry> entries;
    int sel = 0;
    int top = 0;
    int click_sel = -1;
};

struct State {
    int w = 900, h = 560;
    int page = PAGE_WALLPAPER;

    std::vector<Tile> tiles;
    int tiles_gen = -1;  // settings_generation() the tile list was built for

    std::string status;
    uint32_t status_col = ST_MUTED;

    FileDialog dlg;
};

State g;

// -- small paint helpers ---------------------------------------------------
void t(Pixmap& c, int x, int y, const char* s, uint32_t col, int size) {
    tx(c, x, y, s, kcolor(col), size);
}

// A 6px track with a 12px knob, matching draw_slider() in src/desktop.cpp so
// the panel and the start-menu status column look like one widget.
void slider(Pixmap& c, int x1, int x2, int cy, int value) {
    if (x2 <= x1) return;
    int v = std::max(0, std::min(100, value));
    int kx = x1 + (x2 - x1) * v / 100;
    box(c, x1, cy - 3, x2, cy + 2, kcolor(ST_LINE));
    if (kx > x1) box(c, x1, cy - 3, kx, cy + 2, kcolor(ST_ACCENT));
    box(c, kx - 5, cy - 7, kx + 5, cy + 6, kcolor(ST_WHITE));
    outline(c, kx - 5, cy - 7, kx + 5, cy + 6, kcolor(ST_LINE));
}

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool hit(int px, int py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};

void button(Pixmap& c, const Rect& r, const char* label, bool primary) {
    box(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1, kcolor(primary ? ST_ACCENT : ST_WHITE));
    outline(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1, kcolor(primary ? ST_ACCENT : ST_LINE));
    int lw = tw(label, 13);
    t(c, r.x + (r.w - lw) / 2, r.y + (r.h - 15) / 2, label, primary ? ST_WHITE : ST_TEXT, 13);
}

// The section card every setting row sits on.
void card(Pixmap& c, int x, int y, int w, int h) {
    box(c, x, y, x + w - 1, y + h - 1, kcolor(ST_CARD));
    outline(c, x, y, x + w - 1, y + h - 1, kcolor(ST_LINE));
}

int page_x() { return SB_W + PAGE_PAD; }
int page_w() { return std::max(200, g.w - page_x() - PAGE_PAD); }

std::string base_name(const std::string& p) {
    size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

void set_status(const std::string& s, uint32_t col) {
    g.status = s;
    g.status_col = col;
}

// -- wallpaper tiles -------------------------------------------------------
void rebuild_tiles() {
    g.tiles.clear();
    for (const std::string& p : wallpaper_library()) {
        Tile tile;
        tile.path = p;
        tile.name = base_name(p);
        g.tiles.push_back(std::move(tile));
    }
    g.tiles_gen = settings_generation();
}

void ensure_tiles() {
    // The library only changes when something in settings does (an import
    // bumps the generation), so this is a cheap guard, not a per-frame scan.
    if (g.tiles_gen != settings_generation() || g.tiles.empty()) rebuild_tiles();
}

const Pixmap& tile_thumb(Tile& tile) {
    if (!tile.tried) {
        tile.tried = true;
        Pixmap full;
        if (load_png(tile.path.c_str(), full) && full.width > 0)
            tile.thumb = resize_png(full, THUMB_W, THUMB_H);
    }
    return tile.thumb;
}

int tiles_per_row() {
    int n = (page_w() + THUMB_GAP) / (THUMB_W + THUMB_GAP);
    return n < 1 ? 1 : n;
}

Rect tile_rect(int index) {
    int cols = tiles_per_row();
    int r = index / cols, col = index % cols;
    return {page_x() + col * (THUMB_W + THUMB_GAP),
            THUMB_TOP + r * (THUMB_H + THUMB_GAP + 20), THUMB_W, THUMB_H};
}

// -- page: 桌面与壁纸 ------------------------------------------------------
Rect upload_button() { return {page_x(), 62, 108, BTN_H}; }
Rect reset_button() { return {page_x() + 118, 62, 108, BTN_H}; }

void draw_wallpaper_page(Pixmap& c) {
    ensure_tiles();
    t(c, page_x(), 24, "桌面与壁纸", ST_TEXT, 20);
    button(c, upload_button(), "上传壁纸...", true);
    button(c, reset_button(), "恢复默认", false);

    const std::string& current = theme_wallpaper_path();
    for (size_t i = 0; i < g.tiles.size(); ++i) {
        Rect r = tile_rect((int)i);
        if (r.y > g.h) break;  // below the fold; no scrolling yet
        Tile& tile = g.tiles[i];
        bool active = !current.empty() && current == tile.path;

        box(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1, kcolor(0xdfe6efff));
        const Pixmap& th = tile_thumb(tile);
        if (th.width > 0) blend_png(c, r.x, r.y, th);
        else t(c, r.x + 8, r.y + r.h / 2 - 8, "无法预览", ST_MUTED, 12);

        // Two-pixel accent frame marks the wallpaper that is actually applied.
        outline(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1, kcolor(active ? ST_ACCENT : ST_LINE));
        if (active) {
            outline(c, r.x - 1, r.y - 1, r.x + r.w, r.y + r.h, kcolor(ST_ACCENT));
            box(c, r.x, r.y + r.h - 18, r.x + r.w - 1, r.y + r.h - 1, kcolor(ST_ACCENT));
            t(c, r.x + 8, r.y + r.h - 16, "使用中", ST_WHITE, 12);
        }
        tx_clip(c, r.x, r.y + r.h + 4, tile.name.c_str(), kcolor(ST_MUTED), 12, r.w);
    }

    if (g.tiles.empty())
        t(c, page_x(), THUMB_TOP, "壁纸库为空，点击“上传壁纸...”添加图片。", ST_MUTED, 13);
}

// -- page: 显示 ------------------------------------------------------------
Rect bri_track() { return {page_x() + 24, 128, std::max(120, page_w() - 140), 1}; }
Rect dock_toggle() { return {page_x() + page_w() - 60, 214, 44, 26}; }

void draw_display_page(Pixmap& c) {
    const DesktopSettings& s = settings();
    t(c, page_x(), 24, "显示", ST_TEXT, 20);

    card(c, page_x(), 62, page_w(), 108);
    t(c, page_x() + 24, 80, "屏幕亮度", ST_TEXT, 14);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%d%%", s.brightness);
    t(c, page_x() + page_w() - 24 - tw(buf, 13), 81, buf, ST_MUTED, 13);
    Rect bt = bri_track();
    slider(c, bt.x, bt.x + bt.w, bt.y, s.brightness);
    std::snprintf(buf, sizeof(buf), "软件调光，最低 %d%%；点击滑条设置亮度。", kMinBrightness);
    t(c, page_x() + 24, 144, buf, ST_MUTED, 12);

    card(c, page_x(), 186, page_w(), 68);
    t(c, page_x() + 24, 204, "显示程序坞", ST_TEXT, 14);
    t(c, page_x() + 24, 224, "关闭后可在壁纸右键菜单里重新打开。", ST_MUTED, 12);
    Rect tg = dock_toggle();
    icon(c, tg.x, tg.y, s.dock_visible ? "switch_on" : "switch_off", 28);

    int sw_ = 0, sh_ = 0;
    if (display_size(&sw_, &sh_)) {
        std::snprintf(buf, sizeof(buf), "当前分辨率：%d x %d", sw_, sh_);
        t(c, page_x(), 272, buf, ST_MUTED, 12);
    }
}

// -- page: 声音 ------------------------------------------------------------
Rect vol_track() { return {page_x() + 24, 128, std::max(120, page_w() - 140), 1}; }
Rect mute_toggle() { return {page_x() + page_w() - 60, 214, 44, 26}; }

void draw_sound_page(Pixmap& c) {
    const DesktopSettings& s = settings();
    t(c, page_x(), 24, "声音", ST_TEXT, 20);

    card(c, page_x(), 62, page_w(), 108);
    t(c, page_x() + 24, 80, "主音量", ST_TEXT, 14);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%d%%", s.volume);
    t(c, page_x() + page_w() - 24 - tw(buf, 13), 81, buf, ST_MUTED, 13);
    Rect vt = vol_track();
    slider(c, vt.x, vt.x + vt.w, vt.y, s.muted ? 0 : s.volume);
    t(c, page_x() + 24, 144, s.muted ? "已静音" : "点击滑条设置音量。", ST_MUTED, 12);

    card(c, page_x(), 186, page_w(), 68);
    t(c, page_x() + 24, 204, "静音", ST_TEXT, 14);
    t(c, page_x() + 24, 224, "XJGUI 只保存音量状态，不驱动主机混音器。", ST_MUTED, 12);
    Rect mt = mute_toggle();
    icon(c, mt.x, mt.y, s.muted ? "switch_on" : "switch_off", 28);
}

// -- page: 关于 ------------------------------------------------------------
void draw_about_page(Pixmap& c) {
    t(c, page_x(), 24, "关于", ST_TEXT, 20);
    card(c, page_x(), 62, page_w(), 168);

    const Pixmap& logo = icon_pixmap("xjver", 56);
    if (logo.width > 0) blend_png(c, page_x() + 24, 82, logo);

    int tx0 = page_x() + 96;
    t(c, tx0, 84, "XJ380 桌面环境", ST_TEXT, 16);
    t(c, tx0, 108, "XJGUI — 可移植 GUI 框架 (C++17)", ST_MUTED, 12);
    t(c, tx0, 128, "Apache License 2.0 · 详见 NOTICE", ST_MUTED, 12);

    const std::string& wp = theme_wallpaper_path();
    std::string line = "壁纸：" + (wp.empty() ? std::string("内置背景") : base_name(wp));
    tx_clip(c, page_x() + 24, 164, line.c_str(), kcolor(ST_MUTED), 12, page_w() - 48);
    tx_clip(c, page_x() + 24, 184, ("壁纸库：" + wallpaper_dir()).c_str(), kcolor(ST_MUTED), 12,
            page_w() - 48);
    t(c, page_x() + 24, 204, "亮度与音量均为界面状态，不访问主机硬件。", ST_MUTED, 12);
}

// -- chrome ----------------------------------------------------------------
Rect sidebar_row(int page) { return {0, SB_TOP + page * SB_ROW_H, SB_W, SB_ROW_H}; }

void draw_sidebar(Pixmap& c) {
    box(c, 0, 0, SB_W - 1, g.h - 1, kcolor(ST_SIDEBAR));
    box(c, SB_W - 1, 0, SB_W - 1, g.h - 1, kcolor(ST_LINE));
    t(c, 20, 22, "系统设置", ST_TEXT, 17);

    for (int i = 0; i < PAGE_COUNT; ++i) {
        Rect r = sidebar_row(i);
        if (i == g.page) {
            box(c, 0, r.y, SB_W - 2, r.y + r.h - 1, kcolor(ST_WHITE));
            box(c, 0, r.y, 3, r.y + r.h - 1, kcolor(ST_ACCENT));
        }
        icon(c, 16, r.y + (SB_ROW_H - 20) / 2, kPages[i].icon, 20);
        t(c, 46, r.y + (SB_ROW_H - 16) / 2, kPages[i].title, i == g.page ? ST_ACCENT : ST_TEXT, 14);
    }
}

void draw_status(Pixmap& c) {
    if (g.status.empty()) return;
    box(c, SB_W, g.h - 26, g.w - 1, g.h - 1, kcolor(ST_SIDEBAR));
    tx_clip(c, page_x(), g.h - 22, g.status.c_str(), kcolor(g.status_col), 12, page_w());
}

// -- modal dialog ----------------------------------------------------------
const int DLG_ROW_H = 22;
const int DLG_HEADER_H = 40;
const int DLG_FOOTER_H = 48;

Rect dlg_rect() {
    int w = std::max(440, g.w - 160);
    int h = std::max(320, g.h - 140);
    return {(g.w - w) / 2, (g.h - h) / 2, w, h};
}

int dlg_list_top() { return dlg_rect().y + DLG_HEADER_H + 6; }
int dlg_list_bottom() { return dlg_rect().y + dlg_rect().h - DLG_FOOTER_H - 6; }

Rect dlg_pick_button() {
    Rect dr = dlg_rect();
    return {dr.x + dr.w - 16 - 80 - 10 - 80, dr.y + dr.h - DLG_FOOTER_H + 10, 80, 28};
}

Rect dlg_cancel_button() {
    Rect dr = dlg_rect();
    return {dr.x + dr.w - 16 - 80, dr.y + dr.h - DLG_FOOTER_H + 10, 80, 28};
}

bool looks_like_image(const std::string& n) {
    static const char* kExt[] = {".png", ".jpg", ".jpeg", ".bmp", ".tga"};
    std::string lower;
    for (char ch : n) lower.push_back((char)std::tolower((unsigned char)ch));
    for (const char* e : kExt) {
        size_t len = std::strlen(e);
        if (lower.size() > len && lower.compare(lower.size() - len, len, e) == 0) return true;
    }
    return false;
}

void dlg_refresh() {
    g.dlg.entries.clear();
    DIR* d = ::opendir(g.dlg.dir.c_str());
    if (!d) return;
    struct dirent* de;
    while ((de = ::readdir(d)) != nullptr) {
        std::string n = de->d_name;
        if (n == "." || n == "..") continue;  // both, or Enter on row 0 goes up
        struct stat st;
        std::string full = g.dlg.dir + "/" + n;
        bool is_dir = ::stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        // Only directories and pictures: this browser exists to pick an image.
        if (!is_dir && !looks_like_image(n)) continue;
        g.dlg.entries.push_back({n, is_dir});
    }
    ::closedir(d);
    std::sort(g.dlg.entries.begin(), g.dlg.entries.end(), [](const FsEntry& a, const FsEntry& b) {
        if (a.is_dir != b.is_dir) return a.is_dir;
        return a.name < b.name;
    });
    if (g.dlg.sel >= (int)g.dlg.entries.size()) g.dlg.sel = (int)g.dlg.entries.size() - 1;
    if (g.dlg.sel < 0) g.dlg.sel = 0;
}

void dlg_open() {
    const char* home = std::getenv("HOME");
    g.dlg.open = true;
    g.dlg.dir = (home && *home) ? home : ".";
    g.dlg.sel = 0;
    g.dlg.top = 0;
    g.dlg.click_sel = -1;
    dlg_refresh();
}

// Import the highlighted picture into the library and apply it straight away —
// picking a wallpaper and then having to find it again in the grid would be
// one click too many.
void dlg_pick() {
    if (g.dlg.sel < 0 || g.dlg.sel >= (int)g.dlg.entries.size()) return;
    const FsEntry& e = g.dlg.entries[g.dlg.sel];
    std::string full = g.dlg.dir + "/" + e.name;
    if (e.is_dir) {
        g.dlg.dir = full;
        g.dlg.sel = 0;
        g.dlg.top = 0;
        g.dlg.click_sel = -1;
        dlg_refresh();
        return;
    }

    std::string copied = import_wallpaper(full.c_str());
    if (copied.empty()) {
        set_status("无法导入 " + e.name, ST_ERR);
        return;
    }
    if (!set_wallpaper(copied.c_str())) {
        set_status("无法解码 " + e.name + "，已保留原壁纸", ST_ERR);
    } else {
        set_status("已应用 " + base_name(copied), ST_OK);
    }
    rebuild_tiles();
    g.dlg.open = false;
}

void dlg_up() {
    if (g.dlg.dir == "." || g.dlg.dir == "/") {
        g.dlg.dir = ".";
    } else {
        size_t p = g.dlg.dir.find_last_of('/');
        if (p == std::string::npos) g.dlg.dir = ".";
        else if (p == 0) g.dlg.dir = "/";
        else g.dlg.dir = g.dlg.dir.substr(0, p);
    }
    g.dlg.sel = 0;
    g.dlg.top = 0;
    g.dlg.click_sel = -1;
    dlg_refresh();
}

void draw_dialog(Pixmap& c) {
    Rect dr = dlg_rect();
    box(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + dr.h - 1, kcolor(ST_WHITE));
    outline(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + dr.h - 1, kcolor(0x5b7aa0ff));

    box(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + DLG_HEADER_H - 1, kcolor(ST_ACCENT));
    t(c, dr.x + 16, dr.y + 5, "选择壁纸图片", ST_WHITE, 14);
    tx_clip(c, dr.x + 16, dr.y + 23, g.dlg.dir.c_str(), kcolor(0xd8ecffff), 12, dr.w - 32);

    int lt = dlg_list_top(), lb = dlg_list_bottom();
    outline(c, dr.x + 8, lt - 4, dr.x + dr.w - 9, lb + 3, kcolor(ST_LINE));

    int visible = (lb - lt) / DLG_ROW_H;
    if (g.dlg.sel < g.dlg.top) g.dlg.top = g.dlg.sel;
    if (g.dlg.sel >= g.dlg.top + visible) g.dlg.top = g.dlg.sel - visible + 1;
    if (g.dlg.top < 0) g.dlg.top = 0;
    for (int i = 0; i < visible; ++i) {
        int idx = g.dlg.top + i;
        if (idx >= (int)g.dlg.entries.size()) break;
        int y = lt + i * DLG_ROW_H;
        const FsEntry& e = g.dlg.entries[idx];
        if (idx == g.dlg.sel) box(c, dr.x + 10, y, dr.x + dr.w - 11, y + DLG_ROW_H - 1,
                                  kcolor(0xe8f1ffff));
        std::string label = (e.is_dir ? "[目录] " : "        ") + e.name;
        tx_clip(c, dr.x + 16, y + 3, label.c_str(), kcolor(e.is_dir ? ST_ACCENT : ST_TEXT), 13,
                dr.w - 40);
    }
    if (g.dlg.entries.empty())
        t(c, dr.x + 16, lt + 6, "此目录下没有图片。", ST_MUTED, 13);

    int fy = dr.y + dr.h - DLG_FOOTER_H;
    box(c, dr.x, fy, dr.x + dr.w - 1, fy, kcolor(ST_LINE));
    button(c, dlg_pick_button(), "选择", true);
    button(c, dlg_cancel_button(), "取消", false);
    t(c, dr.x + 16, fy + 17, "↑↓选择  Enter打开/选择  Backspace上级  Esc取消", ST_MUTED, 12);
}

}  // namespace

// --------------------------------------------------------------------------
// Public entry points
// --------------------------------------------------------------------------
void settings_open(const char* page) {
    if (!page || !*page) return;
    std::string p = page;
    if (p == "display") g.page = PAGE_DISPLAY;
    else if (p == "sound") g.page = PAGE_SOUND;
    else if (p == "about") g.page = PAGE_ABOUT;
    else if (p == "wallpaper") g.page = PAGE_WALLPAPER;
    else if (p == "wallpaper-import") {
        g.page = PAGE_WALLPAPER;
        dlg_open();
    }
}

void settings_draw(Pixmap& c) {
    g.w = c.width;
    g.h = c.height;
    c.clear(kcolor(ST_BG));

    draw_sidebar(c);
    switch (g.page) {
        case PAGE_DISPLAY: draw_display_page(c); break;
        case PAGE_SOUND:   draw_sound_page(c);   break;
        case PAGE_ABOUT:   draw_about_page(c);   break;
        default:           draw_wallpaper_page(c); break;
    }
    draw_status(c);
    if (g.dlg.open) draw_dialog(c);
}

void settings_click(int x, int y, int button_id) {
    if (button_id != kMouseLeft) return;

    // The dialog is modal: it swallows every click while it is open.
    if (g.dlg.open) {
        if (dlg_cancel_button().hit(x, y)) {
            g.dlg.open = false;
            return;
        }
        if (dlg_pick_button().hit(x, y)) {
            dlg_pick();
            return;
        }
        int lt = dlg_list_top(), lb = dlg_list_bottom();
        if (y >= lt && y < lb) {
            int idx = g.dlg.top + (y - lt) / DLG_ROW_H;
            if (idx >= 0 && idx < (int)g.dlg.entries.size()) {
                if (idx == g.dlg.click_sel) {
                    g.dlg.click_sel = -1;
                    dlg_pick();  // second click on the same row commits it
                } else {
                    g.dlg.sel = idx;
                    g.dlg.click_sel = idx;
                }
            }
        }
        return;
    }

    if (x < SB_W) {
        for (int i = 0; i < PAGE_COUNT; ++i) {
            if (sidebar_row(i).hit(x, y)) {
                g.page = i;
                g.status.clear();
                return;
            }
        }
        return;
    }

    if (g.page == PAGE_WALLPAPER) {
        if (upload_button().hit(x, y)) {
            dlg_open();
            return;
        }
        if (reset_button().hit(x, y)) {
            set_wallpaper(nullptr);
            set_status("已恢复内置壁纸", ST_OK);
            return;
        }
        ensure_tiles();
        for (size_t i = 0; i < g.tiles.size(); ++i) {
            if (!tile_rect((int)i).hit(x, y)) continue;
            if (set_wallpaper(g.tiles[i].path.c_str()))
                set_status("已应用 " + g.tiles[i].name, ST_OK);
            else
                set_status("无法解码 " + g.tiles[i].name, ST_ERR);
            return;
        }
        return;
    }

    if (g.page == PAGE_DISPLAY) {
        Rect bt = bri_track();
        if (y >= bt.y - 10 && y <= bt.y + 10 && x >= bt.x - 6 && x <= bt.x + bt.w + 6) {
            int pct = (x - bt.x) * 100 / std::max(1, bt.w);
            // The track spans the *usable* range, so 0% on screen is the floor.
            set_brightness(kMinBrightness + pct * (100 - kMinBrightness) / 100);
            return;
        }
        if (dock_toggle().hit(x, y)) {
            set_dock_visible(!settings().dock_visible);
            set_status(settings().dock_visible ? "程序坞已显示" : "程序坞已隐藏", ST_MUTED);
        }
        return;
    }

    if (g.page == PAGE_SOUND) {
        Rect vt = vol_track();
        if (y >= vt.y - 10 && y <= vt.y + 10 && x >= vt.x - 6 && x <= vt.x + vt.w + 6) {
            set_volume((x - vt.x) * 100 / std::max(1, vt.w));
            set_muted(false);
            return;
        }
        if (mute_toggle().hit(x, y)) {
            set_muted(!settings().muted);
            set_status(settings().muted ? "已静音" : "已取消静音", ST_MUTED);
        }
        return;
    }
}

void settings_key(int key, int mods) {
    (void)mods;
    if (g.dlg.open) {
        switch (key) {
            case KEY_UP:
                if (g.dlg.sel > 0) --g.dlg.sel;
                break;
            case KEY_DOWN:
                if (g.dlg.sel < (int)g.dlg.entries.size() - 1) ++g.dlg.sel;
                break;
            case KEY_ENTER:
                dlg_pick();
                break;
            case KEY_BACKSPACE:
                dlg_up();
                break;
            case KEY_ESC:
                g.dlg.open = false;
                break;
            default:
                if (key >= 32 && key < 127) {
                    // Type a letter to jump to the first entry starting with it.
                    for (size_t i = 0; i < g.dlg.entries.size(); ++i) {
                        if (std::tolower((unsigned char)g.dlg.entries[i].name[0]) ==
                            std::tolower(key)) {
                            g.dlg.sel = (int)i;
                            break;
                        }
                    }
                }
                break;
        }
        return;
    }

    switch (key) {
        case KEY_UP:
            if (g.page > 0) --g.page;
            break;
        case KEY_DOWN:
            if (g.page < PAGE_COUNT - 1) ++g.page;
            break;
        case KEY_LEFT:
            if (g.page == PAGE_DISPLAY) set_brightness(settings().brightness - 5);
            else if (g.page == PAGE_SOUND) set_volume(settings().volume - 5);
            break;
        case KEY_RIGHT:
            if (g.page == PAGE_DISPLAY) set_brightness(settings().brightness + 5);
            else if (g.page == PAGE_SOUND) set_volume(settings().volume + 5);
            break;
        default:
            break;
    }
}

}  // namespace xjapp

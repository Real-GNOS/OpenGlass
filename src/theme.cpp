// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Shared window theme + chrome renderer.
//
// The chrome geometry is taken from the kernel window manager
// (graphics/window/windowm.cpp):
//   * sheet   = (w+24) x (h+47)
//   * close   at (w-21, 5) 41x18
//   * max     at (w-48, 5) 26x18   (only when the window can be maximized)
//   * min     at (w-74, 5) 26x18   (shifts to w-48 when there is no max button)
//   * title   XJ380F.ttf size 11, black, at (12, 4) with a soft white fog
//   * there is NO active/inactive chrome variant in XJ380; focus is conveyed by
//     z-order and the dock focus ball only.

#include "xjgui/theme.h"
#include "xjgui/image.h"
#include "xjgui/resource.h"
#include "xjgui/draw.h"
#include "xjgui/colors.h"
#include "xjgui/freedesktop.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace xjgui {

namespace {

WindowTheme* g_theme = nullptr;
std::map<std::string, Pixmap>* g_icons = nullptr;

// Runtime wallpaper override, kept out of WindowTheme so it outlives a
// theme_reload() (see theme_set_wallpaper).
std::string g_wallpaper_path;
int g_wallpaper_gen = 0;

bool load_into(const std::string& path, Pixmap& out) {
    if (load_png(path.c_str(), out) && out.width > 0) return true;
    out = Pixmap();
    return false;
}

// "utilities-terminal, terminal" -> {"utilities-terminal", "terminal"}
std::vector<std::string> split_names(const char* spec) {
    std::vector<std::string> out;
    std::string cur;
    for (const char* p = spec; ; ++p) {
        if (*p && *p != ',') {
            cur += *p;
            continue;
        }
        size_t a = cur.find_first_not_of(" \t");
        size_t b = cur.find_last_not_of(" \t");
        if (a != std::string::npos) out.push_back(cur.substr(a, b - a + 1));
        cur.clear();
        if (!*p) break;
    }
    return out;
}

}  // namespace

const WindowTheme& theme() {
    if (g_theme) return *g_theme;
    g_theme = new WindowTheme();
    WindowTheme& t = *g_theme;

    bool ok = true;
    ok &= load_into(theme_png("top.png"), t.top);
    ok &= load_into(theme_png("bottom.png"), t.bottom);
    ok &= load_into(theme_png("left.png"), t.left);
    ok &= load_into(theme_png("right.png"), t.right);
    ok &= load_into(theme_png("close.png"), t.close);
    ok &= load_into(theme_png("min.png"), t.min);
    ok &= load_into(theme_png("max.png"), t.max);
    t.loaded = ok;

    // The user's own picture wins; the OS ships background2.png as the shell
    // wallpaper, with background3.png as the documented fallback.
    if (g_wallpaper_path.empty() || !load_into(g_wallpaper_path, t.wallpaper))
        if (!load_into(wallpaper_png("background2.png"), t.wallpaper))
            load_into(wallpaper_png("background3.png"), t.wallpaper);

    load_into(logo_png("xj380.png"), t.logo_xj380);
    load_into(logo_png("xingji.png"), t.logo_xingji);
    return t;
}

void theme_reload() {
    delete g_theme;
    g_theme = nullptr;
    delete g_icons;
    g_icons = nullptr;
    ++g_wallpaper_gen;  // the rebuilt theme hands out a different Pixmap
}

bool theme_set_wallpaper(const char* path) {
    const WindowTheme& t = theme();  // make sure the cache exists
    (void)t;

    if (!path || !*path) {
        g_wallpaper_path.clear();
        if (!load_into(wallpaper_png("background2.png"), g_theme->wallpaper))
            load_into(wallpaper_png("background3.png"), g_theme->wallpaper);
        ++g_wallpaper_gen;
        return true;
    }

    // Decode into a scratch Pixmap first: a broken file must not wipe the
    // wallpaper the user is currently looking at.
    Pixmap img;
    if (!load_into(path, img)) return false;
    g_theme->wallpaper = std::move(img);
    g_wallpaper_path = path;
    ++g_wallpaper_gen;
    return true;
}

const std::string& theme_wallpaper_path() { return g_wallpaper_path; }

int theme_wallpaper_generation() { return g_wallpaper_gen; }

const Pixmap& icon_pixmap(const char* name, int size) {
    static Pixmap empty;
    if (!name || !*name || size <= 0) return empty;
    if (!g_icons) g_icons = new std::map<std::string, Pixmap>();

    std::string key = std::string(name) + "@" + std::to_string(size);
    auto it = g_icons->find(key);
    if (it != g_icons->end()) return it->second;

    // Walk the comma-separated preference list. For each candidate the bundled
    // artwork wins: XJ380's own applications must look like XJ380 whatever the
    // host desktop is themed with. Only names the framework does not ship —
    // i.e. icons of third-party apps discovered through their .desktop files —
    // fall through to the freedesktop icon theme.
    Pixmap raw;
    Pixmap scaled;
    bool ok = false;
    for (const std::string& cand : split_names(name)) {
        if (load_png(icon_png((cand + ".png").c_str()).c_str(), raw) && raw.width > 0) {
            ok = true;
            break;
        }
        raw = Pixmap();
        std::string fd = fd_icon_path(cand.c_str(), size);
        if (!fd.empty() && load_png(fd.c_str(), raw) && raw.width > 0) {
            ok = true;
            break;
        }
        raw = Pixmap();
    }
    if (ok) scaled = resize_png(raw, size, size);
    auto res = g_icons->emplace(key, std::move(scaled));
    return res.first->second;
}

bool hit_close_button(int w, int lx, int ly) {
    return lx >= w - 21 && lx < w - 21 + 41 && ly >= 5 && ly < 5 + 18;
}

bool hit_min_button(int w, int lx, int ly, bool can_maximize) {
    int bx = can_maximize ? w - 74 : w - 48;
    return lx >= bx && lx < bx + 26 && ly >= 5 && ly < 5 + 18;
}

bool hit_max_button(int w, int lx, int ly, bool can_maximize) {
    if (!can_maximize) return false;
    return lx >= w - 48 && lx < w - 48 + 26 && ly >= 5 && ly < 5 + 18;
}

// Soft white "fog" behind the title text, so black glyphs stay legible on any
// theme artwork. Alpha ramps down towards the edges of the strip.
static void title_fog(Pixmap& sheet, int x0, int x1) {
    for (int y = 1; y <= 25; ++y) {
        int vedge = std::min(y - 1, 25 - y);
        for (int x = x0; x < x1; ++x) {
            if (x < 0 || x >= sheet.width) continue;
            int edge = std::min(x - x0, x1 - 1 - x);
            int a = 150;
            if (edge < 10) a = a * edge / 10;
            if (vedge < 4) a = a * vedge / 4;
            if (a <= 0) continue;

            uint32_t c = sheet.get_pixel(x, y);
            int sr = c & 0xFF, sg = (c >> 8) & 0xFF, sb = (c >> 16) & 0xFF, sa = (c >> 24) & 0xFF;
            int r = (255 * a + sr * (255 - a)) / 255;
            int g = (255 * a + sg * (255 - a)) / 255;
            int b = (255 * a + sb * (255 - a)) / 255;
            int oa = a + sa * (255 - a) / 255;
            sheet.set_pixel(x, y, pack_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)std::min(255, oa)));
        }
    }
}

void draw_sheet_chrome(Pixmap& sheet, const char* title, int w, int h, bool can_maximize,
                       const Font* font) {
    const WindowTheme& t = theme();
    int sw = w + XWM_PAD_X;

    if (t.loaded) {
        blend_png(sheet, 0, 0, resize_png(t.top, sw, XWM_TITLE_H));
        blend_png(sheet, 0, h + XWM_TITLE_H, resize_png(t.bottom, sw, XWM_BOTTOM_H));
        blend_png(sheet, 0, XWM_TITLE_H, resize_png(t.left, XWM_BORDER, h));
        blend_png(sheet, w + XWM_BORDER, XWM_TITLE_H, resize_png(t.right, XWM_BORDER, h));
        blend_png(sheet, w - 21, 5, t.close);
        if (can_maximize) {
            blend_png(sheet, w - 48, 5, t.max);
            blend_png(sheet, w - 74, 5, t.min);
        } else {
            blend_png(sheet, w - 48, 5, t.min);
        }
    } else {
        // No artwork available: flat chrome with the same metrics.
        fill_rect(sheet, 0, 0, sw, XWM_TITLE_H, colors::GRAY());
        fill_rect(sheet, 0, XWM_TITLE_H, XWM_BORDER, h, colors::GRAY());
        fill_rect(sheet, w + XWM_BORDER, XWM_TITLE_H, XWM_BORDER, h, colors::GRAY());
        fill_rect(sheet, 0, h + XWM_TITLE_H, sw, XWM_BOTTOM_H, colors::GRAY());
        fill_rect(sheet, w - 21, 5, 41, 18, colors::RED());
        if (can_maximize) {
            fill_rect(sheet, w - 48, 5, 26, 18, colors::BGRAY());
            fill_rect(sheet, w - 74, 5, 26, 18, colors::BGRAY());
        } else {
            fill_rect(sheet, w - 48, 5, 26, 18, colors::BGRAY());
        }
    }

    if (!font) font = default_font();
    const int tx = 12, tsize = 11;
    int text_w = title ? font->measure(title, tsize) : 0;
    if (text_w > 0) {
        int fog_x1 = std::min(tx + text_w + 8, w - 80);
        if (fog_x1 > tx - 6) title_fog(sheet, tx - 6, fog_x1);
        font->render_text(sheet, tx, 4, title, colors::BLACK(), tsize);
    }
}

}  // namespace xjgui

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

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// graphics/window/theme.cpp: keep the fixed left/right bands and repeat the
// centre column instead of resampling the whole texture. This preserves the
// skyglass highlight/shadow widths as windows grow.
static Pixmap resize_theme_width(const Pixmap& src, int width) {
    Pixmap dst;
    if (width <= 0 || src.width <= 0 || src.height <= 0) return dst;
    dst.allocate(width, src.height, PixelFormat::RGBA8888);

    if (width < src.width) {
        int shrink = src.width - width;
        int left = width / 2;
        for (int y = 0; y < src.height; ++y) {
            for (int x = 0; x < left; ++x) dst.set_pixel(x, y, src.get_pixel(x, y));
            for (int x = left; x < width; ++x) dst.set_pixel(x, y, src.get_pixel(x + shrink, y));
        }
        return dst;
    }

    int minus = width - src.width;
    int left = src.width / 2;
    int right = src.width - left - 1;
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x <= left; ++x) dst.set_pixel(x, y, src.get_pixel(x, y));
        for (int x = left + 1; x <= width - right; ++x) dst.set_pixel(x, y, src.get_pixel(left, y));
        for (int x = width - right + 1; x < width; ++x) dst.set_pixel(x, y, src.get_pixel(x - minus, y));
    }
    return dst;
}

static Pixmap resize_theme_height(const Pixmap& src, int height) {
    Pixmap dst;
    if (height <= 0 || src.width <= 0 || src.height <= 0) return dst;
    dst.allocate(src.width, height, PixelFormat::RGBA8888);

    if (height < src.height) {
        int shrink = src.height - height;
        int top = height / 2;
        for (int x = 0; x < src.width; ++x) {
            for (int y = 0; y < top; ++y) dst.set_pixel(x, y, src.get_pixel(x, y));
            for (int y = top; y < height; ++y) dst.set_pixel(x, y, src.get_pixel(x, y + shrink));
        }
        return dst;
    }

    int minus = height - src.height;
    int top = src.height / 2;
    int bottom = src.height - top - 1;
    for (int x = 0; x < src.width; ++x) {
        for (int y = 0; y <= top; ++y) dst.set_pixel(x, y, src.get_pixel(x, y));
        for (int y = top + 1; y <= height - bottom; ++y) dst.set_pixel(x, y, src.get_pixel(x, top));
        for (int y = height - bottom + 1; y < height; ++y) dst.set_pixel(x, y, src.get_pixel(x, y - minus));
    }
    return dst;
}

static void blend_pixel_with_white(Pixmap& sheet, int x, int y, int alpha) {
    uint32_t c = sheet.get_pixel(x, y);
    int sr = c & 0xFF, sg = (c >> 8) & 0xFF, sb = (c >> 16) & 0xFF, sa = (c >> 24) & 0xFF;
    int r = sr + ((255 - sr) * alpha) / 255;
    int g = sg + ((255 - sg) * alpha) / 255;
    int b = sb + ((255 - sb) * alpha) / 255;
    int a = sa + ((255 - sa) * alpha) / 255;
    sheet.set_pixel(x, y, pack_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a));
}

// graphics/window/windowm.cpp: title fog is a smoothstep-edged strip with a
// centre glow, not a flat alpha ramp.
static void title_fog(Pixmap& sheet, const char* title, int frame_width, const Font* font,
                      int tx, int tsize) {
    if (!title || !*title) return;

    const int title_x = tx;
    const int title_y = 8;
    const int pad_x = 8;
    const int pad_y = 3;
    const int fog_h = 19;
    const int feather = 10;

    int title_width = font->measure(title, tsize);
    if (title_width < 12) title_width = 12;

    int left = title_x - pad_x;
    int top = title_y - pad_y;
    int right = title_x + title_width + pad_x;
    int bottom = top + fog_h;
    int button_left = frame_width - 78;
    int max_right = button_left > title_x ? button_left : sheet.width - 1;

    left = clamp_int(left, 0, sheet.width - 1);
    right = clamp_int(right, left, max_right);
    top = clamp_int(top, 0, sheet.height - 1);
    bottom = clamp_int(bottom, top, sheet.height - 1);

    for (int y = top; y <= bottom; ++y) {
        int dy = y - top;
        int v_edge = std::min(dy, bottom - y);
        for (int x = left; x <= right; ++x) {
            int dx = x - left;
            int h_edge = std::min(dx, right - x);
            int edge = std::min(h_edge, v_edge);
            int edge_alpha = clamp_int(edge * 255 / feather, 0, 255);
            int t2 = edge_alpha * edge_alpha / 255;
            int t3 = t2 * edge_alpha / 255;
            int t4 = t3 * edge_alpha / 255;
            int t5 = t4 * edge_alpha / 255;
            edge_alpha = clamp_int(6 * t5 - 15 * t4 + 10 * t3, 0, 255);

            int center = (right - left) / 2;
            int center_dist = dx > center ? dx - center : center - dx;
            int glow = 44 - (center_dist * 44) / (center + 1);
            int alpha = (96 + glow) * edge_alpha / 255;
            if (alpha > 0) blend_pixel_with_white(sheet, x, y, alpha);
        }
    }
}

void draw_sheet_chrome(Pixmap& sheet, const char* title, int w, int h, bool can_maximize,
                       const Font* font) {
    const WindowTheme& t = theme();
    int sw = w + XWM_PAD_X;

    if (t.loaded) {
        blend_png(sheet, 0, 0, resize_theme_width(t.top, sw));
        blend_png(sheet, 0, h + XWM_TITLE_H, resize_theme_width(t.bottom, sw));
        blend_png(sheet, 0, XWM_TITLE_H, resize_theme_height(t.left, h));
        blend_png(sheet, w + XWM_BORDER, XWM_TITLE_H, resize_theme_height(t.right, h));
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
    if (title && *title) {
        title_fog(sheet, title, w, font, tx, tsize);
        font->render_text(sheet, tx, 4, title, colors::BLACK(), tsize);
    }
}

}  // namespace xjgui

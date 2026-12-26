// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Application bundle plumbing: the content registry, the desktop opener and
// the standalone runner.

#include "xjgui_app.h"
#include "paint.h"
#include "xjgui/image.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace xjapp {

using namespace xjgui;

// --------------------------------------------------------------------------
// Registry
// --------------------------------------------------------------------------
namespace {

// Hosted-vs-standalone bookkeeping for xapp_close(): the desktop pointer is set
// while the shell owns the windows, the flag is what the standalone loop reads.
Desktop* g_host = nullptr;
int g_win_for_app[XAPP_COUNT] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
bool g_standalone_quit = false;

const AppContent kContent[] = {
    {XAPP_FILE,     filemanager_draw, filemanager_key, filemanager_click},
    {XAPP_SETTINGS, settings_draw,    settings_key,    settings_click},
    {XAPP_TERMINAL, terminal_draw,    terminal_key,    terminal_click},
    {XAPP_TEXTER,   texter_draw,      texter_key,      texter_click},
    {XAPP_CALC,     calc_draw,        calc_key,        calc_click},
    {XAPP_ABOUT,    about_draw,       about_key,       about_click},
};

int open_in_desktop(Desktop& d, int app) {
    const AppInfo* info = xapp_info(app);
    const AppContent* content = content_for(app);
    if (!info || !content) return -1;

    // The shell asks for a specific settings page when the request came from a
    // context menu ("显示设置", "上传壁纸..."). Consuming the hint here rather
    // than inside the draw callback keeps the side effect out of painting.
    if (app == XAPP_SETTINGS) settings_open(xapp_take_open_hint());

    // Scale the authored size to the actual desktop resolution.
    int w = info->w, h = info->h;
    xapp_default_size(app, d.width(), d.height(), &w, &h);

    int x = 0, y = 0;
    d.next_window_position(w, h, &x, &y);

    int id = d.add_window(info->title, x, y, w, h, info->icon, content->draw, content->key);
    if (content->click) d.set_window_click(id, content->click);
    if (app >= 0 && app < XAPP_COUNT) {
        g_host = &d;
        g_win_for_app[app] = id;
    }
    return id;
}

}  // namespace

const AppContent* content_for(int app) {
    for (const AppContent& c : kContent)
        if (c.id == app) return &c;
    return nullptr;
}

void register_apps() { xapp_set_opener(&open_in_desktop); }

void xapp_close(int app) {
    if (getenv("XJGUI_WM_LOG"))
        std::fprintf(stderr, "xapp_close(%d) host=%p win=%d\n", app, (void*)g_host,
                     (app >= 0 && app < XAPP_COUNT) ? g_win_for_app[app] : -99);
    if (app < 0 || app >= XAPP_COUNT) return;
    if (g_host) {
        if (g_win_for_app[app] >= 0) g_host->close_window(g_win_for_app[app]);
        g_win_for_app[app] = -1;
        return;
    }
    g_standalone_quit = true;
}

// --------------------------------------------------------------------------
// Fonts
// --------------------------------------------------------------------------
const Font* load_desktop_font() {
    static const Font* cached = nullptr;
    static bool tried = false;
    if (tried) return cached;
    tried = true;
    // XJ380F.ttf is the shell face; XJ380C.ttf carries the CJK coverage.
    cached = load_ttf_font(font_path("XJ380F.ttf").c_str(), font_path("XJ380C.ttf").c_str());
    if (cached) xapp_set_font(cached);
    return cached;
}

// --------------------------------------------------------------------------
// Shared paint helper
// --------------------------------------------------------------------------
void draw_authored(Pixmap& dst, int aw, int ah, void (*paint)(Pixmap&)) {
    if (dst.width == aw && dst.height == ah) {
        paint(dst);
        return;
    }
    Pixmap canvas;
    canvas.allocate(aw, ah, PixelFormat::RGBA8888);
    paint(canvas);
    Pixmap fitted = resize_png(canvas, dst.width, dst.height);
    if (fitted.width != dst.width || fitted.height != dst.height) return;
    for (int y = 0; y < dst.height; ++y)
        std::memcpy(dst.row(y), fitted.row(y), (size_t)dst.width * 4);
}

void tx_clip(Pixmap& c, int x, int y, const char* s, uint32_t col, int size, int max_w) {
    if (!s || !*s) return;
    if (tw(s, size) <= max_w) {
        tx(c, x, y, s, col, size);
        return;
    }
    std::string cut(s);
    while (!cut.empty() && tw((cut + "...").c_str(), size) > max_w) {
        // Step back over a whole UTF-8 sequence so multi-byte glyphs survive.
        size_t n = cut.size() - 1;
        while (n > 0 && ((unsigned char)cut[n] & 0xC0) == 0x80) --n;
        cut.resize(n);
    }
    tx(c, x, y, (cut + "...").c_str(), col, size);
}

void scrollbar_v(Pixmap& c, int x1, int y1, int x2, int y2, int thumb_y1, int thumb_y2) {
    const uint32_t track = kcolor(0xe7eef6ff);
    const uint32_t border = kcolor(0x9eafc5ff);
    const uint32_t thumb = kcolor(0xb8c7d9ff);
    box(c, x1, y1, x2, y2, track);
    outline(c, x1, y1, x2, y2, border);
    box(c, x1 + 2, thumb_y1, x2 - 2, thumb_y2, thumb);
    outline(c, x1 + 2, thumb_y1, x2 - 2, thumb_y2, border);
}

void icon(Pixmap& c, int x, int y, const char* name, int size) {
    const Pixmap& px = icon_pixmap(name, size);
    if (px.width > 0) blend_png(c, x, y, px);
}

// --------------------------------------------------------------------------
// Standalone runner
// --------------------------------------------------------------------------
int run_standalone(int app, int argc, char** argv) {
    const AppInfo* info = xapp_info(app);
    const AppContent* content = content_for(app);
    if (!info || !content) return 1;

    bool framed = false;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--frame") == 0) framed = true;

    load_desktop_font();
    g_host = nullptr;          // standalone: xapp_close() must exit the loop
    g_standalone_quit = false;

    // Content size, scaled from the authored 1280x768 baseline to this display.
    int cw = info->w, ch = info->h;
    int screen_w = 0, screen_h = 0;
    if (display_size(&screen_w, &screen_h))
        xapp_default_size(app, screen_w, screen_h, &cw, &ch);

    WindowConfig cfg;
    cfg.title = info->title;
    cfg.width = cw + (framed ? XWM_PAD_X : 0);
    cfg.height = ch + (framed ? XWM_PAD_Y : 0);
    Window win(cfg);

    Pixmap sheet;
    Pixmap content_px;
    // (Re)build the offscreen buffers for the current content size. Called
    // again whenever the window manager resizes the window.
    auto rebuild = [&](int new_cw, int new_ch) {
        cw = new_cw > 0 ? new_cw : 1;
        ch = new_ch > 0 ? new_ch : 1;
        content_px.allocate(cw, ch, PixelFormat::RGBA8888);
        if (framed) {
            sheet.allocate(cw + XWM_PAD_X, ch + XWM_PAD_Y, PixelFormat::RGBA8888);
            sheet.clear(0);
            draw_sheet_chrome(sheet, info->title, cw, ch, true, xapp_font());
        }
    };
    rebuild(cw, ch);

    win.run([&](Window& w) {
        Event e;
        bool got_event = false;
        while (w.poll(e)) {
            got_event = true;
            switch (e.type) {
                case EventType::Quit:
                    w.close();
                    break;
                case EventType::Resize:
                    // poll() already resized the canvas; follow it so the app
                    // paints the whole window instead of a corner of it.
                    rebuild(e.width - (framed ? XWM_PAD_X : 0),
                            e.height - (framed ? XWM_PAD_Y : 0));
                    break;
                case EventType::KeyDown:
                    // ESC belongs to the hosted app (terminal/vim, editor
                    // dialogs). Standalone windows close with Ctrl+Shift+Q.
                    if (e.key == 'q' && (e.mods & 3) == 3) w.close();
                    else if (content->key) content->key(e.key, e.mods);
                    else if (e.key == KEY_ESC) w.close();
                    break;
                case EventType::MouseDown: {
                    int cx = e.x - (framed ? XWM_BORDER : 0);
                    int cy = e.y - (framed ? XWM_TITLE_H : 0);
                    if (framed && hit_close_button(cw, e.x, e.y)) {
                        w.close();
                        break;
                    }
                    if (content->click && cx >= 0 && cy >= 0 && cx < cw && cy < ch)
                        content->click(cx, cy, e.button);
                    break;
                }
                default:
                    break;
            }
        }
        if (g_standalone_quit) w.close();
        if (!w.running()) return;

        // Idle apps must not repaint. Content is static between input events, so
        // redrawing 1280x768 twice (content buffer + sheet/canvas) every 16 ms
        // was pure waste: it kept a core busy on an app nobody is touching. The
        // one-second floor is there in case an app shows a clock; it costs
        // almost nothing and keeps such a frame from freezing.
        static uint64_t last_paint = 0;
        const uint64_t now = w.now_ms();
        if (!got_event && now - last_paint < 1000) {
            w.skip_present();
            return;
        }
        last_paint = now;

        content_px.clear(xjgui::colors::WHITE());
        content->draw(content_px);

        Pixmap& canvas = w.canvas();
        // Row-wise memcpy instead of set_pixel/get_pixel per pixel: identical
        // pixels, ~1/20 the work for a full-screen frame.
        if (framed) {
            // content -> sheet (chrome already painted there) -> canvas.
            const int n = cw < sheet.width - XWM_BORDER ? cw : sheet.width - XWM_BORDER;
            for (int y = 0; y < ch && y + XWM_TITLE_H < sheet.height; ++y)
                std::memcpy(sheet.row(y + XWM_TITLE_H) + (size_t)XWM_BORDER * 4,
                            content_px.row(y), (size_t)n * 4);
            const int sh = sheet.height < canvas.height ? sheet.height : canvas.height;
            for (int y = 0; y < sh; ++y) {
                const int m = sheet.width < canvas.width ? sheet.width : canvas.width;
                std::memcpy(canvas.row(y), sheet.row(y), (size_t)m * 4);
            }
        } else {
            const int m = canvas.width < content_px.width ? canvas.width : content_px.width;
            for (int y = 0; y < canvas.height && y < content_px.height; ++y)
                std::memcpy(canvas.row(y), content_px.row(y), (size_t)m * 4);
        }
    }, 16);

    return 0;
}

}  // namespace xjapp

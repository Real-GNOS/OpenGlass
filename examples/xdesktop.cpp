// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// XJ380 full-desktop replica, built on XJGUI.
//
//   xdesktop                 -> run the live desktop (X11 backend)
//   xdesktop --png out.png   -> render one frame offscreen and write a PNG
//                                (headless self-test; works on any backend)
//
// The desktop is an independent, resource-faithful replica of the visible
// XJ380 shell: wallpaper, desktop icon grid, top shortcut bar (星纪 logo + 5
// shortcuts + clock), bottom dock (big logo + per-window 64x64 icons + focus
// balls), skyglass 9-patch window decorations, logo/power menu, message box,
// and a 3-state software cursor. It is not an official XINGJI Studios build.
// XJ380 assets (theme/skyglass, wallpaper, logos, icons, XJ380F/XJ380C fonts)
// are loaded from the framework resources.

#include "xjgui/xjgui.h"

#include <cstdio>
#include <cstring>

using namespace xjgui;

#if defined(XJGUI_BACKEND_STUB)
#define LIVE_OK 0
#else
#define LIVE_OK 1
#endif

int main(int argc, char** argv) {
    bool png_mode = false;
    const char* png_path = "xdesktop.png";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--png") == 0) {
            png_mode = true;
            if (i + 1 < argc) png_path = argv[++i];
        }
    }

    // Load the real desktop TrueType fonts (XJ380F primary, XJ380C CJK fallback).
    Font* owned = load_ttf_font(font_path("XJ380F.ttf").c_str(), font_path("XJ380C.ttf").c_str());
    const Font* font = owned ? owned : default_font();
    xapp_set_font(font);

    if (png_mode) {
        // Offscreen self-test: 1280x768 (the XJ380 default desktop resolution).
        Desktop desk(1280, 768);
        desk.set_font(font);
        open_all_apps(desk);
        desk.message_box("欢迎", "XJ380 桌面已加载");
        const Pixmap& s = desk.snapshot(620, 360, CursorShape::Arrow);
        if (write_png(png_path, s)) {
            std::printf("xdesktop: wrote %s (%dx%d)\n", png_path, s.width, s.height);
            delete owned;
            return 0;
        }
        std::printf("xdesktop: failed to write %s\n", png_path);
        delete owned;
        return 1;
    }

    if (!LIVE_OK) {
        std::printf("xdesktop: live mode needs the X11 backend (built stub). Use --png.\n");
        delete owned;
        return 0;
    }

    WindowConfig cfg;
    cfg.width = 1280;
    cfg.height = 768;
    cfg.title = "XJ380 Desktop";
    Desktop desk(cfg);
    if (!desk.running()) {
        std::printf("xdesktop: failed to create window (no display?)\n");
        delete owned;
        return 1;
    }
    desk.set_font(font);
    open_all_apps(desk);
    desk.message_box("欢迎", "XJ380 桌面已加载");
    desk.run();

    delete owned;
    std::printf("xdesktop: exited\n");
    return 0;
}

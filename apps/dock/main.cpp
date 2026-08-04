// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xdesktop-dock — the XJ380 shell panel.
//
// The second core binary: the top shortcut bar (星纪 logo + five shortcuts +
// clock) and the bottom dock (xj380 logo start button, 64x64 window icons and
// focus balls), drawn on a transparent surface so it can be layered over
// whatever xdesktopcore is showing. It carries its own copy of the start menu,
// because the start button lives on the dock.
//
//   xdesktop-dock                    run the panel
//   xdesktop-dock --size 1600x900    panel surface size (match the screen)
//   xdesktop-dock --root DIR         resource root
//   xdesktop-dock --png FILE         render one frame offscreen and exit

#include "../common/xjgui_app.h"

#include <cstdio>
#include <cstring>

using namespace xjgui;

int main(int argc, char** argv) {
    // The panel is layered over the whole screen, so match the display.
    int width = 1280, height = 768;
    display_size(&width, &height);
    const char* png_path = nullptr;
    bool open_menu = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 320 && h > 240) {
                width = w;
                height = h;
            }
        } else if (std::strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            set_resource_root(argv[++i]);
        } else if (std::strcmp(argv[i], "--png") == 0 && i + 1 < argc) {
            png_path = argv[++i];
        } else if (std::strcmp(argv[i], "--menu") == 0) {
            open_menu = true;
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("usage: xdesktop-dock [--menu] [--size WxH] [--root DIR] [--png FILE]\n");
            return 0;
        }
    }

    const Font* font = xjapp::load_desktop_font();
    if (!font) font = default_font();
    xjapp::register_apps();

    if (png_path) {
        Desktop dock(width, height);
        dock.set_font(font);
        dock.set_panel_mode(true);
        if (open_menu) dock.open_start_menu();
        const Pixmap& s = dock.snapshot(-1, -1, CursorShape::Arrow);
        if (!write_png(png_path, s)) {
            std::printf("xdesktop-dock: failed to write %s\n", png_path);
            return 1;
        }
        std::printf("xdesktop-dock: wrote %s (%dx%d)\n", png_path, s.width, s.height);
        return 0;
    }

    WindowConfig cfg;
    cfg.width = width;
    cfg.height = height;
    cfg.title = "XJ380 Dock";
    cfg.transparent = true;
    Desktop dock(cfg);
    if (!dock.running()) {
        std::printf("xdesktop-dock: no display\n");
        return 1;
    }
    dock.set_font(font);
    dock.set_panel_mode(true);
    if (open_menu) dock.open_start_menu();
    dock.run();
    return 0;
}

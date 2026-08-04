// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xdesktopcore — the XJ380 desktop environment core.
//
// One of the framework's core binaries. It owns the background and the start
// menu, plus the window manager around them: chrome, z-order, drag, resize,
// minimize/maximize and the window POSITION each application is handed. It
// draws nothing inside a content rectangle — that belongs to the application
// bundle in apps/. The dock and top shortcut bar are a separate binary
// (xdesktop-dock), so this program leaves the bottom strip empty and keeps only
// the start hot corner plus the Win key.
//
// Session start-up is not handled here: logging in is the display manager's job
// (LightDM), which execs this program as the session.
//
//   xdesktopcore                    run the session
//   xdesktopcore --dock             also draw the built-in dock + top bar
//   xdesktopcore --size 1600x900    session surface size
//   xdesktopcore --root DIR         resource root (theme/wallpaper/icons/fonts)
//   xdesktopcore --png FILE         render one frame offscreen and exit
//   xdesktopcore --menu             open the start menu at start-up
//   xdesktopcore --bare             start with no application windows
//
// Unless --bare is given the session starts its core applications — every
// installed .desktop shortcut with X-XJGUI-Core=true, i.e. the file manager and
// the terminal — and places them as one centred row in the work area.

#include "../common/xjgui_app.h"

#include <cstdio>
#include <cstring>

using namespace xjgui;

int main(int argc, char** argv) {
    // A session fills the display. 1280x768 (the XJ380 default desktop
    // resolution) is only the fallback when the display cannot be queried.
    int width = 1280, height = 768;
    display_size(&width, &height);
    const char* png_path = nullptr;
    bool bare = false, with_dock = false, open_menu = false;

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
        } else if (std::strcmp(argv[i], "--dock") == 0) {
            with_dock = true;
        } else if (std::strcmp(argv[i], "--menu") == 0) {
            open_menu = true;
        } else if (std::strcmp(argv[i], "--bare") == 0) {
            bare = true;
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf(
                "usage: xdesktopcore [--dock] [--menu] [--bare] [--size WxH] [--root DIR]\n"
                "                    [--png FILE]\n");
            return 0;
        }
    }

    const Font* font = xjapp::load_desktop_font();
    if (!font) font = default_font();

    // Install the application bundle: from here on the shell only ever asks
    // "open app N", never "draw app N".
    xjapp::register_apps();

    if (png_path) {
        Desktop desk(width, height);
        desk.set_font(font);
        desk.set_dock_visible(with_dock);
        // The screenshot must include the session's two core applications.
        if (!bare) open_core_apps(desk);
        if (open_menu) desk.open_start_menu();
        const Pixmap& s = desk.snapshot(620, 360, CursorShape::Arrow);
        if (!write_png(png_path, s)) {
            std::printf("xdesktopcore: failed to write %s\n", png_path);
            return 1;
        }
        std::printf("xdesktopcore: wrote %s (%dx%d)\n", png_path, s.width, s.height);
        return 0;
    }

    WindowConfig cfg;
    cfg.width = width;
    cfg.height = height;
    cfg.title = "XJ380";
    Desktop desk(cfg);
    if (!desk.running()) {
        std::printf("xdesktopcore: no display\n");
        return 1;
    }
    desk.set_font(font);
    desk.set_dock_visible(with_dock);
    if (!bare) open_core_apps(desk);
    if (open_menu) desk.open_start_menu();
    desk.run();
    return 0;
}

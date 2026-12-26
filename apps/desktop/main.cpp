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
#include <unistd.h>

// Spawn the dock panel as a separate process so it draws on its own window,
// which the X11 stacking order places above the desktop.
static void spawn_dock(const char* argv0, int width, int height, const char* root) {
    std::string size_arg = std::to_string(width) + "x" + std::to_string(height);
    pid_t pid = fork();
    if (pid != 0) return;  // parent (or fork failure) continues

    // Child: try the same directory as argv[0] first, then PATH.
    if (const char* slash = std::strrchr(argv0, '/')) {
        std::string path(argv0, slash - argv0 + 1);
        path += "xdesktop-dock";
        if (root && *root)
            execl(path.c_str(), "xdesktop-dock", "--size", size_arg.c_str(),
                  "--root", root, (char*)nullptr);
        else
            execl(path.c_str(), "xdesktop-dock", "--size", size_arg.c_str(),
                  (char*)nullptr);
    }
    if (root && *root)
        execlp("xdesktop-dock", "xdesktop-dock", "--size", size_arg.c_str(),
               "--root", root, (char*)nullptr);
    else
        execlp("xdesktop-dock", "xdesktop-dock", "--size", size_arg.c_str(),
               (char*)nullptr);
    _exit(1);  // exec failed
}

using namespace xjgui;

int main(int argc, char** argv) {
    // A session fills the display. 1280x768 (the XJ380 default desktop
    // resolution) is only the fallback when the display cannot be queried.
    int width = 1280, height = 768;
    display_size(&width, &height);
    const char* png_path = nullptr, *root_dir = nullptr;
    bool bare = false, with_dock = false, open_menu = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 320 && h > 240) {
                width = w;
                height = h;
            }
        } else if (std::strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            root_dir = argv[++i];
            set_resource_root(root_dir);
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

    // Who draws the top bar + dock? A separate ARGB window is the right answer
    // only when a compositing manager exists AND the server will hand out an
    // alpha window at all. Otherwise the panel's alpha has nowhere to go: the
    // window falls back to 24 bits and the best it can do is a binary shape
    // mask, which is translucency-shaped but not translucent.
    //
    // The desktop core already holds the fully composited frame in its own
    // `screen_` buffer, so drawing the panel there is not an approximation: the
    // 49 %-opaque bar is blended against the real pixels underneath — wallpaper,
    // icons, and any window passing behind the bar — for free, in the frame that
    // was going to be uploaded anyway.
    if (!with_dock && !(platform_has_compositor() && platform_can_transparent())) {
        with_dock = true;
        std::printf("xdesktopcore: no usable ARGB compositing (%s); drawing the panel "
                    "in-process for real alpha\n",
                    platform_has_compositor() ? "server refuses depth-32 windows"
                                              : "no compositing manager");
        std::fflush(stdout);
    }

    // Install the application bundle: from here on the shell only ever asks
    // "open app N", never "draw app N".
    xjapp::register_apps();

    if (png_path) {
        Desktop desk(width, height);
        desk.set_font(font);
        desk.set_dock_builtin(with_dock);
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
    desk.set_dock_builtin(with_dock);
    if (!bare) open_core_apps(desk);
    if (open_menu) desk.open_start_menu();
    // Launch the dock panel as a separate window on top of the desktop.
    // `with_dock` means the core draws the dock itself (--dock flag), so the
    // external binary is only needed when the core does NOT draw it.
    if (!with_dock)
        spawn_dock(argv[0], width, height, root_dir);
    desk.run();
    return 0;
}

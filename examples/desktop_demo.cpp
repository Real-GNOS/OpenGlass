// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// XJGUI desktop demo (new Desktop API): a few decorated windows managed by the
// window manager, with the OS desktop TrueType font. Useful as a lightweight
// live smoke test; for the full 380 desktop replica see xdesktop.cpp.

#include "xjgui/xjgui.h"

#include <cstdio>

using namespace xjgui;

static Font* try_load_desktop_font() {
    Font* f = load_ttf_font(font_path("XJ380F.ttf").c_str(), font_path("XJ380C.ttf").c_str());
    if (f) std::printf("desktop font: %s (+%s)\n", font_path("XJ380F.ttf").c_str(),
                       font_path("XJ380C.ttf").c_str());
    else
        std::printf("desktop font: falling back to bitmap\n");
    return f;
}

int main() {
    WindowConfig cfg;
    cfg.width = 900;
    cfg.height = 600;
    cfg.title = "XJ380 Desktop (XJGUI)";

    Desktop desk(cfg);
    if (!desk.running()) {
        std::printf("XJGUI: failed to create desktop window (no display?)\n");
        return 1;
    }

    Font* ttf = try_load_desktop_font();
    if (ttf) desk.set_font(ttf);
    xapp_set_font(ttf);

    desk.add_window("文件", 40, 70, 300, 200, "folder", [&](Pixmap& c) {
        c.clear(pack_rgba(36, 38, 54, 255));
        if (ttf) ttf->render_text(c, 14, 14, "文件管理器", 0xFFFFFFFF, 16);
    });
    desk.add_window("终端", 360, 100, 320, 220, "terminal", [&](Pixmap& c) {
        c.clear(pack_rgba(18, 18, 24, 255));
        if (ttf) ttf->render_text(c, 12, 40, "$ uname -a", 0xFFC8FFD0, 14);
    });
    desk.add_window("设置", 180, 300, 300, 180, "settings", [](Pixmap& c) {
        c.clear(pack_rgba(30, 44, 40, 255));
    });

    desk.run();

    delete ttf;
    std::printf("desktop exited\n");
    return 0;
}

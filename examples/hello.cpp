// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Minimal XJGUI demo: open a window, draw a panel + label, react to clicks.
// Builds unchanged on every backend (X11 or stub) because all rendering goes
// through the portable Pixmap + draw APIs.

#include "xjgui/xjgui.h"

#include <cstdio>

using namespace xjgui;

int main() {
    WindowConfig cfg;
    cfg.width = 480;
    cfg.height = 320;
    cfg.title = "XJGUI Hello";

    Window win(cfg);
    if (!win.running()) {
        std::printf("XJGUI: failed to create window (no display?)\n");
        return 1;
    }

    int frames = 0;
    int clicks = 0;

    win.run([&](Window& w) {
        Event e;
        while (w.poll(e)) {
            if (e.type == EventType::Quit) {
                w.close();
                return;
            }
            if (e.type == EventType::MouseDown) {
                ++clicks;
                std::printf("click at %d,%d (button %d)\n", e.x, e.y, e.button);
            }
        }

        Pixmap& s = w.canvas();
        fill_rect(s, 0, 0, s.width, s.height, pack_rgba(28, 30, 42, 255));
        Panel panel;
        panel.bounds = {24, 24, 432, 128};
        panel.bg = pack_rgba(58, 92, 168, 255);
        panel.draw(s);
        Label label;
        label.bounds = {48, 64, 0, 0};
        label.text = "Hello from XJGUI";
        label.color = pack_rgba(255, 255, 255, 255);
        label.draw(s);
        ++frames;
    });

    std::printf("bye (%d frames, %d clicks)\n", frames, clicks);
    return 0;
}

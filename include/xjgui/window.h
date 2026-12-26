// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include "xjgui/event.h"
#include "xjgui/platform.h"
#include <functional>

namespace xjgui {

struct WindowConfig {
    int width = 640;
    int height = 480;
    const char* title = "XJGUI";
    bool transparent = false;  // ARGB window (dock panel, overlays)
};

// A window: owns one Pixmap (the drawing canvas) and a platform surface. The
// user renders into canvas() and calls present(); input is drained with poll().
class Window {
public:
    explicit Window(const WindowConfig& cfg);
    ~Window();

    int width() const { return surface_.width; }
    int height() const { return surface_.height; }

    // The CPU drawing surface. Render here, then call present().
    Pixmap& canvas() { return surface_; }

    // Return the next pending event, or false if none. A Quit event also flips
    // running() to false so run() exits.
    bool poll(Event& e);

    // Blit canvas() to the native window.
    void present();

    // The frame changed: make the next present() happen. Any input event marks
    // the window dirty on its own, so an app that only reacts to input needs
    // nothing extra; an app with its own timer (a blinking caret, an animation)
    // calls this when the timer fires.
    void mark_dirty() { dirty_ = true; }

    // "I looked at the state and nothing changed" — skip the blit for this
    // frame. This is what keeps an idle desktop at 0% CPU: no repaint, no
    // upload, no full-screen pixel pass.
    void skip_present() { dirty_ = false; }

    // Sleep until input arrives or `ms` elapse (see Platform::wait_event).
    void wait_event(int ms);

    uint64_t now_ms();

    // Request the loop to stop (also set by a Quit event).
    void close() { running_ = false; }
    bool running() const { return running_; }

    // Run `frame` repeatedly until running() becomes false. Each iteration:
    // frame(*this) (which should poll input), then present() if anything is
    // dirty, then block in wait_event() instead of spinning. Without input the
    // loop wakes at most once per idle interval, so an idle window costs no CPU.
    void run(const std::function<void(Window&)>& frame, uint64_t frame_ms = 16);

private:
    Pixmap surface_;
    Platform* platform_;
    SurfaceHandle handle_;
    bool running_ = true;
    bool dirty_ = true;  // first frame always paints
};

}  // namespace xjgui

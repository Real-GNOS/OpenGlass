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

    // Request the loop to stop (also set by a Quit event).
    void close() { running_ = false; }
    bool running() const { return running_; }

    // Run `frame` repeatedly until running() becomes false:
    //     frame(*this); present(); drain-timing; usleep(frame_ms)
    // `frame` should call poll() itself to handle input (including Quit).
    void run(const std::function<void(Window&)>& frame, uint64_t frame_ms = 16);

private:
    Pixmap surface_;
    Platform* platform_;
    SurfaceHandle handle_;
    bool running_ = true;
};

}  // namespace xjgui

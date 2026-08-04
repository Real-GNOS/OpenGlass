// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#include "xjgui/window.h"

namespace xjgui {

Window::Window(const WindowConfig& cfg) {
    surface_.allocate(cfg.width, cfg.height, PixelFormat::RGBA8888);
    platform_ = create_platform();
    handle_ = platform_ ? platform_->create_window(cfg.width, cfg.height, cfg.title, cfg.transparent) : nullptr;
    if (!handle_) running_ = false;
}

Window::~Window() {
    if (platform_) {
        if (handle_) platform_->destroy_window(handle_);
        delete platform_;
    }
}

bool Window::poll(Event& e) {
    if (!platform_) return false;
    if (platform_->poll_event(e)) {
        if (e.type == EventType::Quit) running_ = false;
        // Keep the canvas the same size as the native window, otherwise the
        // frame keeps being painted at the original size in a bigger window.
        if (e.type == EventType::Resize && e.width > 0 && e.height > 0 &&
            (e.width != surface_.width || e.height != surface_.height)) {
            surface_.allocate(e.width, e.height, PixelFormat::RGBA8888);
            surface_.clear(0);
        }
        return true;
    }
    return false;
}

void Window::present() {
    if (platform_ && handle_) platform_->present(handle_, surface_);
}

void Window::run(const std::function<void(Window&)>& frame, uint64_t frame_ms) {
    while (running_) {
        frame(*this);
        if (!running_) break;
        present();
        platform_->usleep(frame_ms * 1000);
    }
    // No final present: run() only exits once the window is closing, and the
    // native surface may already be destroyed at that point (X11 raises
    // BadDrawable if we draw to it).
}

}  // namespace xjgui

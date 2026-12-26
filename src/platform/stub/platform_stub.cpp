// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Stub backend for XJGUI. Implements the same six-method Platform PAL as the
// X11 backend, but performs no real display I/O. It exists for two reasons:
//   1. The framework always builds even on a host with no display server.
//   2. It is the canonical TEMPLATE for porting XJGUI to a new platform:
//      copy this file, rename the class, and fill in the six methods. See
//      PORTING.md.

#include "xjgui/platform.h"

#include <unistd.h>
#include <time.h>

namespace xjgui {

class StubPlatform : public Platform {
public:
    SurfaceHandle create_window(int, int, const char*, bool) override {
        // Return any non-null opaque token; present()/destroy_window() ignore
        // it. A real backend would allocate a native window struct here.
        return (SurfaceHandle)1;
    }

    void destroy_window(SurfaceHandle) override {}

    void present(SurfaceHandle, const Pixmap&) override {
        // A real backend copies `fb` (RGBA8888) into its native surface here.
    }

    bool poll_event(Event& e) override {
        // A real backend would dequeue a native event and translate it. Here we
        // emit a single Quit so run() loops terminate instead of spinning.
        static bool quit_sent = false;
        if (!quit_sent) {
            quit_sent = true;
            e.type = EventType::Quit;
            return true;
        }
        return false;
    }

    void usleep(uint64_t us) override { ::usleep((useconds_t)us); }

    uint64_t now_ms() override {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }
};

Platform* create_platform() { return new StubPlatform(); }

// Headless: no display to measure, so callers keep their own default.
bool display_size(int*, int*) { return false; }

// The stub has no server to composite anything, and nothing draws besides us.
bool platform_has_compositor() { return false; }
bool platform_can_transparent() { return false; }


void platform_cursor(int, int, CursorShape) {}
void platform_cursor_hide() {}
bool platform_has_cursor_overlay() { return false; }
bool platform_enable_wm() { return false; }
bool platform_hide_native_cursor() { return false; }
void platform_set_work_area(int, int) {}

}  // namespace xjgui

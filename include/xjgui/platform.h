// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include "xjgui/event.h"
#include <cstdint>

namespace xjgui {

// Opaque handle to a native window/surface, produced by the backend.
using SurfaceHandle = void*;

// ============================================================================
// Platform Abstraction Layer (PAL)
//
// This is the ONLY boundary a porter must implement to run XJGUI on a new
// UNIX-like system. The portable core never calls any OS/display API directly;
// it only talks to this interface. A minimal backend implements exactly six
// virtual methods plus the create_platform() factory below.
//
// Contract:
//   - create_window(): open a top-level window of w x h; return an opaque
//                      handle (or nullptr on failure). The backend owns the
//                      handle's storage. It MUST also listen for the platform
//                      "close" gesture and surface it as an EventType::Quit.
//   - destroy_window(): release the native window.
//   - present():       copy `fb` (an RGBA8888 Pixmap) into the window. This is
//                      the single point where pixel-format conversion happens.
//   - poll_event():    return the next pending input event, or false if none.
//   - usleep()/now_ms(): timing helpers (the core avoids <unistd.h>/<chrono>
//                      so the same code builds on every target).
// ============================================================================
class Platform {
public:
    virtual ~Platform() = default;

    virtual SurfaceHandle create_window(int w, int h, const char* title, bool transparent) = 0;
    virtual void destroy_window(SurfaceHandle h) = 0;
    virtual void present(SurfaceHandle h, const Pixmap& fb) = 0;
    virtual bool poll_event(Event& e) = 0;
    virtual void usleep(uint64_t us) = 0;
    virtual uint64_t now_ms() = 0;

    // Block until input arrives or `ms` elapse, without burning CPU. This is
    // what lets an idle window cost 0%: the event loop calls it instead of
    // spinning on poll_event(). The default just sleeps, which is correct but
    // cannot wake early; a backend that can block on its own event source (X11:
    // select() on the display fd) overrides it so the app wakes the instant a
    // key or click arrives.
    virtual void wait_event(int ms) {
        if (ms > 0) usleep((uint64_t)ms * 1000);
    }
};

// Backend factory. Exactly ONE translation unit in the build defines this
// (selected by the XJGUI_BACKEND CMake option). See PORTING.md.
Platform* create_platform();

// Size of the primary display, queried without owning a window. Returns false
// when the backend cannot answer (headless), leaving *w / *h untouched; callers
// must have a sensible fallback. Defined by the same translation unit as
// create_platform().
bool display_size(int* w, int* h);

// True when the display can composite per-pixel alpha, i.e. a compositing
// manager is running (X11: the owner of _NET_WM_CM_S<screen>). Without one, an
// ARGB window has no one to blend it, so a panel must not rely on alpha: the X11
// backend can still create the window, but nothing in the stack will composite
// it. Callers use this to choose between "panel as its own ARGB window" and
// "panel drawn by the desktop, which already has the composited frame in hand".
bool platform_has_compositor();

// True when this display would actually show translucency: a compositing
// manager owns _NET_WM_CM_S<screen> AND the server accepts creating a depth-32
// window (X11: a 32-bit ARGB visual that accepts being a child of the root).
// Both halves are required — without a compositor the alpha channel is never
// consumed and a depth-32 window paints solid black. Some servers advertise the
// visual and then fail the create with BadMatch, so the only honest answer is
// to try it once. This is the whole test a translucent panel needs; the desktop
// core additionally consults platform_has_compositor() only to word its log.
bool platform_can_transparent();

}  // namespace xjgui

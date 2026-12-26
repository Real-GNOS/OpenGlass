// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include "xjgui/event.h"
#include "xjgui/cursor.h"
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

// --- pointer and foreign windows (optional, X11 only) -----------------------
//
// The X server draws its own arrow unless it is taken away, and the shell draws
// a bitmap cursor of its own. Without these two calls you get two pointers: the
// server's (instant) and the drawn one (as fresh as the last repaint).
//
// platform_cursor() puts the shell's cursor into an override-redirect overlay
// window that floats above every window, so it tracks the pointer at event rate
// instead of frame rate, and it stays visible over a managed foreign window.
// A backend without an overlay simply draws nothing here and the core keeps
// compositing the cursor into its own frame (see Desktop::draw_cursor_now).
// `shape` is a CursorShape value, passed as int because Xlib's X.h defines a
// `CursorShape` macro and this header is included both before and after it.
void platform_cursor(int x, int y, int shape);
void platform_cursor_hide();
bool platform_has_cursor_overlay();

// Adopt foreign top-level windows: become the window manager for this display
// (reparent new clients into XJ380 frames, drag/close/maximize them) and take
// the server's cursor away from every window we own. Returns false when another
// window manager already owns the screen — the desktop then keeps running with
// foreign windows unmanaged rather than fighting for the root window.
bool platform_enable_wm();

// Take the server's pointer away for the whole display (X11: XFixes). Returns
// false when the backend has no such mechanism, in which case the per-window
// blank cursor is all there is.
bool platform_hide_native_cursor();

// Strips the desktop's own panel occupies. Maximizing a managed window fills
// only what is left of the screen.
void platform_set_work_area(int top, int bottom);

}  // namespace xjgui

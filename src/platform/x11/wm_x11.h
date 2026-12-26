// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// X11 glue that is not about drawing one window: taking the pointer away from
// the server, and adopting foreign top-level windows.
//
// Two problems this solves, both visible the moment you start `xterm` on the
// desktop:
//
//   1. The X server draws its own arrow cursor. The shell draws a bitmap cursor
//      (the XJ380 one) into its frame, so you see two pointers, and the drawn
//      one lags behind because it only moves when a whole frame is repainted.
//      Answer: put a 1x1 blank cursor on every window we own, and draw the real
//      cursor into a small override-redirect window that floats above
//      everything. Moving it is one XMoveWindow, so it tracks the pointer even
//      while the desktop is busy compositing.
//
//   2. A foreign client (xterm, xclock, anything not built against XJGUI) is a
//      separate top-level window. With no window manager running it lands at
//      0,0 with no frame, no title, no drag. Answer: be the window manager for
//      the screen — SubstructureRedirect on the root, reparent each new client
//      into a frame we draw with the XJ380 chrome, and handle the drag, close
//      and maximize interactions ourselves.
//
// Everything here runs on the display connection the desktop already owns, so
// the WM's events arrive in the same queue the shell polls and no extra thread,
// fd or locking is involved.

#pragma once

#include <X11/Xlib.h>

// X.h defines `CursorShape` as a macro (0). Nothing in this file needs it, and
// it would otherwise rewrite the enum name in cursor.h into a literal.
#ifdef CursorShape
#undef CursorShape
#endif

#include "xjgui/cursor.h"

namespace xjgui {
namespace x11wm {

// Become the window manager for `root` on `dpy`. `own` is the shell's own window
// (never adopted). Idempotent; returns false if another WM already selected
// SubstructureRedirect — in that case we leave it alone and keep the desktop
// running unmanaged rather than fighting for the root window.
bool attach(Display* dpy, ::Window root, ::Window own);

// True if this event belongs to the WM (foreign windows, frames) and was fully
// handled: the caller must drop it instead of translating it into a GUI event.
bool handle(Display* dpy, XEvent& ev);

// Put an invisible 1x1 cursor on `w` so the server stops drawing its arrow
// there. Call for every window we create or reparent.
void hide_native_cursor(Display* dpy, ::Window w);

// The overlay cursor. `shape` is redrawn into the overlay when it changes;
// a move costs one XMoveWindow.
void cursor_overlay_show(Display* dpy, int x, int y, int shape);  // CursorShape as int

// Work area: the strips reserved by the desktop's own panel. A maximized frame
// fills what is left, so fullscreen clients stop hiding the dock and clock.
void set_work_area(int top, int bottom);

// Hide the server's pointer for the whole display (XFixes), not just on the
// windows we own. Without XFixes at runtime this returns false and callers fall
// back to per-window blank cursors.
bool hide_pointer_globally(Display* dpy);
void cursor_overlay_hide(Display* dpy);

void shutdown(Display* dpy);

}  // namespace x11wm
}  // namespace xjgui

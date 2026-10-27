// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// X11 backend for XJGUI. Implements the six-method Platform PAL (see
// platform.h). This is the reference UNIX backend; the same contract applies to
// Wayland, KMS/framebuffer, macOS (Cocoa), etc. See PORTING.md.

#include "xjgui/platform.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <unistd.h>
#include <time.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace xjgui {

struct X11Win {
    Display* dpy = nullptr;
    ::Window win = 0;
    XImage* img = nullptr;
    Atom wm_delete = 0;
    int w = 0, h = 0;
    int depth = 24;         // 24 (normal) or 32 (ARGB)
    Visual* visual = nullptr;
    bool mapped = false;  // false once the server destroyed the window
};

// Xlib aborts the process on an unhandled protocol error. Races around window
// teardown (present() reaching the server after the window is gone) are normal,
// so downgrade errors to a no-op instead of dying.
static int x11_error_handler(Display*, XErrorEvent*) { return 0; }

class X11Platform : public Platform {
public:
    X11Platform() = default;
    ~X11Platform() override = default;

    SurfaceHandle create_window(int w, int h, const char* title, bool transparent) override {
        X11Win* s = new X11Win;
        s->w = w;
        s->h = h;
        XSetErrorHandler(x11_error_handler);
        s->dpy = XOpenDisplay(nullptr);
        if (!s->dpy) {
            delete s;
            return nullptr;
        }
        int screen = DefaultScreen(s->dpy);
        ::Window root = RootWindow(s->dpy, screen);

        // For transparent windows (dock panel), find a 32-bit ARGB visual so
        // alpha=0 pixels show through to the desktop underneath.  Requires a
        // compositing WM; falls back to opaque if no ARGB visual exists.
        XVisualInfo vinfo;
        if (transparent &&
            XMatchVisualInfo(s->dpy, screen, 32, TrueColor, &vinfo) &&
            vinfo.depth == 32) {
            s->depth = 32;
            s->visual = vinfo.visual;
        } else {
            s->depth = 24;
            s->visual = DefaultVisual(s->dpy, screen);
        }

        XSetWindowAttributes attr;
        std::memset(&attr, 0, sizeof(attr));
        attr.background_pixel = BlackPixel(s->dpy, screen);
        attr.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
                          ButtonReleaseMask | PointerMotionMask | StructureNotifyMask;
        if (s->depth == 32) {
            attr.colormap = XCreateColormap(s->dpy, root, s->visual, AllocNone);
            s->win = XCreateWindow(s->dpy, root, 0, 0, (unsigned)w, (unsigned)h, 0,
                                   s->depth, InputOutput, s->visual,
                                   CWBackPixel | CWEventMask | CWColormap, &attr);
        } else {
            s->win = XCreateWindow(s->dpy, root, 0, 0, (unsigned)w, (unsigned)h, 0,
                                   CopyFromParent, InputOutput, CopyFromParent,
                                   CWBackPixel | CWEventMask, &attr);
        }

        const char* name = title && *title ? title : "XJGUI";
        // XStoreName stores bytes in the host locale (usually Latin-1), which
        // mangles UTF-8 titles. Xutf8SetWMProperties writes WM_NAME/WM_ICON_NAME
        // in UTF-8 where the locale supports it, and also writes WM_CLASS.
        XClassHint class_hint;
        class_hint.res_name = const_cast<char*>("xjgui");
        class_hint.res_class = const_cast<char*>("XJGUI");
        Xutf8SetWMProperties(s->dpy, s->win, name, name, nullptr, 0, nullptr, nullptr, &class_hint);

        // EWMH title: _NET_WM_NAME with UTF8_STRING is what modern WMs prefer.
        Atom net_wm_name = XInternAtom(s->dpy, "_NET_WM_NAME", False);
        Atom utf8 = XInternAtom(s->dpy, "UTF8_STRING", False);
        XChangeProperty(s->dpy, s->win, net_wm_name, utf8, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(name), (int)std::strlen(name));

        // Tell the WM the intended and minimum sizes so the window is not
        // created at 1x1 on some compositors.
        XSizeHints hints;
        std::memset(&hints, 0, sizeof(hints));
        hints.flags = PSize | PBaseSize | PMinSize;
        hints.width = w;
        hints.height = h;
        hints.base_width = w;
        hints.base_height = h;
        hints.min_width = std::max(160, w / 3);
        hints.min_height = std::max(120, h / 3);
        XSetWMNormalHints(s->dpy, s->win, &hints);

        s->wm_delete = XInternAtom(s->dpy, "WM_DELETE_WINDOW", False);
        XSetWMProtocols(s->dpy, s->win, &s->wm_delete, 1);

        // Tell the WM this window wants keyboard input. Without the WM_HINTS
        // input flag a focus-stealing-prevention WM may refuse to give it the
        // keyboard focus, so KeyPress events never reach the app.
        XWMHints wm_hints;
        std::memset(&wm_hints, 0, sizeof(wm_hints));
        wm_hints.flags = InputHint;
        wm_hints.input = True;
        XSetWMHints(s->dpy, s->win, &wm_hints);

        XMapWindow(s->dpy, s->win);
        // Grab the keyboard focus ourselves so the window is immediately
        // typeable without the user having to click it first.
        // Skip for transparent (panel) windows — the desktop owns the cursor.
        if (!transparent)
            XSetInputFocus(s->dpy, s->win, RevertToParent, CurrentTime);
        s->mapped = true;

        s->img = XCreateImage(s->dpy, s->visual, s->depth, ZPixmap, 0, nullptr, w, h, 32, 0);
        s->img->data = (char*)std::malloc((size_t)s->img->bytes_per_line * h);
        s->img->byte_order = LSBFirst;  // host is little-endian; see present() note
        m_state = s;                    // remember for poll_event()
        return s;
    }

    void destroy_window(SurfaceHandle h) override {
        X11Win* s = static_cast<X11Win*>(h);
        if (!s) return;
        if (s->img) {
            // XCreateImage's destroy callback also frees img->data. Free it
            // ourselves and detach the pointer so XDestroyImage does not free
            // the same buffer a second time.
            if (s->img->data) std::free(s->img->data);
            s->img->data = nullptr;
            XDestroyImage(s->img);
        }
        if (s->dpy) {
            if (s->win && s->mapped) XDestroyWindow(s->dpy, s->win);
            XCloseDisplay(s->dpy);
        }
        delete s;
    }

    void present(SurfaceHandle h, const Pixmap& fb) override {
        X11Win* s = static_cast<X11Win*>(h);
        if (!s || !s->img || !s->dpy || !s->mapped) return;
        int w = fb.width < s->w ? fb.width : s->w;
        int hh = fb.height < s->h ? fb.height : s->h;
        int pitch = s->img->bytes_per_line / 4;  // 32bpp row length in pixels
        uint32_t* dst = reinterpret_cast<uint32_t*>(s->img->data);
        for (int y = 0; y < hh; ++y) {
            const uint8_t* src = fb.row(y);
            uint32_t* drow = dst + (size_t)y * pitch;
            for (int x = 0; x < w; ++x) {
                uint8_t r = src[x * 4 + 0];
                uint8_t g = src[x * 4 + 1];
                uint8_t b = src[x * 4 + 2];
                uint8_t a = src[x * 4 + 3];
                if (s->depth == 32) {
                    // ARGB: alpha in bits 24..31, R=16..23, G=8..15, B=0..7
                    // (standard X11 compositing ARGB layout).
                    drow[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) |
                              ((uint32_t)g << 8) | b;
                } else {
                    // TrueColor masks are R=0xFF0000,G=0x00FF00,B=0x0000FF with
                    // LSBFirst, so red lives in bits 16..23 of the stored uint32_t.
                    drow[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                }
            }
        }
        XPutImage(s->dpy, s->win, DefaultGC(s->dpy, DefaultScreen(s->dpy)), s->img, 0, 0, 0, 0,
                  (unsigned)w, (unsigned)hh);
    }

    bool poll_event(Event& e) override {
        X11Win* s = static_cast<X11Win*>(m_state);
        if (!s || !s->dpy) return false;
        while (XPending(s->dpy)) {
            XEvent ev;
            XNextEvent(s->dpy, &ev);
            switch (ev.type) {
                case KeyPress:
                    e.type = EventType::KeyDown;
                    e.key = key_from_event(ev.xkey);
                    e.mods = mods_from_state(ev.xkey.state);
                    return true;
                case KeyRelease:
                    e.type = EventType::KeyUp;
                    e.key = key_from_event(ev.xkey);
                    e.mods = mods_from_state(ev.xkey.state);
                    return true;
                case ButtonPress:
                    e.type = EventType::MouseDown;
                    e.button = ev.xbutton.button - 1;
                    e.x = ev.xbutton.x;
                    e.y = ev.xbutton.y;
                    return true;
                case ButtonRelease:
                    e.type = EventType::MouseUp;
                    e.button = ev.xbutton.button - 1;
                    e.x = ev.xbutton.x;
                    e.y = ev.xbutton.y;
                    return true;
                case MotionNotify:
                    e.type = EventType::MouseMove;
                    e.x = ev.xmotion.x;
                    e.y = ev.xmotion.y;
                    return true;
                case ClientMessage:
                    if ((Atom)ev.xclient.data.l[0] == s->wm_delete) {
                        e.type = EventType::Quit;
                        return true;
                    }
                    break;
                case ConfigureNotify:
                    // The WM resized us. Re-cut the XImage to the new size and
                    // tell the core so it can grow its Pixmap; without this the
                    // window keeps painting at its original size.
                    if (ev.xconfigure.width != s->w || ev.xconfigure.height != s->h) {
                        resize_image(s, ev.xconfigure.width, ev.xconfigure.height);
                        e.type = EventType::Resize;
                        e.width = s->w;
                        e.height = s->h;
                        return true;
                    }
                    break;
                case DestroyNotify:
                    // The window is gone; stop drawing to it.
                    s->mapped = false;
                    e.type = EventType::Quit;
                    return true;
                default:
                    break;  // ignore (Expose, etc.) and fetch the next event
            }
        }
        return false;
    }

    void usleep(uint64_t us) override { ::usleep((useconds_t)us); }

    uint64_t now_ms() override {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }

private:
    // Rebuild the shared XImage for a new window size.
    static void resize_image(X11Win* s, int w, int h) {
        if (w <= 0 || h <= 0) return;
        s->w = w;
        s->h = h;
        if (s->img) {
            if (s->img->data) std::free(s->img->data);
            s->img->data = nullptr;
            XDestroyImage(s->img);
            s->img = nullptr;
        }
        s->img = XCreateImage(s->dpy, s->visual, s->depth, ZPixmap, 0, nullptr, w, h, 32, 0);
        if (!s->img) return;
        s->img->data = (char*)std::malloc((size_t)s->img->bytes_per_line * h);
        s->img->byte_order = LSBFirst;
    }

    static int mods_from_state(unsigned int state) {
        int m = 0;
        if (state & ShiftMask) m |= 1;
        if (state & ControlMask) m |= 2;
        if (state & Mod1Mask) m |= 4;  // Alt
        return m;
    }

    // XLookupKeysym(x, 0) always returns the unshifted level, which made every
    // GUI app receive lowercase letters and digits.  Pick the shifted level for
    // printable keys, while leaving named keys (arrows, Tab, F-keys) alone.
    static int key_from_event(XKeyEvent& ev) {
        bool shift = (ev.state & ShiftMask) != 0;
        bool caps = (ev.state & LockMask) != 0;
        int level = (shift != caps) ? 1 : 0;
        KeySym ks = XLookupKeysym(&ev, level);
        if (level == 1 && (ks < 0x20 || (ks >= 0x7f && ks < 0x100)))
            ks = XLookupKeysym(&ev, 0);
        return (int)ks;
    }

    // For poll_event we need the win state; store the last-created window.
    SurfaceHandle m_state = nullptr;
    // Override create_window to also remember state for poll_event.
};

Platform* create_platform() { return new X11Platform(); }

bool display_size(int* w, int* h) {
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;
    int screen = DefaultScreen(dpy);
    if (w) *w = DisplayWidth(dpy, screen);
    if (h) *h = DisplayHeight(dpy, screen);
    XCloseDisplay(dpy);
    return true;
}

}  // namespace xjgui

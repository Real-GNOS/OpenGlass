// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// X11 backend for XJGUI. Implements the six-method Platform PAL (see
// platform.h). This is the reference UNIX backend; the same contract applies to
// Wayland, KMS/framebuffer, macOS (Cocoa), etc. See PORTING.md.

#include "xjgui/platform.h"
#include "xjgui/simd.h"
#include "wm_x11.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#ifdef XJGUI_HAVE_SHAPE
#include <X11/extensions/shape.h>
#endif
#include <unistd.h>
#include <sys/select.h>
#include <time.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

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
    // A panel that wanted ARGB but had to fall back to a 24-bit window: cut the
    // fully transparent pixels out with a 1-bit shape mask, or the panel would
    // paint an opaque full-screen rectangle over the desktop.
    bool shape = false;
    bool transparent_wanted = false;  // the caller asked for cfg.transparent
    ::Pixmap shape_mask = 0;
    int shape_w = 0, shape_h = 0;
    GC shape_gc = 0;
};

// Xlib aborts the process on an unhandled protocol error. Races around window
// teardown (present() reaching the server after the window is gone) are normal,
// so downgrade errors to a no-op instead of dying — but remember the last one,
// because "the request failed" and "the request did nothing" look identical to
// a caller that never sees an error.
static int x11_last_error = 0;

// The backend keeps one current surface; the WM and the cursor overlay need its
// display connection, and they must not open a second one (two connections would
// mean two event queues and a WM that never sees the shell's windows).
static SurfaceHandle g_current_state = nullptr;
static SurfaceHandle x11_current_state() { return g_current_state; }
static unsigned int x11_last_request = 0;

static int x11_error_handler(Display*, XErrorEvent* e) {
    x11_last_error = e->error_code;
    x11_last_request = e->request_code;
    return 0;
}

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
        // alpha=0 pixels show through to the desktop underneath. That needs a
        // compositing WM *and* a server that will actually create a depth-32
        // child of a 24-bit root; plenty do not (bare Xorg, Xvfb, Xwayland
        // without a compositor, some drivers), and XCreateWindow then answers
        // BadMatch instead of failing loudly. Creating the window "successfully"
        // in that state is how the dock used to end up as an invisible process:
        // the panel existed, ran, and had no window — so no top bar, and no
        // start menu either, because the start button lives on the panel.
        // So: try ARGB, check the request actually happened, and fall back to an
        // ordinary opaque window instead of disappearing.
        // A depth-32 window is only translucent if somebody composites it. The
        // create succeeds on a bare server too, and then the window is simply
        // black over the whole screen (nothing ever consumes its alpha), so the
        // compositor check comes before the visual check, not after.
        XVisualInfo vinfo;
        bool want_argb = transparent && platform_has_compositor() &&
                         XMatchVisualInfo(s->dpy, screen, 32, TrueColor, &vinfo) &&
                         vinfo.depth == 32;
        ::Window win = 0;
        Colormap cmap = 0;

        XSetWindowAttributes attr;
        std::memset(&attr, 0, sizeof(attr));
        attr.background_pixel = BlackPixel(s->dpy, screen);
        // A child whose visual depth differs from its parent's cannot inherit a
        // border from the parent: X requires both background_pixel and
        // border_pixel to be given (X protocol, CreateWindow). Leaving
        // border_pixel out is what made every depth-32 ARGB request fail with
        // BadMatch — "the server refuses ARGB" was never the real story.
        attr.border_pixel = 0;
        attr.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
                          ButtonReleaseMask | PointerMotionMask | StructureNotifyMask;

        if (want_argb) {
            cmap = XCreateColormap(s->dpy, root, vinfo.visual, AllocNone);
            attr.colormap = cmap;
            x11_last_error = 0;
            win = XCreateWindow(s->dpy, root, 0, 0, (unsigned)w, (unsigned)h, 0, 32,
                                InputOutput, vinfo.visual,
                                CWBackPixel | CWBorderPixel | CWEventMask | CWColormap, &attr);
            XSync(s->dpy, False);
            if (x11_last_error) {
                // Some other reason (no ARGB child on this screen, depth limit):
                // take the pixels rather than the alpha.
                if (cmap) XFreeColormap(s->dpy, cmap);
                cmap = 0;
                win = 0;
                x11_last_error = 0;
            } else {
                s->depth = 32;
                s->visual = vinfo.visual;
            }
        }
        if (!win) {
            s->depth = 24;
            s->visual = DefaultVisual(s->dpy, screen);
            attr.colormap = 0;
            win = XCreateWindow(s->dpy, root, 0, 0, (unsigned)w, (unsigned)h, 0,
                                CopyFromParent, InputOutput, CopyFromParent,
                                CWBackPixel | CWEventMask, &attr);
            XSync(s->dpy, False);
            if (x11_last_error) {
                // Not even an opaque window: the display is unusable for us.
                XCloseDisplay(s->dpy);
                delete s;
                return nullptr;
            }
        }
        s->win = win;
        s->transparent_wanted = transparent;

#ifdef XJGUI_HAVE_SHAPE
        // The panel wanted ARGB but got a 24-bit window (no composite, or the
        // server refused a depth-32 child of the root). Ask for the Shape
        // extension: a 1-bit mask of the opaque pixels is what lets the desktop
        // show through, and it makes the empty area click-through as well.
        if (transparent && s->depth == 24) {
            int shape_ev = 0, shape_err = 0;
            s->shape = XShapeQueryExtension(s->dpy, &shape_ev, &shape_err) != 0;
            if (!s->shape)
                std::fprintf(stderr,
                             "xjgui: no SHAPE extension; the panel will cover the screen\n");
        }
#endif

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
        // The server's arrow would otherwise sit on top of the shell's own
        // bitmap cursor (and over the panel's frame, where the shell's is not
        // drawn at all).
        x11wm::hide_native_cursor(s->dpy, s->win);

        s->img = XCreateImage(s->dpy, s->visual, s->depth, ZPixmap, 0, nullptr, w, h, 32, 0);
        s->img->data = (char*)std::malloc((size_t)s->img->bytes_per_line * h);
        s->img->byte_order = LSBFirst;  // host is little-endian; see present() note
        m_state = s;                    // remember for poll_event()
        g_current_state = s;            // for the WM and the cursor overlay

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
        // A transparent window that fell back to 24 bits has no alpha channel to
        // give the panel its translucency, and the drawing code accumulates
        // straight-alpha "over" on a transparent base, so a 50% white sheet ends
        // up as mid grey (0x7F7F7F at a=0x7D). Without a compositor the best we
        // can do is undo that premultiplication by hand, which restores the
        // intended colour (near-white glass) instead of a dull grey bar.
        const bool fade = s->depth == 24 && s->transparent_wanted;
        if (s->depth == 24 && !fade) {
            // Straight RGBA -> 0x00RRGGBB, 8 pixels per AVX2 instruction. This is
            // the desktop's own window: one full-screen conversion per frame.
            for (int y = 0; y < hh; ++y)
                simd::rgba_to_xrgb_row(dst + (size_t)y * pitch, fb.row(y), w);
            XPutImage(s->dpy, s->win, DefaultGC(s->dpy, DefaultScreen(s->dpy)), s->img, 0, 0, 0,
                      0, (unsigned)w, (unsigned)hh);
#ifdef XJGUI_HAVE_SHAPE
            if (s->shape) apply_shape_mask(s, fb, w, hh);
#endif
            return;
        }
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
                    if (fade && a && a < 255) {
                        const int k = 255 / a;
                        int rr = r * k, gg = g * k, bb = b * k;
                        r = (uint8_t)(rr > 255 ? 255 : rr);
                        g = (uint8_t)(gg > 255 ? 255 : gg);
                        b = (uint8_t)(bb > 255 ? 255 : bb);
                    }
                    // TrueColor masks are R=0xFF0000,G=0x00FF00,B=0x0000FF with
                    // LSBFirst, so red lives in bits 16..23 of the stored uint32_t.
                    drow[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                }
            }
        }
        XPutImage(s->dpy, s->win, DefaultGC(s->dpy, DefaultScreen(s->dpy)), s->img, 0, 0, 0, 0,
                  (unsigned)w, (unsigned)hh);
#ifdef XJGUI_HAVE_SHAPE
        if (s->shape) apply_shape_mask(s, fb, w, hh);
#endif
    }

    bool poll_event(Event& e) override {
        X11Win* s = static_cast<X11Win*>(m_state);
        if (!s || !s->dpy) return false;
        while (XPending(s->dpy)) {
            XEvent ev;
            XNextEvent(s->dpy, &ev);
            // Foreign windows, frames and the WM's own bookkeeping come through
            // the same connection; they are handled here and never surface as
            // GUI events, because the shell cannot draw them.
            if (x11wm::handle(s->dpy, ev)) continue;
            // Events for windows that are not ours: the WM's own frames and the
            // override-redirect cursor overlay share this connection and this
            // queue. The overlay is resized to the arrow bitmap's size (10x21),
            // and its ConfigureNotify used to arrive here and be mistaken for a
            // request to shrink the *desktop* to 10x21 — after which the core's
            // Pixmap no longer matched the screen, present() uploaded a 10x21
            // corner, and every later frame appeared frozen. Filter by window id
            // before the switch, so only our own window speaks for us.
            switch (ev.type) {
                case KeyPress:
                case KeyRelease:
                    if (ev.xkey.window != s->win) continue;
                    break;
                case ButtonPress:
                case ButtonRelease:
                    if (ev.xbutton.window != s->win) continue;
                    break;
                case MotionNotify:
                    if (ev.xmotion.window != s->win) continue;
                    break;
                case Expose:
                    if (ev.xexpose.window != s->win) continue;
                    break;
                case ConfigureNotify:
                    if (ev.xconfigure.window != s->win) continue;
                    break;
                case DestroyNotify:
                    if (ev.xdestroywindow.window != s->win) continue;
                    break;
                case ClientMessage:
                    if (ev.xclient.window != s->win) continue;
                    break;
                default:
                    break;
            }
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
                    if (getenv("XJGUI_EVENT_LOG"))
                        fprintf(stderr, "ev: button %d at %d,%d win=0x%lx\n", ev.xbutton.button,
                                ev.xbutton.x, ev.xbutton.y, (unsigned long)ev.xbutton.window);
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
                case Expose:
                    // Never dropped: the pointer overlay is an override-redirect
                    // window above us, so every time the cursor moves, the pixels
                    // it uncovers are damaged. Dropping the event left a trail of
                    // stale cursors on screen.
                    e.type = EventType::Damaged;
                    return true;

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

    // Block until the server has something for us, or `ms` pass. select() on the
    // display fd is what makes an idle desktop cost 0% CPU: the event loop sleeps
    // here instead of re-rendering the whole screen every 16 ms.
    void wait_event(int ms) override {
        X11Win* s = static_cast<X11Win*>(m_state);
        if (!s || !s->dpy) {
            if (ms > 0) ::usleep((useconds_t)ms * 1000);
            return;
        }
        if (XPending(s->dpy)) return;  // input is already queued, do not sleep
        int fd = ConnectionNumber(s->dpy);
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd, &fds);
        struct timeval tv;
        struct timeval* ptv = nullptr;
        if (ms >= 0) {
            tv.tv_sec = ms / 1000;
            tv.tv_usec = (ms % 1000) * 1000;
            ptv = &tv;
        }
        // EINTR (a signal) simply ends the wait; the caller re-checks events.
        (void)select(fd + 1, &fds, nullptr, nullptr, ptv);
    }

    uint64_t now_ms() override {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }

private:
#ifdef XJGUI_HAVE_SHAPE
    // Build a 1-bit mask where the frame is not fully transparent and use it as
    // both the bounding and the input shape, so the panel gets real holes: the
    // desktop shows through them and clicks land on the desktop, not on a
    // full-screen invisible sheet.
    static void apply_shape_mask(X11Win* s, const Pixmap& fb, int w, int h) {
        if (w <= 0 || h <= 0) return;
        const int stride = (w + 7) / 8;
        std::vector<uint8_t> bits((size_t)stride * (size_t)h, 0);
        for (int y = 0; y < h; ++y) {
            const uint8_t* src = fb.row(y);
            uint8_t* drow = bits.data() + (size_t)stride * (size_t)y;
            // A pixel belongs to the panel when it is (nearly) opaque. The 8/255
            // floor drops the antialias fringe of the rounded corners, which
            // would otherwise fatten the silhouette by a pixel.
            for (int x = 0; x < w; ++x) {
                if (src[(size_t)x * 4 + 3] >= 8)
                    drow[x >> 3] |= (uint8_t)(1u << (x & 7));
            }
        }
        if (!s->shape_mask || s->shape_w != w || s->shape_h != h) {
            if (s->shape_mask) XFreePixmap(s->dpy, s->shape_mask);
            s->shape_mask = XCreatePixmap(s->dpy, s->win, (unsigned)w, (unsigned)h, 1);
            s->shape_w = w;
            s->shape_h = h;
            if (!s->shape_mask) {
                s->shape = false;  // out of pixmap memory: stay opaque
                return;
            }
            if (s->shape_gc) XFreeGC(s->dpy, s->shape_gc);
            s->shape_gc = XCreateGC(s->dpy, s->shape_mask, 0, nullptr);
            // A 1-bit mask is uploaded with XPutImage, which maps bit 1 onto the
            // GC *foreground*. The default GC foreground is 0, so unless this is
            // set the mask comes out inverted: the panel keeps only its holes.
            XSetForeground(s->dpy, s->shape_gc, 1L);
            XSetBackground(s->dpy, s->shape_gc, 0L);
        }
        XImage* mask = XCreateImage(s->dpy, nullptr, 1, XYBitmap, 0, (char*)bits.data(),
                                    (unsigned)w, (unsigned)h, 8, 0);
        if (!mask) return;
        mask->bitmap_bit_order = LSBFirst;
        mask->byte_order = LSBFirst;
        XPutImage(s->dpy, s->shape_mask, s->shape_gc, mask, 0, 0, 0, 0, (unsigned)w,
                  (unsigned)h);
        mask->data = nullptr;  // owned by `bits`, not by Xlib
        XDestroyImage(mask);
        XShapeCombineMask(s->dpy, s->win, ShapeBounding, 0, 0, s->shape_mask, ShapeSet);
        XShapeCombineMask(s->dpy, s->win, ShapeInput, 0, 0, s->shape_mask, ShapeSet);
    }
#endif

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

// A compositing manager announces itself by owning the _NET_WM_CM_S<screen>
// selection (EWMH 1.4). That selection — not the presence of the Composite
// extension — is the honest signal: Xorg has had the extension since 2004 and
// still runs fine with nothing compositing, in which case an ARGB window's alpha
// is simply thrown away.
bool platform_has_compositor() {
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;
    int screen = DefaultScreen(dpy);
    char atom_name[64];
    std::snprintf(atom_name, sizeof(atom_name), "_NET_WM_CM_S%d", screen);
    Atom sel = XInternAtom(dpy, atom_name, True);
    bool have = false;
    if (sel != None) have = XGetSelectionOwner(dpy, sel) != None;
    XCloseDisplay(dpy);
    return have;
}

// Ask the server, not the documentation. Two independent things have to hold:
//   1. somebody composites (platform_has_compositor). A depth-32 window on a
//      server with no compositing manager is not translucent, it is BLACK: the
//      alpha channel is never consumed by anything, so the pixels stay
//      uninitialised. Creating the window still succeeds, which is exactly the
//      trap that produced a full-screen black rectangle when the dock asked for
//      "can I have an alpha window" and got a yes.
//   2. the create itself is accepted. Xvfb used to match a depth-32 visual in
//      XMatchVisualInfo() and then fail the create with BadMatch, because the
//      screen's visual list is what matters, not the visual's existence.
// So this answers "would real translucency work here", not "does a 32-bit
// visual exist".
bool platform_can_transparent() {
    if (!platform_has_compositor()) return false;
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;
    int screen = DefaultScreen(dpy);
    XVisualInfo vinfo;
    bool ok = false;
    if (XMatchVisualInfo(dpy, screen, 32, TrueColor, &vinfo)) {
        XSetErrorHandler(x11_error_handler);
        x11_last_error = 0;
        XSetWindowAttributes attr;
        std::memset(&attr, 0, sizeof(attr));
        attr.colormap = XCreateColormap(dpy, RootWindow(dpy, screen), vinfo.visual, AllocNone);
        attr.background_pixel = 0;
        attr.border_pixel = 0;
        ::Window w = XCreateWindow(dpy, RootWindow(dpy, screen), 0, 0, 1, 1, 0, 32, InputOutput,
                                   vinfo.visual, CWColormap | CWBackPixel | CWBorderPixel, &attr);
        XSync(dpy, False);
        ok = (x11_last_error == 0 && w != 0);
        if (w) XDestroyWindow(dpy, w);
        if (attr.colormap) XFreeColormap(dpy, attr.colormap);
        XSync(dpy, False);
        x11_last_error = 0;
    }
    XCloseDisplay(dpy);
    return ok;
}

// --- pointer overlay / window management -----------------------------------

static X11Win* current_win() {
    // create_platform() lives in this TU too; m_state is where the backend keeps
    // the last created window, which is the shell's.
    return static_cast<X11Win*>(x11_current_state());
}

void platform_cursor(int x, int y, int shape) {
    X11Win* s = current_win();
    if (!s || !s->dpy) return;
    x11wm::cursor_overlay_show(s->dpy, x, y, shape);
}

void platform_cursor_hide() {
    X11Win* s = current_win();
    if (!s || !s->dpy) return;
    x11wm::cursor_overlay_hide(s->dpy);
}

bool platform_has_cursor_overlay() { return true; }

bool platform_hide_native_cursor() {
    X11Win* s = current_win();
    if (!s || !s->dpy) return false;
    return x11wm::hide_pointer_globally(s->dpy);
}

void platform_set_work_area(int top, int bottom) { x11wm::set_work_area(top, bottom); }

bool platform_enable_wm() {
    X11Win* s = current_win();
    if (!s || !s->dpy) return false;
    int screen = DefaultScreen(s->dpy);
    return x11wm::attach(s->dpy, RootWindow(s->dpy, screen), s->win);
}

}  // namespace xjgui

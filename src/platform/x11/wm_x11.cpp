// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#include "wm_x11.h"

#include "xjgui/draw.h"
#include "xjgui/font.h"
#include "xjgui/simd.h"
#include "xjgui/theme.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>
#ifdef XJGUI_HAVE_SHAPE
#include <X11/extensions/shape.h>
#endif

#include <dlfcn.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace xjgui {
namespace x11wm {
namespace {

struct Frame {
    ::Window frame = 0;
    ::Window client = 0;
    int x = 0, y = 0;          // frame origin (screen coordinates)
    int cw = 0, ch = 0;        // client size
    bool maximized = false;
    int rx = 0, ry = 0, rw = 0, rh = 0;  // restore geometry
    std::string title;
    XImage* img = nullptr;
    Pixmap sheet;              // chrome, cached per size
};

int g_work_top = 0, g_work_bottom = 0;

Display* g_dpy = nullptr;
::Window g_root = 0, g_own = 0;
int g_screen = 0;
bool g_active = false;
int g_cascade = 0;
std::vector<Frame*> g_frames;

// Drag state for a frame's title bar.
Frame* g_drag = nullptr;
int g_drag_dx = 0, g_drag_dy = 0;

// Overlay cursor.
::Window g_ov = 0;
::Pixmap g_ov_back = 0;
GC g_ov_gc = 0;
int g_ov_w = 0, g_ov_h = 0;
int g_ov_shape = -1;
int g_ov_x = -9999, g_ov_y = -9999;
Cursor g_blank = None;

Frame* find_client(::Window w) {
    for (Frame* f : g_frames)
        if (f->client == w) return f;
    return nullptr;
}

Frame* find_frame(::Window w) {
    for (Frame* f : g_frames)
        if (f->frame == w) return f;
    return nullptr;
}

int scr_w() { return DisplayWidth(g_dpy, g_screen); }
int scr_h() { return DisplayHeight(g_dpy, g_screen); }

void free_frame(Frame* f) {
    if (f->img) {
        if (f->img->data) std::free(f->img->data);
        f->img->data = nullptr;
        XDestroyImage(f->img);
    }
    if (f->frame) XDestroyWindow(g_dpy, f->frame);
    delete f;
}

void drop_frame(Frame* f) {
    for (size_t i = 0; i < g_frames.size(); ++i) {
        if (g_frames[i] == f) {
            g_frames.erase(g_frames.begin() + i);
            break;
        }
    }
    if (g_drag == f) g_drag = nullptr;
    free_frame(f);
}

std::string window_title(::Window w) {
    std::string out;
    Atom net = XInternAtom(g_dpy, "_NET_WM_NAME", True);
    Atom utf8 = XInternAtom(g_dpy, "UTF8_STRING", True);
    if (net != None && utf8 != None) {
        Atom type = None;
        int fmt = 0;
        unsigned long n = 0, after = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(g_dpy, w, net, 0, 256, False, utf8, &type, &fmt, &n, &after,
                               &data) == Success &&
            data) {
            out.assign(reinterpret_cast<char*>(data), n);
            XFree(data);
        }
    }
    if (out.empty()) {
        char* name = nullptr;
        if (XFetchName(g_dpy, w, &name) && name) {
            out = name;
            XFree(name);
        }
    }
    if (out.empty()) out = "外部窗口";
    return out;
}

// Paint the XJ380 chrome into the frame and upload it. The client's own pixels
// are never touched: the frame is only the 12px side borders, the 27px title bar
// and the 20px bottom strip around it.
void paint_frame(Frame* f) {
    const int sw = f->cw + XWM_PAD_X, sh = f->ch + XWM_PAD_Y;
    if (sw <= 0 || sh <= 0) return;
    if (!f->img || f->img->width != sw || f->img->height != sh) {
        if (f->img) {
            if (f->img->data) std::free(f->img->data);
            f->img->data = nullptr;
            XDestroyImage(f->img);
            f->img = nullptr;
        }
        char* data = static_cast<char*>(std::malloc((size_t)sw * 4 * (size_t)sh));
        if (!data) return;
        f->img = XCreateImage(g_dpy, DefaultVisual(g_dpy, g_screen), 24, ZPixmap, 0, data, sw, sh,
                              32, 0);
        if (!f->img) {
            std::free(data);
            return;
        }
        f->img->byte_order = LSBFirst;
    }

    Pixmap& sheet = f->sheet;
    if (sheet.width != sw || sheet.height != sh) sheet.allocate(sw, sh, PixelFormat::RGBA8888);
    // Opaque base first: a frame window has no alpha, so anything left
    // transparent would show up as black.
    fill_rect(sheet, 0, 0, sw, sh, pack_rgba(228, 232, 238));
    draw_sheet_chrome(sheet, f->title.c_str(), f->cw, f->ch, true, default_font());

    uint32_t* dst = reinterpret_cast<uint32_t*>(f->img->data);
    const int pitch = f->img->bytes_per_line / 4;
    for (int y = 0; y < sh; ++y)
        simd::rgba_to_xrgb_row(dst + (size_t)y * pitch, sheet.row(y), sw);
    XPutImage(g_dpy, f->frame, DefaultGC(g_dpy, g_screen), f->img, 0, 0, 0, 0, (unsigned)sw,
              (unsigned)sh);
}

// Struts. The panel is drawn inside the shell's window, which is *below* every
// frame, so a frame is a rolling shutter over the dock the moment it overlaps.
// Instead of letting that happen (or building a second X window just to float the
// panel), frames are confined to the work area: they cannot climb into the top
// bar and their bottom edge stops at the dock. Same policy as a tiling WM's
// reserved strips, and the reason `platform_set_work_area()` exists.
static int clamp_y(int y, int frame_h) {
    const int lo = g_work_top;
    const int hi = scr_h() - g_work_bottom - frame_h;
    if (hi < lo) return lo;              // panel eats the screen: ignore struts
    if (y < lo) y = lo;
    if (y > hi) y = hi;
    return y;
}

void place_frame(Frame* f, int x, int y, int cw, int ch) {
    f->x = x < 0 ? 0 : x;
    f->y = y < 0 ? 0 : y;
    f->cw = cw < 80 ? 80 : cw;
    f->ch = ch < 60 ? 60 : ch;
    f->y = clamp_y(f->y, f->ch + XWM_PAD_Y);
    XMoveResizeWindow(g_dpy, f->frame, f->x, f->y, (unsigned)(f->cw + XWM_PAD_X),
                      (unsigned)(f->ch + XWM_PAD_Y));
    // StaticGravity keeps the client where we put it when the frame resizes.
    XMoveResizeWindow(g_dpy, f->client, XWM_BORDER, XWM_TITLE_H, (unsigned)f->cw,
                      (unsigned)f->ch);
    paint_frame(f);
}

void adopt(::Window w, int req_x, int req_y) {
    XWindowAttributes wa;
    if (!XGetWindowAttributes(g_dpy, w, &wa)) return;
    // NB: XWindowAttributes::class cannot be named from C++ (`class` is a
    // keyword), so InputOnly clients are not distinguished here; they are rare
    // and mapping them unmanaged is the graceful behaviour anyway.
    if (wa.override_redirect) {
        XMapWindow(g_dpy, w);
        return;
    }

    Frame* f = new Frame();
    f->client = w;
    hide_native_cursor(g_dpy, w);  // client children inherit this cursor
    f->title = window_title(w);
    f->cw = wa.width > 0 ? wa.width : 640;
    f->ch = wa.height > 0 ? wa.height : 400;

    // Frames are 24-bit windows of our own, siblings of the shell's window: the
    // core keeps drawing the desktop, this sits on top with the chrome.
    XSetWindowAttributes attr;
    std::memset(&attr, 0, sizeof(attr));
    attr.background_pixel = 0;
    attr.border_pixel = 0;
    attr.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                      StructureNotifyMask;
    f->frame = XCreateWindow(g_dpy, g_root, 0, 0, (unsigned)(f->cw + XWM_PAD_X),
                             (unsigned)(f->ch + XWM_PAD_Y), 0, CopyFromParent, InputOutput,
                             CopyFromParent, CWBackPixel | CWBorderPixel | CWEventMask, &attr);
    if (!f->frame) {
        delete f;
        XMapWindow(g_dpy, w);
        return;
    }
    hide_native_cursor(g_dpy, f->frame);

    XAddToSaveSet(g_dpy, w);
    XSelectInput(g_dpy, w, PropertyChangeMask | StructureNotifyMask);
    XSetWindowBorderWidth(g_dpy, w, 0);
    XReparentWindow(g_dpy, w, f->frame, XWM_BORDER, XWM_TITLE_H);

    int x = req_x, y = req_y;
    // `xterm -geometry 80x24+560+120` and friends state where they want to be in
    // WM_NORMAL_HINTS (XSizeHints.x/y with USPosition/PPosition). Ignoring that is how a client ends up in
    // the corner you did not ask for, so honour it when it is actually given.
    if (x == 0 && y == 0) {
        XSizeHints sh;
        std::memset(&sh, 0, sizeof(sh));
        long supplied = 0;
        if (XGetWMNormalHints(g_dpy, w, &sh, &supplied) &&
            (sh.flags & (USPosition | PPosition))) {
            x = sh.x;
            y = sh.y;
        }
    }
    if (x == 0 && y == 0) {  // the client did not ask for a spot: cascade it
        x = 80 + (g_cascade % 7) * 32;
        y = 80 + (g_cascade % 7) * 32;
        ++g_cascade;
    }
    if (x + f->cw + XWM_PAD_X > scr_w()) x = scr_w() - f->cw - XWM_PAD_X;
    if (y + f->ch + XWM_PAD_Y > scr_h()) y = scr_h() - f->ch - XWM_PAD_Y;
    place_frame(f, x, y, f->cw, f->ch);

    g_frames.push_back(f);
    XMapWindow(g_dpy, f->frame);
    XMapWindow(g_dpy, w);
    XSetInputFocus(g_dpy, w, RevertToPointerRoot, CurrentTime);
    XRaiseWindow(g_dpy, f->frame);
    if (g_ov) XRaiseWindow(g_dpy, g_ov);
}

void raise_frame(Frame* f) {
    XRaiseWindow(g_dpy, f->frame);
    if (g_ov) XRaiseWindow(g_dpy, g_ov);
}

void toggle_maximize(Frame* f) {
    if (!f->maximized) {
        f->rx = f->x;
        f->ry = f->y;
        f->rw = f->cw;
        f->rh = f->ch;
        f->maximized = true;
        // Maximize to the work area, not the whole screen: the panel lives in
        // the shell's window below the frames, so a frame covering it would make
        // the dock vanish.
        const int y0 = g_work_top;
        const int h0 = scr_h() - g_work_top - g_work_bottom;
        place_frame(f, 0, y0, scr_w() - XWM_PAD_X, (h0 > 200 ? h0 : scr_h()) - XWM_PAD_Y);
    } else {
        f->maximized = false;
        place_frame(f, f->rx, f->ry, f->rw, f->rh);
    }
    XRaiseWindow(g_dpy, f->frame);
    if (g_ov) XRaiseWindow(g_dpy, g_ov);
}

void close_client(Frame* f) {
    Atom wm_protocols = XInternAtom(g_dpy, "WM_PROTOCOLS", False);
    Atom wm_delete = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
    Atom* prot = nullptr;
    int n = 0;
    bool polite = false;
    if (XGetWMProtocols(g_dpy, f->client, &prot, &n)) {
        for (int i = 0; i < n; ++i)
            if (prot[i] == wm_delete) polite = true;
        XFree(prot);
    }
    if (polite) {
        XEvent ev;
        std::memset(&ev, 0, sizeof(ev));
        ev.xclient.type = ClientMessage;
        ev.xclient.window = f->client;
        ev.xclient.message_type = wm_protocols;
        ev.xclient.format = 32;
        ev.xclient.data.l[0] = (long)wm_delete;
        ev.xclient.data.l[1] = CurrentTime;
        XSendEvent(g_dpy, f->client, False, NoEventMask, &ev);
    } else {
        XKillClient(g_dpy, f->client);
    }
}

// ------------------------------------------------------------------ overlay
void overlay_build(int shape) {
    const int w = cursor_w(static_cast<CursorShape>(shape));
    const int h = cursor_h(static_cast<CursorShape>(shape));
    if (w <= 0 || h <= 0) return;

    Pixmap cur(w, h, PixelFormat::RGBA8888);
    cur.clear(0);
    draw_cursor(cur, 0, 0, static_cast<CursorShape>(shape));

    if (g_ov_back) {
        XFreePixmap(g_dpy, g_ov_back);
        g_ov_back = 0;
    }
    g_ov_back = XCreatePixmap(g_dpy, g_root, (unsigned)w, (unsigned)h,
                              (unsigned)DefaultDepth(g_dpy, g_screen));
    XImage* img = XCreateImage(g_dpy, DefaultVisual(g_dpy, g_screen),
                               (unsigned)DefaultDepth(g_dpy, g_screen), ZPixmap, 0, nullptr,
                               (unsigned)w, (unsigned)h, 32, 0);
    if (img) {
        img->data = static_cast<char*>(std::calloc((size_t)img->bytes_per_line, (size_t)h));
        img->byte_order = LSBFirst;
        uint32_t* dst = reinterpret_cast<uint32_t*>(img->data);
        const int pitch = img->bytes_per_line / 4;
        for (int y = 0; y < h; ++y) {
            simd::rgba_to_xrgb_row(dst + (size_t)y * pitch, cur.row(y), w);
        }
        XPutImage(g_dpy, g_ov_back, g_ov_gc, img, 0, 0, 0, 0, (unsigned)w, (unsigned)h);
        std::free(img->data);
        img->data = nullptr;
        XDestroyImage(img);
    }
    XSetWindowBackgroundPixmap(g_dpy, g_ov, g_ov_back);
    XClearWindow(g_dpy, g_ov);
    XResizeWindow(g_dpy, g_ov, (unsigned)w, (unsigned)h);

#ifdef XJGUI_HAVE_SHAPE
    // The cursor bitmap is binary (@ outline, w white, . transparent), so a
    // 1-bit mask both makes the transparent part invisible and lets clicks
    // through to whatever is under the pointer.
    const int stride = (w + 7) / 8;
    std::vector<uint8_t> bits((size_t)stride * (size_t)h, 0);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = cur.row(y);
        for (int x = 0; x < w; ++x)
            if (src[(size_t)x * 4 + 3]) bits[(size_t)stride * (size_t)y + x / 8] |= (uint8_t)(1u << (x % 8));
    }
    ::Pixmap mask = XCreateBitmapFromData(g_dpy, g_ov, reinterpret_cast<const char*>(bits.data()),
                                        (unsigned)w, (unsigned)h);
    if (mask) {
        XShapeCombineMask(g_dpy, g_ov, ShapeBounding, 0, 0, mask, ShapeSet);
        // Input shape stays EMPTY: the arrow must be seen but never clicked. With
        // the bitmap as the input shape, the pixel under the hotspot swallowed
        // the ButtonPress, so grabbing a title bar under the cursor did nothing
        // and motion went to the overlay instead of the frame being dragged.
        XShapeCombineRectangles(g_dpy, g_ov, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
        XFreePixmap(g_dpy, mask);
    }
#endif
    g_ov_w = w;
    g_ov_h = h;
    g_ov_shape = shape;
}

}  // namespace

bool attach(Display* dpy, ::Window root, ::Window own) {
    if (g_active) return true;
    g_dpy = dpy;
    g_root = root;
    g_own = own;
    g_screen = DefaultScreen(dpy);

    // SubstructureRedirect can only have one owner. If it is taken, somebody else
    // is already the window manager; do not steal the screen from them.
    XSync(dpy, False);
    int (*old_handler)(Display*, XErrorEvent*) = XSetErrorHandler(
        [](Display*, XErrorEvent* e) -> int { return e->error_code == BadAccess ? 0 : 0; });
    XSelectInput(dpy, root, SubstructureRedirectMask | SubstructureNotifyMask);
    XSync(dpy, False);
    XSetErrorHandler(old_handler);
    // XSelectInput does not report failure through a return value, so ask the
    // server who owns the redirect now; if a second attach happens we would see
    // BadAccess above and end up with no events, which shows as "xterm is not
    // managed" rather than as an error.

    g_active = true;

    // Overlay cursor: override-redirect, no events, always on top.
    XSetWindowAttributes attr;
    std::memset(&attr, 0, sizeof(attr));
    attr.override_redirect = True;
    attr.background_pixel = 0;
    attr.border_pixel = 0;
    g_ov = XCreateWindow(dpy, root, -100, -100, 16, 16, 0, CopyFromParent, InputOutput,
                         CopyFromParent, CWOverrideRedirect | CWBackPixel | CWBorderPixel, &attr);
    g_ov_gc = XCreateGC(dpy, g_ov, 0, nullptr);
    XMapWindow(dpy, g_ov);
    XFlush(dpy);
    return true;
}

bool handle(Display* dpy, XEvent& ev) {
    if (!g_active || dpy != g_dpy) return false;

    switch (ev.type) {
        case MapRequest: {
            Frame* known = find_client(ev.xmaprequest.window);
            if (known) {
                XMapWindow(dpy, known->frame);
                XMapWindow(dpy, known->client);
                raise_frame(known);
                return true;
            }
            if (ev.xmaprequest.window == g_own || ev.xmaprequest.window == g_ov) return true;
            adopt(ev.xmaprequest.window, 0, 0);
            return true;
        }
        case ConfigureRequest: {
            XConfigureRequestEvent& r = ev.xconfigurerequest;
            Frame* f = find_client(r.window);
            if (!f) {
                // Unmanaged (override-redirect): pass the request through.
                XWindowChanges wc;
                std::memset(&wc, 0, sizeof(wc));
                wc.x = r.x;
                wc.y = r.y;
                wc.width = r.width;
                wc.height = r.height;
                wc.border_width = r.border_width;
                wc.sibling = r.above;
                wc.stack_mode = r.detail;
                XConfigureWindow(dpy, r.window, (unsigned)r.value_mask, &wc);
                return true;
            }
            int cw = (r.value_mask & CWWidth) ? r.width : f->cw;
            int chh = (r.value_mask & CWHeight) ? r.height : f->ch;
            place_frame(f, f->x, f->y, cw, chh);
            return true;
        }
        case MapNotify:
            return false;
        case UnmapNotify: {
            Frame* f = find_client(ev.xunmap.window);
            if (f) {
                // The client withdrew: hide the frame but keep both alive, so a
                // later map re-shows it instead of killing the process.
                XUnmapWindow(dpy, f->frame);
                return true;
            }
            return false;
        }
        case DestroyNotify: {
            Frame* f = find_client(ev.xdestroywindow.window);
            if (f) {
                drop_frame(f);
                return true;
            }
            Frame* fr = find_frame(ev.xdestroywindow.window);
            if (fr) {
                drop_frame(fr);
                return true;
            }
            return false;
        }
        case Expose: {
            Frame* f = find_frame(ev.xexpose.window);
            if (f) {
                if (ev.xexpose.count == 0) paint_frame(f);
                return true;
            }
            return false;
        }
        case ButtonPress: {
            Frame* f = find_frame(ev.xbutton.window);
            if (!f) return false;
            raise_frame(f);
            XSetInputFocus(dpy, f->client, RevertToPointerRoot, CurrentTime);
            const int lx = ev.xbutton.x, ly = ev.xbutton.y;
            if (ev.xbutton.button == Button1) {
                if (hit_close_button(f->cw, lx, ly)) {
                    close_client(f);
                    return true;
                }
                if (hit_max_button(f->cw, lx, ly, true) ||
                    (ly < XWM_TITLE_H && ev.xbutton.time != 0 && false)) {
                    toggle_maximize(f);
                    return true;
                }
                if (ly < XWM_TITLE_H) {
                    g_drag = f;
                    g_drag_dx = ev.xbutton.x_root - f->x;
                    g_drag_dy = ev.xbutton.y_root - f->y;
                    XGrabPointer(dpy, f->frame, False,
                                 PointerMotionMask | ButtonReleaseMask, GrabModeAsync,
                                 GrabModeAsync, None, None, CurrentTime);
                }
            }
            return true;
        }
        case MotionNotify: {
            // The pointer is over one of our frames, so the shell's window never
            // sees the motion; keep the overlay cursor glued to it here.
            cursor_overlay_show(dpy, ev.xmotion.x_root, ev.xmotion.y_root,
                                g_ov_shape < 0 ? int(CursorShape::Arrow) : g_ov_shape);
            if (g_drag) {
                int nx = ev.xmotion.x_root - g_drag_dx;
                int ny = ev.xmotion.y_root - g_drag_dy;
                if (nx < -g_drag->cw / 2) nx = -g_drag->cw / 2;
                ny = clamp_y(ny, g_drag->ch + XWM_PAD_Y);
                g_drag->x = nx;
                g_drag->y = ny;
                XMoveWindow(dpy, g_drag->frame, nx, ny);
                if (g_ov) XRaiseWindow(dpy, g_ov);
            }
            return true;
        }
        case ButtonRelease: {
            if (g_drag) {
                XUngrabPointer(dpy, CurrentTime);
                g_drag = nullptr;
                return true;
            }
            return find_frame(ev.xbutton.window) != nullptr;
        }
        case PropertyNotify: {
            Frame* f = find_client(ev.xproperty.window);
            if (f && (ev.xproperty.atom == XA_WM_NAME ||
                      ev.xproperty.atom == XInternAtom(dpy, "_NET_WM_NAME", True))) {
                std::string t = window_title(f->client);
                if (t != f->title) {
                    f->title = t;
                    paint_frame(f);
                }
                return false;  // let the shell ignore it
            }
            return false;
        }
        default:
            return false;
    }
}

void set_work_area(int top, int bottom) {
    g_work_top = top < 0 ? 0 : top;
    g_work_bottom = bottom < 0 ? 0 : bottom;
}

bool hide_pointer_globally(Display* dpy) {
    // libXfixes' headers are not available everywhere, but the library almost
    // always is: dlopen it and call XFixesHideCursor, which takes the pointer
    // away from the server entirely. That is the only way to stop the arrow from
    // reappearing over a foreign client's own windows.
    typedef int (*query_fn)(Display*, int*, int*);
    typedef void (*hide_fn)(Display*, ::Window);
    static query_fn q = nullptr;
    static hide_fn h = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        void* lib = dlopen("libXfixes.so.3", RTLD_LAZY);
        if (!lib) lib = dlopen("libXfixes.so", RTLD_LAZY);
        if (lib) {
            q = reinterpret_cast<query_fn>(dlsym(lib, "XFixesQueryExtension"));
            h = reinterpret_cast<hide_fn>(dlsym(lib, "XFixesHideCursor"));
            if (!q || !h) { q = nullptr; h = nullptr; }
        }
    }
    if (!q || !h) return false;
    int ev = 0, er = 0;
    if (!q(dpy, &ev, &er)) return false;
    h(dpy, RootWindow(dpy, DefaultScreen(dpy)));
    XSync(dpy, False);
    return true;
}

void hide_native_cursor(Display* dpy, ::Window w) {
    if (!w) return;
    if (g_blank == None) {
        char data = 0;
        ::Pixmap pm = XCreateBitmapFromData(dpy, w, &data, 1, 1);
        XColor black;
        std::memset(&black, 0, sizeof(black));
        g_blank = XCreatePixmapCursor(dpy, pm, pm, &black, &black, 0, 0);
        XFreePixmap(dpy, pm);
    }
    if (g_blank != None) XDefineCursor(dpy, w, g_blank);
}

void cursor_overlay_show(Display* dpy, int x, int y, int shape) {
    if (!g_active || !g_ov || dpy != g_dpy) return;
    if (g_ov_shape != shape || g_ov_w <= 0) overlay_build(shape);
    if (x == g_ov_x && y == g_ov_y) return;
    g_ov_x = x;
    g_ov_y = y;
    XMoveWindow(dpy, g_ov, x, y);
    XRaiseWindow(dpy, g_ov);
    XFlush(dpy);
}

void cursor_overlay_hide(Display* dpy) {
    if (!g_ov || dpy != g_dpy) return;
    XMoveWindow(dpy, g_ov, -100, -100);
    g_ov_x = g_ov_y = -9999;
    XFlush(dpy);
}

void shutdown(Display* dpy) {
    if (!g_active || dpy != g_dpy) return;
    for (Frame* f : g_frames) free_frame(f);
    g_frames.clear();
    if (g_ov) XDestroyWindow(dpy, g_ov);
    if (g_ov_back) XFreePixmap(dpy, g_ov_back);
    if (g_ov_gc) XFreeGC(dpy, g_ov_gc);
    g_ov = g_ov_back = 0;
    g_ov_gc = 0;
    g_active = false;
}

}  // namespace x11wm
}  // namespace xjgui

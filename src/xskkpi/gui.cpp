// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// XAPI window/drawing/control calls -> XJGUI.
//
// XJ380's window server is in its kernel; here it is XJGUI, running in the same
// process. A window handle owns one XJGUI window plus its CPU canvas, so a
// DrawRect is a raster operation on a Pixmap and a RefreshWindow is a present.
//
// The one semantic difference that matters when porting: XJ380 delivers
// messages from a kernel message thread, so an app can block in Getch and still
// receive clicks. Here there is no other thread, so messages are delivered by
// pump() — which xapi_Sleep() calls, and which a port can also call itself
// between frames.

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "xjgui/xjgui.h"
#include "internal.h"

namespace xskkpi {
namespace detail {
namespace {

using xjgui::Pixmap;

struct Control {
    enum Kind { Button, Switch, VScroll, HScroll } kind;
    int x, y, w, h;
    uint64_t id;
    std::string text;
    bool on;
    int position;
};

struct WindowState {
    xjgui::Window* win = nullptr;
    MsgPrcor proc = nullptr;
    int w = 0, h = 0;
    std::string title;
    std::vector<Control> controls;
    bool closed = false;
    uint64_t id = 0;
};

std::map<uint64_t, WindowState*>& registry() {
    static std::map<uint64_t, WindowState*> r;
    return r;
}

uint64_t g_next_id = 1;

WindowState* state_of(uint64_t handle) {
    auto* h = (WINDOW_HANDLE*)handle;
    if (!h || !h->WindowNodePtr) return nullptr;
    return (WindowState*)h->WindowNodePtr;
}

Pixmap* canvas_of(uint64_t handle) {
    WindowState* st = state_of(handle);
    return st && st->win ? &st->win->canvas() : nullptr;
}

void deliver(WindowState* st, uint64_t type, uint64_t hi, uint64_t lo) {
    if (st && st->proc) st->proc(type, hi, lo);
}

void draw_controls(WindowState* st, Pixmap& c) {
    for (const Control& k : st->controls) {
        const uint32_t face = from_rgb(k.on ? 0x2D7FF9 : 0xF2F4F7);
        const uint32_t text = from_rgb(k.on ? 0xFFFFFF : 0x1B1E23);
        switch (k.kind) {
            case Control::Button:
            case Control::Switch:
                xjgui::kfill_rect(c, k.x, k.y, k.x + k.w - 1, k.y + k.h - 1, face);
                xjgui::kframe_rect(c, k.x, k.y, k.x + k.w - 1, k.y + k.h - 1,
                                   from_rgb(0xC7CCD4));
                if (!k.text.empty()) {
                    const int tw = xjgui::default_font()->measure(k.text.c_str(), 10);
                    xjgui::default_font()->render_text(c, k.x + (k.w - tw) / 2,
                                                       k.y + (k.h - 14) / 2, k.text.c_str(), text,
                                                       10);
                }
                break;
            case Control::VScroll:
            case Control::HScroll: {
                const bool v = k.kind == Control::VScroll;
                xjgui::kfill_rect(c, k.x, k.y, k.x + k.w - 1, k.y + k.h - 1,
                                  from_rgb(0xE9ECF0));
                const int track = v ? k.h : k.w;
                const int thumb = track / 3;
                const int pos = (int)((int64_t)(track - thumb) * k.position / 100);
                if (v)
                    xjgui::kfill_rect(c, k.x + 1, k.y + pos, k.x + k.w - 2, k.y + pos + thumb,
                                      from_rgb(0x9AA3AE));
                else
                    xjgui::kfill_rect(c, k.x + pos, k.y + 1, k.x + pos + thumb, k.y + k.h - 2,
                                      from_rgb(0x9AA3AE));
                break;
            }
        }
    }
}

Control* control_at(WindowState* st, int x, int y) {
    for (auto& k : st->controls) {
        if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) return &k;
    }
    return nullptr;
}

}  // namespace

uint64_t gui_call(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                  uint64_t a6) {
    switch (n) {
        case XAPI_CREATE_WINDOW: {
            WINDOW_HANDLE** out = (WINDOW_HANDLE**)a1;
            XWINDOW* desc = (XWINDOW*)a2;
            if (!out || !desc) return fail(EINVAL);
            xjgui::WindowConfig cfg;
            cfg.width = (int)(desc->width ? desc->width : 640);
            cfg.height = (int)(desc->height ? desc->height : 480);
            cfg.title = desc->title ? desc->title : "XJ380";
            WindowState* st = new WindowState();
            st->w = cfg.width;
            st->h = cfg.height;
            st->title = cfg.title;
            st->id = g_next_id++;
            st->win = new xjgui::Window(cfg);
            if (!st->win->running()) {
                delete st->win;
                delete st;
                return fail(ENODEV);
            }
            WINDOW_HANDLE* h = (WINDOW_HANDLE*)std::calloc(1, sizeof(WINDOW_HANDLE));
            if (!h) {
                delete st->win;
                delete st;
                return fail(ENOMEM);
            }
            h->WindowNodePtr = st;
            h->is_paint_surface = true;
            registry()[st->id] = st;
            *out = h;
            return 0;
        }
        case XAPI_SET_WINDOW_TITLE: {
            WindowState* st = state_of(a1);
            if (!st || !a2) return fail(EINVAL);
            st->title = (const char*)a2;
            return 0;
        }
        case XAPI_CLOSE_WINDOW: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            if (st->win) st->win->close();
            st->closed = true;
            registry().erase(st->id);
            return 0;
        }
        case XAPI_GET_WIN_SZIE: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            if (a2) *(uint64_t*)a2 = (uint64_t)st->w;
            if (a3) *(uint64_t*)a3 = (uint64_t)st->h;
            return 0;
        }
        case XAPI_SET_MSH_PROCOR: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            st->proc = (MsgPrcor)a2;
            return 0;
        }
        case XAPI_DRAW_POINT: {
            Pixmap* c = canvas_of(a1);
            if (!c) return fail(EINVAL);
            xjgui::kfill_rect(*c, (int)a2, (int)a3, (int)a2, (int)a3, color_arg(a4));
            return 0;
        }
        case XAPI_DRAW_LINE: {
            Pixmap* c = canvas_of(a1);
            if (!c) return fail(EINVAL);
            xjgui::line(*c, (int)a2, (int)a3, (int)a4, (int)a5, color_arg(a6));
            return 0;
        }
        case XAPI_DRAW_RECT:
        case XAPI_DRAW_RECT_FILL: {
            Pixmap* c = canvas_of(a1);
            if (!c) return fail(EINVAL);
            const bool fill = n == XAPI_DRAW_RECT_FILL;
            if (fill)
                xjgui::kfill_rect(*c, (int)a2, (int)a3, (int)a4, (int)a5, color_arg(a6));
            else
                xjgui::kframe_rect(*c, (int)a2, (int)a3, (int)a4, (int)a5, color_arg(a6));
            return 0;
        }
        case XAPI_DRAW_CIRCLE:
        case XAPI_DRAW_CIRCLE_FILL: {
            Pixmap* c = canvas_of(a1);
            if (!c) return fail(EINVAL);
            const int cx = (int)a2, cy = (int)a3, r = (int)a4;
            const uint32_t col = color_arg(a5);
            if (r <= 0) return 0;
            // Midpoint circle, filled or outlined; XJ380's circle API is the
            // same shape of call, so this keeps ported drawing identical.
            const bool fill = n == XAPI_DRAW_CIRCLE_FILL;
            for (int dy = -r; dy <= r; ++dy) {
                const int span = (int)(std::sqrt((double)(r * r - dy * dy)));
                if (fill) {
                    xjgui::kfill_rect(*c, cx - span, cy + dy, cx + span, cy + dy, col);
                } else {
                    xjgui::kfill_rect(*c, cx - span, cy + dy, cx - span, cy + dy, col);
                    xjgui::kfill_rect(*c, cx + span, cy + dy, cx + span, cy + dy, col);
                }
            }
            return 0;
        }
        case XAPI_DRAW_TEXT:
        case XAPI_DRAW_TEXT_L:
        case XAPI_DRAW_TEXT_SW: {
            Pixmap* c = canvas_of(a1);
            if (!c) return fail(EINVAL);
            int x = 0, y = 0;
            uint64_t str_p = 0, size = 10, color = 0;
            if (n == XAPI_DRAW_TEXT) {
                x = (int)a2;
                y = (int)a3;
                str_p = a4;
                size = a5;
                color = a6;
            } else if (n == XAPI_DRAW_TEXT_L) {
                // xapi_DrawTextl packs (x << 32) | y into one argument.
                x = (int)(a2 >> 32);
                y = (int)(a2 & 0xFFFFFFFFu);
                str_p = a3;
                size = a4;
                color = a5;
            } else {
                x = (int)a2;
                y = (int)a3;
                str_p = a4;
                size = 10;
                color = a5;
            }
            if (!str_p) return fail(EINVAL);
            xjgui::default_font()->render_text(*c, x, y, (const char*)str_p, color_arg(color),
                                               (int)size);
            return 0;
        }
        case XAPI_CALC_TEXT_WIDTH: {
            if (!a1) return fail(EINVAL);
            return (uint64_t)xjgui::default_font()->measure((const char*)a1, (int)a2);
        }
        case XAPI_READBUFFER:
        case XAPI_READBUFFERA: {
            Pixmap* c = canvas_of(a1);
            uint8_t* dst = (uint8_t*)a6;
            if (!c || !dst) return fail(EINVAL);
            const int x = (int)a2, y = (int)a3, w = (int)a4, h = (int)a5;
            const size_t bpp = 4;
            for (int row = 0; row < h; ++row)
                std::memcpy(dst + (size_t)row * w * bpp, c->row(y + row) + (size_t)x * bpp,
                            (size_t)w * bpp);
            return 0;
        }
        case XAPI_WRITEBUFFER:
        case XAPI_WRITEBUFFERA: {
            Pixmap* c = canvas_of(a1);
            const uint8_t* src = (const uint8_t*)a6;
            if (!c || !src) return fail(EINVAL);
            const int x = (int)a2, y = (int)a3, w = (int)a4, h = (int)a5;
            const size_t bpp = 4;
            for (int row = 0; row < h; ++row)
                std::memcpy(c->row(y + row) + (size_t)x * bpp, src + (size_t)row * w * bpp,
                            (size_t)w * bpp);
            return 0;
        }
        case XAPI_REFRESH_WINDOW:
        case XAPI_REFRESH_PART_WINDOW: {
            WindowState* st = state_of(a1);
            if (!st || !st->win) return fail(EINVAL);
            Pixmap& c = st->win->canvas();
            draw_controls(st, c);
            st->win->mark_dirty();
            st->win->present();
            return 0;
        }
        case XAPI_BUTTON:
        case XAPI_BUTTON_EMP: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            Control k{Control::Button, (int)a2, (int)a3, 0, 24, a4, ""};
            if (a5) k.text = (const char*)a5;
            if (k.w == 0) k.w = a5 ? xjgui::default_font()->measure(k.text.c_str(), 10) + 24 : 80;
            st->controls.push_back(k);
            return 0;
        }
        case XAPI_DELETE_BUTTON: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            auto& v = st->controls;
            for (size_t i = 0; i < v.size(); ++i)
                if (v[i].id == a2) {
                    v.erase(v.begin() + (long)i);
                    break;
                }
            return 0;
        }
        case XAPI_PUT_SWITCH: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            st->controls.push_back(Control{Control::Switch, (int)a2, (int)a3, 44, 24, a5, "", a4 != 0, 0});
            return 0;
        }
        case XAPI_SET_SWITCH: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            for (auto& k : st->controls)
                if (k.id == a2 && k.kind == Control::Switch) k.on = a3 != 0;
            return 0;
        }
        case XAPI_DEL_SWITCH: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            auto& v = st->controls;
            for (size_t i = 0; i < v.size(); ++i)
                if (v[i].id == a2) {
                    v.erase(v.begin() + (long)i);
                    break;
                }
            return 0;
        }
        case XAPI_PUT_VERTICAL_SCROLL_BAR:
        case XAPI_PUT_HORIZONTAL_SCROLL_BAR: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            const bool v = n == XAPI_PUT_VERTICAL_SCROLL_BAR;
            Control k{v ? Control::VScroll : Control::HScroll, (int)a2, (int)a3, v ? 14 : (int)a4,
                      v ? (int)a4 : 14, a5, "", false, 0};
            st->controls.push_back(k);
            return 0;
        }
        case XAPI_DELETE_SCROLL_BAR: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            auto& v = st->controls;
            for (size_t i = 0; i < v.size(); ++i)
                if (v[i].id == a2) {
                    v.erase(v.begin() + (long)i);
                    break;
                }
            return 0;
        }
        case XAPI_SET_SCROLL_BAR_POSITION: {
            WindowState* st = state_of(a1);
            if (!st) return fail(EINVAL);
            for (auto& k : st->controls)
                if (k.id == a2) k.position = (int)(a3 > 100 ? 100 : a3);
            return 0;
        }
        case XAPI_CAPTURE_SCREEN: {
            // The XJGUI desktop can be captured, but a single process (this one)
            // does not own the screen: return ENOSYS rather than a wrong picture.
            return fail(ENOSYS);
        }
        default: return enosys();
    }
}

int pump() {
    // Notification action clicks are delivered the same way window messages are:
    // while the application is inside pump().
    notify_pump();
    int delivered = 0;
    for (auto& kv : registry()) {
        WindowState* st = kv.second;
        if (!st || !st->win) continue;
        xjgui::Event e;
        while (st->win->poll(e)) {
            switch (e.type) {
                case xjgui::EventType::Quit:
                    deliver(st, MSG_CLOSE, 0, 0);
                    ++delivered;
                    break;
                case xjgui::EventType::MouseDown: {
                    Control* k = control_at(st, e.x, e.y);
                    if (k && k->id) {
                        if (k->kind == Control::Switch) k->on = !k->on;
                        deliver(st, MSG_CRL, (uint64_t)k->id, (uint64_t)(k->on ? 1 : 0));
                        ++delivered;
                    } else {
                        deliver(st, MSG_LBUTTONDOWN, (uint64_t)e.x, (uint64_t)e.y);
                        deliver(st, MSG_LBUTTON, (uint64_t)e.x, (uint64_t)e.y);
                        delivered += 2;
                    }
                    break;
                }
                case xjgui::EventType::MouseUp:
                    deliver(st, MSG_LBUTTONUP, (uint64_t)e.x, (uint64_t)e.y);
                    ++delivered;
                    break;
                case xjgui::EventType::MouseMove:
                    deliver(st, MSG_MOVE, (uint64_t)e.x, (uint64_t)e.y);
                    ++delivered;
                    break;
                case xjgui::EventType::KeyDown: {
                    // MSG_CHAR carries one byte; anything outside printable
                    // ASCII is reported as MSG_SPCHAR with the keysym, which is
                    // how XJ380 distinguishes "text" from "key".
                    if (e.key >= 0x20 && e.key < 0x7F) {
                        deliver(st, MSG_CHAR, 0, e.key);
                    } else {
                        deliver(st, MSG_SPCHAR, (uint64_t)e.key, 0);
                    }
                    ++delivered;
                    break;
                }
                case xjgui::EventType::KeyUp:
                    deliver(st, MSG_KEYUP, (uint64_t)e.key, 0);
                    ++delivered;
                    break;
                case xjgui::EventType::Resize:
                    st->w = e.width;
                    st->h = e.height;
                    deliver(st, MSG_RESIZE, (uint64_t)e.width, (uint64_t)e.height);
                    ++delivered;
                    break;
                default: break;
            }
        }
    }
    return delivered;
}

void present_all() {
    for (auto& kv : registry()) {
        WindowState* st = kv.second;
        if (st && st->win) st->win->present();
    }
}

}  // namespace

int pump() { return detail::pump(); }
void present_all() { detail::present_all(); }

}  // namespace xskkpi

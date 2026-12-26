// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// SDL3 backend for XJGUI. Implements the Platform PAL using SDL3 for cross-
// platform windowing, input, and rendering.

#include "xjgui/platform.h"

#include <SDL3/SDL.h>
#include <unistd.h>
#include <time.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace xjgui {

struct SDL3Win {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    int w = 0, h = 0;
    bool mapped = false;
};

static std::vector<SDL3Win*> g_windows;

// ---- SDL scancode → XJGUI KeyCode (X11 keysym numbers) ----
static int translate_key(SDL_Scancode sc) {
    switch (sc) {
        case SDL_SCANCODE_ESCAPE:        return KEY_ESC;
        case SDL_SCANCODE_RETURN:        return KEY_ENTER;
        case SDL_SCANCODE_BACKSPACE:     return KEY_BACKSPACE;
        case SDL_SCANCODE_TAB:           return KEY_TAB;
        case SDL_SCANCODE_HOME:          return KEY_HOME;
        case SDL_SCANCODE_LEFT:          return KEY_LEFT;
        case SDL_SCANCODE_UP:            return KEY_UP;
        case SDL_SCANCODE_RIGHT:         return KEY_RIGHT;
        case SDL_SCANCODE_DOWN:          return KEY_DOWN;
        case SDL_SCANCODE_PAGEUP:        return KEY_PAGE_UP;
        case SDL_SCANCODE_PAGEDOWN:      return KEY_PAGE_DOWN;
        case SDL_SCANCODE_END:           return KEY_END;
        case SDL_SCANCODE_INSERT:        return KEY_DELETE;
        case SDL_SCANCODE_DELETE:        return KEY_DELETE;
        case SDL_SCANCODE_SPACE:         return KEY_SPACE;
        case SDL_SCANCODE_LGUI:          return KEY_SUPER_L;
        case SDL_SCANCODE_RGUI:          return KEY_SUPER_R;
        default:
            if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)
                return 'a' + (sc - SDL_SCANCODE_A);
            if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9)
                return '1' + (sc - SDL_SCANCODE_1);
            if (sc == SDL_SCANCODE_0) return '0';
            return 0;
    }
}

static int mods_from_state(SDL_Keymod mod) {
    int m = 0;
    if (mod & SDL_KMOD_SHIFT) m |= 1;
    if (mod & SDL_KMOD_CTRL)  m |= 2;
    if (mod & SDL_KMOD_ALT)   m |= 4;
    return m;
}

static SDL3Win* find_by_id(SDL_WindowID id) {
    for (auto* w : g_windows) {
        if (w->mapped && SDL_GetWindowID(w->window) == id)
            return w;
    }
    return nullptr;
}

class SDL3Platform : public Platform {
public:
    SDL3Platform() {
        SDL_Init(SDL_INIT_VIDEO);
    }
    ~SDL3Platform() override {
        SDL_Quit();
    }

    SurfaceHandle create_window(int w, int h, const char* title, bool transparent) override {
        SDL3Win* s = new SDL3Win;
        s->w = w;
        s->h = h;

        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
                              title && *title ? title : "XJGUI");
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
        if (transparent) {
            SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_ALWAYS_ON_TOP_BOOLEAN, true);
        }

        s->window = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
        if (!s->window) {
            delete s;
            return nullptr;
        }

        s->renderer = SDL_CreateRenderer(s->window, nullptr);
        if (s->renderer) {
            SDL_SetRenderDrawBlendMode(s->renderer, SDL_BLENDMODE_BLEND);
            s->texture = SDL_CreateTexture(s->renderer, SDL_PIXELFORMAT_ARGB8888,
                                           SDL_TEXTUREACCESS_STREAMING, w, h);
        }

        s->mapped = true;
        g_windows.push_back(s);
        return s;
    }

    void destroy_window(SurfaceHandle h) override {
        SDL3Win* s = static_cast<SDL3Win*>(h);
        if (!s) return;
        s->mapped = false;
        for (auto it = g_windows.begin(); it != g_windows.end(); ++it) {
            if (*it == s) { g_windows.erase(it); break; }
        }
        if (s->texture) SDL_DestroyTexture(s->texture);
        if (s->renderer) SDL_DestroyRenderer(s->renderer);
        if (s->window) SDL_DestroyWindow(s->window);
        delete s;
    }

    void present(SurfaceHandle h, const Pixmap& fb) override {
        SDL3Win* s = static_cast<SDL3Win*>(h);
        if (!s || !s->texture || !s->renderer) return;

        int w = fb.width < s->w ? fb.width : s->w;
        int hh = fb.height < s->h ? fb.height : s->h;

        void* pixels = nullptr;
        int pitch = 0;
        if (!SDL_LockTexture(s->texture, nullptr, &pixels, &pitch)) return;

        uint32_t* dst = static_cast<uint32_t*>(pixels);
        int dpitch = pitch / 4;
        for (int y = 0; y < hh; ++y) {
            const uint8_t* src = fb.row(y);
            uint32_t* drow = dst + (size_t)y * dpitch;
            for (int x = 0; x < w; ++x) {
                uint8_t r = src[x * 4 + 0];
                uint8_t g = src[x * 4 + 1];
                uint8_t b = src[x * 4 + 2];
                uint8_t a = src[x * 4 + 3];
                drow[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) |
                          ((uint32_t)g << 8) | b;
            }
        }
        SDL_UnlockTexture(s->texture);

        SDL_RenderClear(s->renderer);
        SDL_FRect dst_r = {0, 0, (float)w, (float)hh};
        SDL_RenderTexture(s->renderer, s->texture, nullptr, &dst_r);
        SDL_RenderPresent(s->renderer);
    }

    bool poll_event(Event& e) override {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_EVENT_QUIT:
                    e.type = EventType::Quit;
                    return true;
                case SDL_EVENT_KEY_DOWN:
                    e.type = EventType::KeyDown;
                    e.key = translate_key(ev.key.scancode);
                    e.mods = mods_from_state(SDL_GetModState());
                    return true;
                case SDL_EVENT_KEY_UP:
                    e.type = EventType::KeyUp;
                    e.key = translate_key(ev.key.scancode);
                    e.mods = mods_from_state(SDL_GetModState());
                    return true;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    e.type = EventType::MouseDown;
                    e.x = (int)ev.button.x;
                    e.y = (int)ev.button.y;
                    e.button = ev.button.button - 1;
                    return true;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    e.type = EventType::MouseUp;
                    e.x = (int)ev.button.x;
                    e.y = (int)ev.button.y;
                    e.button = ev.button.button - 1;
                    return true;
                case SDL_EVENT_MOUSE_MOTION:
                    e.type = EventType::MouseMove;
                    e.x = (int)ev.motion.x;
                    e.y = (int)ev.motion.y;
                    return true;
                case SDL_EVENT_WINDOW_RESIZED: {
                    SDL3Win* s = find_by_id(ev.window.windowID);
                    if (s) {
                        s->w = ev.window.data1;
                        s->h = ev.window.data2;
                        if (s->texture) {
                            SDL_DestroyTexture(s->texture);
                            s->texture = SDL_CreateTexture(s->renderer,
                                SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STREAMING, s->w, s->h);
                        }
                        e.type = EventType::Resize;
                        e.width = s->w;
                        e.height = s->h;
                        return true;
                    }
                    break;
                }
                default:
                    break;
            }
        }
        return false;
    }

    void usleep(uint64_t us) override { SDL_Delay((Uint32)(us / 1000)); }

    uint64_t now_ms() override { return SDL_GetTicks(); }
};

Platform* create_platform() { return new SDL3Platform(); }

bool display_size(int* w, int* h) {
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
    if (mode) {
        if (w) *w = (int)mode->w;
        if (h) *h = (int)mode->h;
        SDL_Quit();
        return true;
    }

    SDL_Quit();
    return false;
}

// SDL windows carry no cross-process alpha here: the desktop window is opaque and
// the panel is drawn by the same process, so there is nothing to composite.
bool platform_has_compositor() { return false; }
bool platform_can_transparent() { return false; }


void platform_cursor(int, int, CursorShape) {}
void platform_cursor_hide() {}
bool platform_has_cursor_overlay() { return false; }
bool platform_enable_wm() { return false; }
bool platform_hide_native_cursor() { return false; }
void platform_set_work_area(int, int) {}

}  // namespace xjgui

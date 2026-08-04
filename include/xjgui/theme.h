// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include "xjgui/font.h"

#include <string>

namespace xjgui {

// Window geometry copied verbatim from the XJ380 kernel window manager
// (graphics/window/windowm.cpp). A window "sheet" is (w+24) x (h+47):
//   12px left border + 12px right border, 27px title bar, 20px bottom strip.
static const int XWM_BORDER = 12;
static const int XWM_TITLE_H = 27;
static const int XWM_BOTTOM_H = 20;
static const int XWM_PAD_X = 24;  // left + right border
static const int XWM_PAD_Y = 47;  // title + bottom

// The skyglass window theme plus the two desktop logos and the wallpaper, all
// loaded once from the resource root. Shared by the desktop environment and by
// standalone applications so a window looks the same however it is hosted.
struct WindowTheme {
    Pixmap top, bottom, left, right;
    Pixmap close, min, max;
    Pixmap wallpaper;
    Pixmap logo_xj380, logo_xingji;
    bool loaded = false;  // true when the 9-patch chrome is available
};

// Process-wide theme, lazily loaded from the current resource root.
const WindowTheme& theme();
// Drop the cached theme + icons (call after set_resource_root()).
void theme_reload();

// Replace the desktop wallpaper at runtime (系统设置 -> 桌面与壁纸). Passing
// null or an empty path restores the bundled background. Returns false and
// keeps the current image when `path` cannot be decoded.
//
// The override is remembered separately from the loaded Pixmap so it survives
// a theme_reload(); otherwise switching the resource root would silently snap
// the wallpaper back to the shipped one.
bool theme_set_wallpaper(const char* path);
const std::string& theme_wallpaper_path();

// Bumped whenever the wallpaper changes. Anything caching a rescaled copy of
// theme().wallpaper (the desktop does) must key off this.
int theme_wallpaper_generation();

// Scaled-icon cache, rendered at size x size. The returned Pixmap is owned by
// the cache and stays valid for the process lifetime; a missing asset yields an
// empty (width == 0) Pixmap.
//
// `name` is a comma-separated preference list of icon names, most preferred
// first (e.g. "terminal,utilities-terminal"). Each name is resolved against
// XJGUI's bundled resources/icons/<name>.png first and only then through the
// freedesktop Icon Theme Specification (see fd_icon_path()). That order is
// deliberate: the bundled applications keep their own XJ380 artwork, while
// third-party apps discovered through their .desktop files — whose icon names
// the framework does not ship — get the host icon theme's artwork.
const Pixmap& icon_pixmap(const char* name, int size);

// Draw the XJ380 window chrome for a `w` x `h` content area into `sheet`, which
// must be (w + XWM_PAD_X) x (h + XWM_PAD_Y). This is the desktop environment's
// only visual contract with an application: the shell owns the frame, the app
// owns the content.
void draw_sheet_chrome(Pixmap& sheet, const char* title, int w, int h, bool can_maximize,
                       const Font* font);

// Hit-test helpers for the title-bar buttons, in sheet-local coordinates.
bool hit_close_button(int w, int lx, int ly);
bool hit_min_button(int w, int lx, int ly, bool can_maximize);
bool hit_max_button(int w, int lx, int ly, bool can_maximize);

}  // namespace xjgui

// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <string>
#include <vector>

namespace xjgui {

// Session-wide desktop preferences, shared by the shell (src/desktop.cpp) and
// the 系统设置 application (apps/settings). Both live in the same process, so
// one process-global record is all the plumbing they need: the settings app
// writes it, the desktop reads it on the next frame.
//
// Nothing here touches host hardware. `brightness` is a software dimming layer
// the desktop composites over the finished frame and `volume` is UI state only
// — XJGUI is a GUI framework, not a mixer. Keeping both purely pixel-side is
// what lets the stub backend and the headless --png self-test exercise them.
struct DesktopSettings {
    int volume = 70;        // 0..100, UI state only
    bool muted = false;
    int brightness = 100;   // kMinBrightness..100, software dim overlay
    bool dock_visible = true;
    std::string wallpaper;  // absolute path; empty = the bundled default

    // --- ctrlmenu.settings keys (the 外观 page) ---------------------------
    // XJ380 keeps 深色模式 / 两处栏透明度 / 控制中心背景 in the same settings
    // file as the wallpaper. dark_mode is preference-only there too ("外观暂不
    // 改变"), so it round-trips without repainting anything.
    bool dark_mode = false;
    int taskbar_alpha = 125;        // 0..255, the dock/top bar glass
    int shortcut_bar_alpha = 125;   // 0..255, the quick bar glass
    std::string ctrlmenu_background;  // absolute path; empty = bundled
};

// The dim overlay stops here so a mis-set brightness can never leave the user
// with a black screen and no way back to the settings window.
const int kMinBrightness = 30;

DesktopSettings& settings();

// Bumped by every mutation below so cached renderings know when to rebuild.
int settings_generation();
void settings_touch();

void set_volume(int v);
void set_muted(bool v);
void set_brightness(int v);
void set_dock_visible(bool v);
void set_dark_mode(bool v);
void set_taskbar_alpha(int v);
void set_shortcut_bar_alpha(int v);
void set_ctrlmenu_background(const char* path);

// Apply `path` as the desktop wallpaper, or restore the bundled default when
// `path` is null/empty. Returns false and keeps the current wallpaper when the
// image cannot be decoded.
bool set_wallpaper(const char* path);

// ~/.config/xjgui/desktop.conf, read once on the first settings() call and
// rewritten by every mutation. settings_path() reports the file actually used,
// so a diagnostic can name it instead of guessing.
void settings_load();
bool settings_save();
std::string settings_path();

// Where imported wallpapers are kept (~/.local/share/xjgui/wallpapers).
std::string wallpaper_dir();

// The bundled resources/wallpaper images followed by everything imported into
// wallpaper_dir(), as absolute paths.
std::vector<std::string> wallpaper_library();

// Copy `src` into the wallpaper library and return its new path (empty on
// failure). This is what 系统设置 "上传壁纸" does, so a picture picked from
// anywhere on disk survives the end of the session.
std::string import_wallpaper(const char* src);

}  // namespace xjgui

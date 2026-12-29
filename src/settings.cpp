// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Session-wide desktop preferences.
//
// The XJ380 kernel keeps this state in ctrlmenu's own storage; the port keeps
// it in one process-global record plus a plain key=value file under
// ~/.config/xjgui, because the shell and 系统设置 are two halves of the same
// process here. Volume and brightness are deliberately pixel-side only (see
// settings.h) so the headless backend behaves exactly like the X11 one.

#include "xjgui/settings.h"
#include "xjgui/resource.h"
#include "xjgui/theme.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

namespace xjgui {

namespace {

DesktopSettings* g_settings = nullptr;
int g_generation = 0;
bool g_loaded = false;

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

std::string env_or(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : fallback;
}

std::string home_dir() { return env_or("HOME", "."); }

std::string config_dir() {
    return env_or("XDG_CONFIG_HOME", home_dir() + "/.config") + "/xjgui";
}

std::string config_path() { return config_dir() + "/desktop.conf"; }

// mkdir -p, ignoring "already exists".
void make_dirs(const std::string& path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur += path[i];
        if (path[i] == '/' && cur.size() > 1) ::mkdir(cur.c_str(), 0755);
    }
    if (!cur.empty()) ::mkdir(cur.c_str(), 0755);
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool is_image_name(const std::string& n) {
    static const char* kExt[] = {".png", ".jpg", ".jpeg", ".bmp", ".tga"};
    std::string lower;
    for (char c : n) lower.push_back((char)std::tolower((unsigned char)c));
    for (const char* e : kExt) {
        size_t len = std::strlen(e);
        if (lower.size() > len && lower.compare(lower.size() - len, len, e) == 0) return true;
    }
    return false;
}

void list_images(const std::string& dir, std::vector<std::string>& out) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> names;
    struct dirent* de;
    while ((de = ::readdir(d)) != nullptr) {
        std::string n = de->d_name;
        if (n == "." || n == "..") continue;
        if (!is_image_name(n)) continue;
        names.push_back(n);
    }
    ::closedir(d);
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) out.push_back(dir + "/" + n);
}

std::string base_name(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool copy_file(const std::string& from, const std::string& to) {
    std::FILE* in = std::fopen(from.c_str(), "rb");
    if (!in) return false;
    std::FILE* out = std::fopen(to.c_str(), "wb");
    if (!out) {
        std::fclose(in);
        return false;
    }
    char buf[16384];
    size_t n;
    bool ok = true;
    while ((n = std::fread(buf, 1, sizeof(buf), in)) > 0) {
        if (std::fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    std::fclose(in);
    std::fclose(out);
    if (!ok) ::remove(to.c_str());
    return ok;
}

bool file_exists(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

}  // namespace

DesktopSettings& settings() {
    if (!g_settings) {
        g_settings = new DesktopSettings();
        settings_load();
    }
    return *g_settings;
}

int settings_generation() { return g_generation; }

void settings_touch() { ++g_generation; }

void set_dark_mode(bool v) {
    DesktopSettings& s = settings();
    if (s.dark_mode == v) return;
    s.dark_mode = v;
    settings_touch();
    settings_save();
}

void set_taskbar_alpha(int v) {
    DesktopSettings& s = settings();
    v = clampi(v, 0, 255);
    if (s.taskbar_alpha == v) return;
    s.taskbar_alpha = v;
    settings_touch();
    settings_save();
}

void set_shortcut_bar_alpha(int v) {
    DesktopSettings& s = settings();
    v = clampi(v, 0, 255);
    if (s.shortcut_bar_alpha == v) return;
    s.shortcut_bar_alpha = v;
    settings_touch();
    settings_save();
}

void set_ctrlmenu_background(const char* path) {
    DesktopSettings& s = settings();
    std::string v = path ? path : "";
    if (s.ctrlmenu_background == v) return;
    s.ctrlmenu_background = v;
    settings_touch();
    settings_save();
}

void set_volume(int v) {
    DesktopSettings& s = settings();
    v = clampi(v, 0, 100);
    if (s.volume == v) return;
    s.volume = v;
    if (v > 0) s.muted = false;
    settings_touch();
    settings_save();
}

void set_muted(bool v) {
    DesktopSettings& s = settings();
    if (s.muted == v) return;
    s.muted = v;
    settings_touch();
    settings_save();
}

void set_brightness(int v) {
    DesktopSettings& s = settings();
    v = clampi(v, kMinBrightness, 100);
    if (s.brightness == v) return;
    s.brightness = v;
    settings_touch();
    settings_save();
}

void set_dock_visible(bool v) {
    DesktopSettings& s = settings();
    if (s.dock_visible == v) return;
    s.dock_visible = v;
    settings_touch();
    settings_save();
}

bool set_wallpaper(const char* path) {
    DesktopSettings& s = settings();
    if (!theme_set_wallpaper(path)) return false;
    s.wallpaper = theme_wallpaper_path();
    settings_touch();
    settings_save();
    return true;
}

void settings_load() {
    if (!g_settings) g_settings = new DesktopSettings();
    if (g_loaded) return;
    g_loaded = true;

    std::FILE* f = std::fopen(config_path().c_str(), "rb");
    if (!f) return;

    DesktopSettings& s = *g_settings;
    char line[1024];
    while (std::fgets(line, sizeof(line), f)) {
        std::string text = trim(line);
        if (text.empty() || text[0] == '#') continue;
        size_t eq = text.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(text.substr(0, eq));
        std::string val = trim(text.substr(eq + 1));

        if (key == "volume") s.volume = clampi(std::atoi(val.c_str()), 0, 100);
        else if (key == "muted") s.muted = (val == "1" || val == "true");
        else if (key == "brightness") s.brightness = clampi(std::atoi(val.c_str()), kMinBrightness, 100);
        else if (key == "dock_visible") s.dock_visible = (val == "1" || val == "true");
        else if (key == "wallpaper") s.wallpaper = val;
        else if (key == "dark_mode") s.dark_mode = (val == "1" || val == "true");
        else if (key == "taskbar_alpha") s.taskbar_alpha = clampi(std::atoi(val.c_str()), 0, 255);
        else if (key == "shortcut_bar_alpha") s.shortcut_bar_alpha = clampi(std::atoi(val.c_str()), 0, 255);
        else if (key == "ctrlmenu_background") s.ctrlmenu_background = val;
    }
    std::fclose(f);

    // Applying the saved picture here (rather than on first paint) keeps the
    // desktop from flashing the bundled wallpaper for one frame. A picture the
    // user has since deleted simply leaves the default in place.
    if (!s.wallpaper.empty() && !theme_set_wallpaper(s.wallpaper.c_str())) s.wallpaper.clear();
    ++g_generation;
}

std::string settings_path() { return config_path(); }

bool settings_save() {
    if (!g_settings) return false;
    make_dirs(config_dir());
    std::FILE* f = std::fopen(config_path().c_str(), "wb");
    if (!f) return false;

    const DesktopSettings& s = *g_settings;
    std::fprintf(f, "# XJGUI desktop settings — written by 系统设置\n");
    std::fprintf(f, "volume=%d\n", s.volume);
    std::fprintf(f, "muted=%d\n", s.muted ? 1 : 0);
    std::fprintf(f, "brightness=%d\n", s.brightness);
    std::fprintf(f, "dock_visible=%d\n", s.dock_visible ? 1 : 0);
    std::fprintf(f, "wallpaper=%s\n", s.wallpaper.c_str());
    std::fprintf(f, "dark_mode=%d\n", s.dark_mode ? 1 : 0);
    std::fprintf(f, "taskbar_alpha=%d\n", s.taskbar_alpha);
    std::fprintf(f, "shortcut_bar_alpha=%d\n", s.shortcut_bar_alpha);
    std::fprintf(f, "ctrlmenu_background=%s\n", s.ctrlmenu_background.c_str());
    std::fclose(f);
    return true;
}

std::string wallpaper_dir() {
    return env_or("XDG_DATA_HOME", home_dir() + "/.local/share") + "/xjgui/wallpapers";
}

std::vector<std::string> wallpaper_library() {
    std::vector<std::string> out;
    list_images(res("resources/wallpaper"), out);
    list_images(wallpaper_dir(), out);
    return out;
}

std::string import_wallpaper(const char* src) {
    if (!src || !*src) return "";
    if (!file_exists(src)) return "";

    std::string dir = wallpaper_dir();
    make_dirs(dir);

    std::string name = base_name(src);
    if (name.empty()) return "";

    // Never clobber a picture already in the library: park the new one under
    // "name-2.png", "name-3.png" and so on.
    std::string stem = name, ext;
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) {
        stem = name.substr(0, dot);
        ext = name.substr(dot);
    }
    std::string target = dir + "/" + name;
    for (int n = 2; file_exists(target) && n < 1000; ++n)
        target = dir + "/" + stem + "-" + std::to_string(n) + ext;

    if (!copy_file(src, target)) return "";
    return target;
}

}  // namespace xjgui

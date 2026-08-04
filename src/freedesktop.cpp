// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Freedesktop icon resolution (Icon Theme + XDG Base Directory specs).
//
// Given an icon name from a .desktop file, find the best-matching PNG under the
// standard XDG icon directories. This lets the taskbar render the real DE icons
// (e.g. Deepin's utilities-terminal) instead of XJGUI's bundled copies.

#include "xjgui/freedesktop.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>

namespace xjgui {

static bool file_exists(const std::string& p) {
    if (p.empty()) return false;
    struct stat st;
    return ::stat(p.c_str(), &st) == 0;
}

static std::string getenv_str(const char* n, const std::string& def) {
    const char* v = std::getenv(n);
    return (v && *v) ? std::string(v) : def;
}

static std::vector<std::string> split_colon(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ':') { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

// $XDG_DATA_HOME (default ~/.local/share) then $XDG_DATA_DIRS
// (default /usr/local/share:/usr/share).
std::vector<std::string> fd_data_dirs() {
    std::vector<std::string> dirs;
    std::string home = getenv_str("HOME", "");
    std::string data_home = getenv_str("XDG_DATA_HOME", home + "/.local/share");
    if (!data_home.empty()) dirs.push_back(data_home);
    for (auto& d : split_colon(getenv_str("XDG_DATA_DIRS", "/usr/local/share:/usr/share")))
        if (!d.empty()) dirs.push_back(d);
    return dirs;
}

// Desktop Entry Specification, "Localized values for keys": build the list of
// locale names to try, most specific first. The POSIX locale name has the form
// lang_COUNTRY.ENCODING@MODIFIER; ENCODING never participates in matching.
std::vector<std::string> fd_locales() {
    std::string loc = getenv_str("LC_ALL", "");
    if (loc.empty()) loc = getenv_str("LC_MESSAGES", "");
    if (loc.empty()) loc = getenv_str("LANG", "");
    if (loc.empty() || loc == "C" || loc == "POSIX") return {};

    // Split lang[_COUNTRY][.ENCODING][@MODIFIER].
    std::string modifier;
    size_t at = loc.find('@');
    if (at != std::string::npos) {
        modifier = loc.substr(at + 1);
        loc = loc.substr(0, at);
    }
    size_t dot = loc.find('.');
    if (dot != std::string::npos) loc = loc.substr(0, dot);

    std::string lang = loc, country;
    size_t us = loc.find('_');
    if (us != std::string::npos) {
        lang = loc.substr(0, us);
        country = loc.substr(us + 1);
    }

    std::vector<std::string> out;
    if (!country.empty() && !modifier.empty()) out.push_back(lang + "_" + country + "@" + modifier);
    if (!country.empty()) out.push_back(lang + "_" + country);
    if (!modifier.empty()) out.push_back(lang + "@" + modifier);
    if (!lang.empty()) out.push_back(lang);
    return out;
}

// Read gtk-icon-theme-name from the usual config files. Returns "" if unknown,
// in which case the caller falls back to its own theme list. $XJGUI_ICON_THEME
// overrides it, which is how the theme can be forced for testing.
static std::string active_icon_theme() {
    std::string forced = getenv_str("XJGUI_ICON_THEME", "");
    if (!forced.empty()) return forced;

    std::string home = getenv_str("HOME", "");
    std::string cfg = getenv_str("XDG_CONFIG_HOME", home + "/.config");
    const char* locs[] = {"/gtk-3.0/settings.ini", "/gtk-4.0/settings.ini", "/.gtkrc-2.0"};
    for (const char* l : locs) {
        std::string path = cfg + l;
        FILE* f = std::fopen(path.c_str(), "r");
        if (!f) continue;
        char line[512];
        while (std::fgets(line, sizeof(line), f)) {
            std::string s(line);
            if (!s.empty() && s.back() == '\n') s.pop_back();
            size_t pos = s.find("gtk-icon-theme-name");
            if (pos == std::string::npos) continue;
            size_t eq = s.find('=', pos);
            if (eq == std::string::npos) continue;
            std::string val = s.substr(eq + 1);
            size_t a = val.find_first_not_of(" \t\"");
            size_t b = val.find_last_not_of(" \t\"\n\r");
            if (a != std::string::npos && b != std::string::npos) {
                std::fclose(f);
                return val.substr(a, b - a + 1);
            }
        }
        std::fclose(f);
    }
    return "";
}

// Read the `Inherits=` list from a theme's index.theme (Icon Theme Spec: a
// theme falls back to the themes it inherits before hicolor).
static std::vector<std::string> theme_inherits(const std::string& theme) {
    for (const std::string& base : fd_data_dirs()) {
        std::string path = base + "/icons/" + theme + "/index.theme";
        FILE* f = std::fopen(path.c_str(), "r");
        if (!f) continue;
        char line[1024];
        while (std::fgets(line, sizeof(line), f)) {
            std::string s(line);
            if (s.compare(0, 9, "Inherits=") != 0) continue;
            std::fclose(f);
            std::vector<std::string> out;
            std::string cur;
            for (size_t i = 9; i <= s.size(); ++i) {
                char c = (i < s.size()) ? s[i] : ',';
                if (c == ',' || c == '\n' || c == '\r') {
                    if (!cur.empty()) out.push_back(cur);
                    cur.clear();
                } else {
                    cur += c;
                }
            }
            return out;
        }
        std::fclose(f);
    }
    return {};
}

// Every theme directory installed on the system, alphabetically. Used as a
// last resort so an icon is still found when the configured theme cannot be
// determined (Deepin, for instance, does not write the GTK settings file).
static std::vector<std::string> installed_themes() {
    std::vector<std::string> out;
    for (const std::string& base : fd_data_dirs()) {
        std::string dir = base + "/icons";
        DIR* d = ::opendir(dir.c_str());
        if (!d) continue;
        struct dirent* de;
        while ((de = ::readdir(d)) != nullptr) {
            std::string n = de->d_name;
            if (n == "." || n == "..") continue;
            if (!file_exists(dir + "/" + n + "/index.theme")) continue;
            if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
        }
        ::closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Configured theme, the themes it inherits, hicolor (the spec's mandated
// fallback), then everything else installed. Resolved to concrete existing
// <data dir>/icons/<theme> roots and cached, so a lookup miss does not stat
// its way through directories that are not there.
static const std::vector<std::string>& theme_roots() {
    static std::vector<std::string>* cached = nullptr;
    if (cached) return *cached;

    std::vector<std::string> order;
    auto add = [&](const std::string& t) {
        if (!t.empty() && std::find(order.begin(), order.end(), t) == order.end())
            order.push_back(t);
    };
    std::string at = active_icon_theme();
    add(at);
    if (!at.empty())
        for (const std::string& p : theme_inherits(at)) add(p);
    add("hicolor");
    for (const std::string& t : installed_themes()) add(t);

    cached = new std::vector<std::string>();
    std::vector<std::string> bases = fd_data_dirs();
    for (const std::string& theme : order)
        for (const std::string& base : bases) {
            std::string root = base + "/icons/" + theme;
            if (file_exists(root)) cached->push_back(root);
        }
    return *cached;
}

std::string fd_icon_path(const char* name, int size) {
    if (!name || !*name) return "";

    std::string nm(name);
    // Absolute path: trust it directly.
    if (nm[0] == '/') return file_exists(nm) ? nm : "";
    // Relative path that happens to exist on disk.
    if (nm.find('/') != std::string::npos && file_exists(nm)) return nm;

    // Candidate pixel sizes, ordered by Icon Theme Spec directory distance:
    // exact first, then the smallest size that is still >= requested, then the
    // largest size that is < requested. This keeps upscaling (blurry) the last
    // resort and avoids grabbing a 512px icon when a 64px one is available.
    std::vector<int> sizes;
    if (size > 0) {
        sizes.push_back(size);
        for (int s : {16, 22, 24, 32, 42, 48, 64, 96, 128, 192, 256, 512})
            if (s > size) sizes.push_back(s);
        for (int s : {512, 256, 192, 128, 96, 64, 48, 42, 32, 24, 22, 16})
            if (s < size) sizes.push_back(s);
    } else {
        sizes = {256, 128, 96, 64, 48, 42, 32, 24, 22, 16};
    }

    // Icon Theme Spec contexts. "apps" holds application icons; the others are
    // needed for the generic names a .desktop file may reference (folder,
    // text-x-generic, ...). Only PNG is probed: the framework has no SVG
    // rasterizer, so "scalable" directories are skipped.
    static const char* kContexts[] = {"apps",      "places",     "devices",
                                      "mimetypes", "categories", "status",
                                      "actions",   "emblems"};

    // Size-major search: the requested size is probed across *every* theme
    // root before we fall back to a smaller size. (Icon Theme Spec: an icon
    // that matches the desired size is preferred over any smaller/larger one.)
    // The root order already encodes theme priority (configured theme first,
    // then its Inherits, then hicolor, then the rest), so within a single size
    // tier the higher-priority theme still wins.
    for (int s : sizes) {
        std::string dim = std::to_string(s) + "x" + std::to_string(s);
        for (const std::string& root : theme_roots()) {
            for (const char* ctx : kContexts) {
                // Both directory layouts in the wild: <size>x<size>/<ctx>
                // (hicolor, Adwaita) and <ctx>/<size> (Deepin, Papirus).
                std::string a = root + "/" + dim + "/" + ctx + "/" + nm + ".png";
                if (file_exists(a)) return a;
                std::string b = root + "/" + ctx + "/" + dim + "/" + nm + ".png";
                if (file_exists(b)) return b;
                std::string c = root + "/" + ctx + "/" + std::to_string(s) + "/" + nm + ".png";
                if (file_exists(c)) return c;
            }
        }
    }

    for (const std::string& base : fd_data_dirs()) {
        // pixmaps dir is a common fallback for app icons.
        std::string pm = base + "/pixmaps/" + nm + ".png";
        if (file_exists(pm)) return pm;
        // Some themes ship a flat file directly under icons/.
        std::string flat = base + "/icons/" + nm + ".png";
        if (file_exists(flat)) return flat;
    }
    return "";
}

}  // namespace xjgui

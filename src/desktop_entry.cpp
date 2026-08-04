// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// freedesktop.org Desktop Entry Specification reader.
//
// XJGUI shortcuts are .desktop files, not hardcoded structs: the desktop shell
// discovers what it can launch by scanning applications/ directories exactly
// like a real desktop environment. That is what lets the taskbar pick up the
// host's icon theme (the Icon key is a theme name resolved by freedesktop.cpp)
// and lets a user drop a new shortcut in ~/.local/share/applications.
//
// Implemented per spec:
//   * INI-like groups, only `[Desktop Entry]` is read
//   * `#` comments and blank lines ignored
//   * localestring keys resolved via the LC_MESSAGES matching order
//   * string escapes \s \n \t \r \\
//   * boolean values "true"/"false"
//   * Desktop File ID = path under applications/ with '/' turned into '-'

#include "xjgui/desktop_entry.h"
#include "xjgui/freedesktop.h"
#include "xjgui/resource.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>

namespace xjgui {

namespace {

std::vector<DesktopEntry>* g_entries = nullptr;

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Spec: strings may contain the escape sequences \s \n \t \r \\.
std::string unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out += s[i];
            continue;
        }
        switch (s[++i]) {
            case 's': out += ' '; break;
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case '\\': out += '\\'; break;
            default: out += '\\'; out += s[i]; break;
        }
    }
    return out;
}

bool is_dir(const std::string& p) {
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// A localestring key: the plain value plus every `key[locale]` variant seen.
struct LocaleValue {
    std::string plain;
    std::vector<std::pair<std::string, std::string>> localized;

    void set(const std::string& locale, const std::string& value) {
        if (locale.empty()) {
            plain = value;
            return;
        }
        for (auto& kv : localized) {
            if (kv.first == locale) {
                kv.second = value;
                return;
            }
        }
        localized.emplace_back(locale, value);
    }

    // Spec: try lang_COUNTRY@MODIFIER, lang_COUNTRY, lang@MODIFIER, lang, then
    // the unlocalized value. Never fall back to a *different* locale.
    std::string resolve(const std::vector<std::string>& locales) const {
        for (const std::string& want : locales)
            for (const auto& kv : localized)
                if (kv.first == want) return kv.second;
        return plain;
    }
};

}  // namespace

std::string DesktopEntry::icon_spec() const {
    // Bundled artwork first (see icon_pixmap): a shortcut for one of XJGUI's
    // own apps names it in X-XJGUI-Icon, and only a third-party entry — which
    // has no X-XJGUI-Icon — resolves through the host icon theme.
    if (xj_icon.empty()) return icon;
    if (icon.empty() || icon == xj_icon) return xj_icon;
    return xj_icon + "," + icon;
}

bool parse_desktop_entry(const std::string& path, DesktopEntry* out) {
    if (!out) return false;
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;

    LocaleValue name, generic, comment, icon;
    DesktopEntry e;
    e.file = path;

    bool in_group = false;
    bool saw_group = false;
    char line[4096];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s = trim(line);
        if (s.empty() || s[0] == '#') continue;

        if (s[0] == '[') {
            // Only the [Desktop Entry] group is interesting; any following
            // group (desktop actions, ...) ends the interesting region.
            in_group = (s == "[Desktop Entry]");
            if (in_group) saw_group = true;
            continue;
        }
        if (!in_group) continue;

        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(s.substr(0, eq));
        std::string val = trim(s.substr(eq + 1));

        // Split off a `[locale]` suffix.
        std::string locale;
        size_t br = key.find('[');
        if (br != std::string::npos && key.back() == ']') {
            locale = key.substr(br + 1, key.size() - br - 2);
            key = key.substr(0, br);
        }

        if (key == "Name") name.set(locale, unescape(val));
        else if (key == "GenericName") generic.set(locale, unescape(val));
        else if (key == "Comment") comment.set(locale, unescape(val));
        else if (key == "Icon") icon.set(locale, unescape(val));
        else if (locale.empty()) {
            if (key == "Type") e.type = val;
            else if (key == "Exec") e.exec = unescape(val);
            else if (key == "TryExec") e.try_exec = unescape(val);
            else if (key == "Categories") e.categories = val;
            else if (key == "X-XJGUI-App") e.xj_app = val;
            else if (key == "X-XJGUI-Icon") e.xj_icon = val;
            else if (key == "X-XJGUI-Core") e.xj_core = (val == "true");
            else if (key == "NoDisplay") e.no_display = (val == "true");
            else if (key == "Hidden") e.hidden = (val == "true");
            else if (key == "Terminal") e.terminal = (val == "true");
        }
    }
    std::fclose(f);
    if (!saw_group) return false;

    std::vector<std::string> locales = fd_locales();
    e.name = name.resolve(locales);
    e.generic_name = generic.resolve(locales);
    e.comment = comment.resolve(locales);
    e.icon = icon.resolve(locales);
    *out = std::move(e);
    return true;
}

std::vector<std::string> desktop_entry_dirs() {
    std::vector<std::string> dirs;
    // XJGUI's own shortcuts ship with the framework and take priority for its
    // own Desktop File IDs.
    std::string bundled = res("resources/applications");
    if (is_dir(bundled)) dirs.push_back(bundled);
    for (const std::string& base : fd_data_dirs()) {
        std::string d = base + "/applications";
        if (is_dir(d)) dirs.push_back(d);
    }
    return dirs;
}

namespace {

// Recursive scan. `prefix` accumulates the sub-path so the Desktop File ID can
// be built by replacing '/' with '-' as the spec requires.
void scan_dir(const std::string& dir, const std::string& prefix,
              std::vector<DesktopEntry>& out) {
    DIR* d = ::opendir(dir.c_str());
    if (!d) return;
    struct dirent* de;
    while ((de = ::readdir(d)) != nullptr) {
        std::string n = de->d_name;
        if (n == "." || n == "..") continue;
        std::string full = dir + "/" + n;
        if (is_dir(full)) {
            scan_dir(full, prefix + n + "-", out);
            continue;
        }
        if (n.size() < 9 || n.compare(n.size() - 8, 8, ".desktop") != 0) continue;

        std::string id = prefix + n.substr(0, n.size() - 8);
        bool dup = false;
        for (const DesktopEntry& e : out)
            if (e.id == id) { dup = true; break; }
        if (dup) continue;  // a higher-priority directory already provided it

        DesktopEntry e;
        if (!parse_desktop_entry(full, &e)) continue;
        if (e.hidden) continue;  // Hidden means "deleted by the user"
        e.id = id;
        out.push_back(std::move(e));
    }
    ::closedir(d);
}

}  // namespace

const std::vector<DesktopEntry>& desktop_entries() {
    if (g_entries) return *g_entries;
    g_entries = new std::vector<DesktopEntry>();
    for (const std::string& dir : desktop_entry_dirs()) scan_dir(dir, "", *g_entries);
    return *g_entries;
}

const DesktopEntry* find_desktop_entry(const char* id) {
    if (!id || !*id) return nullptr;
    for (const DesktopEntry& e : desktop_entries())
        if (e.id == id) return &e;
    return nullptr;
}

const DesktopEntry* find_desktop_entry_for_app(const char* xj_app) {
    if (!xj_app || !*xj_app) return nullptr;
    for (const DesktopEntry& e : desktop_entries())
        if (e.xj_app == xj_app) return &e;
    return nullptr;
}

void desktop_entries_reload() {
    delete g_entries;
    g_entries = nullptr;
}

}  // namespace xjgui

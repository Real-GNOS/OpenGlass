// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <string>
#include <vector>

namespace xjgui {

// One parsed `[Desktop Entry]` group of a freedesktop.org desktop entry file.
//
// Only the keys XJGUI actually consumes are kept. Localestring keys (Name,
// GenericName, Comment) and the Icon iconstring are already resolved against
// the user's locale by the parser, so consumers never see `Name[zh_CN]`.
struct DesktopEntry {
    std::string id;    // Desktop File ID, e.g. "cool.cnb.xj380.Terminal"
    std::string file;  // absolute path of the .desktop file it came from

    std::string type;          // "Application" | "Link" | "Directory"
    std::string name;          // localestring, required
    std::string generic_name;  // localestring
    std::string comment;       // localestring
    std::string icon;          // iconstring: theme name or absolute path
    std::string exec;          // Exec, with %f/%u style codes left intact
    std::string try_exec;
    std::string categories;

    // XJGUI extensions. The spec reserves the X- prefix for exactly this.
    std::string xj_app;    // X-XJGUI-App: links the entry to a bundled XApp
    std::string xj_icon;   // X-XJGUI-Icon: bundled resources/icons fallback
    bool xj_core = false;  // X-XJGUI-Core: auto-started with the desktop

    bool no_display = false;
    bool hidden = false;
    bool terminal = false;

    // "X-XJGUI-Icon,Icon" — the preference list icon_pixmap() expects: XJ380's
    // bundled artwork first, the freedesktop theme name as the fallback. A
    // third-party entry has no X-XJGUI-Icon and so resolves purely through the
    // host's icon theme.
    std::string icon_spec() const;
};

// Parse a single .desktop file. Returns false when the file cannot be read or
// has no `[Desktop Entry]` group. `id` is left empty (the caller derives the
// Desktop File ID from the position inside an applications/ directory).
bool parse_desktop_entry(const std::string& path, DesktopEntry* out);

// The directories scanned for desktop entries, in priority order: the
// framework's bundled resources/applications first (so XJGUI's own shortcuts
// always win for its own apps), then <data dir>/applications for every XDG
// data directory.
std::vector<std::string> desktop_entry_dirs();

// All visible entries found in those directories, cached after the first call.
// Entries whose Desktop File ID was already seen in a higher-priority
// directory are skipped, as the spec requires, and Hidden=true entries are
// dropped entirely.
const std::vector<DesktopEntry>& desktop_entries();

// Look an entry up by Desktop File ID ("cool.cnb.xj380.Terminal") or by the
// X-XJGUI-App key ("terminal"). Returns nullptr when there is no match.
const DesktopEntry* find_desktop_entry(const char* id);
const DesktopEntry* find_desktop_entry_for_app(const char* xj_app);

// Drop the cache (call after changing $XDG_DATA_DIRS or the resource root).
void desktop_entries_reload();

}  // namespace xjgui

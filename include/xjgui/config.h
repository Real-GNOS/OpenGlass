// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace xjgui {

// ---------------------------------------------------------------------------
// og.json — the desktop's configuration file
//
// One JSON document, read once at start-up from
//   $XJGUI_CONFIG, else $XDG_CONFIG_HOME/openglass/og.json,
//   else ~/.config/openglass/og.json
// and overridable per run with `xdesktopcore --config PATH`.
//
// It configures the shell's *behaviour*: which process owns the panel, how
// opaque the glass is, how tall the bars are, the clock format, the wallpaper,
// and what to launch. Anything the user toggles at runtime from 系统设置 (volume,
// brightness, dock visibility) stays in ~/.config/xjgui/desktop.conf, because
// two programs would otherwise fight over one file: og.json is the hand-written
// baseline, desktop.conf is the session's live state.
//
// Every field is optional. A missing file, a missing key or a key of the wrong
// type leaves that field at the default compiled in here — and says so on
// stderr instead of failing silently, because a config typo that "does nothing"
// is the worst kind of bug. `//` and `/* */` comments are allowed: this file is
// meant to be edited by hand.
// ---------------------------------------------------------------------------

enum class PanelMode {
    Auto,      // ARGB dock process when a compositor exists and depth-32 works,
               // the core draws the panel itself otherwise (the default)
    Builtin,   // always draw the panel inside xdesktopcore, never spawn the dock
    External,  // always spawn xdesktop-dock, even on a non-composited server
};

struct PanelConfig {
    PanelMode mode = PanelMode::Auto;
    // Alpha of the top bar and the dock (DOCK_GLASS in user/dock/dock.cpp is
    // 0xffffff7d, i.e. white at 49 %). 0.0 = invisible, 1.0 = opaque.
    double opacity = 0.49;
    uint32_t color = 0xffffff;  // 0xRRGGBB; the alpha comes from `opacity`
    int dock_height = 48;       // px, bottom dock
    // -1 = the kernel's 3/4 of the screen width; 0 < n <= 1 = that fraction of
    // the screen; n > 1 = that many pixels.
    double dock_width = -1;
    int top_height = 24;        // px, top shortcut bar
    double top_width = -1;      // same units as dock_width (-1 = 5/8, centred)
    int icon_size = 64;         // dock window icons
    int slot = 80;              // px per dock slot
};

struct ClockConfig {
    // strftime format. %H:%M is the kernel's, %H:%M:%S and %m-%d %H:%M both work.
    std::string format = "%H:%M";
    // Repaint once a second instead of once a minute. Implied by a format that
    // shows seconds, so `%H:%M:%S` alone is enough. The idle cost of a ticking
    // clock is one frame a second; the desktop is still asleep in between.
    bool show_seconds = false;
};

struct StartupConfig {
    // Open the .desktop shortcuts marked X-XJGUI-Core (file manager, terminal)
    // the way `xdesktopcore` always has.
    bool core_apps = true;
    // Extra commands, each run through `/bin/sh -c` after the core apps.
    std::vector<std::string> commands;
};

struct OgConfig {
    PanelConfig panel;
    ClockConfig clock;
    StartupConfig startup;
    std::string wallpaper;  // empty = bundled / whatever desktop.conf selected

    // Diagnostics.
    std::string source;                    // file actually read ("" = none found)
    std::vector<std::string> warnings;     // human-readable, one per problem
    bool parsed = false;                   // a file was found and parsed
};

// The process-wide config. Loads on first use from the default path.
const OgConfig& config();

// (Re)load from `path`; nullptr or "" means the default path. Returns false
// only when a file exists but could not be parsed at all (everything then stays
// at its default). Safe to call before or after config().
bool config_load(const char* path);

// $XJGUI_CONFIG, else $XDG_CONFIG_HOME/openglass/og.json, else
// ~/.config/openglass/og.json.
std::string config_default_path();

// Resolved values as JSON (what the process is actually running with), for
// `xdesktopcore --dump-config`.
std::string config_dump_json();

// Write the annotated sample to `path` (creating directories). Used by
// `xdesktopcore --write-config`; refuses to overwrite an existing file.
bool config_write_example(const char* path);

// The sample document as a string (the same text config_write_example writes).
const char* config_example_text();

// Bumped on every config_load() so cached renderings can invalidate.
int config_generation();

}  // namespace xjgui

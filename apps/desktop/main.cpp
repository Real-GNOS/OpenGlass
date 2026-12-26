// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xdesktopcore — the XJ380 desktop environment core.
//
// One of the framework's core binaries. It owns the background and the start
// menu, plus the window manager around them: chrome, z-order, drag, resize,
// minimize/maximize and the window POSITION each application is handed. It
// draws nothing inside a content rectangle — that belongs to the application
// bundle in apps/. The dock and top shortcut bar are a separate binary
// (xdesktop-dock), so this program leaves the bottom strip empty and keeps only
// the start hot corner plus the Win key.
//
// Session start-up is not handled here: logging in is the display manager's job
// (LightDM), which execs this program as the session.
//
//   xdesktopcore                    run the session
//   xdesktopcore --dock             also draw the built-in dock + top bar
//   xdesktopcore --size 1600x900    session surface size
//   xdesktopcore --root DIR         resource root (theme/wallpaper/icons/fonts)
//   xdesktopcore --png FILE         render one frame offscreen and exit
//   xdesktopcore --menu             open the start menu at start-up
//   xdesktopcore --bare             start with no application windows
//   xdesktopcore --config FILE      read FILE instead of ~/.config/openglass/og.json
//   xdesktopcore --dump-config      print the resolved configuration and exit
//   xdesktopcore --write-config     write the annotated sample og.json and exit
//
// Unless --bare is given the session starts its core applications — every
// installed .desktop shortcut with X-XJGUI-Core=true, i.e. the file manager and
// the terminal — and places them as one centred row in the work area.

#include "../common/xjgui_app.h"
#include "xjgui/config.h"
#include "xjgui/settings.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

// Where the panel binary is. `xdesktopcore` may be started as
// `./build/apps/xdesktopcore` (look next to it), as a bare `xdesktopcore` from
// PATH (look there), or by a session script from an install prefix (look in the
// libexec directories). Getting this wrong used to mean the dock silently never
// started: fork succeeded, execvp failed in the child, and the child exited with
// nobody watching. Now the search is explicit and the failure is reported.
static bool is_executable(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

static std::vector<std::string> dock_candidates(const char* argv0) {
    std::vector<std::string> out;
    if (argv0 && std::strchr(argv0, '/')) {
        std::string dir(argv0, std::strrchr(argv0, '/') - argv0 + 1);
        out.push_back(dir + "xdesktop-dock");
        // ../libexec/xjgui relative to a bin/ directory in a prefix install.
        out.push_back(dir + "../libexec/xjgui/xdesktop-dock");
        out.push_back(dir + "../lib/xjgui/xdesktop-dock");
    }
    if (const char* path = std::getenv("PATH")) {
        const char* p = path;
        while (*p) {
            const char* colon = std::strchr(p, ':');
            size_t len = colon ? (size_t)(colon - p) : std::strlen(p);
            if (len > 0) out.push_back(std::string(p, len) + "/xdesktop-dock");
            if (!colon) break;
            p = colon + 1;
        }
    }
    out.push_back("/usr/libexec/xjgui/xdesktop-dock");
    out.push_back("/usr/local/libexec/xjgui/xdesktop-dock");
    out.push_back("/usr/lib/xjgui/xdesktop-dock");
    return out;
}

static std::string find_dock_binary(const char* argv0) {
    for (const std::string& c : dock_candidates(argv0))
        if (is_executable(c)) return c;
    return "";
}

// Spawn the dock panel as a separate process so it draws on its own window.
// Returns its pid, or -1 with `err` filled in — the child's exec errno travels
// back through a close-on-exec pipe, so "the dock did not start" is a fact with
// a reason rather than a missing window.
static pid_t spawn_dock(const char* argv0, int width, int height, const char* root,
                        const char* cfg_path, std::string* err, std::string* used_path) {
    std::string path = find_dock_binary(argv0);
    if (path.empty()) {
        std::string list;
        for (const std::string& c : dock_candidates(argv0)) {
            if (!list.empty()) list += ", ";
            list += c;
        }
        *err = "xdesktop-dock not found (searched: " + list + ")";
        return -1;
    }
    *used_path = path;

    std::string size_arg = std::to_string(width) + "x" + std::to_string(height);

    // The dock draws the same panel, so it must read the same og.json — pass the
    // override along instead of letting it fall back to the default path.
    std::vector<std::string> sargs;
    sargs.push_back("xdesktop-dock");
    sargs.push_back("--size");
    sargs.push_back(size_arg);
    if (root && *root) {
        sargs.push_back("--root");
        sargs.push_back(root);
    }
    if (cfg_path && *cfg_path) {
        sargs.push_back("--config");
        sargs.push_back(cfg_path);
    }
    std::vector<char*> args;
    for (std::string& a : sargs) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);

    int fds[2];
    if (::pipe(fds) != 0) {
        *err = std::string("pipe: ") + std::strerror(errno);
        return -1;
    }
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);  // exec closes it: EOF means success

    pid_t pid = ::fork();
    if (pid < 0) {
        *err = std::string("fork: ") + std::strerror(errno);
        ::close(fds[0]);
        ::close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        ::close(fds[0]);
        ::execv(path.c_str(), args.data());
        int e = errno;
        ssize_t ignored = ::write(fds[1], &e, sizeof(e));
        (void)ignored;
        _exit(127);
    }
    ::close(fds[1]);
    int child_errno = 0;
    ssize_t n = ::read(fds[0], &child_errno, sizeof(child_errno));
    ::close(fds[0]);
    if (n == (ssize_t)sizeof(child_errno)) {
        *err = path + ": " + std::strerror(child_errno);
        return -1;
    }
    return pid;
}

using namespace xjgui;

int main(int argc, char** argv) {
    // A session fills the display. 1280x768 (the XJ380 default desktop
    // resolution) is only the fallback when the display cannot be queried.
    int width = 1280, height = 768;
    display_size(&width, &height);
    const char* png_path = nullptr, *root_dir = nullptr, *cfg_path = nullptr;
    bool bare = false, with_dock = false, open_menu = false;
    bool dump_config = false, write_config = false, diagnose = false;
    const char* open_app = nullptr;  // --open NAME: start one app on boot

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 320 && h > 240) {
                width = w;
                height = h;
            }
        } else if (std::strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            root_dir = argv[++i];
            set_resource_root(root_dir);
        } else if (std::strcmp(argv[i], "--png") == 0 && i + 1 < argc) {
            png_path = argv[++i];
        } else if (std::strcmp(argv[i], "--dock") == 0) {
            with_dock = true;
        } else if (std::strcmp(argv[i], "--open") == 0 && i + 1 < argc) {
            open_app = argv[++i];
        } else if (std::strcmp(argv[i], "--menu") == 0) {
            open_menu = true;
        } else if (std::strcmp(argv[i], "--bare") == 0) {
            bare = true;
        } else if (std::strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            cfg_path = argv[++i];
        } else if (std::strcmp(argv[i], "--dump-config") == 0) {
            dump_config = true;
        } else if (std::strcmp(argv[i], "--write-config") == 0) {
            write_config = true;
        } else if (std::strcmp(argv[i], "--diagnose") == 0) {
            diagnose = true;
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf(
                "usage: xdesktopcore [--dock] [--menu] [--bare] [--size WxH] [--root DIR]\n"
                "                    [--config FILE] [--dump-config] [--write-config]\n"
                "                    [--diagnose] [--png FILE]\n"
                "\n"
                "  --dock          draw the top bar + dock inside this process\n"
                "  --config FILE   read FILE instead of ~/.config/openglass/og.json\n"
                "  --dump-config   print the resolved configuration and exit\n"
                "  --write-config  write the annotated og.json sample and exit\n"
                "  --diagnose      explain who is supposed to draw the panel, and why\n"
                "  --open NAME     also open one application on start-up (file, settings,\n"
                "                  terminal, process, about, texter, calc, ...)\n");
            return 0;
        }
    }

    config_load(cfg_path);  // no file is fine: every field keeps its default
    const OgConfig& og = config();
    for (const std::string& w : og.warnings) std::printf("og.json: %s\n", w.c_str());
    if (!og.warnings.empty()) std::fflush(stdout);

    if (write_config) {
        std::string target = cfg_path ? std::string(cfg_path) : config_default_path();
        if (config_write_example(target.c_str())) {
            std::printf("xdesktopcore: wrote %s\n", target.c_str());
            return 0;
        }
        std::printf("xdesktopcore: %s already exists, not overwriting\n", target.c_str());
        return 1;
    }
    if (dump_config) {
        std::printf("%s", config_dump_json().c_str());
        return 0;
    }

    // --open NAME: the same opener the start menu uses, so a hosted window can be
    // inspected without driving the UI by hand.
    auto open_named = [&](Desktop& d) {
        if (!open_app) return;
        int app = xapp_for_exe(open_app);
        if (app < 0) {
            std::printf("xdesktopcore: --open %s: no such application\n", open_app);
            return;
        }
        if (xapp_open(d, app) < 0)
            std::printf("xdesktopcore: --open %s: the application bundle declined\n", open_app);
    };

    const Font* font = xjapp::load_desktop_font();
    if (!font) font = default_font();

    // Who draws the top bar + dock? A separate ARGB window is the right answer
    // only when a compositing manager exists AND the server will hand out an
    // alpha window at all. Otherwise the panel's alpha has nowhere to go: the
    // window falls back to 24 bits and the best it can do is a binary shape
    // mask, which is translucency-shaped but not translucent.
    //
    // The desktop core already holds the fully composited frame in its own
    // `screen_` buffer, so drawing the panel there is not an approximation: the
    // 49 %-opaque bar is blended against the real pixels underneath — wallpaper,
    // icons, and any window passing behind the bar — for free, in the frame that
    // was going to be uploaded anyway.
    // Reasons the panel can be missing, in the order they bite:
    //   1. settings().dock_visible == 0 — the user hid it from 系统设置 (or a
    //      stale desktop.conf says so). Nothing is drawn, by design.
    //   2. panel.mode / the compositor decision put the panel in a process that
    //      is not there (dock binary missing, exec failed).
    // `--diagnose` prints all three inputs; the run below states the outcome as
    // one line, always, so "no dock" is never a silent mystery.
    const bool comp = platform_has_compositor();
    const bool can_alpha = platform_can_transparent();

    if (diagnose) {
        std::printf("panel: who draws the top bar + dock?\n");
        std::printf("  config file      %s%s\n", og.source.c_str(),
                    og.parsed ? "" : "  (not found / unparsable: defaults in use)");
        std::printf("  config mode      %s\n",
                    og.panel.mode == PanelMode::Builtin ? "builtin"
                    : og.panel.mode == PanelMode::External ? "external" : "auto");
        std::printf("  compositor       %s (_NET_WM_CM_S<screen> selection %s)\n",
                    comp ? "yes" : "no", comp ? "owned" : "unowned");
        std::printf("  depth-32 alpha   %s\n", can_alpha ? "yes" : "no");
        std::printf("  dock_visible     %s  (%s)\n", settings().dock_visible ? "yes" : "NO",
                    settings_path().c_str());
        std::string dock = find_dock_binary(argv[0]);
        std::printf("  dock binary      %s\n",
                    dock.empty() ? "NOT FOUND (only matters for mode=external/auto+alpha)"
                                 : dock.c_str());
        bool builtin = with_dock || og.panel.mode == PanelMode::Builtin ||
                       (og.panel.mode == PanelMode::Auto && !(comp && can_alpha));
        std::printf("  => %s\n",
                    !settings().dock_visible
                        ? "NOTHING IS DRAWN: dock_visible=0 in desktop.conf (desktop right-click "
                          "-> 显示程序坞)"
                        : builtin ? "the core draws the panel in this process"
                                  : "xdesktop-dock draws the panel (separate process)");
        return 0;
    }

    // og.json can override the decision ("builtin" / "external"); otherwise ask
    // the platform what it can actually do.
    switch (og.panel.mode) {
        case PanelMode::Builtin:
            with_dock = true;
            break;
        case PanelMode::External:
            with_dock = false;
            break;
        case PanelMode::Auto:
            if (!with_dock && !(comp && can_alpha)) with_dock = true;
            break;
    }

    // Install the application bundle: from here on the shell only ever asks
    // "open app N", never "draw app N".
    xjapp::register_apps();

    // og.json wins over the bundled background when it names one; an unreadable
    // path was already filtered out while parsing.
    if (!og.wallpaper.empty() && !set_wallpaper(og.wallpaper.c_str()))
        std::printf("og.json: wallpaper %s could not be decoded\n", og.wallpaper.c_str());

    if (png_path) {
        Desktop desk(width, height);
        desk.set_font(font);
        desk.set_dock_builtin(with_dock);
        // The screenshot must include the session's two core applications.
        if (!bare && og.startup.core_apps) open_core_apps(desk);
        open_named(desk);
        if (open_menu) desk.open_start_menu();
        const Pixmap& s = desk.snapshot(620, 360, CursorShape::Arrow);
        if (!write_png(png_path, s)) {
            std::printf("xdesktopcore: failed to write %s\n", png_path);
            return 1;
        }
        std::printf("xdesktopcore: wrote %s (%dx%d)\n", png_path, s.width, s.height);
        return 0;
    }

    WindowConfig cfg;
    cfg.width = width;
    cfg.height = height;
    cfg.title = "XJ380";
    Desktop desk(cfg);
    if (!desk.running()) {
        std::printf("xdesktopcore: no display\n");
        return 1;
    }
    desk.set_font(font);
    desk.set_dock_builtin(with_dock);

    // Whoever ends up owning the panel, say so once — and if the dock binary is
    // the owner, prove it started instead of assuming fork() meant success.
    if (with_dock) {
        if (settings().dock_visible) {
            std::printf("xdesktopcore: panel: drawn in-process (top bar + dock)\n");
        } else {
            std::printf("xdesktopcore: panel: HIDDEN — dock_visible=0 in %s; nothing draws the "
                        "bars until it is turned back on (desktop right-click -> 显示程序坞, or "
                        "set dock_visible=1)\n",
                        settings_path().c_str());
        }
    } else if (!settings().dock_visible) {
        std::printf("xdesktopcore: panel: HIDDEN — dock_visible=0 in %s; xdesktop-dock will "
                    "start but draw nothing\n",
                    settings_path().c_str());
    }
    std::fflush(stdout);

    // Children are either long-lived (the dock) or fire-and-forget (startup
    // commands); neither is waited for, and neither should linger as a zombie.
    ::signal(SIGCHLD, SIG_IGN);

    if (!bare && og.startup.core_apps) open_core_apps(desk);
    open_named(desk);
    if (open_menu) desk.open_start_menu();
    // Launch the dock panel as a separate window on top of the desktop.
    // `with_dock` means the core draws the dock itself (--dock flag), so the
    // external binary is only needed when the core does NOT draw it.
    if (!with_dock) {
        std::string err, path;
        pid_t dock_pid = spawn_dock(argv[0], width, height, root_dir, cfg_path, &err, &path);
        if (dock_pid < 0)
            std::printf("xdesktopcore: panel: could NOT start xdesktop-dock — %s\n", err.c_str());
        else
            std::printf("xdesktopcore: panel: xdesktop-dock pid %d (%s)%s\n", (int)dock_pid,
                        path.c_str(),
                        comp && can_alpha ? "" : "  [no compositor: shape mask, not alpha]");
        std::fflush(stdout);
    }

    // startup.commands: each entry is a shell command line, run once the session
    // is on screen. Detached (no wait) so a hanging command cannot hold the
    // session, and silent so it cannot scribble on its stdout.
    for (const std::string& cmd : og.startup.commands) {
        pid_t pid = fork();
        if (pid == 0) {
            execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr);
            _exit(127);
        }
        std::printf("xdesktopcore: startup command: %s\n", cmd.c_str());
    }
    if (!og.startup.commands.empty()) std::fflush(stdout);
    desk.run();
    return 0;
}

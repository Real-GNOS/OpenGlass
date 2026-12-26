# XJGUI — PROJECT KNOWLEDGE BASE (for AI agents)

**Generated:** 2026-08-04 (settings/wallpaper/dock-context-menu pass)
**Scope:** `XJGUI/` — an independent, self-contained C++17 port/replica of the
XJ380 desktop environment that runs as native apps under a regular X11 window
manager (Linux/UNIX). It is not an official XINGJI Studios component and is
deliberately decoupled from the kernel. It is the GUI reference for the apps in
this repository.

This file is the deep-analysis companion to `README.md` (user-facing overview)
and `PORTING.md` (how to add a new backend). Read it before changing the window
lifecycle, the Platform Abstraction Layer, window sizing, or the text editor.

---

## 1. WHAT THIS IS (mental model)

XJGUI is **two things at once**:

1. A **portable GUI core** (`src/*.cpp`) with zero OS/display calls. It draws
   into an RGBA8888 `Pixmap` and only talks to the OS through one interface:
   `Platform` (`include/xjgui/platform.h`).
2. A **replica of the XJ380 desktop shell** (start menu, dock, window chrome,
   desktop icons) plus four bundled apps (终端/terminal, 文本编辑器/texter,
   文件资源管理器/file manager, 系统设置/settings), living in `apps/`.

The single most important architectural rule: **the desktop decides WHERE a
window goes and paints its frame; the application owns everything inside the
content rectangle and never touches the frame.** Keep this boundary intact.

Backends are selected at CMake time (`-DXJGUI_BACKEND=x11|stub|auto`):
- `x11`  — real X11 (default when libX11 is found). Full keyboard/mouse/resize.
- `stub` — headless template. Always builds. Implements `create_platform()`
  with no-op/empty events; used to bring up a new port and for `-DXJGUI_BACKEND`
  smoke checks.
- `auto` — x11 if available else stub.

---

## 2. BUILD / RUN

```bash
# X11 backend (what you normally want on a Linux desktop)
cmake -S . -B build_x11 -DXJGUI_BACKEND=x11
cmake --build build_x11 -j"$(nproc)"

# Headless / porting backend
cmake -S . -B build -DXJGUI_BACKEND=stub
cmake --build build -j"$(nproc)"
```

Build options (`CMakeLists.txt`):
- `XJGUI_BUILD_APPS` (ON) — desktop, dock, terminal, texter, file manager.
- `XJGUI_BUILD_EXAMPLES` (ON) — `examples/` hello-world programs.

Produced binaries (in the build dir, under `apps/`):

| Binary | Source | Role |
|--------|--------|------|
| `xdesktopcore` | `apps/desktop/main.cpp` | Full desktop: wallpaper, start menu, WM, dock. Supports `--png FILE` to render one offscreen frame and exit (headless self-test). |
| `xdesktop-dock` | `apps/dock/main.cpp` | Top shortcut bar + bottom dock panel only (`panel_mode`). |
| `xdesktop-terminal` | `apps/terminal/main.cpp` | 终端 (standalone). |
| `xdesktop-texter` | `apps/texter/main.cpp` | 文本编辑器 (standalone). |
| `xdesktop-fmanager` | `apps/filemanager/main.cpp` | 文件资源管理器 (standalone). |
| `xdesktop-settings` | `apps/settings/main.cpp` | 系统设置 (standalone). `--page wallpaper\|display\|sound\|about` opens on a given page. |

Standalone apps accept `--frame` to paint the XJ380 window chrome (title bar
with close button) inside the window — needed when the host WM is undecorated.

**Dependencies:** Python3 (font embedding), ZLIB (PNG read/write), and libX11
for the x11 backend. The bitmap font `fonts/hankaku.bin` is embedded into
`font_data.inc` at build time; TTF fonts (`XJ380F.ttf`, `XJ380C.ttf`) are loaded
at runtime from `resources/` for CJK rendering.

**Headless verify (no display needed):**
```bash
./build_x11/apps/xdesktopcore --png /tmp/desktop.png
# renders the whole desktop with a representative set of apps opened
```

---

## 3. DIRECTORY LAYOUT

```
XJGUI/
├── CMakeLists.txt            # backend selection, core + apps build
├── README.md                 # user-facing overview
├── PORTING.md                # how to implement a new Platform backend
├── include/xjgui/            # PUBLIC API (what apps/ and external code use)
│   ├── pixmap.h              # RGBA8888 drawing surface (draw.cpp impl)
│   ├── event.h               # Event, EventType, KeyCode (X11 keysym numbers)
│   ├── window.h              # Window: owns a Pixmap canvas + Platform surface
│   ├── platform.h            # Platform PAL interface + create_platform()/display_size()
│   ├── desktop.h             # Desktop WM + start menu + dock
│   ├── apps.h                # XApp enum, AppInfo, xapp_default_size(), opener API
│   ├── settings.h            # DesktopSettings (volume/brightness/dock/wallpaper) + persistence
│   ├── font.h / theme.h      # fonts, palette
│   └── ...
├── src/                      # PORTABLE CORE (no OS calls)
│   ├── draw.cpp font.cpp font_ttf.cpp pixmap logic
│   ├── window.cpp            # Window::run/poll/present
│   ├── desktop.cpp           # the WM (window chrome, z-order, drag/resize, dock, menu)
│   ├── app_registry.cpp      # XApp -> AppInfo table + xapp_default_size() + open hint
│   ├── settings.cpp          # ~/.config/xjgui/desktop.conf + wallpaper library
│   ├── image/png*.cpp        # PNG decode/encode (zlib)
│   └── platform/
│       ├── x11/platform_x11.cpp   # THE X11 backend (window lifecycle, focus, titles, resize)
│       └── stub/platform_stub.cpp # headless template backend
├── apps/                     # the desktop shell + 4 bundled apps
│   ├── common/xjgui_app.h    # AppContent callbacks, run_standalone(), register_apps()
│   ├── common/app_shell.cpp  # registry wiring, open_in_desktop(), run_standalone()
│   ├── common/paint.h        # shared paint helpers (box, outline, sw, icon, scrollbar_v)
│   ├── desktop/  dock/  terminal/  texter/  filemanager/  settings/  # one dir per app
│   └── CMakeLists.txt
├── examples/                 # minimal hello-world programs
├── resources/               # icons/ and fonts copied for runtime use
├── fonts/  tools/           # bundled font + embed_font.py
└── tests/ (if present)      # offline render checks
```

---

## 4. KEY FILES / CLASSES (where to look)

### Platform PAL — `include/xjgui/platform.h`, `src/platform/x11/platform_x11.cpp`
The **only** OS boundary. A backend implements 6 virtuals: `create_window`,
`destroy_window`, `present`, `poll_event`, `usleep`, `now_ms`, plus the
`create_platform()` factory and `display_size()`, and may override the
non-pure `wait_event(ms)` (default `usleep(ms)`; X11 waits in `select()` on
`ConnectionNumber(dpy)`). The x11 backend keeps a `static X11Win*` (`m_state`)
for single-window poll_event — see §6.4 about the single-window assumption.

### Window — `src/window.cpp`, `include/xjgui/window.h`
Owns one `Pixmap` canvas + a `Platform` surface. `run(frame, frame_ms)` loops:
drain events (`poll()`), call `frame(*this)`, and `present()` **only if the frame
marked itself dirty** (`mark_dirty()`); otherwise it calls `skip_present()` and
blocks in `wait_event(frame_ms)`. An idle window must not repaint: the desktop
used to re-render 786 k pixels twice per frame at 60 Hz and sat at 28 % CPU
doing nothing. `poll()` sets `running_ = false` on `EventType::Quit`, re-sizes
the canvas on `Resize`, and marks the window dirty for any input event.
**Do not `present()` after the surface is gone** — see §6.2.

### Desktop (the WM) — `src/desktop.cpp`, `include/xjgui/desktop.h`
Manages `DesktopWindow`s (a `content` Pixmap + a `sheet` Pixmap = content +
`XWM_PAD_X`/`XWM_PAD_Y` chrome). Handles drag, resize, minimize, maximize,
cascade, start menu, top bar, dock, desktop icons. `resize_screen(w,h)` is the
live-resolution entry point (§6.5).

### App registry — `src/app_registry.cpp`, `include/xjgui/apps.h`
`xapp_info(app)` returns static `AppInfo` (title/icon/size). `xapp_default_size()`
scales the 1280×768-authored sizes to the real display (§6.4). The desktop
opener is installed via `xapp_set_opener()` in `apps/common/app_shell.cpp`.

### App bundle — `apps/common/xjgui_app.h`, `apps/common/app_shell.cpp`
Each app is reduced to three callbacks: `draw(Pixmap&)`, `key(int,int)`,
`click(int,int,int)` — all in **content-local** coordinates. `run_standalone()`
(`app_shell.cpp`) is the shared host for every `apps/<name>/main.cpp`.

### Texter — `apps/texter/texter.cpp`
Self-contained text editor. **Notable:** it carries its own modal file-open
dialog (§6.6) and an inline save-as prompt, because the framework has no
shared modal-dialog primitive.

---

## 5. THE PORTABLE INPUT / KEY MODEL

`include/xjgui/event.h` defines `KeyCode` reusing **X11 keysym numbers** (e.g.
`KEY_LEFT = 0xFF51`, `KEY_ENTER = 0xFF0D`, `KEY_BACKSPACE = 0xFF08`). This is
intentional so the X11 backend needs zero key translation: `XLookupKeysym`
already returns those values, and printable ASCII maps to itself. The x11
backend forwards `KeyPress` as `EventType::KeyDown` with `e.key = keysym` and
`e.mods` = shift(1)/ctrl(2)/alt(4) from the X event state. **Do not "fix" the
key enum to be sequential — it would break the x11 backend's zero-translation
contract.**

---

## 6. COMMON BUGS / GOTCHAS (deep dive — read before touching these areas)

These are the issues that have actually bitten this codebase. Each is a trap
for the next change.

### 6.1 UTF-8 window titles come out as mojibake
**Symptom:** `xprop` shows `WM_NAME(STRING) = "ç»\302\210ç«¯"` instead of `终端`.
**Root cause:** `XStoreName()` stores the bytes in the host locale (Latin-1),
which mangles UTF-8. Modern WMs read `_NET_WM_NAME` (UTF8_STRING), not `WM_NAME`.
**Fix (in `platform_x11.cpp::create_window`):**
- `Xutf8SetWMProperties(dpy, win, name, name, nullptr, 0, nullptr, nullptr, &class_hint)`
  writes a correct UTF-8 `WM_NAME`.
- Also set `_NET_WM_NAME` explicitly:
  ```cpp
  Atom net_wm_name = XInternAtom(dpy, "_NET_WM_NAME", False);
  Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
  XChangeProperty(dpy, win, net_wm_name, utf8, 8, PropModeReplace,
                  (const unsigned char*)name, (int)strlen(name));
  ```
- Set `WM_CLASS` via `XClassHint{res_name="xjgui", res_class="XJGUI"}` so
  `xdotool search --class xjgui` works.
**Rule:** never use `XStoreName`/`XSetIconName` for UTF-8 titles.

### 6.2 Closing a window segfaults (double-free + BadDrawable)
Two distinct faults, both real:
1. **Double-free in `destroy_window`:** `XCreateImage` allocates its own pixel
   buffer; its destroy callback frees `img->data`. If you also `std::free` it,
   you free the same buffer twice. **Fix:** free `img->data` yourself, then set
   `img->data = nullptr` *before* `XDestroyImage(img)`, so the callback frees a
   null pointer. Apply the same null-out dance in `resize_image()`.
2. **BadDrawable / X_PutImage after teardown:** if `present()` runs after the
   server destroyed the window (or after `XCloseDisplay`), Xlib aborts. **Fix:**
   track a `bool mapped` on `X11Win`; set it `true` on `XMapWindow` and `false`
   on `DestroyNotify`; `present()` early-returns when `!mapped`. Also guard
   `XDestroyWindow` with `if (s->mapped)`.
3. **Xlib aborts the process on protocol errors** (it calls `exit()` by default
   on `BadDrawable`/`BadWindow`). Install a no-op handler:
   `XSetErrorHandler([](Display*, XErrorEvent*){ return 0; })` at window
   creation. This downgrades fatal aborts to harmless no-ops — essential when
   the WM races you on teardown.
4. **Final `present()` in `Window::run()`:** do **not** call `present()` after
   the loop exits; the surface may already be destroyed. `window.cpp::run()`
   returns right after the loop with no final blit.
**Rule:** once `Quit`/`DestroyNotify` fires, stop drawing. Gate every `present`
on `mapped`.

### 6.3 Keyboard input does nothing ("can't input")
**Symptom:** app launches, you click it, typing has no effect.
**Root cause:** the X11 backend never requested keyboard focus. New top-level
windows do **not** automatically receive input focus under focus-stealing-
prevention WMs, and `KeyPress` is only delivered to the focused window. The
kernel's WM gave XJ380 apps focus; a stock X11 app must ask for it.
**Fix (in `create_window`, after `XMapWindow`):**
```cpp
XWMHints wm_hints; memset(&wm_hints, 0, sizeof(wm_hints));
wm_hints.flags = InputHint; wm_hints.input = True;
XSetWMHints(dpy, win, &wm_hints);
XSetInputFocus(dpy, win, RevertToParent, CurrentTime);
```
**Verification:** launch, then `xdotool getwindowfocus` must equal the window
id *without* any click; `xdotool type "abc"` should reach `texter_key`.
**Caveat:** this enables ASCII/keysym input. Full CJK composition (IME/XIM) is
**not** implemented — typing Chinese requires an input method framework the
backend does not yet wire up.

### 6.4 App windows are tiny on a large display; live resize paints into a corner
**Symptom:** windows authored for 1280×768 look postage-stamp-sized on
1920×1080; and after the WM resizes the window, content only fills the top-left.
**Root cause:** `AppInfo::w/h` are literal pixels for the 1280×768 baseline, and
the canvas Pixmap is allocated once at creation — it never grows.
**Fixes:**
- *Initial size:* `xapp_default_size(app, screen_w, screen_h, &w, &h)`
  (`app_registry.cpp`) scales uniformly by `min(screen_w/1280, screen_h/768)`,
  floored at 100% (never shrinks) and clamped to the screen. `open_in_desktop()`
  and `run_standalone()` both call it. Desktop/dock call `display_size()` to
  fill the actual screen (`apps/desktop/main.cpp`, `apps/dock/main.cpp`).
- *Live resize:* the X11 backend must emit `EventType::Resize` on
  `ConfigureNotify`, rebuilding its `XImage` via `resize_image()`; `Window::poll`
  re-allocates `surface_` to the new size; `Desktop::on_event` calls
  `resize_screen()`; `run_standalone` calls its `rebuild()` lambda so the
  offscreen `content`/`sheet` Pixmaps follow. Without all three, the app keeps
  painting at the original size in a bigger window.
**Rule:** any change to window sizing must update (a) `xapp_default_size`,
(b) the `ConfigureNotify`→`Resize` path, (c) the canvas realloc, and
(d) `Desktop::resize_screen` — keep them in sync.

### 6.5 Desktop auto-resolution / live screen change
`platform.h::display_size(w,h)` returns the primary display size without owning
a window. `Desktop::resize_screen(w,h)` reallocates `screen_`, rebuilds the icon
grid, keeps maximized windows full-size, and clamps window positions back on
screen. The desktop listens for `EventType::Resize` in `on_event`. This is how
the desktop "auto-sets" to the display and survives the WM resizing the root.

### 6.6 The texter file dialog (modal pattern + a "." / ".." trap)
`xdesktop-texter` "打开" shows a **modal** file browser rendered by the app
itself (`dlg_open`/`dlg_refresh`/`dlg_enter`/`dlg_up` in `texter.cpp`), because
the framework has no shared dialog primitive. Nav: ↑/↓ select, Enter open file
or `cd` into dir, Backspace parent, Esc cancel, type a letter to jump.
**Gotcha:** `dlg_refresh` reads `opendir()` and **must skip both "." and ".."**.
Skipping only "." left `..` as entry 0 (dirs sort first), so pressing Enter on
the top item navigated *up* instead of opening the file. Always `continue` on
both `.` and `..`. The dialog is modal: `texter_key`/`texter_click` check
`g_dlg.open` first and swallow all input while it is open.

### 6.7 Session settings, and the two different "dock visible" flags
`include/xjgui/settings.h` holds the session preferences (volume, brightness,
dock visibility, wallpaper) in one process-global record persisted to
`~/.config/xjgui/desktop.conf`. Both the shell (start-menu status column,
context menus) and 系统设置 (`apps/settings/`) write through the same
`set_volume` / `set_brightness` / `set_dock_visible` / `set_wallpaper` mutators,
so they can never disagree. **Nothing here touches host hardware**: brightness
is a translucent black sheet composited over the finished frame
(`Desktop::draw_dim_overlay`) and volume is UI state only. That is deliberate —
it keeps the stub backend and the headless `--png` self-test able to exercise
these features.

**The trap:** there are *two* dock flags and they mean different things.
- `Desktop::set_dock_builtin(bool)` — a **binary role** flag: does this process
  draw the dock at all? `xdesktopcore` says no by default (the dock is the
  separate `xdesktop-dock` binary); `set_panel_mode(true)` implies yes. It is
  **not** persisted.
- `xjgui::set_dock_visible(bool)` — the **user preference**, persisted.

`Desktop::dock_visible()` is the AND of the two. Wiring `--dock` to
`set_dock_visible` instead (which an earlier revision did) makes every headless
`xdesktopcore --png` run rewrite the user's config to `dock_visible=0`.

The wallpaper override lives in `theme.cpp` (`g_wallpaper_path`), *not* in
`WindowTheme`, so it survives a `theme_reload()`; `theme_wallpaper_generation()`
is what invalidates the desktop's cached rescaled copy. Any new cache of
`theme().wallpaper` must key off that counter.

`xapp_set_open_hint()` / `xapp_take_open_hint()` is a one-shot channel so a
context menu can ask for a specific settings page ("display", "wallpaper",
"wallpaper-import"); `open_in_desktop()` consumes it and calls
`settings_open()`. Consume it there, not in a draw callback.

### 6.8 `xdesktop-dock` runs but draws nothing (no top bar, no start menu)

Symptom: the dock process is alive and eating CPU, `xwininfo -root -tree` shows
**no** `XJ380 Dock` window at all, and the desktop has no top bar — the start
button is part of the dock, so the start menu is unreachable too.

Cause: `apps/dock/main.cpp` sets `cfg.transparent = true`, so the backend called
`XCreateWindow(..., depth 32, ..., CWBackPixel | CWEventMask | CWColormap)`.
A child whose depth differs from its parent's **must** be given a border pixel —
X has no parent-relative default to inherit — so the request failed with
**BadMatch** (error 8, request 1). The Xlib error handler returns 0 (it may not
throw), so the process did not abort, but the returned window id does not refer
to a window: every later `XPutImage` failed with BadDrawable (3) and was
dropped. "The server refuses ARGB" was never true; the attribute mask was wrong.

Fix, in three parts — all of them needed, none of them optional:

1. `create_window()` passes `CWBorderPixel` with `border_pixel = 0`, then
   `XSync()`s and checks `x11_last_error`, freeing the colormap and retrying as a
   24-bit window if the server truly refuses.
2. If an ARGB window *is* created, its canvas is already **premultiplied** (the
   draw code accumulates straight-alpha over on a transparent black base), so
   `present()` writes it unchanged — that is what X Render wants. A 24-bit
   fallback gets a 1-bit SHAPE mask (bounding + input, so holes are
   click-through) and unpremultiplied colours, because a mask is binary.
3. Ownership of the panel is decided by capability, not by hope: `xdesktopcore`
   checks `platform_has_compositor()` (owner of `_NET_WM_CM_S<screen>`, i.e. a
   real compositing manager — the Composite *extension* is not the signal) and
   `platform_can_transparent()` (probe: create/destroy a 1×1 depth-32 window).
   When either is false it draws the top bar, dock and start menu itself and does
   not spawn the dock at all. That is real alpha, not a fake: `blend_rect` runs
   against the composited `screen_` frame, so the 49 % bar is 49 % over the actual
   wallpaper/windows behind it.

Mask inversion trap (costs an hour if you meet it): in a 1-bit `XPutImage` a set
bit maps to the GC **foreground**, whose default is 0 — without
`XSetForeground(gc, 1)` the mask comes out inverted and the panel keeps only its
holes, i.e. a black screen with bar-shaped windows into the desktop.

Sources: `src/platform/x11/platform_x11.cpp` (`create_window`,
`platform_has_compositor`, `platform_can_transparent`, `apply_shape_mask`,
`present`), `apps/desktop/main.cpp`, `CMakeLists.txt` (`XJGUI_HAVE_SHAPE`).

---

## 7. DEBUGGING RECIPES (on a real X display)

```bash
# Window id(s) for the framework's class:
xdotool search --class xjgui

# Verify the UTF-8 title (must show _NET_WM_NAME(UTF8_STRING) = "终端"):
xprop -id <WID> _NET_WM_NAME WM_NAME WM_CLASS WM_NORMAL_HINTS

# Verify keyboard focus is grabbed on launch:
xdotool getwindowfocus        # should equal the WID right after launch

# Drive an app headlessly and confirm key delivery:
xdotool windowfocus <WID>; xdotool type "abc"
xdotool key --window <WID> ctrl+o        # open the texter file dialog
xdotool key --window <WID> Return        # open selected entry

# Live resize test (no painting-into-corner):
xdotool windowsize <WID> 640 420; xdotool getwindowgeometry --shell <WID>

# Clean-close test (process must exit, no segfault, no "still alive"):
xdotool windowclose <WID>; sleep 0.5; kill -0 <PID> && echo STILL-ALIVE

# Headless full-desktop render (no display required):
./build_x11/apps/xdesktopcore --png /tmp/desktop.png
```

**Reading a crash:** if you see `X Error ... BadWindow/BadDrawable` coming from
*the app*, it is the §6.2 teardown race. If it comes from `xdotool` itself at
test teardown, that is a harmless harness artifact (event sent to an already-
destroyed window) — confirm with the `kill -0` check above.

---

## 8. ANTI-PATTERNS (do NOT do these)

- Do **not** use `XStoreName` for UTF-8 titles (§6.1). Use
  `Xutf8SetWMProperties` + `_NET_WM_NAME`.
- Do **not** `std::free(img->data)` and then `XDestroyImage(img)` without
  nulling `img->data` first (§6.2).
- Do **not** draw to the window after `Quit`/`DestroyNotify`; gate on `mapped`
  and install the no-op `XErrorHandler` (§6.2).
- Do **not** launch a top-level window without `XSetWMHints(input=True)` +
  `XSetInputFocus` (§6.3).
- Do **not** change `KeyCode` to be sequential — it is intentionally X11
  keysym numbers (§5).
- Do **not** size windows with raw `AppInfo::w/h` pixels on large displays
  without going through `xapp_default_size()` (§6.4).
- Do **not** read a directory listing and skip only `"."` in a file dialog
  (§6.6) — skip `".."` too.
- Do **not** let the desktop/app shell reach *inside* an app's content
  rectangle; the app owns its content, the shell owns the frame (§1).
- Do **not** wire a binary's `--dock` role flag to the persisted
  `set_dock_visible()` preference — use `set_dock_builtin()` (§6.7).
- Do **not** cache `theme().wallpaper` without keying off
  `theme_wallpaper_generation()` (§6.7).
- Do **not** put the wallpaper override inside `WindowTheme`; a
  `theme_reload()` would silently discard it (§6.7).
- Keep the Portable Core free of OS/display calls. New system behaviour belongs
  in a `Platform` backend, not in `src/*.cpp`.

---

## 9. TASK MAP (where to make common changes)

| Task | File(s) |
|------|---------|
| Fix window lifecycle / focus / title / resize | `src/platform/x11/platform_x11.cpp` |
| Change the run loop or canvas realloc | `src/window.cpp` |
| Add/adjust a bundled app's behaviour | `apps/<name>/<name>.cpp` |
| Change app default sizes / scaling | `src/app_registry.cpp`, `include/xjgui/apps.h` |
| Change the WM, dock, start menu, icons | `src/desktop.cpp`, `include/xjgui/desktop.h` |
| Change a session preference / its persistence | `include/xjgui/settings.h`, `src/settings.cpp` |
| Change the 系统设置 panel | `apps/settings/settings.cpp` |
| Change the wallpaper pipeline | `src/theme.cpp`, `src/settings.cpp`, `Desktop::draw_wallpaper` |
| Add a new app to the registry/opener | `src/app_registry.cpp`, `apps/common/app_shell.cpp`, `include/xjgui/apps.h` |
| Port to a new OS/display | new `src/platform/<name>/platform_<name>.cpp`, then `PORTING.md` + `CMakeLists.txt` |
| Headless / CI render check | `apps/desktop/main.cpp` (`xdesktopcore --png`) |

---

## 10. CONVENTIONS

- C++17, freestanding-ish but links against the host (X11/zlib). No RTTI/errors
  required by the core.
- Public headers in `include/xjgui/` start with `#pragma once`.
- Bitmap drawing helpers live in `apps/common/paint.h` (`box`, `outline`, `sw`,
  `icon`, `scrollbar_v`); CJK text uses the TTF font loaded by
  `load_desktop_font()`.
- Coordinate systems: desktop/shell coords are screen-global; app `draw`/`click`
  callbacks receive **content-local** coordinates. The standalone runner
  subtracts `XWM_BORDER`/`XWM_TITLE_H` for the framed case.
- Follow the XJ380 visual constants (chrome sizes `XWM_BORDER`, `XWM_TITLE_H`,
  `XWM_BOTTOM_H`, `XWM_PAD_X/Y`) so the port matches the real OS.

## 6.9 og.json — one file for shell behaviour

`src/config.cpp` + `include/xjgui/config.h`. Read before anything renders; the
dock gets the same path forwarded by `spawn_dock()` so both processes agree.

Rules that keep this from rotting:

- **Defaults live in the struct**, not in the file. A missing key must behave
  exactly like the shipped default, so `--write-config` can always be the doc.
- **Never silently ignore a mistake.** Unknown keys, wrong types and out-of-range
  numbers each push a `warnings` line that `main()` prints as `og.json: …`.
  A config that "does nothing" is the worst failure mode there is.
- **Geometry is derived, never literal.** `dock_h()`, `dock_w()`, `top_h()`,
  `dock_icon_top()`, `topbar_x1/x2()` are the only places that know how tall the
  bars are; every hit test and every painter goes through them. Two bugs came
  from literals surviving a resize: the start button's hot area and the start
  menu's vertical origin.
- **`panel.opacity` flows into `dock_glass()`**, which is used by both paths —
  the in-process panel (blended into the already-composited frame) and the ARGB
  dock window (premultiplied canvas, alpha straight through to the compositor).
  One number, two renderers, same result: verified at 0.20 × `#102040` over the
  real background to the exact byte.

The trap that cost a full-screen black rectangle: `platform_can_transparent()`
must require a compositing manager *before* it probes for a depth-32 visual. A
depth-32 window on a bare server is created successfully and then paints solid
black, because nothing consumes its alpha — "the create worked" is not "the alpha
works". `create_window()` checks `platform_has_compositor()` for the same reason.

# XJGUI

A small, **portable, cross-platform GUI framework** for UNIX-like systems, plus
an independent, hosted port/replica of the XJ380 desktop shell. This is not an
official XINGJI Studios component and is not part of the XJ380 kernel.

- **Cross-platform**: runs on multiple UNIX systems via a Platform Abstraction
  Layer. The default backend is **X11** (Linux/BSD); a headless **stub** backend
  builds everywhere. Porting to a new system means implementing **six methods**
  plus one optional event wait — see [PORTING.md](PORTING.md).
- **Idle when idle**: the desktop repaints on input and when the clock's minute
  changes, and blocks in `select()` in between. A full 1024×768 desktop idles at
  ~0.1 % of one core instead of ~28 %.
- **Real alpha, with or without a compositor**: with a compositing manager the
  panel is an ARGB window (depth 32, premultiplied); without one the desktop core
  draws the panel itself, blending against the frame it already composited — so a
  49 %-opaque bar is 49 % over the actual wallpaper and windows, not a solid
  slab.
- **Zero kernel dependency**: pure hosted C++17 (standard library only). The
  directory can be copied into any UNIX tree and built with CMake.
- **Bundled runtime resources**: the bitmap fallback is embedded at build time;
  the full shell loads the shipped XJ380 theme, wallpaper, icons and fonts from
  `resources/` and `fonts/` at runtime, so no external XJ380 installation is
  required.

## Layout

```
XJGUI/
├── CMakeLists.txt          # backend selection (x11 | stub | auto)
├── PORTING.md              # how to port to a new platform (6-method contract + wait_event)
├── include/xjgui/          # public, portable API
│   ├── pixmap.h            # CPU pixel buffer (the drawing surface)
│   ├── draw.h              # 2D primitives (rect/line/blit/text)
│   ├── font.h              # Font interface + BitmapFont + scalable TTFont
│   ├── event.h             # portable input events + key codes
│   ├── widget.h            # Panel / Label + widget tree
│   ├── platform.h          # THE porting boundary (Platform PAL)
│   ├── window.h            # Window + event loop
│   └── desktop.h           # full desktop / window manager
├── src/                    # portable core + per-backend platforms/
│   ├── desktop.cpp         # window manager, top bar, dock, clock, cursor
│   ├── font_ttf.cpp        # TTFont (stb_truetype-backed)
│   └── third_party/stb/     # vendored third-party code (stb_*, public domain)
├── apps/                   # terminal / texter / file manager + session shells
├── resources/              # XJ380 theme, wallpaper, icons, .desktop shortcuts
├── fonts/                  # bundled fonts (no external dependency)
│   ├── hankaku.bin         # 8x16 half-width bitmap font
│   ├── XJ380F.ttf          # OS desktop TrueType font (primary)
│   └── XJ380C.ttf          # OS desktop TrueType font (CJK fallback)
├── tools/embed_font.py     # embeds hankaku.bin as a C array at build time
└── examples/               # hello.cpp, desktop_demo.cpp, xdesktop.cpp
```

## Full desktop

`xjgui::Desktop` is a tiny desktop environment / window manager modeled on the
XJ380 OS desktop: a top shortcut bar (logo + live clock), a bottom dock with
one button per window (click to focus / minimize), draggable / closable /
resizable decorated windows, and a mouse cursor. All text is rendered with the
OS desktop TrueType font (`load_ttf_font("XJ380F.ttf", "XJ380C.ttf")`), so the
typography matches the OS. See `examples/desktop_demo.cpp`.

## Applications

The session bundle implements the terminal, text editor and file manager. The
start menu keeps the other XJ380 entries for parity; selecting one currently
shows `未安装` until a corresponding implementation is added.

## Fonts

Two font backends share one `Font` interface (size-aware):
- `BitmapFont` (default, `default_font()`): bundled 8x16 bitmap, zero deps.
- `TTFont` (`load_ttf_font`): scalable TrueType via vendored stb_truetype.

The desktop uses the TTFont so it renders with the OS's font. `TTFont` treats
the supplied size as XJ380's logical font size and renders at 2x, matching
XJ380's `pixels = size * 2`; the ported UI constants therefore keep their
original pixel proportions. Fonts never touch the Platform PAL, so adding a new
platform requires **no** font changes.

## Build

```sh
cmake -B build .                       # auto-selects x11 if libX11 present
# or force a backend:
cmake -DXJGUI_BACKEND=x11 -B build .
cmake -DXJGUI_BACKEND=stub -B build .  # headless / CI
cmake --build build
./build/examples/hello
./build/examples/desktop_demo
```

## Configuration: `og.json`

The desktop reads one JSON file at start-up:

```
$XJGUI_CONFIG                      # explicit override
$XDG_CONFIG_HOME/openglass/og.json # usually ~/.config/openglass/og.json
```

```sh
xdesktopcore --write-config    # create it, annotated, with every default
xdesktopcore --dump-config     # print what this process is actually using
xdesktopcore --config FILE     # run with another file (the dock inherits it)
```

Every key is optional; a missing file or key keeps the compiled-in default, and a
malformed one is reported with a line number instead of silently doing nothing.
Comments and trailing commas are accepted — the file is meant to be hand-edited.
Runtime toggles (volume, brightness, dock visibility) stay in
`~/.config/xjgui/desktop.conf`, which 系统设置 owns.

| key | default | meaning |
|---|---|---|
| `panel.mode` | `"auto"` | `auto` / `builtin` (core draws the panel) / `external` (always spawn `xdesktop-dock`) |
| `panel.opacity` | `0.49` | alpha of the bars; `0.49` is the kernel's `DOCK_GLASS 0xffffff7d` |
| `panel.color` | `"#ffffff"` | glass colour, alpha comes from `opacity` |
| `panel.dock_height` | `48` | px; the dock's icons keep their overhang |
| `panel.top_height` | `24` | px |
| `panel.dock_width` | `-1` | `-1` = 3/4 of the screen; `0<n<=1` = fraction; `n>1` = px |
| `panel.top_width` | `-1` | same units; `-1` = 5/8, centred |
| `panel.icon_size` / `panel.slot` | `64` / `80` | dock icon size and per-icon pitch |
| `clock.format` | `"%H:%M"` | strftime; `%S`/`%T` repaint once a second automatically |
| `clock.seconds` | `false` | force the per-second heartbeat |
| `startup.core_apps` | `true` | open the file manager + terminal |
| `startup.commands` | `[]` | extra `/bin/sh -c` command lines, run after the core apps |
| `wallpaper` | `""` | absolute or `~/...`; empty keeps the bundled picture |

Measured with the shipped 1024×768 session on Xvfb (no compositor): the panel is
drawn in-process, `(1024,768)` idles at **0.07 %** of a core with the default
`%H:%M` clock and **1.4 %** with `%H:%M:%S`, because a tick then costs one full
frame a second instead of one a minute.

## Quick start

```cpp
#include "xjgui/xjgui.h"
using namespace xjgui;

int main() {
    Window win({480, 320, "demo"});
    win.run([](Window& w) {
        Event e;
        while (w.poll(e)) if (e.type == EventType::Quit) { w.close(); return; }
        fill_rect(w.canvas(), 0, 0, w.width(), w.height(), pack_rgba(30,30,42,255));
        Label l; l.bounds = {20,20,0,0}; l.text = "hi"; l.draw(w.canvas());
    });
}
```

All drawing goes through the portable `Pixmap` + `draw` APIs; the backend only
ever sees the final `Pixmap` in `present()`.

## License

XJGUI is licensed under the **Apache License, Version 2.0** (see `LICENSE`).
It is a derivative work of **OpenXJ380** (Apache-2.0, XINGJI Studios) and
**StardustUI** (MIT, Copyright (c) 2026 XINGJI Studios). All original
copyright, patent, trademark, and attribution notices are preserved in the
`NOTICE` file and in the headers of bundled third-party sources
(e.g. `third_party/stb/stb_image.h`).

The bundled fonts are **not** relicensed under Apache-2.0: `XJ380F.ttf`
(Source Han Sans CN Normal) and `XJ380C.ttf` (Maple Mono NF CN Light) remain
under the SIL Open Font License 1.1. Their copyright notices and the full OFL
text are in `THIRD_PARTY_NOTICES.md`.

The XJGUI derivative in this tree is copyrighted by **Yinyuan34513**, who is
not affiliated with XINGJI Studios / XINGJI Interactive Software, has never
joined it, and is not and has never been a contributor to OpenXJ380 or any
other XINGJI Studios project (and does not appear in any of their contributor
lists). The XINGJI Studios attributions above refer only to the upstream
OpenXJ380/StardustUI works and are retained per their license requirements.

Any derivative work that incorporates XJGUI's original code must be distributed
under the Apache License, Version 2.0, and must retain the `LICENSE` and `NOTICE`
files and the embedded source notices. Bundled fonts remain under the SIL Open
Font License 1.1 as described above.

## Running XJ380 applications

XJ380's `xapi_*` API is implemented on top of this toolkit by
[**libxsk**](https://github.com/Real-GNOS/libxsk) — a separate repository, so an
XJ380 application links `-lxsk` and runs without a source edit. Point the build
at a checkout:

```sh
cmake -S . -B build -DXJGUI_BACKEND=x11 -DXSK_DIR=../libxsk
```

XJGUI itself stays a toolkit: it has no opinion about XJ380's API.

## Mirrors

| Remote | URL |
|---|---|
| GitHub (canonical) | https://github.com/Real-GNOS/OpenGlass |
| Gitee (mirror) | https://gitee.com/yajn-yin/OpenGlass |

`main` is pushed to both; a release is only tagged once the two agree. Push both
with:

```sh
git push origin HEAD:main && git push gitee HEAD:main
```

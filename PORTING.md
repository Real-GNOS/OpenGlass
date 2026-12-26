# Porting XJGUI to a new platform

XJGUI is designed so that the *only* code you write to support a new UNIX-like
system is a **Platform Abstraction Layer (PAL)** backend. The entire GUI core
(`pixmap`, `draw`, `font`, `event`, `widget`, `window`) is portable C++17 and
never calls any OS/display API.

## The porting contract

Implement the `xjgui::Platform` interface (`include/xjgui/platform.h`). Exactly
**six** virtual methods, plus one optional method that already has a default
implementation, plus a `create_platform()` factory:

| Method | What to do |
|--------|------------|
| `create_window(w,h,title)` | Open a top-level window; return an opaque handle (or `nullptr`). Listen for the native "close" gesture and surface it as `EventType::Quit`. |
| `destroy_window(handle)` | Release the native window / free the handle. |
| `present(handle, fb)` | Copy `fb` (an `RGBA8888` `Pixmap`) into the window. This is the **only** place pixel-format conversion happens. |
| `poll_event(e)` | Dequeue the next native input event, translate it to `xjgui::Event`, return `true`. Return `false` when none is pending. |
| `usleep(us)` | Sleep for `us` microseconds. |
| `now_ms()` | Monotonic millisecond clock. |
| `wait_event(ms)` *(optional)* | Block until input arrives or `ms` elapses. Default implementation is `usleep(ms)`; overriding it with a real wait (X11: `select()` on the display fd) is what lets an idle window sleep instead of polling. |

That's it. The portable core does all drawing into a CPU `Pixmap`; your backend
just blits it to the screen.

## Two things the backend must not get wrong

**Idle cost.** The core only calls `present()` for a window that was marked
dirty; everything else blocks in `wait_event()`. If `wait_event()` degenerates
into `usleep()`, an idle desktop still wakes 60 times a second, re-renders
nothing and burns a core. The X11 backend waits on `ConnectionNumber(dpy)`.

**Transparent windows.** `WindowConfig::transparent` asks for a window with an
alpha channel so a panel can float over the desktop. Three separate things have
to be right, and each one on its own makes the panel disappear:

1. **The window request.** A child whose visual depth differs from its parent's
   cannot inherit a border from the parent: X requires `background_pixel` *and*
   `border_pixel` to be given (X protocol, `CreateWindow`). Omitting
   `CWBorderPixel` makes every depth-32 request fail with `BadMatch`, which the
   Xlib error handler (`return 0`, it may not throw) then swallows — the call
   returns a window id that does not exist, `XPutImage` on it fails with
   `BadDrawable` and is dropped, and the panel loops forever drawing into
   nothing. So: pass both pixels, `XSync()`, and check the recorded error.
2. **Someone to composite it.** An ARGB window without a compositing manager is
   a black hole: no server-side blend exists, so the alpha is discarded and the
   window paints as garbage. Detect it honestly by the EWMH selection owner of
   `_NET_WM_CM_S<screen>` (`platform_has_compositor()`), not by the presence of
   the Composite extension — Xorg has shipped that extension since 2004 and
   still runs fine with nothing compositing.
3. **A place for the alpha to go.** If 2 fails, do not try to fake it: draw the
   panel where the composited frame already exists. `xdesktopcore` calls
   `platform_has_compositor() && platform_can_transparent()`, and when either is
   false it draws the top bar/dock/start menu itself (`--dock` mode) instead of
   spawning the ARGB `xdesktop-dock`. That is *not* an approximation: `blend_rect`
   runs against the real `screen_` frame — wallpaper, icons, windows — so a
   49 %-opaque bar is genuinely 49 % over what is behind it, for free, in the
   frame that was going to be uploaded anyway. `platform_can_transparent()`
   probes by creating and destroying a 1×1 depth-32 window, because a server can
   advertise the visual in `XMatchVisualInfo()` and still refuse the create.

If an ARGB panel *is* created (full Xorg + `picom`/`xcompmgr`), the canvas is
already premultiplied — the drawing code accumulates straight-alpha "over" on a
transparent black base — so `present()` writes it out unchanged, which is what
the X Render compositing spec wants. A 24-bit fallback window instead gets a
**1-bit SHAPE mask** (`XShapeCombineMask` on both `ShapeBounding` and
`ShapeInput`, so holes are click-through) plus per-pixel unpremultiplication,
because a mask is binary and the silhouette is all it can keep. That fallback
exists for a panel run on its own (`xdesktop-dock` invoked directly); the
desktop does not rely on it.

## Steps to add a backend

1. Copy `src/platform/stub/platform_stub.cpp` to `src/platform/<your_os>/platform_<your_os>.cpp`.
2. Rename `StubPlatform` to e.g. `MyOsPlatform` and fill in the six methods.
   - For `present()`: read `fb.row(y)` (RGBA bytes `R,G,B,A`) and write to your
     surface in its native format. See `platform_x11.cpp` for the X11 bit
     layout (TrueColor, LSBFirst).
   - For `poll_event()`: map your native key/mouse codes into `xjgui::Event`.
     Reuse `xjgui::KeyCode` values where they match (X11 Keysyms are reused
     intentionally so the X11 backend needs zero key translation).
3. In `CMakeLists.txt`, add a branch:
   ```cmake
   elseif(XJGUI_BACKEND STREQUAL "myos")
       target_sources(xjgui PRIVATE src/platform/myos/platform_myos.cpp)
       # target_include_directories / target_link_libraries for your libs
       target_compile_definitions(xjgui PRIVATE XJGUI_BACKEND_MYOS=1)
   ```
4. Build: `cmake -DXJGUI_BACKEND=myos -B build && cmake --build build`.

The `stub` backend is a working, headless reference implementation of this exact
contract — start from it and you cannot forget a method.

## Why this is "rapid"

- **No core changes**: adding FreeBSD (X11 already works), a KMS/framebuffer
  backend, Wayland, or macOS (Cocoa) touches *only* one new file.
- **No dependency on the rest of XJ380**: the framework is freestanding-hosted
  C++17 (standard library only), so the directory can be copied into any
  UNIX tree and built with CMake.
- **No font dependency for the PAL**: the bitmap font is embedded at build time,
  and the optional TrueType backend uses the vendored stb_truetype (public
  domain) plus the bundled `.ttf` files. Neither touches `platform.h`, so a new
  platform needs **zero** font work.

## Notes for the full desktop

`xjgui::Desktop` (window manager + dock + clock + cursor) is also fully within
the portable core: it only reads `xjgui::Event` and writes the screen `Pixmap`.
Porting the desktop to a new backend is automatic once `Platform` is implemented
-- no desktop-specific code is needed.

# Porting XJGUI to a new platform

XJGUI is designed so that the *only* code you write to support a new UNIX-like
system is a **Platform Abstraction Layer (PAL)** backend. The entire GUI core
(`pixmap`, `draw`, `font`, `event`, `widget`, `window`) is portable C++17 and
never calls any OS/display API.

## The porting contract

Implement the `xjgui::Platform` interface (`include/xjgui/platform.h`). Exactly
**six** virtual methods, plus a `create_platform()` factory:

| Method | What to do |
|--------|------------|
| `create_window(w,h,title)` | Open a top-level window; return an opaque handle (or `nullptr`). Listen for the native "close" gesture and surface it as `EventType::Quit`. |
| `destroy_window(handle)` | Release the native window / free the handle. |
| `present(handle, fb)` | Copy `fb` (an `RGBA8888` `Pixmap`) into the window. This is the **only** place pixel-format conversion happens. |
| `poll_event(e)` | Dequeue the next native input event, translate it to `xjgui::Event`, return `true`. Return `false` when none is pending. |
| `usleep(us)` | Sleep for `us` microseconds. |
| `now_ms()` | Monotonic millisecond clock. |

That's it. The portable core does all drawing into a CPU `Pixmap`; your backend
just blits it to the screen.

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

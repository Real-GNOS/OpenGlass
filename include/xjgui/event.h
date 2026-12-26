// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <cstdint>

namespace xjgui {

enum class EventType {
    None,
    Quit,
    KeyDown,
    KeyUp,
    MouseDown,
    MouseUp,
    MouseMove,
    Resize,
    // Something uncovered part of the window (another window moved away, the
    // pointer overlay slid off it). Redraw; it is not input. Named Damaged
    // because X.h defines `Expose` as a macro.
    Damaged,
};

// Portable input event. The platform backend translates its native event type
// into this neutral shape so the rest of the framework never sees X11/Win/Mac
// specifics. Fields used depend on `type`.
struct Event {
    EventType type = EventType::None;
    int x = 0, y = 0;        // mouse position for Mouse* events
    int button = 0;          // 0=left, 1=middle, 2=right, 3=wheel up, 4=wheel down
    int key = 0;             // portable key code (see KeyCode) for Key*
    int mods = 0;            // bitmask: 1=shift, 2=ctrl, 4=alt
    int width = 0, height = 0;  // new size for Resize
};

// Mouse button ids carried in Event::button. Matches the X11 backend mapping
// (XButtonEvent::button - 1) so no translation is needed there.
enum MouseButton : int {
    kMouseLeft = 0,
    kMouseMiddle = 1,
    kMouseRight = 2,
};

// A small, stable key-code set shared across every backend. ASCII characters
// map to their own value; the symbolic keys intentionally reuse X11 Keysym
// numbers so the X11 backend needs zero translation.
enum KeyCode : int {
    KEY_NONE = 0,
    KEY_ESC = 0xFF1B,
    KEY_ENTER = 0xFF0D,
    KEY_BACKSPACE = 0xFF08,
    KEY_TAB = 0xFF09,
    KEY_HOME = 0xFF50,
    KEY_LEFT = 0xFF51,
    KEY_UP = 0xFF52,
    KEY_RIGHT = 0xFF53,
    KEY_DOWN = 0xFF54,
    KEY_PAGE_UP = 0xFF55,
    KEY_PAGE_DOWN = 0xFF56,
    KEY_END = 0xFF57,
    KEY_INSERT = 0xFF63,
    KEY_DELETE = 0xFFFF,
    KEY_F1 = 0xFFBE,
    KEY_F2 = 0xFFBF,
    KEY_F3 = 0xFFC0,
    KEY_F4 = 0xFFC1,
    KEY_F5 = 0xFFC2,
    KEY_F6 = 0xFFC3,
    KEY_F7 = 0xFFC4,
    KEY_F8 = 0xFFC5,
    KEY_F9 = 0xFFC6,
    KEY_F10 = 0xFFC7,
    KEY_F11 = 0xFFC8,
    KEY_F12 = 0xFFC9,
    KEY_SPACE = ' ',
    KEY_SUPER_L = 0xFFEB,  // "Win" key — the XJ380 start-menu shortcut
    KEY_SUPER_R = 0xFFEC,
};

}  // namespace xjgui

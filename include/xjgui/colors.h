// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"

// Color palette ported from the kernel's include/global_color.h, expressed as
// xjgui RGBA-packed values (byte order R,G,B,A). Used so the replicated desktop
// matches the OS look exactly.
namespace xjgui {

// Convert a kernel color literal (0xRRGGBBAA, as written throughout the XJ380
// sources) into an xjgui packed pixel. Ported UI code should quote the kernel
// constant verbatim and wrap it in kcolor() so the two stay comparable.
inline uint32_t kcolor(uint32_t rrggbbaa) {
    return pack_rgba((uint8_t)(rrggbbaa >> 24), (uint8_t)(rrggbbaa >> 16), (uint8_t)(rrggbbaa >> 8),
                     (uint8_t)rrggbbaa);
}

namespace colors {

inline uint32_t WHITE() { return pack_rgba(255, 255, 255, 255); }
inline uint32_t BLACK() { return pack_rgba(0, 0, 0, 255); }
inline uint32_t XINGJI_BLUE() { return pack_rgba(0x00, 0xa2, 0xe8, 255); }
inline uint32_t XINGJI_YELLOW() { return pack_rgba(0xff, 0xf2, 0x00, 255); }
inline uint32_t WIN_BLUE() { return pack_rgba(0x13, 0x6d, 0xff, 255); }  // Windows11 blue
inline uint32_t GRAY() { return pack_rgba(0xe6, 0xe6, 0xe6, 255); }
inline uint32_t BGRAY() { return pack_rgba(0x7f, 0x7f, 0x7f, 255); }
inline uint32_t PURPLE() { return pack_rgba(0xe6, 0x43, 0xa9, 255); }
inline uint32_t PINK() { return pack_rgba(0xff, 0xae, 0xc9, 255); }
inline uint32_t RED() { return pack_rgba(0xed, 0x1c, 0x24, 255); }
inline uint32_t CHINA_RED() { return pack_rgba(0xff, 0x00, 0x01, 255); }
inline uint32_t GOLD() { return pack_rgba(0xff, 0xc9, 0x0e, 255); }
inline uint32_t GREEN() { return pack_rgba(0x22, 0xb1, 0x4c, 255); }
inline uint32_t LIGHT_GREEN() { return pack_rgba(0xb5, 0x6e, 0x1d, 255); }
inline uint32_t BLUE() { return pack_rgba(0x3f, 0x48, 0xcc, 255); }
inline uint32_t SKY_BLUE() { return pack_rgba(0x99, 0xd9, 0xea, 255); }

// Dock / taskbar color: white at alpha 0x7d (semi-transparent), from DOCK_COL.
inline uint32_t DOCK_COL() { return pack_rgba(255, 255, 255, 125); }
// Wallpaper fallback when no image is available (0x0f4c9aff).
inline uint32_t WALLPAPER_FALLBACK() { return pack_rgba(0x0f, 0x4c, 0x9a, 255); }

}  // namespace colors
}  // namespace xjgui

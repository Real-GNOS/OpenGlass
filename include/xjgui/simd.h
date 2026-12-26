// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <cstdint>

#include "xjgui/pixmap.h"

namespace xjgui {

// Row kernels for the two operations that dominate every frame: alpha-blending
// a solid colour onto a row, and converting the RGBA canvas into the X server's
// 0x00RRGGBB word. Both are dispatched once at start-up to the widest thing the
// CPU actually has (AVX2 -> SSE2 -> scalar); they are bit-identical to the
// scalar code, including the truncating division by 255, so a blend that lands
// on 49 % white still lands on exactly 124/125 of 251, not "about right".
namespace simd {

enum Level { kScalar = 0, kSse2 = 1, kAvx2 = 2 };

// Widest supported level, or the one forced by $XJGUI_SIMD ("scalar" / "sse2" /
// "avx2"). Forcing a narrower level is how the fallbacks get tested.
Level level();
const char* level_name();  // "scalar", "sse2" or "avx2"
const char* cpu_name();    // what the CPU reported, regardless of the override

// dst[i] = src over dst[i], for `w` pixels. `color` is pack_rgba(), i.e. bytes
// are R,G,B,A in memory; the alpha must be 1..254 (0 and 255 are handled by the
// caller, which is a fill or nothing at all).
void blend_solid_row(uint32_t* dst, int w, uint32_t color);

// dst[i] = 0x00RRGGBB from an RGBA byte row (the X server's TrueColor word).
void rgba_to_xrgb_row(uint32_t* dst, const uint8_t* src, int w);

}  // namespace simd
}  // namespace xjgui

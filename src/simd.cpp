// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// SIMD row kernels with runtime dispatch.
//
// Two things cost the desktop nearly all of its frame time: blending a solid
// colour onto a row (glass bars, window chrome, hover highlights) and converting
// the RGBA canvas into the X server's 0x00RRGGBB word before upload. Both are
// embarrassingly parallel over pixels, so both get an AVX2 path, an SSE2 path
// and the original scalar path, chosen once from __builtin_cpu_supports().
//
// Exactness matters here: the scalar code divides by 255 and truncates, and the
// "49 % white over this wallpaper" numbers in the docs are checked to the byte.
// So the vector paths use div255(v) = (v + (v >> 8) + 1) >> 8, which is exact for
// every 16-bit v, not the usual (v*257)>>16 approximation.

#include "xjgui/simd.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#define XJGUI_X86 1
#else
#define XJGUI_X86 0
#endif

namespace xjgui {

namespace simd {
namespace {

Level g_level = kScalar;
bool g_init = false;
char g_cpu[16] = "generic";

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---------------------------------------------------------------- scalar
void blend_scalar(uint32_t* dst, int w, uint32_t color) {
    const int sa = (color >> 24) & 0xFF;
    const int sr = color & 0xFF, sg = (color >> 8) & 0xFF, sb = (color >> 16) & 0xFF;
    const int ia = 255 - sa;
    for (int i = 0; i < w; ++i) {
        const uint32_t d = dst[i];
        const int dr = d & 0xFF, dg = (d >> 8) & 0xFF, db = (d >> 16) & 0xFF;
        const int da = (d >> 24) & 0xFF;
        const unsigned r = (unsigned)(sr * sa + dr * ia) / 255u;
        const unsigned g = (unsigned)(sg * sa + dg * ia) / 255u;
        const unsigned b = (unsigned)(sb * sa + db * ia) / 255u;
        unsigned a = (unsigned)(sa * 255 + da * ia) / 255u;
        if (a > 255) a = 255;
        dst[i] = pack_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a);
    }
}

void xrgb_scalar(uint32_t* dst, const uint8_t* src, int w) {
    for (int i = 0; i < w; ++i) {
        dst[i] = ((uint32_t)src[0] << 16) | ((uint32_t)src[1] << 8) | src[2];
        src += 4;
    }
}

#if XJGUI_X86
// ---------------------------------------------------------------- SSE2
// Four pixels at a time: 16 RGBA bytes expand to 16 16-bit lanes, the blend runs
// in 16-bit, then packs back with a saturating pack.
__attribute__((target("sse2"))) void blend_sse2(uint32_t* dst, int w, uint32_t color) {
    const int sa = (color >> 24) & 0xFF;
    // src vector carries s per channel, with the alpha lane set to 255 so the
    // destination alpha comes out as div255(sa*255 + da*(255-sa)) like the scalar
    // version, not div255(sa*sa + ...).
    // The source colour as bytes (R,G,B,255 repeated). It has to be widened to
    // 16-bit lanes first: set1_epi32(0xFFFFFFFF) is 0xFFFF per 16-bit lane, i.e.
    // 65535, and 65535*sa overflows mullo — that is what turned every green
    // channel down by a few counts in the first version.
    const __m128i s8 = _mm_set1_epi32((int)((color & 0x00FFFFFFu) | 0xFF000000u));
    const __m128i slo_c = _mm_unpacklo_epi8(s8, _mm_setzero_si128());
    const __m128i shi_c = _mm_unpackhi_epi8(s8, _mm_setzero_si128());
    const __m128i a = _mm_set1_epi16((short)sa);
    const __m128i ia = _mm_set1_epi16((short)(255 - sa));
    const __m128i zero = _mm_setzero_si128();
    int i = 0;
    for (; i + 4 <= w; i += 4) {
        const __m128i d8 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + i));
        __m128i lo = _mm_unpacklo_epi8(d8, zero);
        __m128i hi = _mm_unpackhi_epi8(d8, zero);
        // v = s*a + d*(255-a)
        lo = _mm_add_epi16(_mm_mullo_epi16(slo_c, a), _mm_mullo_epi16(lo, ia));
        hi = _mm_add_epi16(_mm_mullo_epi16(shi_c, a), _mm_mullo_epi16(hi, ia));
        // div255: (v + (v>>8) + 1) >> 8, exact for v <= 65535
        lo = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(lo, _mm_srli_epi16(lo, 8)),
                                          _mm_set1_epi16(1)),
                            8);
        hi = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(hi, _mm_srli_epi16(hi, 8)),
                                          _mm_set1_epi16(1)),
                            8);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), _mm_packus_epi16(lo, hi));
    }
    if (i < w) blend_scalar(dst + i, w - i, color);
}

__attribute__((target("ssse3"))) void xrgb_ssse3(uint32_t* dst, const uint8_t* src, int w) {
    // RGBA -> BGR0: byte 0 -> position 2, 1 -> 1, 2 -> 0, alpha dropped.
    const __m128i mask = _mm_setr_epi8(2, 1, 0, -1, 6, 5, 4, -1, 10, 9, 8, -1, 14, 13, 12, -1);
    int i = 0;
    for (; i + 4 <= w; i += 4) {
        const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), _mm_shuffle_epi8(s, mask));
        src += 16;
    }
    if (i < w) xrgb_scalar(dst + i, src, w - i);
}

// ---------------------------------------------------------------- AVX2
// Eight pixels at a time. unpack/pack work inside 128-bit lanes, so the two
// halves are re-merged with a 64-bit permute.
__attribute__((target("avx2"))) void blend_avx2(uint32_t* dst, int w, uint32_t color) {
    const int sa = (color >> 24) & 0xFF;
    const __m256i s8 = _mm256_set1_epi32((int)((color & 0x00FFFFFFu) | 0xFF000000u));
    const __m256i slo_c = _mm256_unpacklo_epi8(s8, _mm256_setzero_si256());
    const __m256i shi_c = _mm256_unpackhi_epi8(s8, _mm256_setzero_si256());
    const __m256i a = _mm256_set1_epi16((short)sa);
    const __m256i ia = _mm256_set1_epi16((short)(255 - sa));
    const __m256i one = _mm256_set1_epi16(1);
    const __m256i zero = _mm256_setzero_si256();
    int i = 0;
    for (; i + 8 <= w; i += 8) {
        const __m256i d8 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        __m256i lo = _mm256_unpacklo_epi8(d8, zero);
        __m256i hi = _mm256_unpackhi_epi8(d8, zero);
        lo = _mm256_add_epi16(_mm256_mullo_epi16(slo_c, a), _mm256_mullo_epi16(lo, ia));
        hi = _mm256_add_epi16(_mm256_mullo_epi16(shi_c, a), _mm256_mullo_epi16(hi, ia));
        lo = _mm256_srli_epi16(_mm256_add_epi16(_mm256_add_epi16(lo, _mm256_srli_epi16(lo, 8)), one), 8);
        hi = _mm256_srli_epi16(_mm256_add_epi16(_mm256_add_epi16(hi, _mm256_srli_epi16(hi, 8)), one), 8);
        // unpacklo/hi split *within* each 128-bit lane, and packus_epi16
        // re-merges inside the same lanes: lane 0 becomes pixels 0..3, lane 1
        // becomes pixels 4..7. No cross-lane permute is needed — adding one
        // scrambles the row into 0,2,1,3.
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_packus_epi16(lo, hi));
    }
    for (; i + 4 <= w; i += 4) blend_sse2(dst + i, 4, color);
    if (i < w) blend_scalar(dst + i, w - i, color);
}

__attribute__((target("avx2"))) void xrgb_avx2(uint32_t* dst, const uint8_t* src, int w) {
    const __m256i mask = _mm256_setr_epi8(2, 1, 0, -1, 6, 5, 4, -1, 10, 9, 8, -1, 14, 13, 12, -1,
                                          2, 1, 0, -1, 6, 5, 4, -1, 10, 9, 8, -1, 14, 13, 12, -1);
    int i = 0;
    for (; i + 8 <= w; i += 8) {
        const __m256i s = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_shuffle_epi8(s, mask));
        src += 32;
    }
    for (; i + 4 <= w; i += 4) xrgb_ssse3(dst + i, src, 4), src += 16;
    if (i < w) xrgb_scalar(dst + i, src, w - i);
}
#endif  // XJGUI_X86

void (*g_blend)(uint32_t*, int, uint32_t) = blend_scalar;
void (*g_xrgb)(uint32_t*, const uint8_t*, int) = xrgb_scalar;

void init() {
    if (g_init) return;
    g_init = true;

#if XJGUI_X86
    const bool has_avx2 = __builtin_cpu_supports("avx2");
    const bool has_sse2 = __builtin_cpu_supports("sse2");
    const bool has_ssse3 = __builtin_cpu_supports("ssse3");
    if (has_avx2) {
        g_level = kAvx2;
        std::snprintf(g_cpu, sizeof(g_cpu), "avx2");
    } else if (has_sse2) {
        g_level = kSse2;
        std::snprintf(g_cpu, sizeof(g_cpu), "sse2");
    } else {
        g_level = kScalar;
        std::snprintf(g_cpu, sizeof(g_cpu), "scalar");
    }
#else
    g_level = kScalar;
    std::snprintf(g_cpu, sizeof(g_cpu), "no-x86-simd");
#endif

    // $XJGUI_SIMD=scalar|sse2|avx2 forces a narrower (or wider, if it is really
    // there) path. This exists so the fallbacks can be exercised and timed on
    // the same machine instead of being taken on faith.
    Level want = g_level;
    if (const char* env = std::getenv("XJGUI_SIMD")) {
        if (std::strcmp(env, "scalar") == 0) want = kScalar;
        else if (std::strcmp(env, "sse2") == 0) want = kSse2;
        else if (std::strcmp(env, "avx2") == 0) want = kAvx2;
    }
    if (want > g_level) want = g_level;  // never promise what the CPU lacks

#if XJGUI_X86
    if (want == kAvx2) {
        g_blend = blend_avx2;
        g_xrgb = xrgb_avx2;
    } else if (want == kSse2) {
        g_blend = blend_sse2;
        // The RGBA->BGR0 shuffle needs SSSE3 (pshufb); SSE2 alone cannot do it,
        // so a strictly-SSE2 CPU keeps the scalar converter.
        g_xrgb = has_ssse3 ? xrgb_ssse3 : xrgb_scalar;
    } else {
        g_blend = blend_scalar;
        g_xrgb = xrgb_scalar;
    }
#else
    (void)want;
    g_blend = blend_scalar;
    g_xrgb = xrgb_scalar;
#endif
    g_level = want;
}

}  // namespace

Level level() {
    init();
    return g_level;
}

const char* level_name() {
    init();
    return g_level == kAvx2 ? "avx2" : g_level == kSse2 ? "sse2" : "scalar";
}

const char* cpu_name() {
    init();
    return g_cpu;
}

void blend_solid_row(uint32_t* dst, int w, uint32_t color) {
    if (w <= 0) return;
    init();
    g_blend(dst, w, color);
}

void rgba_to_xrgb_row(uint32_t* dst, const uint8_t* src, int w) {
    if (w <= 0) return;
    init();
    g_xrgb(dst, src, w);
}

}  // namespace simd
}  // namespace xjgui

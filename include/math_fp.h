// Shared fixed-point math helpers (8.8 subpixels, 16-bit angles, zero runtime division).
#pragma once
#include "gba.h"
#include "sin_lut.h"
#include "world.h"

#define WORLD_FP_BITS   18
#define WORLD_WRAP_MASK ((WORLD_PX << 8) - 1)

_Static_assert((WORLD_PX << 8) == (1 << WORLD_FP_BITS),
               "WORLD_PX << 8 must equal 1 << WORLD_FP_BITS for bit-shift wrapping");

static inline s32 isin(s32 angle) {
    return SIN_LUT[((u32)angle >> 8) & 255u];
}

static inline s32 icos(s32 angle) {
    return SIN_LUT[(((u32)angle >> 8) + 64u) & 255u];
}

static inline s32 wrap_world(s32 v) {
    return v & WORLD_WRAP_MASK;
}

// Finite huge world: positions clamp at edges instead of wrapping.
#define WORLD_PX_SUB ((WORLD_PX << 8))
static inline s32 clamp_world(s32 v) {
    if (v < 0) return 0;
    if (v >= WORLD_PX_SUB) return WORLD_PX_SUB - 1;
    return v;
}

// Branchless wrap of a world-space delta into [-131072, 131071] subpixels.
static inline s32 wrap_delta(s32 d) {
    return (s32)((u32)d << (32 - WORLD_FP_BITS)) >> (32 - WORLD_FP_BITS);
}

// Smoothly approach target by factor num/256 with symmetric rounding and zero deadzone.
static inline s32 approach_fp8(s32 cur, s32 target, s32 num) {
    s32 d = target - cur;
    if (d > 0) return cur + ((d * num + 255) >> 8);
    if (d < 0) return cur + ((d * num) >> 8);
    return cur;
}

// Compute L-infinity normalized velocity (dx, dy) * spd / max(|dx|, |dy|, 256)
// without any runtime division using RECIP_LUT.
static inline void aim_velocity(s32 dx, s32 dy, s32 spd, s16 *vx, s16 *vy) {
    u32 ax = (u32)(dx < 0 ? -dx : dx);
    u32 ay = (u32)(dy < 0 ? -dy : dy);
    u32 m = ax > ay ? ax : ay;
    if (m < 256u) m = 256u;

    int shift = 1;
    if (m >= (256u << 8)) { m >>= 8; shift += 8; }
    if (m >= (256u << 4)) { m >>= 4; shift += 4; }
    if (m >= (256u << 2)) { m >>= 2; shift += 2; }
    if (m >= (256u << 1)) { m >>= 1; shift += 1; }
    m >>= 1; // normalized into [128, 255]

    s32 scale = (spd * (s32)RECIP_LUT[m - 128u]) >> 8;
    int total_shift = shift + 8;
    *vx = (s16)((dx * scale) >> total_shift);
    *vy = (s16)((dy * scale) >> total_shift);
}

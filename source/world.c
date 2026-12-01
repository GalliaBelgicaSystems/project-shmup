#include "world.h"

#ifdef HAVE_WORLD_DATA

void world_init(u32 seed) {
    (void)seed;
    for (int i = 0; i < 64; i++) BG_PAL[i] = WORLD_PAL[i];
    for (int i = 0; i < WORLD_NTILES * 32; i++) VRAM[i] = WORLD_TILES_DATA[i];   // charblock 0
    volatile u16 *map = VRAM + (8 * 0x800) / 2;                                  // screenblock 8
    for (int i = 0; i < WORLD_TILES * WORLD_TILES / 2; i++) map[i] = WORLD_MAP[i];
}

#else  // placeholder terrain

// tile ids = materials: 0 deep, 1 shallow, 2 sand, 3 grass, 4 trees, 5 rock, 6 snow
#define NTILES 7

static const u8 MAT_RGB[NTILES][3] = {  // 8-bit, taken from MAT_TOP in scene.ts
    {36, 104, 180}, {66, 160, 216}, {238, 220, 164}, {96, 178, 52},
    {42, 122, 54},  {146, 140, 134}, {246, 250, 255},
};

static u32 hash(u32 x, u32 y, u32 seed) {
    u32 h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static int lattice(int x, int y, int cells, u32 seed) {
    return hash(x & (cells - 1), y & (cells - 1), seed) & 255;
}
static int smooth(int f) { return (f * f * (768 - 2 * f)) >> 16; }  // f, result: 0..256

// tileable value noise, 0..255; `cell` (power of two) is the lattice spacing in tiles
static int vnoise(int x, int y, int cell, u32 seed) {
    int cells = WORLD_TILES / cell;
    int x0 = x / cell, y0 = y / cell;
    int sx = smooth((x % cell) * 256 / cell);
    int sy = smooth((y % cell) * 256 / cell);
    int a = lattice(x0, y0, cells, seed),     b = lattice(x0 + 1, y0, cells, seed);
    int c = lattice(x0, y0 + 1, cells, seed), d = lattice(x0 + 1, y0 + 1, cells, seed);
    int top = a + (((b - a) * sx) >> 8);
    int bot = c + (((d - c) * sx) >> 8);
    return top + (((bot - top) * sy) >> 8);
}

static u8 tile_at(int x, int y, u32 seed) {
    int h = (4 * vnoise(x, y, 32, seed) + 2 * vnoise(x, y, 16, seed + 1) + vnoise(x, y, 8, seed + 2)) / 7;
    if (h < 100) return 0;
    if (h < 116) return 1;
    if (h < 122) return 2;
    if (h < 150) return 3;
    if (h < 168) return 4;
    if (h < 185) return 5;
    return 6;
}

void world_init(u32 seed) {
    // palette: entries 0..6 are the materials, 8..14 a slightly lighter variant
    for (int m = 0; m < NTILES; m++) {
        int c[3], l[3];
        for (int i = 0; i < 3; i++) {
            c[i] = MAT_RGB[m][i] >> 3;
            l[i] = c[i] + 2 > 31 ? 31 : c[i] + 2;
        }
        BG_PAL[m]     = RGB15(c[0], c[1], c[2]);
        BG_PAL[m + 8] = RGB15(l[0], l[1], l[2]);
    }
    // tiles (8 bpp, 64 bytes): flat colour, one lighter pixel so motion over open sea is visible
    for (int t = 0; t < NTILES; t++) {
        volatile u16 *tile = VRAM + t * 32;
        for (int i = 0; i < 32; i++) tile[i] = (u16)(t | (t << 8));
        tile[31] = (u16)(t | ((t + 8) << 8));
    }
    // map: affine maps use one byte per tile, so write two tiles per 16-bit store
    volatile u16 *map = VRAM + (8 * 0x800) / 2;  // screenblock 8
    for (int y = 0; y < WORLD_TILES; y++)
        for (int x = 0; x < WORLD_TILES; x += 2)
            map[y * (WORLD_TILES / 2) + x / 2] =
                (u16)(tile_at(x, y, seed) | (tile_at(x + 1, y, seed) << 8));
}

#endif

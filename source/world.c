#include "world.h"

#ifdef HAVE_WORLD_DATA

void world_init(u32 seed) {
    (void)seed;
    for (int i = 0; i < 64; i++) BG_PAL[i] = WORLD_PAL[i];
    for (int i = 0; i < WORLD_NTILES * 32; i++) VRAM[i] = WORLD_TILES_DATA[i];   // charblock 0
    volatile u16 *map = VRAM + (8 * 0x800) / 2;                                  // screenblock 8
    for (int i = 0; i < WORLD_TILES * WORLD_TILES / 2; i++) map[i] = WORLD_MAP[i];
}

#else  // Kenney prefab path: curated 3x3 chunks placed on a water field

#include "world_tiles.h"

// logical grid: 64x64 cells of 16px (the affine map stays 128x128 bytes,
// each Kenney tile occupying a 2x2 block of GBA tiles)
#define LCELLS 64
#define SLOT   4                 // prefab slot is 4 cells: 3 tile + 1 water gutter
#define SLOTS  (LCELLS / SLOT)

static u8 field[LCELLS * LCELLS];   // Kenney tile id per logical cell (4 KB)

static u32 hash(u32 x, u32 y, u32 seed) {
    u32 h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static int wrap_cell(int v) { return (v + LCELLS) & (LCELLS - 1); }

// Pick a prefab for slot (sx,sy), or -1 for open water. The coarse hash on
// sx>>2 / sy>>2 makes 4x4-slot regions land-heavy or ocean-heavy, so chunks
// cluster instead of forming a uniform checkerboard.
static int prefab_for(int sx, int sy, u32 seed) {
    if (sx == 8 && sy == 8) return P_FOREST_ISLAND;  // interesting spawn
    int region = (int)(hash((u32)(sx >> 2), (u32)(sy >> 2), seed) & 255);
    if (region < 48) return -1;                       // open-ocean region
    int chance = 130 + (region >> 1);                 // 130..255 out of 256
    if ((int)(hash((u32)sx, (u32)sy, seed + 11u) & 255) >= chance) return -1;

    // mostly local choice, lightly biased by region so types do not band
    int t = (int)(((hash((u32)sx, (u32)sy, seed + 23u) & 255) * 3
                 + (hash((u32)(sx >> 2), (u32)(sy >> 2), seed + 31u) & 255)) / 4);
    if (t < 60)  return P_GRASS_ISLAND;
    if (t < 100) return P_GRASS_ISLAND_M;
    if (t < 130) return P_FOREST_ISLAND;
    if (t < 155) return P_FOREST_ISLAND_M;
    if (t < 180) return P_GRASS_POND;
    if (t < 210) return P_SAND_ISLAND;
    if (t < 230) return P_SAND_ISLAND_M;
    return P_SAND_POND;
}

void world_init(u32 seed) {
    for (int i = 0; i < WORLD_TPAL_N; i++) BG_PAL[i] = WORLD_TPAL[i];
    for (int i = 0; i < WORLD_TSET_NTILES * 32; i++) VRAM[i] = WORLD_TSET[i];  // charblock 0

    // deep water with rare speckles; prefabs overwrite cells as they are stamped
    for (int y = 0; y < LCELLS; y++)
        for (int x = 0; x < LCELLS; x++)
            field[y * LCELLS + x] =
                (hash((u32)x, (u32)y, seed + 3u) & 7) ? T_WATER_0 : T_WATER_1;

    for (int sy = 0; sy < SLOTS; sy++) {
        for (int sx = 0; sx < SLOTS; sx++) {
            int p = prefab_for(sx, sy, seed);
            if (p < 0) continue;
            int ox = sx * SLOT, oy = sy * SLOT;
            for (int py = 0; py < PREFAB_H; py++) {
                for (int px = 0; px < PREFAB_W; px++) {
                    int ty = wrap_cell(oy + py), tx = wrap_cell(ox + px);
                    field[ty * LCELLS + tx] = WORLD_PREFABS[p][py * PREFAB_W + px];
                }
            }
        }
    }

    // affine map: one byte per GBA tile, two logical cells per byte row
    volatile u16 *map = VRAM + (8 * 0x800) / 2;  // screenblock 8
    for (int y = 0; y < LCELLS; y++) {
        for (int x = 0; x < LCELLS; x++) {
            int base = field[y * LCELLS + x] * 4;
            int w0 = (2 * y) * (WORLD_TILES / 2) + x;
            map[w0] = (u16)(base | ((base + 1) << 8));
            map[w0 + WORLD_TILES / 2] = (u16)((base + 2) | ((base + 3) << 8));
        }
    }
}

#endif

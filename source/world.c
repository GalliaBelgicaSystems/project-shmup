#include "world.h"

#ifdef HAVE_WORLD_DATA

void world_init(u32 seed) {
    (void)seed;
    dma3_copy16(BG_PAL, WORLD_PAL, 64);
    dma3_copy16(VRAM, WORLD_TILES_DATA, WORLD_NTILES * 32);              // charblock 0
    volatile u16 *map = VRAM + (8 * 0x800) / 2;                          // screenblock 8
    dma3_copy16(map, WORLD_MAP, WORLD_TILES * WORLD_TILES / 2);
}

int world_cell_is_land(int cx, int cy) {
    // Exported-data path: no material grid; treat tile > deep/shallow as land.
    if ((unsigned)cx >= 64u || (unsigned)cy >= 64u) return 0;
    int tx = cx * 2, ty = cy * 2;
    int idx = ty * WORLD_TILES + tx;
    const volatile u8 *m = (const volatile u8 *)WORLD_MAP;
    u8 t = m[idx];
    return t > 3;
}

#else  // Kenney prefab path: material clusters -> edge-tile coastlines

#include "world_tiles.h"

#define LCELLS 64

// Scratch arrays only used during boot-time world_init(): placed in EWRAM
// so we don't permanently tie up 8 KB of 32 KB fast IWRAM.
static u8 EWRAM_BSS mat[LCELLS * LCELLS];
static u8 EWRAM_BSS field[LCELLS * LCELLS];
static u32 rng_state;

static const u8 grass_pf[] = {
    P_GRASS_ISLAND, P_GRASS_ISLAND_M, P_FOREST_ISLAND, P_FOREST_ISLAND_M
};
static const u8 sand_pf[] = { P_SAND_ISLAND, P_SAND_ISLAND_M };

static inline u32 rnd(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 16;
}

static inline int rndn(u32 n) {
    return (int)((rnd() * n) >> 16);
}

static inline int wrap_cell(int v) {
    return (v + LCELLS) & (LCELLS - 1);
}

// Stamp material, not tiles: overlapping chunks merge naturally with no
// internal foam stripes. Ponds (merge=0) can cut water holes into land.
static void stamp(int p, int x, int y, int merge) {
    for (int py = 0; py < PREFAB_H; py++) {
        int cy = wrap_cell(y + py) * LCELLS;
        for (int px = 0; px < PREFAB_W; px++) {
            int cx = wrap_cell(x + px);
            u8 m = WORLD_PREFAB_MAT[p][py * PREFAB_W + px];
            if (merge && mat[cy + cx] != MAT_WATER && m == MAT_WATER) {
                continue; // preserve existing land
            }
            mat[cy + cx] = m;
        }
    }
}

// Random-walk cluster: produces islets, medium islands, or continents.
static void cluster(int cx, int cy, int n, int sand) {
    int x = cx, y = cy;
    for (int k = 0; k < n; k++) {
        int p;
        if (sand) {
            p = (rndn(4) == 0) ? grass_pf[rndn(4)] : sand_pf[rndn(2)];
        } else {
            p = (rndn(6) == 0) ? sand_pf[rndn(2)] : grass_pf[rndn(4)];
        }
        stamp(p, x, y, 1);
        if ((k & 3) == 3) {
            x = cx;
            y = cy; // prevent long thin snakes
        } else {
            x = wrap_cell(x + rndn(5) - 2);
            y = wrap_cell(y + rndn(5) - 2);
        }
    }
}

// Water-neighbour bitmask: N=1, E=2, S=4, W=8.
static inline int water_mask(int x, int y) {
    int mask = 0;
    if (mat[wrap_cell(y - 1) * LCELLS + x] == MAT_WATER) mask |= 1;
    if (mat[y * LCELLS + wrap_cell(x + 1)] == MAT_WATER) mask |= 2;
    if (mat[wrap_cell(y + 1) * LCELLS + x] == MAT_WATER) mask |= 4;
    if (mat[y * LCELLS + wrap_cell(x - 1)] == MAT_WATER) mask |= 8;
    return mask;
}

static u8 coast_tile(int m, int mask) {
    u8 t = WORLD_EDGE_TILES[m][mask];
    if (t) return t;
    // Exotic peninsulas: degrade to an available single-side edge.
    for (int b = 0; b < 4; b++) {
        if ((mask & (1 << b)) && (t = WORLD_EDGE_TILES[m][1 << b]) != 0) {
            return t;
        }
    }
    return WORLD_EDGE_TILES[m][0]; // interior flat
}

void world_init(u32 seed) {
    dma3_copy16(BG_PAL, WORLD_TPAL, WORLD_TPAL_N);
    dma3_copy16(VRAM, WORLD_TSET, WORLD_TSET_NTILES * 32); // charblock 0

    rng_state = seed * 2654435761u + 0x9e3779b9u;
    dma3_fill32(mat, 0, sizeof(mat) / 4); // MAT_WATER == 0

    // Guaranteed forested spawn area.
    stamp(P_FOREST_ISLAND, 31, 31, 1);
    stamp(P_GRASS_ISLAND_M, 29, 31, 1);
    stamp(P_GRASS_ISLAND, 33, 31, 1);

    // Continents, medium islands, and small islets.
    for (int c = 0; c < 6; c++) {
        cluster(rndn(LCELLS), rndn(LCELLS), 12 + rndn(13), rndn(3) == 0);
    }
    for (int i = 0; i < 30; i++) {
        cluster(rndn(LCELLS), rndn(LCELLS), 3 + rndn(4), rndn(3) == 0);
    }
    for (int i = 0; i < 45; i++) {
        int p = (rndn(3) == 0) ? sand_pf[rndn(2)] : grass_pf[rndn(4)];
        stamp(p, rndn(LCELLS), rndn(LCELLS), 1);
    }
    // Lakes/ponds cut into land (or tiny islets out at sea).
    for (int i = 0; i < 12; i++) {
        stamp(rndn(2) ? P_GRASS_POND : P_SAND_POND,
              rndn(LCELLS), rndn(LCELLS), 0);
    }

    // Finite world: 2-cell deep ocean border so edges read as a boundary.
    for (int i = 0; i < LCELLS; i++) {
        mat[i] = MAT_WATER;
        mat[LCELLS + i] = MAT_WATER;
        mat[(LCELLS - 1) * LCELLS + i] = MAT_WATER;
        mat[(LCELLS - 2) * LCELLS + i] = MAT_WATER;
        mat[i * LCELLS] = MAT_WATER;
        mat[i * LCELLS + 1] = MAT_WATER;
        mat[i * LCELLS + LCELLS - 1] = MAT_WATER;
        mat[i * LCELLS + LCELLS - 2] = MAT_WATER;
    }

    // Resolve materials to tiles: coasts from prefab-derived edge table,
    // water cells lightened next to land.
    for (int y = 0; y < LCELLS; y++) {
        for (int x = 0; x < LCELLS; x++) {
            int i = y * LCELLS + x;
            int m = mat[i];
            if (m == MAT_WATER) {
                field[i] = water_mask(x, y)
                    ? ((rnd() & 1u) ? T_SHALLOW_WATER_0 : T_SHALLOW_WATER_1)
                    : ((rnd() & 1u) ? T_WATER_0 : T_WATER_1);
            } else {
                field[i] = coast_tile(m, water_mask(x, y));
                if (m == MAT_FOREST && field[i] == T_TREE_0 && rndn(3) != 0) {
                    field[i] = T_GRASS_FLAT; // scattered trees, not solid blocks
                }
            }
        }
    }

    // Affine map: 1 byte per 8x8 GBA tile, 2 logical 16x16 cells per halfword row.
    volatile u16 *map = VRAM + (8 * 0x800) / 2; // screenblock 8
    for (int y = 0; y < LCELLS; y++) {
        int row = (2 * y) * (WORLD_TILES / 2);
        for (int x = 0; x < LCELLS; x++) {
            int base = field[y * LCELLS + x] * 4;
            int w0 = row + x;
            map[w0] = (u16)(base | ((base + 1) << 8));
            map[w0 + WORLD_TILES / 2] = (u16)((base + 2) | ((base + 3) << 8));
        }
    }
}

int world_cell_is_land(int cx, int cy) {
    if ((unsigned)cx >= (unsigned)LCELLS || (unsigned)cy >= (unsigned)LCELLS) return 0;
    return mat[cy * LCELLS + cx] != MAT_WATER;
}

#endif

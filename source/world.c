#include "world.h"

#ifdef HAVE_WORLD_DATA

void world_init(u32 seed) {
    (void)seed;
    for (int i = 0; i < 64; i++) BG_PAL[i] = WORLD_PAL[i];
    for (int i = 0; i < WORLD_NTILES * 32; i++) VRAM[i] = WORLD_TILES_DATA[i];   // charblock 0
    volatile u16 *map = VRAM + (8 * 0x800) / 2;                                  // screenblock 8
    for (int i = 0; i < WORLD_TILES * WORLD_TILES / 2; i++) map[i] = WORLD_MAP[i];
}

#else  // Kenney prefab path: material clusters -> edge-tile coastlines

#include "world_tiles.h"

#define LCELLS 64

static u8 mat[LCELLS * LCELLS];     // material per logical cell (4 KB)
static u8 field[LCELLS * LCELLS];   // resolved Kenney tile id per cell (4 KB)
static u32 rng_state;

static const u8 grass_pf[] = {
    P_GRASS_ISLAND, P_GRASS_ISLAND_M, P_FOREST_ISLAND, P_FOREST_ISLAND_M
};
static const u8 sand_pf[] = { P_SAND_ISLAND, P_SAND_ISLAND_M };

static u32 rnd(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 16;
}
static int rndn(int n) { return (int)(rnd() % (u32)n); }

static int wrap_cell(int v) { return (v + LCELLS) & (LCELLS - 1); }

// Stamp material, not tiles: overlapping chunks then merge naturally, with
// no foam stripes inside the landmass. Ponds (merge=0) can cut water holes.
static void stamp(int p, int x, int y, int merge) {
    for (int py = 0; py < PREFAB_H; py++) {
        for (int px = 0; px < PREFAB_W; px++) {
            int cy = wrap_cell(y + py), cx = wrap_cell(x + px);
            u8 m = WORLD_PREFAB_MAT[p][py * PREFAB_W + px];
            if (merge && mat[cy * LCELLS + cx] != MAT_WATER && m == MAT_WATER)
                continue;                       // keep existing land
            mat[cy * LCELLS + cx] = m;
        }
    }
}

// Random-walk cluster: one call is an islet, a medium island or a continent.
static void cluster(int cx, int cy, int n, int sand) {
    int x = cx, y = cy;
    for (int k = 0; k < n; k++) {
        int p;
        if (sand)
            p = (rndn(4) == 0) ? grass_pf[rndn(4)] : sand_pf[rndn(2)];
        else
            p = (rndn(6) == 0) ? sand_pf[rndn(2)] : grass_pf[rndn(4)];
        stamp(p, x, y, 1);
        if ((k & 3) == 3) {
            x = cx; y = cy;             // prevent long thin snakes
        } else {
            x = wrap_cell(x + rndn(5) - 2);
            y = wrap_cell(y + rndn(5) - 2);
        }
    }
}

// water-neighbour mask: N=1, E=2, S=4, W=8
static int water_mask(int x, int y) {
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
    // exotic peninsulas: degrade to a available single-side edge
    for (int b = 0; b < 4; b++)
        if ((mask & (1 << b)) && (t = WORLD_EDGE_TILES[m][1 << b]) != 0)
            return t;
    return WORLD_EDGE_TILES[m][0];   // interior flat
}

void world_init(u32 seed) {
    for (int i = 0; i < WORLD_TPAL_N; i++) BG_PAL[i] = WORLD_TPAL[i];
    for (int i = 0; i < WORLD_TSET_NTILES * 32; i++) VRAM[i] = WORLD_TSET[i];  // charblock 0

    rng_state = seed * 2654435761u + 0x9e3779b9u;
    for (int i = 0; i < LCELLS * LCELLS; i++) mat[i] = MAT_WATER;

    // guaranteed forested spawn area
    stamp(P_FOREST_ISLAND, 31, 31, 1);
    stamp(P_GRASS_ISLAND_M, 29, 31, 1);
    stamp(P_GRASS_ISLAND, 33, 31, 1);

    // continents (large mixed clusters), medium islands, small islets
    for (int c = 0; c < 6; c++)
        cluster(rndn(LCELLS), rndn(LCELLS), 12 + rndn(13), rndn(3) == 0);
    for (int i = 0; i < 30; i++)
        cluster(rndn(LCELLS), rndn(LCELLS), 3 + rndn(4), rndn(3) == 0);
    for (int i = 0; i < 45; i++) {
        int p = rndn(3) == 0 ? sand_pf[rndn(2)] : grass_pf[rndn(4)];
        stamp(p, rndn(LCELLS), rndn(LCELLS), 1);
    }
    // lakes/ponds cut into land (or become tiny islets out at sea)
    for (int i = 0; i < 12; i++)
        stamp(rndn(2) ? P_GRASS_POND : P_SAND_POND,
              rndn(LCELLS), rndn(LCELLS), 0);

    // resolve materials to tiles: coasts from the prefab-derived edge table,
    // water cells lightened next to land
    for (int y = 0; y < LCELLS; y++) {
        for (int x = 0; x < LCELLS; x++) {
            int i = y * LCELLS + x;
            int m = mat[i];
            if (m == MAT_WATER) {
                field[i] = water_mask(x, y)
                    ? ((rnd() & 1) ? T_SHALLOW_WATER_0 : T_SHALLOW_WATER_1)
                    : ((rnd() & 1) ? T_WATER_0 : T_WATER_1);
            } else {
                field[i] = coast_tile(m, water_mask(x, y));
                if (m == MAT_FOREST && field[i] == T_TREE_0 && (rnd() % 3))
                    field[i] = T_GRASS_FLAT;   // scattered trees, not solid blocks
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

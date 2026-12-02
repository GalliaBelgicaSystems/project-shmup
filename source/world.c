#include "world.h"

// Hand-authored archipelago: 12 guaranteed islands (center cell, radius,
// inner radius) far from the starter island at world centre (3072,3072).
// Shared by the Kenney-path terrain hook below and the identity API at EOF.
typedef struct { int cx, cy, r, ri; } AtollDef;
static const AtollDef ATOLLS[ATOLL_COUNT] = {
    {  700,  800, 44, 20 }, { 1400, 2400, 52, 24 },
    { 2500,  700, 38, 16 }, { 3600, 1500, 56, 26 },
    { 1200, 4200, 48, 22 }, { 2800, 4800, 40, 18 },
    { 4200, 3300, 60, 28 }, { 5100, 1800, 44, 20 },
    { 1800, 5200, 52, 24 }, { 4700, 5200, 40, 18 },
    { 5400, 4200, 48, 22 }, {  900, 1800, 36, 16 },
};

static const char *const ATOLL_NAMES[ATOLL_COUNT] = {
    "GULL REST", "SALT CROWN", "EMBER KEYS", "PALE SOUND",
    "IRON SHOALS", "MIST RANKS", "HOLLOW BAY", "FAR LIGHT",
    "CORAL GATE", "WHITE WAKE", "BLACK REEF", "DUNE MARK",
};

static const char *const REGION_NAMES[REGION_COUNT] = {
    "WEST GYRE", "NORTH SWELL", "EAST GYRE",
    "GREEN VEIL", "FREE HARBOR", "RED REACH",
    "SOUTH SWELL", "AZURE CHAIN", "STILL EYE",
};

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

void world_update_window(s32 px, s32 py) {
    (void)px;
    (void)py;
}

void world_window_origin(s32 *ox, s32 *oy) {
    *ox = 0;
    *oy = 0;
}

#else  // Kenney prefab path: material clusters -> edge-tile coastlines

#include "world_tiles.h"

#define VIEW_CELLS 64
#define WCACHE     (VIEW_CELLS + 2) // window + 1-cell halo for coast lookups

// Nothing is stored: every cell material is a deterministic hash of (x, y).
// Only a 66x66 material cache for the live window sits in EWRAM.
static u32 gen_seed;
static u8 EWRAM_BSS wmat[WCACHE * WCACHE];

// Sliding 64x64-cell VRAM window over the WORLD_CELLS grid.
static int win_cx = -1;
static int win_cy = -1;

// Fast integer hash of cell coords + seed (mults + xor-shift, no division).
static inline u32 cell_hash(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + gen_seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return h;
}

// Single-octave value noise, lattice every 16 cells, output 0..255.
// All integer: bilinear weights in 0..240, shifts only, no division.
static inline int vnoise(int x, int y) {
    int lx = x >> 4;
    int ly = y >> 4;
    int fx = (x & 15) << 4;
    int fy = (y & 15) << 4;
    int a = (int)(cell_hash(lx, ly) >> 24);
    int b = (int)(cell_hash(lx + 1, ly) >> 24);
    int c = (int)(cell_hash(lx, ly + 1) >> 24);
    int d = (int)(cell_hash(lx + 1, ly + 1) >> 24);
    int ab = a + (((b - a) * fx) >> 8);
    int cd = c + (((d - c) * fx) >> 8);
    return ab + (((cd - ab) * fy) >> 8);
}

#define MAT_AT(x, y) world_material((x), (y))

static inline u8 world_material(int x, int y) {
    // 3-cell deep ocean border: the finite edge reads as open sea.
    if (x < 3 || y < 3 || x >= WORLD_CELLS - 3 || y >= WORLD_CELLS - 3) {
        return MAT_WATER;
    }        // Guaranteed forested spawn island at world centre (r = 10 cells).
        {
            int dx = x - WORLD_CELLS / 2;
            int dy = y - WORLD_CELLS / 2;
            if (dx * dx + dy * dy < 100) {
                return ((dx * dx + dy * dy) < 16) ? MAT_FOREST : MAT_GRASS;
            }
        }
        // Authored atolls: forested/grass inner island with a sand ring.
        // (Ocean border above already forced water; atolls never touch it.)
        for (int ai = 0; ai < ATOLL_COUNT; ai++) {
            int ar = ATOLLS[ai].r;
            int dx = x - ATOLLS[ai].cx;
            if (dx > ar || dx < -ar) continue;
            int dy = y - ATOLLS[ai].cy;
            if (dy > ar || dy < -ar) continue;
            int q = dx * dx + dy * dy;
            if (q >= ar * ar) continue;
            int ri = ATOLLS[ai].ri;
            if (q < ri * ri) return vnoise(x, y) > 128 ? MAT_FOREST : MAT_GRASS;
            return MAT_SAND;
        }
    int n = vnoise(x, y);
    if (n < 160) return MAT_WATER;   // ~62% ocean
    if (n < 170) return MAT_SAND;    // thin beaches
    if ((cell_hash(x >> 1, y >> 1) >> 24) > 168) return MAT_FOREST;
    return MAT_GRASS;
}

// Water-neighbour bitmask over the live cache: N=1, E=2, S=4, W=8.
// (wx, wy) are cache coords 1..64; halo ring holds the neighbours.
static inline int water_mask_cache(int wx, int wy) {
    int mask = 0;
    if (wmat[(wy - 1) * WCACHE + wx] == MAT_WATER) mask |= 1;
    if (wmat[wy * WCACHE + wx + 1] == MAT_WATER) mask |= 2;
    if (wmat[(wy + 1) * WCACHE + wx] == MAT_WATER) mask |= 4;
    if (wmat[wy * WCACHE + wx - 1] == MAT_WATER) mask |= 8;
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
    gen_seed = seed ? seed : 0x9e3779b9u;
    win_cx = -1; // force full material resolve on first world_update_window()
    win_cy = -1;

    // Nothing to precompute: materials hash from (x, y) on demand.
    // The first world_update_window() call resolves + copies the window.
    (void)seed;
}

// Resolve one cache cell to its coast/interior tile, reading neighbours
// from the wmat cache (cache coords include the 1-cell halo).
static inline u8 resolve_cache_cell(int wx, int wy, int cell_x, int cell_y) {
    int m = wmat[wy * WCACHE + wx];
    if (m == MAT_WATER) {
        // Shallow next to land? Reuse hash LSB instead of rnd() (deterministic).
        return water_mask_cache(wx, wy)
            ? (((cell_hash(cell_x, cell_y) & 1u)) ? T_SHALLOW_WATER_0 : T_SHALLOW_WATER_1)
            : (((cell_hash(cell_y, cell_x) & 1u)) ? T_WATER_0 : T_WATER_1);
    }
    u8 t = coast_tile((u8)m, water_mask_cache(wx, wy));
    if (m == MAT_FOREST && t == T_TREE_0 &&
        ((cell_hash(cell_x + 7, cell_y + 3) & 3u) != 0)) {
        t = T_GRASS_FLAT; // scattered trees, not solid blocks
    }
    return t;
}

static inline void write_vram_cell(int vx, int vy, u8 tile) {
    volatile u16 *map = VRAM + (8 * 0x800) / 2; // screenblock 8
    int base = (int)tile * 4;
    int w0 = (2 * vy) * (WORLD_TILES / 2) + vx;
    map[w0] = (u16)(base | ((base + 1) << 8));
    map[w0 + WORLD_TILES / 2] = (u16)((base + 2) | ((base + 3) << 8));
}

// Fill wmat cache rect [cx0,cx1) x [cy0,cy1) (cache coords) from the hash.
static void fill_materials(int cx0, int cy0, int cx1, int cy1) {
    for (int cy = cy0; cy < cy1; cy++) {
        int cell_y = win_cy + cy - 1;
        for (int cx = cx0; cx < cx1; cx++) {
            wmat[cy * WCACHE + cx] = world_material(win_cx + cx - 1, cell_y);
        }
    }
}

// Resolve + write VRAM rect [vx0,vx1) x [vy0,vy1) (window coords).
static void write_tiles(int vx0, int vy0, int vx1, int vy1) {
    for (int vy = vy0; vy < vy1; vy++) {
        for (int vx = vx0; vx < vx1; vx++) {
            int cell_x = win_cx + vx;
            int cell_y = win_cy + vy;
            u8 t = resolve_cache_cell(vx + 1, vy + 1, cell_x, cell_y);
            write_vram_cell(vx, vy, t);
        }
    }
}

static void copy_window_full(void) {
    fill_materials(0, 0, WCACHE, WCACHE);
    write_tiles(0, 0, VIEW_CELLS, VIEW_CELLS);
}

void world_update_window(s32 px, s32 py) {
    // Player cell, desired window centred on it, clamped to the grid.
    int pcx = (int)(px >> 12); // world px (8.8) -> 16px cells
    int pcy = (int)(py >> 12);
    if (pcx < 0) pcx = 0; else if (pcx >= WORLD_CELLS) pcx = WORLD_CELLS - 1;
    if (pcy < 0) pcy = 0; else if (pcy >= WORLD_CELLS) pcy = WORLD_CELLS - 1;
    int nx = pcx - (VIEW_CELLS / 2);
    int ny = pcy - (VIEW_CELLS / 2);
    if (nx < 0) nx = 0; else if (nx > WORLD_CELLS - VIEW_CELLS) nx = WORLD_CELLS - VIEW_CELLS;
    if (ny < 0) ny = 0; else if (ny > WORLD_CELLS - VIEW_CELLS) ny = WORLD_CELLS - VIEW_CELLS;
    if (win_cx < 0) {
        win_cx = nx;
        win_cy = ny;
        copy_window_full();
        return;
    }
    int dx = nx - win_cx;
    int dy = ny - win_cy;
    // Hysteresis: only re-copy when >8 cells off-centre.
    if (dx <= 8 && dx >= -8 && dy <= 8 && dy >= -8) return;
    if (dx >= VIEW_CELLS || dx <= -VIEW_CELLS ||
        dy >= VIEW_CELLS || dy <= -VIEW_CELLS) {
        win_cx = nx;
        win_cy = ny;
        copy_window_full();
        return;
    }
    // Shift the material cache, recompute only newly exposed strips.
    if (dy != 0) {
        if (dy > 0) {
            for (int r = 0; r < WCACHE - dy; r++) {
                for (int c = 0; c < WCACHE; c++) wmat[r * WCACHE + c] = wmat[(r + dy) * WCACHE + c];
            }
        } else {
            for (int r = WCACHE - 1; r >= -dy; r--) {
                for (int c = 0; c < WCACHE; c++) wmat[r * WCACHE + c] = wmat[(r + dy) * WCACHE + c];
            }
        }
    }
    if (dx != 0) {
        for (int r = 0; r < WCACHE; r++) {
            if (dx > 0) {
                for (int c = 0; c < WCACHE - dx; c++) wmat[r * WCACHE + c] = wmat[r * WCACHE + c + dx];
            } else {
                for (int c = WCACHE - 1; c >= -dx; c--) wmat[r * WCACHE + c] = wmat[r * WCACHE + c + dx];
            }
        }
    }
    win_cx = nx;
    win_cy = ny;
    // Newly exposed cache strips (halo included): recompute materials.
    if (dy > 0)      fill_materials(0, WCACHE - dy, WCACHE, WCACHE);
    else if (dy < 0) fill_materials(0, 0, WCACHE, -dy);
    if (dx > 0)      fill_materials(WCACHE - dx, 0, WCACHE, WCACHE);
    else if (dx < 0) fill_materials(0, 0, -dx, WCACHE);
    // Shift VRAM rows/cols to match, then write newly exposed tile strips.
    {
        volatile u16 *map = VRAM + (8 * 0x800) / 2;
        if (dy != 0) {
            int dr = 2 * dy; // halfword-rows per cell row
            if (dy > 0) {
                for (int r = 0; r < 128 - dr; r++) {
                    for (int c = 0; c < 64; c++) map[r * 64 + c] = map[(r + dr) * 64 + c];
                }
            } else {
                for (int r = 127; r >= -dr; r--) {
                    for (int c = 0; c < 64; c++) map[r * 64 + c] = map[(r + dr) * 64 + c];
                }
            }
        }
        if (dx != 0) {
            for (int r = 0; r < 128; r++) {
                if (dx > 0) {
                    for (int c = 0; c < 64 - dx; c++) map[r * 64 + c] = map[r * 64 + c + dx];
                } else {
                    for (int c = 63; c >= -dx; c--) map[r * 64 + c] = map[r * 64 + c + dx];
                }
            }
        }
    }
    if (dy > 0)      write_tiles(0, VIEW_CELLS - dy, VIEW_CELLS, VIEW_CELLS);
    else if (dy < 0) write_tiles(0, 0, VIEW_CELLS, -dy);
    if (dx > 0)      write_tiles(VIEW_CELLS - dx, 0, VIEW_CELLS, VIEW_CELLS);
    else if (dx < 0) write_tiles(0, 0, -dx, VIEW_CELLS);
}

void world_window_origin(s32 *ox, s32 *oy) {
    int cx = win_cx < 0 ? 0 : win_cx;
    int cy = win_cy < 0 ? 0 : win_cy;
    *ox = (s32)(cx << 12); // cells -> 8.8 subpixels (16px * 256)
    *oy = (s32)(cy << 12);
}

int world_cell_is_land(int cx, int cy) {
    if (cx < 0 || cy < 0 || cx >= WORLD_CELLS || cy >= WORLD_CELLS) return 0;
    return world_material(cx, cy) != MAT_WATER;
}

#endif

// Territory owner: pure hash of the 1024-cell block, shared by both world
// paths (geography identity is seed-independent). Center block neutral.
int world_territory_owner(int cx, int cy) {
    if (cx < 0 || cy < 0 || cx >= WORLD_CELLS || cy >= WORLD_CELLS) return FACTION_NEUTRAL;
    int bx = cx >> 10;
    int by = cy >> 10;
    if (bx == 3 && by == 3) return FACTION_NEUTRAL; // starter ground
    u32 h = (u32)(bx * 73 + 11) * 374761393u + (u32)(by * 149 + 7) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (int)((h >> 8) & 3u);
}

int world_region_id(int cx, int cy) {
    if (cx < 0 || cy < 0 || cx >= WORLD_CELLS || cy >= WORLD_CELLS) return 4;
    return (cx >> 11) + 3 * (cy >> 11);
}

const char *world_region_name(int id) {
    if (id < 0 || id >= REGION_COUNT) return "OPEN SEA";
    return REGION_NAMES[id];
}

int world_region_threat(int cx, int cy) {
    int o = world_territory_owner(cx, cy);
    if (o == FACTION_RED) return 2;
    if (o == FACTION_NEUTRAL) return 0;
    return 1;
}

int world_atoll_at(int cx, int cy) {
    for (int ai = 0; ai < ATOLL_COUNT; ai++) {
        int ar = ATOLLS[ai].r;
        int dx = cx - ATOLLS[ai].cx;
        if (dx > ar || dx < -ar) continue;
        int dy = cy - ATOLLS[ai].cy;
        if (dy > ar || dy < -ar) continue;
        if (dx * dx + dy * dy < ar * ar) return ai;
    }
    return -1;
}

const char *world_atoll_name(int i) {
    if (i < 0 || i >= ATOLL_COUNT) return "OPEN SEA";
    return ATOLL_NAMES[i];
}

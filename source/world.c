#include "world.h"

#ifdef HAVE_WORLD_DATA

void world_init(u32 seed) {
    (void)seed;
    for (int i = 0; i < 64; i++) BG_PAL[i] = WORLD_PAL[i];
    for (int i = 0; i < WORLD_NTILES * 32; i++) VRAM[i] = WORLD_TILES_DATA[i];   // charblock 0
    volatile u16 *map = VRAM + (8 * 0x800) / 2;                                  // screenblock 8
    for (int i = 0; i < WORLD_TILES * WORLD_TILES / 2; i++) map[i] = WORLD_MAP[i];
}

#else  // Kenney procedural path: tileset + palette generated, map from noise

#include "world_tiles.h"

// logical autotile grid: 64x64 cells of 16px (map stays 128x128 bytes,
// each Kenney tile occupying a 2x2 block of GBA tiles)
#define LCELLS 64

// materials (snow dropped: no snow in the Kenney set, rock takes its share)
#define M_DEEP 0
#define M_SHALLOW 1
#define M_SAND 2
#define M_GRASS 3
#define M_TREES 4
#define M_ROCK 5

static u32 hash(u32 x, u32 y, u32 seed) {
    u32 h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static int lattice(int x, int y, int cells, u32 seed) {
    return hash(x & (cells - 1), y & (cells - 1), seed) & 255;
}
static int smooth(int f) { return (f * f * (768 - 2 * f)) >> 16; }  // f, result: 0..256

// tileable value noise, 0..255; `cell` (power of two) is the lattice spacing in logical cells
static int vnoise(int x, int y, int cell, u32 seed) {
    int cells = LCELLS / cell;
    int x0 = x / cell, y0 = y / cell;
    int sx = smooth((x % cell) * 256 / cell);
    int sy = smooth((y % cell) * 256 / cell);
    int a = lattice(x0, y0, cells, seed),     b = lattice(x0 + 1, y0, cells, seed);
    int c = lattice(x0, y0 + 1, cells, seed), d = lattice(x0 + 1, y0 + 1, cells, seed);
    int top = a + (((b - a) * sx) >> 8);
    int bot = c + (((d - c) * sx) >> 8);
    return top + (((bot - top) * sy) >> 8);
}

static u8 field[LCELLS * LCELLS];

static u8 tile_at(int x, int y, u32 seed) {
    // features at 256/128/64 px, same as before (cells are 16px now)
    int h = (4 * vnoise(x, y, 16, seed) + 2 * vnoise(x, y, 8, seed + 1) + vnoise(x, y, 4, seed + 2)) / 7;
    if (h < 96) return M_DEEP;
    if (h < 114) return M_SHALLOW;
    if (h < 130) return M_SAND;
    if (h < 172) return M_GRASS;
    if (h < 192) return M_TREES;
    return M_ROCK;
}

// trees render as tree art on grass, so neighbours see grass through them
static int eff(int m) { return m == M_TREES ? M_GRASS : m; }

static int at(int x, int y) {
    return field[((y + LCELLS) & (LCELLS - 1)) * LCELLS + ((x + LCELLS) & (LCELLS - 1))];
}

// pick a Kenney tile for logical cell (x, y). Borders are drawn by the
// cell itself as neighbour intrusions; each terrain only rims toward
// lower-priority neighbours, so shared edges never double-draw:
//   water -> sand, sand -> grass, dirt -> grass; grass/trees draw no rims
// mask bits: N=1, E=2, S=4, W=8. Multi-side masks fall back to the first
// straight edge (checkerboard noise is rare; regions are blobby).
static int pick(int x, int y) {
    int m = at(x, y);
    if (m == M_TREES)
        return ((x * 5 + y * 11) & 1) ? T_TREE_0 : T_TREE_1;
    if (m == M_GRASS)
        return ((x * 5 + y * 11) & 1) ? T_GRASS_0 : T_GRASS_1;
    int nn = eff(at(x, y - 1)), ne = eff(at(x + 1, y));
    int ns = eff(at(x, y + 1)), nw = eff(at(x - 1, y));
    if (m == M_DEEP || m == M_SHALLOW) {
        // water rims toward any land
        int mask = 0;
        if (nn != M_DEEP && nn != M_SHALLOW) mask |= 1;
        if (ne != M_DEEP && ne != M_SHALLOW) mask |= 2;
        if (ns != M_DEEP && ns != M_SHALLOW) mask |= 4;
        if (nw != M_DEEP && nw != M_SHALLOW) mask |= 8;
        int sh = (m == M_DEEP);
        if (mask == 1) return sh ? T_WSHORE_N : T_SHALLOW_WSHORE_N;
        if (mask == 2) return sh ? T_WSHORE_E : T_SHALLOW_WSHORE_E;
        if (mask == 4) return sh ? T_WSHORE_S : T_SHALLOW_WSHORE_S;
        if (mask == 8) return sh ? T_WSHORE_W : T_SHALLOW_WSHORE_W;
        if (sh)
            return ((x * 5 + y * 11) & 1) ? T_WATER_1 : T_WATER_0;
        return ((x * 5 + y * 11) & 1) ? T_SHALLOW_WATER_1 : T_SHALLOW_WATER_0;
    }
    // sand / rock rim toward grass only (water draws its own shore)
    int want = M_GRASS, is_sand = (m == M_SAND);
    int mask = 0;
    if (nn == want) mask |= 1;
    if (ne == want) mask |= 2;
    if (ns == want) mask |= 4;
    if (nw == want) mask |= 8;
    if (mask == 0) {
        if (is_sand)
            return ((x * 5 + y * 11) & 1) ? T_SAND_0 : T_SAND_1;
        return ((x * 5 + y * 11) & 1) ? T_DIRT_0 : T_DIRT_1;
    }
    if (mask == 15)
        return is_sand ? T_SAND_BLOB : T_DIRT_BLOB;
    if (mask == 1) return is_sand ? T_GSAND_N : T_RGRASS_N;
    if (mask == 2) return is_sand ? T_GSAND_E : T_RGRASS_E;
    if (mask == 4) return is_sand ? T_GSAND_S : T_RGRASS_S;
    if (mask == 8) return is_sand ? T_GSAND_W : T_RGRASS_W;
    if (mask & 1) return is_sand ? T_GSAND_N : T_RGRASS_N;
    if (mask & 2) return is_sand ? T_GSAND_E : T_RGRASS_E;
    if (mask & 4) return is_sand ? T_GSAND_S : T_RGRASS_S;
    return is_sand ? T_GSAND_W : T_RGRASS_W;
}

void world_init(u32 seed) {
    for (int i = 0; i < WORLD_TPAL_N; i++) BG_PAL[i] = WORLD_TPAL[i];
    for (int i = 0; i < WORLD_TSET_NTILES * 32; i++) VRAM[i] = WORLD_TSET[i];  // charblock 0
    for (int y = 0; y < LCELLS; y++)
        for (int x = 0; x < LCELLS; x++)
            field[y * LCELLS + x] = tile_at(x, y, seed);
    volatile u16 *map = VRAM + (8 * 0x800) / 2;  // screenblock 8, 1 byte per GBA tile
    for (int y = 0; y < LCELLS; y++) {
        for (int x = 0; x < LCELLS; x++) {
            int base = pick(x, y) * 4;
            int w0 = (2 * y) * (WORLD_TILES / 2) + x;
            map[w0] = (u16)(base | ((base + 1) << 8));
            map[w0 + WORLD_TILES / 2] = (u16)((base + 2) | ((base + 3) << 8));
        }
    }
}

#endif

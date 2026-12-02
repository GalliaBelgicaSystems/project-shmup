// Deterministic open-world locations: 64 sites scattered over the finite
// world, stable per seed. Division-free (fold ranges with masks/subtracts).
#include "locations.h"
#include "world.h"

static Location locs[MAX_LOCATIONS];
static int loc_n;

// Integer hash mix (mults + xor-shifts only).
static inline u32 loc_mix(u32 h) {
    h ^= h >> 15;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    return h;
}

// Uniform fold of a hash into the land-search band [64, WORLD_CELLS-64).
// Multiply-shift range reduction: (hi * 5952) >> 16 is uniform to <0.1%
// (65536 = 11*5952 + 64), division-free, boot-time only anyway.
static inline int fold_band(u32 h) {
    return 64 + (int)(((h >> 16) * (u32)(WORLD_CELLS - 128)) >> 16);
}

void locations_init(u32 seed) {
    if (seed == 0) seed = 0x9e3779b9u;
    loc_n = 0;
    for (int i = 0; i < MAX_LOCATIONS; i++) {
        u32 h1 = loc_mix(seed ^ ((u32)i * 0x9e3779b1u));
        u32 h2 = loc_mix(h1 ^ 0xc2b2ae35u);
        int bx, by;
        if (i == 0) {
            // Starter garage: nearest land to world centre (player spawn).
            bx = WORLD_CELLS / 2;
            by = WORLD_CELLS / 2;
        } else if (i == 1) {
            // Starter base: near spawn so there is somewhere to return to.
            bx = WORLD_CELLS / 2 + 48;
            by = WORLD_CELLS / 2 - 32;
        } else {
            bx = fold_band(h1);
            by = fold_band(h2);
        }
        // Probe outward for a land cell (sea sites stay at sea: wrecks,
        // ports and caches at sea are valid flavour, not failures).
        int cx = bx, cy = by;
        for (int k = 0; k < 40; k++) {
            int px = bx + k * 131;
            int py = by + k * 197;
            while (px >= WORLD_CELLS - 64) px -= (WORLD_CELLS - 128);
            while (py >= WORLD_CELLS - 64) py -= (WORLD_CELLS - 128);
            if (world_cell_is_land(px, py)) {
                cx = px;
                cy = py;
                break;
            }
            cx = px;
            cy = py;
        }
        locs[i].cx = (u16)cx;
        locs[i].cy = (u16)cy;
        if (i == 0) {
            locs[i].type = LOC_GARAGE; // starter garage at spawn
        } else if (i == 1) {
            locs[i].type = LOC_BASE;   // starter base near spawn
        } else if ((i & 15) == 0) {
            locs[i].type = LOC_GARAGE; // 3 more spread garages (16,32,48)
        } else {
            // 1..6 spread over the remaining types (mult+shift, no division).
            locs[i].type = (u8)(1 + (int)(((h2 >> 24) * 6u) >> 8));
        }
        locs[i].flags = 0;
        locs[i].faction = (u8)world_territory_owner(cx, cy);
        locs[i].region = (u8)world_region_id(cx, cy);
        loc_n++;
    }
}

int locations_count(void) {
    return loc_n;
}

const Location *locations_get(int i) {
    return &locs[i];
}

void locations_set_discovered(int i) {
    locs[i].flags |= LOC_FLAG_DISCOVERED;
}

void locations_set_looted(int i) {
    locs[i].flags |= LOC_FLAG_LOOTED;
}

const char *location_type_name(u8 type) {
    switch (type) {
        case LOC_GARAGE:  return "GARAGE";
        case LOC_BASE:    return "BASE";
        case LOC_BUNKER:  return "BUNKER";
        case LOC_WRECK:   return "WRECK";
        case LOC_CACHE:   return "CACHE";
        case LOC_PORT:    return "PORT";
        case LOC_OUTPOST: return "OUTPOST";
        default:          return "SITE";
    }
}

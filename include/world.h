#pragma once
#include "gba.h"

#define WORLD_TILES 128                 // map is 128x128 bytes (8x8 GBA tiles)
#define WORLD_PX    (WORLD_TILES * 8)   // = 1024 px visible tile window
// Finite huge world: 6144x6144 logical cells of 16px = 98304x98304 px
// (~10 min to fly across at full speed). Nothing is stored: cell materials
// are a deterministic hash of (x, y, seed), resolved on demand. Only a
// 64x64-cell window lives in VRAM; world.c streams it as you fly.
#define WORLD_CELLS 6144
#define WORLD_W_PX  (WORLD_CELLS * 16)
#define WORLD_W_SUB (WORLD_W_PX << 8)

// With exported data (include/world_data.h) the world is the web scene's
// at half scale. Without it, world_init uses hash-based materials over the
// 6144x6144 grid (water/sand/grass/forest, coast tiles from the Kenney
// prefabs in tools/kenneyterrain.py). Materials: see include/world_tiles.h
// (MAT_WATER/MAT_SAND/MAT_GRASS/MAT_FOREST).
#if __has_include("world_data.h")
#include "world_data.h"
#define HAVE_WORLD_DATA 1
#else
#define WORLD_SCALE 1
#endif

void world_init(u32 seed);
// Streaming window: call each frame with player pos (8.8 subpixels).
// Copies the 64x64-cell VRAM window only when the player nears its edge.
void world_update_window(s32 px, s32 py);
// Window origin in 8.8 subpixels (subtract from world pos for BG offsets).
void world_window_origin(s32 *ox, s32 *oy);
// Finite-world accessor: logical cell (0..255, 16px each) land? (for minimap)
int world_cell_is_land(int cx, int cy);
// ── Factions & territories (color-based, territory-based)
// Owner ids: 0 neutral (starter), 1 RED, 2 BLUE, 3 GREEN. Territories are
// 1024x1024-cell blocks (6x6 over the world), owner is a pure hash of the
// block so it costs no storage and never changes. Center block forced
// neutral so spawn is always friendly ground.
#define FACTION_NEUTRAL 0
#define FACTION_RED     1
#define FACTION_BLUE    2
#define FACTION_GREEN   3
#define FACTION_COUNT   4
int world_territory_owner(int cx, int cy);
static inline const char *faction_name(int f) {
    if (f == FACTION_RED) return "RED";
    if (f == FACTION_BLUE) return "BLUE";
    if (f == FACTION_GREEN) return "GREEN";
    return "FREE";
}
// ── Archipelago identity layer (above the noise terrain, no storage)
// 9 named regions (2048-cell blocks, 3x3; [4] is the FREE HARBOR starter)
// and 12 hand-authored atolls (guaranteed land + beach ring) that give the
// map real islands with names. Atolls override noise inside world_material;
// everything else (streaming, map, sites) reads the same function.
#define REGION_COUNT 9
#define ATOLL_COUNT 12
int world_region_id(int cx, int cy);        // 0..8
const char *world_region_name(int id);
int world_region_threat(int cx, int cy);    // 0 calm .. 2 hot (RED ground)
int world_atoll_at(int cx, int cy);         // atoll index or -1
const char *world_atoll_name(int i);

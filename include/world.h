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
// at half scale. Without it, world_init builds Kenney terrain: a 64x64
// logical grid of 16px cells, value-noise materials with autotiled borders
// (see tools/kenneyterrain.py). Materials: 0 deep, 1 shallow, 2 sand,
// 3 grass, 4 trees, 5 rock (no snow in the Kenney set).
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

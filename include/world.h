#pragma once
#include "gba.h"

#define WORLD_TILES 128                 // map is 128x128 bytes (8x8 GBA tiles)
#define WORLD_PX    (WORLD_TILES * 8)   // = 1024 px, wraps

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
// Finite-world accessor: logical cell (0..63, 16px each) land? (for minimap)
int world_cell_is_land(int cx, int cy);

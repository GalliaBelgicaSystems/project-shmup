#pragma once
#include "gba.h"

#define WORLD_TILES 128                 // map is 128x128 tiles
#define WORLD_PX    (WORLD_TILES * 8)   // = 1024 px, wraps

// Builds the tileset, palette and map in VRAM. Placeholder terrain: value noise.
// Later: replace with data exported from the web scene (heightMap/matMap, downsampled).
void world_init(u32 seed);

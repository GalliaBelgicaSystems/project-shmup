#pragma once
#include "gba.h"

#define WORLD_TILES 128                 // map is 128x128 tiles
#define WORLD_PX    (WORLD_TILES * 8)   // = 1024 px, wraps

// With exported data (include/world_data.h, from tools/export-gba.ts) the world is the web scene's
// at half scale. Without it, world_init builds placeholder noise terrain.
#if __has_include("world_data.h")
#include "world_data.h"
#define HAVE_WORLD_DATA 1
#else
#define WORLD_SCALE 1
#endif

void world_init(u32 seed);

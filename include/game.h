#pragma once
#include "gba.h"

#define JX 120            // where the jet sits on screen
#define JY 108

#define ALT_MAX 255       // altitude range, 0 = ground
static inline int alt_zoom(int alt) { return 256 + alt; }  // 8.8 fixed, 256 = 1x

// Shooter layer: bullets (B), homing enemies, score/lives HUD, game over.
// Call game_init() once after sprite_init(), game_update() + game_draw()
// every frame. Player state stays in main.c and is passed in.
// game_update() returns 1 when the player state should reset to spawn
// (START pressed on the game-over screen).
void game_init(void);
int game_update(s32 px, s32 py, s32 yaw, s32 camYaw, int alt);
void game_draw(void);
int game_is_over(void);

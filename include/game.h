#pragma once
#include "gba.h"

#define JX      120       // jet anchor on screen (pixels, true centre: 240/2, 160/2)
#define JY      80
#define ALT_MAX 255       // altitude range [0..ALT_MAX], 0 = ground

#define WEAPON_STRAIGHT 0
#define WEAPON_SPREAD   1
#define WEAPON_COUNT    2

static inline int alt_zoom(int alt) { return 256 + alt; }  // 8.8 fixed, 256 = 1x

typedef struct {
    s32 px;           // world X in 8.8 fixed-point [0, WORLD_W_SUB)
    s32 py;           // world Y in 8.8 fixed-point [0, WORLD_W_SUB)
    s32 vx, vy;       // velocity, 8.8 subpixels/frame (hybrid heli flight)
    s32 yaw;          // jet heading (65536 = full turn, clockwise)
    s32 cam_yaw;      // camera heading (locked to 0 = north-up for tank/heli controls)
    s32 yaw_rate_fp;  // smoothed turn rate in 8-bit sub-precision (rate << 8)
    int alt;          // altitude [0..ALT_MAX]
} PlayerState;

// Shooter layer: bullets (B), orbiting enemies, altitude-gated hits, HUD, game over.
// Call game_init() once after sprite_init().
// Each frame:
//   1. During HDraw: game_update() -> game_prepare_draw() (builds Shadow OAM)
//   2. During VBlank: game_commit_draw() (DMA3 copies Shadow OAM to hardware OAM)
// game_update() returns 1 when START is pressed on the game-over screen.
void game_init(void);
int  IWRAM_CALL game_update(PlayerState *p, u16 keys);
// SRAM checkpoints (garage SAVE): survive death and power cycles.
// Fresh START after death wipes the checkpoint; boot auto-loads it.
void game_save_checkpoint(const PlayerState *p);
int  game_load_checkpoint(PlayerState *p); // 1 if a valid save applied
int  game_has_save(void);
int  game_move_cap(void);  // per-axis speed cap (TUNED engine raises it)
int  game_turn_cap(void);  // turn rate cap (NIMBLE engine raises it)
void IWRAM_CALL game_prepare_draw(const PlayerState *p);
void IWRAM_CALL game_commit_draw(void);
int  game_is_over(void);
int  game_is_playing(void);

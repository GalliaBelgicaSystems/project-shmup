#pragma once
#include "gba.h"

#define JX      120       // jet anchor on screen (pixels)
#define JY      108
#define ALT_MAX 255       // altitude range [0..ALT_MAX], 0 = ground

static inline int alt_zoom(int alt) { return 256 + alt; }  // 8.8 fixed, 256 = 1x

typedef struct {
    s32 px;           // world X in 8.8 fixed-point [0, WORLD_PX << 8)
    s32 py;           // world Y in 8.8 fixed-point [0, WORLD_PX << 8)
    s32 yaw;          // jet heading (65536 = full turn, clockwise)
    s32 cam_yaw;      // lagged camera heading
    s32 yaw_rate_fp;  // smoothed turn rate in 8-bit sub-precision (rate << 8)
    int alt;          // altitude [0..ALT_MAX]
    u16 prev_keys;    // previous frame's key bitmask (double-tap edge detection)
    s8  tap_dir;      // pending double-tap direction (-1, 0, +1)
    u32 tap_frame;    // frame timestamp of first tap
    u32 ui_frame;     // monotonic frame counter
} PlayerState;

// Shooter layer: bullets (B), orbiting enemies, altitude-gated hits, HUD, game over.
// Call game_init() once after sprite_init().
// Each frame:
//   1. During HDraw: game_update() -> game_prepare_draw() (builds Shadow OAM)
//   2. During VBlank: game_commit_draw() (DMA3 copies Shadow OAM to hardware OAM)
// game_update() returns 1 when START is pressed on the game-over screen.
void game_init(void);
int  IWRAM_CALL game_update(const PlayerState *p, u16 keys);
void IWRAM_CALL game_prepare_draw(const PlayerState *p);
void IWRAM_CALL game_commit_draw(void);
int  game_is_over(void);

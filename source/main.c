// Overhead helicopter/tank-style controls, GBA edition:
//   terrain = Mode 2 affine background (hardware scrolls/zooms it, north-up)
//   jet     = affine sprite (hardware-rotates it with L/R)
// Maths is 8.8 fixed-point; angles are 16-bit (65536 = one turn), yaw grows clockwise.
// Controls: dpad strafe-move, L/R rotate, A+UP/DOWN climb/dive, B fire, SELECT weapon.
#include "gba.h"
#include "game.h"
#include "math_fp.h"
#include "world.h"

#if __has_include("jet_sprite.h")
#include "jet_sprite.h"
#define HAVE_JET_ART 1
#endif

// Hybrid helicopter flight (per-frame, 8.8 fixed point, zero division):
// dpad accelerates, velocity drags toward zero, per-axis speed cap.
// ACCEL/DRAG give terminal ~720 subpx/frame ~= old full speed.
#define ACCEL           90           // subpixels/frame^2 in the pushed direction
#define DRAG_FP8        32           // velocity *= (256-DRAG)/256 per frame
#define MAX_VEL         720          // per-axis speed cap (subpixels/frame)
#define MAX_RATE        720          // snappy turn rate (~240 deg/s)
#define YAW_SMOOTH_FP8  72           // ~28%/frame smoothing on shoulder rotation

typedef struct {
    s16 pa, pb, pc, pd;
    s32 x, y;
} BgAffine;

// Minimal zero-wait-state ARM VBlank IRQ handler (required by BIOS VBlankIntrWait).
static IWRAM_CODE void irq_handler(void) {
    u16 flags = REG_IF;
    REG_IF = flags;
    REG_IFBIOS |= flags;
}

static void gba_irq_init(void) {
    REG_IME = 0;
    REG_IRQ_HANDLER = (u32)irq_handler;
    REG_DISPSTAT = DSTAT_VBL_IRQ;
    REG_IE = IRQ_VBLANK;
    REG_IME = 1;
}

#ifndef HAVE_JET_ART
static int in_jet32(int x, int y) {
    int dx = 2 * x - 31;
    if (dx < 0) dx = -dx;
    if (y < 3 || y > 29) return 0;
    int nose = y - 2 < 5 ? y - 2 : 5;
    if (dx <= nose) return 1;
    return y >= 14 && y <= 26 && dx <= 5 + 2 * (y - 14);
}

static int jet_colour(int x, int y) {
    int X = x * 2, Y = y * 2;
    if (!in_jet32(X, Y)) return 0;
    if (!in_jet32(X - 2, Y) || !in_jet32(X + 2, Y) ||
        !in_jet32(X, Y - 2) || !in_jet32(X, Y + 2)) {
        return 4;
    }
    int dx = 2 * X - 31;
    if (dx < 0) dx = -dx;
    if (Y >= 8 && Y <= 12 && dx <= 3) return 2;
    if (Y >= 14 && dx >= 24) return 3;
    return 1;
}
#endif

static void sprite_init(void) {
#ifdef HAVE_JET_ART
    dma3_copy16(OBJ_PAL, JET_SPR_PAL, 16);
    dma3_copy16(OBJ_VRAM, JET_SPR_TILES, 64);   // tiles 0..3
#else
    OBJ_PAL[1] = RGB15(10, 11, 13);             // body
    OBJ_PAL[2] = RGB15(4, 17, 20);              // canopy
    OBJ_PAL[3] = RGB15(30, 11, 2);              // accent
    OBJ_PAL[4] = RGB15(1, 1, 3);                // outline
    dma3_fill32(OBJ_VRAM, 0, 64 / 2);           // clear tiles 0..3
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int c = jet_colour(x, y);
            if (!c) continue;
            int tile = (y >> 3) * 2 + (x >> 3);
            int at = tile * 16 + (y & 7) * 2 + ((x & 7) >> 2);
            int sh = (x & 3) * 4;
            OBJ_VRAM[at] = (u16)((OBJ_VRAM[at] & ~(15 << sh)) | (c << sh));
        }
    }
#endif
}

static void player_reset(PlayerState *p) {
#ifdef WORLD_SPAWN_X
    p->px = WORLD_SPAWN_X << 8;
    p->py = WORLD_SPAWN_Y << 8;
#else
    p->px = (WORLD_W_PX / 2) << 8;
    p->py = (WORLD_W_PX / 2) << 8;
    p->vx = 0;
    p->vy = 0;
#endif
    p->yaw = 0;
    p->cam_yaw = 0;
    p->yaw_rate_fp = 0;
    p->alt = 0;
}

static void player_update(PlayerState *p, u16 keys) {
    // Shoulders rotate the airframe (tank/helicopter style); dpad translates it.
    int turn = ((keys & KEY_R) ? 1 : 0) - ((keys & KEY_L) ? 1 : 0);

    // Holding A repurposes UP/DOWN for altitude instead of vertical movement.
    int alt_held = (keys & KEY_A) != 0;
    if (alt_held) {
        if ((keys & KEY_UP) && !(keys & KEY_DOWN)) {
            p->alt += 2;
            if (p->alt > ALT_MAX) p->alt = ALT_MAX;
        } else if ((keys & KEY_DOWN) && !(keys & KEY_UP)) {
            p->alt -= 2;
            if (p->alt < 0) p->alt = 0;
        }
    }

    // Division-free turn smoothing in 8-bit sub-precision (zero drift deadzone).
    // NIMBLE engine raises the cap via game_turn_cap() (default MAX_RATE).
    s32 target_rate_fp = (turn * game_turn_cap()) << 8;
    p->yaw_rate_fp = approach_fp8(p->yaw_rate_fp, target_rate_fp, YAW_SMOOTH_FP8);
    p->yaw += p->yaw_rate_fp >> 8;

    // Keep yaw in [0, 65536) — transparent to isin/icos, avoids s32 overflow.
    if (p->yaw >= 65536) {
        p->yaw -= 65536;
    } else if (p->yaw < 0) {
        p->yaw += 65536;
    }

    // Hybrid heli flight: dpad accelerates in screen/world space (camera is
    // north-up, so they match); velocity drags toward hover. A held repurposes
    // UP/DOWN for climb/dive instead of thrust.
    int mx = ((keys & KEY_RIGHT) ? 1 : 0) - ((keys & KEY_LEFT) ? 1 : 0);
    int my = ((keys & KEY_DOWN) ? 1 : 0) - ((keys & KEY_UP) ? 1 : 0);
    if (alt_held) my = 0;
    if (mx != 0 || my != 0) {
        s32 ax = (s32)(mx * ACCEL);
        s32 ay = (s32)(my * ACCEL);
        if (mx != 0 && my != 0) {
            ax = (ax * 181) >> 8; // 1/sqrt(2) keeps diagonals at full thrust
            ay = (ay * 181) >> 8;
        }
        p->vx += ax;
        p->vy += ay;
    }
    // Drag toward hover + per-axis speed cap (both shifts, zero division).
    p->vx -= (p->vx * DRAG_FP8) >> 8;
    p->vy -= (p->vy * DRAG_FP8) >> 8;
    // TUNED engine raises the cap via game_move_cap() (default MAX_VEL).
    int mvc = game_move_cap();
    if (p->vx > mvc) p->vx = mvc;
    else if (p->vx < -mvc) p->vx = -mvc;
    if (p->vy > mvc) p->vy = mvc;
    else if (p->vy < -mvc) p->vy = -mvc;
    p->px = clamp_world(p->px + p->vx);
    p->py = clamp_world(p->py + p->vy);

    // Camera stays north-up so L/R rotation is visible on the sprite.
    p->cam_yaw = 0;
}

// Compute BG2 affine parameters during HDraw (anchored so player world pos lands on (JX, JY)).
// The VRAM map holds a sliding 64x64-cell window, so offsets are relative to its origin.
static inline void bg_prepare(BgAffine *bg, const PlayerState *p) {
    s32 c = icos(p->cam_yaw);
    s32 s = isin(p->cam_yaw);
    s32 zf = alt_zoom(p->alt);             // 8.8 fixed, 256 = 1x, grows with altitude
    s32 pa = (c * zf) >> 8;
    s32 pb = -(s * zf) >> 8;
    s32 pc = (s * zf) >> 8;
    s32 pd = (c * zf) >> 8;
    bg->pa = (s16)pa;
    bg->pb = (s16)pb;
    bg->pc = (s16)pc;
    bg->pd = (s16)pd;
    s32 ox, oy;
    world_window_origin(&ox, &oy);
    bg->x  = (p->px - ox) - (pa * JX + pb * JY);
    bg->y  = (p->py - oy) - (pc * JX + pd * JY);
}

// Commit precomputed BG2 affine registers during VBlank (6 register writes).
static inline void bg_commit(const BgAffine *bg) {
    REG_BG2PA = bg->pa;
    REG_BG2PB = bg->pb;
    REG_BG2PC = bg->pc;
    REG_BG2PD = bg->pd;
    REG_BG2X  = bg->x;
    REG_BG2Y  = bg->y;
}

int main(void) {
    REG_WAITCNT = WAITCNT_OPTIMAL;
    REG_DISPCNT = DCNT_BLANK;

    world_init(7);
    sprite_init();
    game_init();
    gba_irq_init();

    // Finite world: disable map overflow-wrap (bit 13) so past-the-edge
    // shows the backdrop colour instead of wrapped far-side terrain.
    REG_BG2CNT = (u16)(BG2_AFFINE_1024 & ~(1 << 13));

    PlayerState player;
    BgAffine bg;
    player_reset(&player);
    // Resume the last garage checkpoint when SRAM holds one (silent fresh
    // boot otherwise); death-START still wipes it (see game_update).
    game_load_checkpoint(&player);

    // Populate frame 0 cleanly before enabling the LCD.
    world_update_window(player.px, player.py);
    bg_prepare(&bg, &player);
    game_prepare_draw(&player);
    gba_vblank_wait();
    bg_commit(&bg);
    game_commit_draw();

    REG_DISPCNT = DCNT_MODE2 | DCNT_BG2 | DCNT_OBJ | DCNT_OBJ_1D;

    for (;;) {
        u16 keys = gba_read_keys();
        if (game_is_playing()) {
            player_update(&player, keys);
        } else {
            // Frozen sim (intro/finished/pause/over): bleed off velocity so
            // missions and resumes always start from a clean hover.
            player.vx = 0;
            player.vy = 0;
        }
        if (game_update(&player, keys)) {
            player_reset(&player);
        }

        // Stream the terrain window after the player, then build render state.
        // (No-op most frames thanks to hysteresis inside world_update_window.)
        world_update_window(player.px, player.py);
        bg_prepare(&bg, &player);
        game_prepare_draw(&player);

        // Sleep CPU in BIOS HALT until exact start of VBlank.
        gba_vblank_wait();

        // Tear-free VBlank commit: 6 BG registers + 1 DMA3 OAM copy (~300 cycles).
        bg_commit(&bg);
        game_commit_draw();
    }
}

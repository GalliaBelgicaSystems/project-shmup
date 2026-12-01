// Fighter jet, GBA edition: overhead view.
//   terrain = Mode 2 affine background (hardware rotates/scrolls/zooms it)
//   jet     = affine sprite (hardware rotates it)
// Maths is 8.8 fixed-point; angles are 16-bit (65536 = one turn), yaw grows clockwise.
// Controls: left/right turn (double-tap for 180 flip), up/down climb/dive, B fire, START restart.
#include "gba.h"
#include "game.h"
#include "math_fp.h"
#include "world.h"

#if __has_include("jet_sprite.h")
#include "jet_sprite.h"
#define HAVE_JET_ART 1
#endif

// Flight tuning (per-frame fixed point at 60 fps)
#define SPEED           (393 / WORLD_SCALE)
#define FULL_SPEED      (SPEED + (SPEED * 4 / 5))
#define MAX_RATE        720          // snappy fighter-jet turn rate (~240 deg/s, ~40 px turn radius)
#define YAW_SMOOTH_FP8  72           // ~28%/frame (~50 ms bite & stop: nervous, responsive feel)
#define CAM_SMOOTH_FP8  24           // ~9.4%/frame (~170 ms camera follow so view tracks fast banks)
#define DOUBLE_TAP_WIN  20u          // frames for double-tap 180 flip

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

static void player_reset(PlayerState *p, u16 keys) {
#ifdef WORLD_SPAWN_X
    p->px = WORLD_SPAWN_X << 8;
    p->py = WORLD_SPAWN_Y << 8;
#else
    p->px = (WORLD_PX / 2) << 8;
    p->py = (WORLD_PX / 2) << 8;
#endif
    p->yaw = 0;
    p->cam_yaw = 0;
    p->yaw_rate_fp = 0;
    p->alt = 0;
    p->prev_keys = keys;
    p->tap_dir = 0;
    p->tap_frame = 0;
    p->ui_frame = 0;
}

static void player_update(PlayerState *p, u16 keys) {
    int turn = ((keys & KEY_RIGHT) ? 1 : 0) - ((keys & KEY_LEFT) ? 1 : 0);
    p->ui_frame++;

    if ((keys & KEY_UP) && !(keys & KEY_DOWN)) {
        p->alt += 2;
        if (p->alt > ALT_MAX) p->alt = ALT_MAX;
    } else if ((keys & KEY_DOWN) && !(keys & KEY_UP)) {
        p->alt -= 2;
        if (p->alt < 0) p->alt = 0;
    }

    // Double-tap left/right: instant 180 flip to get behind pursuers.
    u16 pressed = (u16)(keys & ~p->prev_keys);
    p->prev_keys = keys;
    if (pressed & (KEY_RIGHT | KEY_LEFT)) {
        s8 dir = (pressed & KEY_RIGHT) ? 1 : -1;
        if (dir == p->tap_dir && (p->ui_frame - p->tap_frame) < DOUBLE_TAP_WIN) {
            p->yaw += (s32)dir * 32768;
            p->cam_yaw += (s32)dir * 32768;
            p->tap_dir = 0;
        } else {
            p->tap_dir = dir;
            p->tap_frame = p->ui_frame;
        }
    }

    // Division-free turn smoothing in 8-bit sub-precision (zero drift deadzone).
    s32 target_rate_fp = (turn * MAX_RATE) << 8;
    p->yaw_rate_fp = approach_fp8(p->yaw_rate_fp, target_rate_fp, YAW_SMOOTH_FP8);
    p->yaw += p->yaw_rate_fp >> 8;

    p->px = wrap_world(p->px + ((isin(p->yaw) * FULL_SPEED) >> 8));
    p->py = wrap_world(p->py - ((icos(p->yaw) * FULL_SPEED) >> 8));

    // Camera follows 3/5 (0.6) of yaw with gentle lag; 19661/32768 = 0.600006.
    s32 cam_target = ((p->yaw >> 5) * 19661) >> 10;
    p->cam_yaw = approach_fp8(p->cam_yaw, cam_target, CAM_SMOOTH_FP8);

    // Keep yaw bounded without a visual jump: 5 yaw turns == 3 camera turns.
    if (p->yaw > 5 * 65536) {
        p->yaw -= 5 * 65536;
        p->cam_yaw -= 3 * 65536;
    } else if (p->yaw < -5 * 65536) {
        p->yaw += 5 * 65536;
        p->cam_yaw += 3 * 65536;
    }
}

// Compute BG2 affine parameters during HDraw (anchored so player world pos lands on (JX, JY)).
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
    bg->x  = p->px - (pa * JX + pb * JY);
    bg->y  = p->py - (pc * JX + pd * JY);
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

    REG_BG2CNT = BG2_AFFINE_1024;

    PlayerState player;
    BgAffine bg;
    player_reset(&player, gba_read_keys());

    // Populate frame 0 cleanly before enabling the LCD.
    bg_prepare(&bg, &player);
    game_prepare_draw(&player);
    gba_vblank_wait();
    bg_commit(&bg);
    game_commit_draw();

    REG_DISPCNT = DCNT_MODE2 | DCNT_BG2 | DCNT_OBJ | DCNT_OBJ_1D;

    for (;;) {
        u16 keys = gba_read_keys();
        if (!game_is_over()) {
            player_update(&player, keys);
        }
        if (game_update(&player, keys)) {
            player_reset(&player, keys);
        }

        // Build all render state during HDraw (zero work left for VBlank).
        bg_prepare(&bg, &player);
        game_prepare_draw(&player);

        // Sleep CPU in BIOS HALT until exact start of VBlank.
        gba_vblank_wait();

        // Tear-free VBlank commit: 6 BG registers + 1 DMA3 OAM copy (~300 cycles).
        bg_commit(&bg);
        game_commit_draw();
    }
}

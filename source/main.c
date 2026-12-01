// Fighter jet, GBA edition: overhead view.
//   terrain = Mode 2 affine background (hardware rotates/scrolls it)
//   jet     = affine sprite (hardware rotates it)
// Maths is 8.8 fixed point; angles are 16-bit (65536 = one turn), yaw grows clockwise.
// Controls: left/right turn, double-tap for a 180 flip, B fire, A unused.
#include "gba.h"
#include "game.h"
#include "sin_lut.h"
#include "world.h"

#if __has_include("jet_sprite.h")
#include "jet_sprite.h"
#define HAVE_JET_ART 1
#endif

// flight tuning (scene.ts defaults, converted to per-frame fixed point at 60 fps)
#define SPEED      (393 / WORLD_SCALE)   // 92 web px/s as 8.8 px per frame, halved with the half-scale world
#define FULL_SPEED (SPEED + (SPEED * 4 / 5))  // the jet always flies flat out; A is unbound
#define MAX_RATE   217    // agility 1.25 rad/s, in angle units per frame
#define CAM_NUM    3      // cameraFollow 0.6 = 3/5
#define CAM_DEN    5

static inline s32 isin(s32 a) { return SIN_LUT[((u32)a >> 8) & 255]; }
static inline s32 icos(s32 a) { return SIN_LUT[(((u32)a >> 8) + 64) & 255]; }

#ifndef HAVE_JET_ART
// ── placeholder jet art: 32x32 top-down nose-up design, sampled at half
// resolution so the fallback matches the exported 16x16 footprint
static int in_jet32(int x, int y) {
    int dx = (2 * x - 31); if (dx < 0) dx = -dx;
    if (y < 3 || y > 29) return 0;
    int nose = y - 2 < 5 ? y - 2 : 5;
    if (dx <= nose) return 1;                              // fuselage
    return y >= 14 && y <= 26 && dx <= 5 + 2 * (y - 14);   // delta wing
}
static int jet_colour(int x, int y) {    // 0 clear, 1 body, 2 canopy, 3 tips, 4 outline
    int X = x * 2, Y = y * 2;
    if (!in_jet32(X, Y)) return 0;
    if (!in_jet32(X - 2, Y) || !in_jet32(X + 2, Y) || !in_jet32(X, Y - 2) || !in_jet32(X, Y + 2)) return 4;
    int dx = (2 * X - 31); if (dx < 0) dx = -dx;
    if (Y >= 8 && Y <= 12 && dx <= 3) return 2;
    if (Y >= 14 && dx >= 24) return 3;
    return 1;
}
#endif

static void sprite_init(void) {
#ifdef HAVE_JET_ART
    for (int i = 0; i < 16; i++) OBJ_PAL[i] = JET_SPR_PAL[i];
    for (int i = 0; i < 64; i++) OBJ_VRAM[i] = JET_SPR_TILES[i];   // tiles 0..3
#else
    OBJ_PAL[1] = RGB15(10, 11, 13);   // body
    OBJ_PAL[2] = RGB15(4, 17, 20);    // canopy
    OBJ_PAL[3] = RGB15(30, 11, 2);    // accent
    OBJ_PAL[4] = RGB15(1, 1, 3);      // outline
    for (int i = 0; i < 64; i++) OBJ_VRAM[i] = 0;   // tiles 0..3
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int c = jet_colour(x, y);
            if (!c) continue;
            int tile = (y >> 3) * 2 + (x >> 3);            // 1D mapping, 2 tiles per row
            int at = tile * 16 + (y & 7) * 2 + ((x & 7) >> 2);
            int sh = (x & 3) * 4;
            OBJ_VRAM[at] = (u16)((OBJ_VRAM[at] & ~(15 << sh)) | (c << sh));
        }
#endif
    for (int i = 0; i < 128; i++) OAM[i * 4] = 0x0200;      // hide every sprite
    OAM[0] = (u16)(((JY - 16) & 0xFF) | (3 << 8));          // sprite 0: affine, double-size box (32x32)
    OAM[1] = (u16)(((JX - 16) & 0x1FF) | (1 << 14));        // 16x16, affine group 0
    OAM[2] = 0;                                              // tile 0, palette 0
}

// ── state
static s32 px, py;          // jet position in the 1024 px world, 8.8
static s32 yaw, camYaw;     // unbounded; only the low 16 bits matter for sin/cos
static s32 yawRate;           // turn smoothing (no throttle: full speed always)
static int alt;             // altitude 0..ALT_MAX: UP climbs, DOWN dives
static u16 prevK;           // previous frame keys, for double-tap edges
static int tapDir, tapFrame, uiFrame;   // snap-turn double-tap state

static void update(void) {
    u16 k = (u16)(~REG_KEYINPUT & 0x3FF);
    int turn = ((k & KEY_RIGHT) ? 1 : 0) - ((k & KEY_LEFT) ? 1 : 0);
    uiFrame++;

    if ((k & KEY_UP) && !(k & KEY_DOWN)) { if (alt < ALT_MAX) alt += 2; }
    else if ((k & KEY_DOWN) && !(k & KEY_UP)) { if (alt > 0) alt -= 2; }

    // double-tap left/right: instant 180 to get back behind your tail
    int rEdge = (k & KEY_RIGHT) && !(prevK & KEY_RIGHT);
    int lEdge = (k & KEY_LEFT) && !(prevK & KEY_LEFT);
    prevK = k;
    if (rEdge || lEdge) {
        int dir = rEdge ? 1 : -1;
        if (dir == tapDir && uiFrame - tapFrame < 20) {
            yaw += dir * 32768;
            camYaw += dir * 32768;
            tapDir = 0;
        } else {
            tapDir = dir;
            tapFrame = uiFrame;
        }
    }

    yawRate += (turn * MAX_RATE - yawRate) / 24;
    yaw += yawRate;

    px = (px + ((isin(yaw) * FULL_SPEED) >> 8)) & ((WORLD_PX << 8) - 1);
    py = (py - ((icos(yaw) * FULL_SPEED) >> 8)) & ((WORLD_PX << 8) - 1);

    // camera turns part of the way with the jet, a beat late
    camYaw += (yaw * CAM_NUM / CAM_DEN - camYaw) / 38;
    // keep the numbers small without a visible jump: 5 turns of yaw = exactly 3 turns of camera
    if (yaw > 5 * 65536)  { yaw -= 5 * 65536; camYaw -= 3 * 65536; }
    if (yaw < -5 * 65536) { yaw += 5 * 65536; camYaw += 3 * 65536; }
}

// call right after VBlank starts; the affine matrix scales with altitude
// (zoom out as you climb) while keeping the jet fixed on screen
static void apply(void) {
    // background: screen up points along camYaw, and the jet's world position lands on (JX, JY)
    s32 c = icos(camYaw), s = isin(camYaw);
    int zf = alt_zoom(alt);               // 8.8 fixed, 256 = 1x, grows with altitude
    s32 pa = (c * zf) >> 8, pb = -(s * zf) >> 8;   // larger entries = more
    s32 pc = (s * zf) >> 8, pd = (c * zf) >> 8;    // world per pixel = zoom out
    REG_BG2PA = (s16)pa;  REG_BG2PB = (s16)pb;
    REG_BG2PC = (s16)pc;  REG_BG2PD = (s16)pd;
    REG_BG2X = px - (pa * JX - pb * JY);
    REG_BG2Y = py - (pc * JX + pd * JY);

    // sprite: rotated by the jet's heading relative to the camera
    s32 phi = yaw - camYaw;
    s32 c2 = icos(phi), s2 = isin(phi);
    OAM[3]  = (u16)c2;   // PA
    OAM[7]  = (u16)s2;   // PB
    OAM[11] = (u16)-s2;  // PC
    OAM[15] = (u16)c2;   // PD
}

static void vsync(void) {
    while (REG_VCOUNT >= 160) {}
    while (REG_VCOUNT < 160) {}
}

int main(void) {
    REG_DISPCNT = DCNT_BLANK;           // screen off while loading
    world_init(7);
    sprite_init();
    game_init();
    REG_BG2CNT = BG2_AFFINE_1024;
#ifdef WORLD_SPAWN_X
    px = WORLD_SPAWN_X << 8;
    py = WORLD_SPAWN_Y << 8;
#else
    px = py = (WORLD_PX / 2) << 8;
#endif
    REG_DISPCNT = DCNT_MODE2 | DCNT_BG2 | DCNT_OBJ | DCNT_OBJ_1D;

    for (;;) {
        if (!game_is_over()) update();
        if (game_update(px, py, yaw, camYaw, alt)) {   // START on game over
#ifdef WORLD_SPAWN_X
            px = WORLD_SPAWN_X << 8;
            py = WORLD_SPAWN_Y << 8;
#else
            px = py = (WORLD_PX / 2) << 8;
#endif
            yaw = camYaw = yawRate = 0;
            alt = 0;
        }
        vsync();
        apply();
        game_draw();
    }
}

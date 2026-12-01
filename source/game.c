// Shooter layer on the flight demo: bullets, enemies, score, health.
// Positions are 8.8 fixed point in the wrapping 1024x1024 world.
// Sprites: 0 jet (affine, owned by main.c), 1..12 player bullets (8x8),
// 13..20 enemies (16x16), 21..25 score digits, 26..29 health readout,
// 30..45 enemy bullets (8x8, same tile, red palette bank 1),
// 46..60 altitude bar track, 61 altitude marker,
// 62..69 enemy shadows, 70 your shadow (16x16, dark palette bank 2).
// Tiles 16..31, 32..42 and OBJ palette slots 5..8,15 are ours; jet art keeps 0..15
// and slots 0..4 (a future exported jet should leave our slots alone).
#include "game.h"
#include "sin_lut.h"
#include "world.h"

#if __has_include("jet_sprite.h")
#include "jet_sprite.h"
#include "game_sprites.h"
#define HAVE_GAME_ART 1   // converter output present: shared palette + tiles
#endif

#define MAX_BULLETS 12
#define MAX_ENEMIES 8
#define MAX_EBULLETS 16
#define WRAPMASK ((WORLD_PX << 8) - 1)

#define BULLET_TILE 16
#define ENEMY_TILE 17          // 16x16 block: tiles 17..20
#define DIGIT_TILE 21         // digit d lives in tile 21+d
#define PCT_TILE 31           // '%' glyph for the health readout

#define BULLET_SPR 1
#define ENEMY_SPR 13
#define SCORE_SPR 21       // 5-digit score, top-left
#define HEALTH_SPR 26      // 3 digits + '%' top-right
#define EBULLET_SPR 30
#define BAR_SPR 46       // 15 track segments, fixed left edge
#define MARK_SPR 61      // altitude marker, slides along the bar
#define SHADOW_SPR 62    // 8 enemy shadows on the ground below them
#define BAR_TILE 32      // white outline column, transparent middle
#define MARK_TILE 33     // solid white bar
#define SHADOW_L_TILE 34 // 16x16 dark blob (tiles 34..37), low altitude
#define SHADOW_M_TILE 38 // 16x16 medium blob (tiles 38..41), mid altitude
#define SHADOW_S_TILE 42 // 8x8 small blob, high altitude; all palette bank 2 slot 5
#define PLAYER_SHADOW_SPR 70
#define ALT_HIT_WINDOW 48  // bullets only connect near your altitude:
                             // climb/dive away from a volley to dodge it

#define BULLET_SPEED 1100    // subpixels/frame (~4.3 px)
#define BULLET_LIFE 75
#define FIRE_COOL 12
#define ENEMY_SPEED 800      // base subpixels/frame: faster than the jet, so the
                             // pack keeps up and hangs on your tail (dodge by turning)
#define ORBIT_R (80 * 256)   // enemies circle you at this distance, in view
#define ORBIT_RATE 200        // angle steps/frame: full circle in ~5.5 s
#define SPAWN_EVERY 80       // frames
#define SPAWN_CAP 3          // max live enemies
#define SPAWN_DIST (220 * 256)
#define EBULLET_SPEED 900    // straight shots: faster than the jet, so trailing
                             // fire can catch you; dodge with height or turns
#define EBULLET_LIFE 170
#define KILL_SCORE 100

static struct { s32 x, y, vx, vy; int life, active, alt; } bullets[MAX_BULLETS];
static struct { s32 x, y, vx, vy; int active, spd, cool, alt, orb; } enemies[MAX_ENEMIES];
static struct { s32 x, y, vx, vy; int life, active, alt; } ebullets[MAX_EBULLETS];
static int score, health, over, invuln, cool, frame;
static u32 rng = 0x12345678;
static s32 cam_ox, cam_oy, cam_c, cam_s;   // frozen camera transform for drawing
static int cam_alt, cam_zf;                // frozen altitude + zoom (8.8, 256 = 1x)

static u32 next_rand(void) {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 16;
}

static inline s32 isin(s32 a) { return SIN_LUT[((u32)a >> 8) & 255]; }
static inline s32 icos(s32 a) { return SIN_LUT[(((u32)a >> 8) + 64) & 255]; }

// wrap a signed world delta into [-131072, 131072) subpixels
static s32 wrap_delta(s32 d) {
    if (d > 131072) d -= 262144;
    else if (d < -131072) d += 262144;
    return d;
}

// 5-wide digit glyphs, 7 rows; slot 10 is '%' for the health readout
static const u8 FONT[11][8] = {
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00}, // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00}, // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F, 0x00}, // 2
    {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E, 0x00}, // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02, 0x00}, // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E, 0x00}, // 5
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E, 0x00}, // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08, 0x00}, // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E, 0x00}, // 8
    {0x0E, 0x11, 0x11, 0x1F, 0x01, 0x02, 0x0C, 0x00}, // 9
    {0x19, 0x1A, 0x04, 0x04, 0x08, 0x13, 0x13, 0x00}, // %
};

static void tile_plot(int tile, int x, int y, int col) {
    int at = tile * 16 + y * 2 + (x >> 2);
    int sh = (x & 3) * 4;
    OBJ_VRAM[at] = (u16)((OBJ_VRAM[at] & ~(15 << sh)) | (col << sh));
}

// 16x16 art into 4 sequential GBA tiles (1D: TL, TR, BL, BR)
static void tile_plot16(int tile, int x, int y, int col) {
    int t = tile + (y >> 3) * 2 + (x >> 3);
    tile_plot(t, x & 7, y & 7, col);
}

// filled circle in a 16x16 tile block; (0,0)-(15,15), radius squared = r2
static void blob16(int tile, int r2, int col) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = 2 * x - 15, dy = 2 * y - 15;
            if (dx * dx + dy * dy <= r2) tile_plot16(tile, x, y, col);
        }
}

#ifndef HAVE_GAME_ART
// placeholder drone: red ring, dark fill, orange core, 16x16
static int enemy_colour(int x, int y) {
    int dx = 2 * x - 15, dy = 2 * y - 15;
    int q = dx * dx + dy * dy;
    if (q > 392) return 0;
    if (q > 242) return 6;
    if (q > 50) return 7;
    return 8;
}
#endif

static void build_tiles(void) {
    for (int i = 0; i < 27 * 16; i++) OBJ_VRAM[16 * 16 + i] = 0;  // tiles 16..42
#ifdef HAVE_GAME_ART
    for (int i = 0; i < 256; i++) OBJ_VRAM[16 * 16 + i] = GAME_SPR_TILES[i];
#else
    for (int y = 2; y < 6; y++)                                  // bullet: 4x4 hot core
        for (int x = 2; x < 6; x++)
            tile_plot(BULLET_TILE, x, y, 5);
    for (int y = 0; y < 16; y++)                                 // enemy drone
        for (int x = 0; x < 16; x++) {
            int c = enemy_colour(x, y);
            if (!c) continue;
            int t = ENEMY_TILE + (y >> 3) * 2 + (x >> 3);
            tile_plot(t, x & 7, y & 7, c);
        }
#endif
    for (int g = 0; g < 11; g++)                                // font + pip (always ours)
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 5; x++)
                if ((FONT[g][y] >> (4 - x)) & 1)
                    tile_plot(DIGIT_TILE + g, x, y, g == 10 ? 6 : 15);
    for (int y = 0; y < 8; y++) {                               // altitude bar track
        tile_plot(BAR_TILE, 0, y, 15);                           // white outline column
        tile_plot(BAR_TILE, 7, y, 15);
    }
    for (int y = 2; y < 6; y++)                                 // altitude marker bar
        for (int x = 0; x < 8; x++)
            tile_plot(MARK_TILE, x, y, 15);
    blob16(SHADOW_L_TILE, 200, 5);   // big soft shadow, low altitude
    blob16(SHADOW_M_TILE, 100, 5);   // medium shadow, mid altitude
    for (int y = 0; y < 8; y++)      // small shadow, high altitude
        for (int x = 0; x < 8; x++) {
            int dx = 2 * x - 7, dy = 2 * y - 7;
            if (dx * dx + dy * dy <= 40) tile_plot(SHADOW_S_TILE, x, y, 5);
        }
}

static void clear_field(void) {
    for (int i = 0; i < MAX_BULLETS; i++) bullets[i].active = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) enemies[i].active = 0;
    for (int i = 0; i < MAX_EBULLETS; i++) ebullets[i].active = 0;
    score = 0;
    health = 100;
    over = 0;
    invuln = 0;
    cool = 0;
}

void game_init(void) {
#ifndef HAVE_GAME_ART
    OBJ_PAL[5] = RGB15(31, 28, 8);    // bullet: hot yellow
    OBJ_PAL[6] = RGB15(30, 4, 4);     // enemy red / life pips
    OBJ_PAL[7] = RGB15(13, 2, 2);     // enemy dark fill
    OBJ_PAL[8] = RGB15(30, 15, 4);    // enemy orange core
    OBJ_PAL[15] = RGB15(31, 31, 31);  // HUD digits: white
#else
    // shared palette already loaded by sprite_init() from JET_SPR_PAL;
    // slots 5 (bullet), 6/7/8 (enemy), 15 (digits) are pinned by the converter
#endif
    build_tiles();
    // OBJ palette bank 1 mirrors bank 0, except slot 5 is enemy-bullet red:
    // same bolt tile, red tint, selectable per sprite via attr2 bits 12..15.
    for (int i = 0; i < 16; i++) OBJ_PAL[16 + i] = OBJ_PAL[i];
    OBJ_PAL[16 + 5] = RGB15(30, 6, 6);
    // OBJ palette bank 2 mirrors bank 0, except slot 5 is shadow dark grey.
    for (int i = 0; i < 16; i++) OBJ_PAL[32 + i] = OBJ_PAL[i];
    OBJ_PAL[32 + 5] = RGB15(10, 10, 12);
    for (int i = 0; i < 15; i++) {   // altitude bar track, fixed left edge
        OAM[(BAR_SPR + i) * 4] = (u16)(30 + i * 8);
        OAM[(BAR_SPR + i) * 4 + 1] = 3;
        OAM[(BAR_SPR + i) * 4 + 2] = BAR_TILE;
    }
    frame = 0;
    rng = 0x12345678;
    clear_field();
}

int game_is_over(void) { return over; }

static void fire(s32 px, s32 py, s32 yaw) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (bullets[i].active) continue;
        s32 s = isin(yaw), c = icos(yaw);
        bullets[i].x = px + ((s * 5120) >> 8);    // nose, 20 px ahead
        bullets[i].y = py - ((c * 5120) >> 8);
        bullets[i].vx = (s * BULLET_SPEED) >> 8;
        bullets[i].vy = -((c * BULLET_SPEED) >> 8);
        bullets[i].life = BULLET_LIFE;
        bullets[i].alt = cam_alt;   // straight and level: dives dodge, climbs engage
        bullets[i].active = 1;
        return;
    }
}

// aim enemy i at a world point (shortest way round the wrapping world)
static void aim_at(int i, s32 tx, s32 ty) {
    s32 dx = wrap_delta(tx - enemies[i].x);
    s32 dy = wrap_delta(ty - enemies[i].y);
    s32 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    s32 m = ax > ay ? ax : ay;
    if (m < 256) m = 256;
    enemies[i].vx = dx * enemies[i].spd / m;
    enemies[i].vy = dy * enemies[i].spd / m;
}

static void spawn(s32 px, s32 py) {
    if ((frame % SPAWN_EVERY) != 0) return;
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) n += enemies[i].active;
    if (n >= SPAWN_CAP) return;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (enemies[i].active) continue;
        u32 r = next_rand();
        s32 a = (s32)((r & 255) << 8);
        s32 s = isin(a), c = icos(a);
        enemies[i].x = (px + ((s * SPAWN_DIST) >> 8)) & WRAPMASK;
        enemies[i].y = (py - ((c * SPAWN_DIST) >> 8)) & WRAPMASK;
        enemies[i].spd = ENEMY_SPEED + (s32)(r % 100);
        enemies[i].cool = 60 + (s32)(r % 60);
        enemies[i].alt = 0;   // climbs up to engage you
        enemies[i].orb = (int)(r & 0xFFFF);
        aim_at(i, px, py);
        enemies[i].active = 1;
        return;
    }
}

// straight shot at the player's current position (no homing)
static void enemy_fire(int i, s32 px, s32 py) {
    for (int b = 0; b < MAX_EBULLETS; b++) {
        if (ebullets[b].active) continue;
        s32 dx = wrap_delta(px - enemies[i].x);
        s32 dy = wrap_delta(py - enemies[i].y);
        s32 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        s32 m = ax > ay ? ax : ay;
        if (m < 256) return;   // on top of the player: hold fire, don't kamikaze
        ebullets[b].x = enemies[i].x;
        ebullets[b].y = enemies[i].y;
        ebullets[b].vx = dx * EBULLET_SPEED / m;
        ebullets[b].vy = dy * EBULLET_SPEED / m;
        ebullets[b].life = EBULLET_LIFE;
        ebullets[b].alt = enemies[i].alt;   // straight and level like yours
        ebullets[b].active = 1;
        return;
    }
}

static void step_things(s32 px, s32 py, s32 yaw, int palt) {
    (void)yaw;
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) continue;
        bullets[i].x = (bullets[i].x + bullets[i].vx) & WRAPMASK;
        bullets[i].y = (bullets[i].y + bullets[i].vy) & WRAPMASK;
        if (--bullets[i].life <= 0) bullets[i].active = 0;
    }
    for (int i = 0; i < MAX_EBULLETS; i++) {
        if (!ebullets[i].active) continue;
        ebullets[i].x = (ebullets[i].x + ebullets[i].vx) & WRAPMASK;
        ebullets[i].y = (ebullets[i].y + ebullets[i].vy) & WRAPMASK;
        if (--ebullets[i].life <= 0) ebullets[i].active = 0;
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) continue;
        // circle the jet: orbit point swings around you so drones stay
        // visible, crossing in front regularly instead of hiding behind
        enemies[i].orb += (i & 1) ? -ORBIT_RATE : ORBIT_RATE;
        s32 ox = (px + ((isin(enemies[i].orb) * ORBIT_R) >> 8)) & WRAPMASK;
        s32 oy = (py - ((icos(enemies[i].orb) * ORBIT_R) >> 8)) & WRAPMASK;
        aim_at(i, ox, oy);
        if (enemies[i].alt < palt) {   // match your height to follow you
            enemies[i].alt += 4;
            if (enemies[i].alt > palt) enemies[i].alt = palt;
        } else if (enemies[i].alt > palt) {
            enemies[i].alt -= 4;
            if (enemies[i].alt < palt) enemies[i].alt = palt;
        }
        enemies[i].x = (enemies[i].x + enemies[i].vx) & WRAPMASK;
        enemies[i].y = (enemies[i].y + enemies[i].vy) & WRAPMASK;
        s32 dx = wrap_delta(px - enemies[i].x) >> 8;
        s32 dy = wrap_delta(py - enemies[i].y) >> 8;
        if (dx * dx + dy * dy > 420 * 420) {
            enemies[i].active = 0;  // lost it
            continue;
        }
        if (--enemies[i].cool <= 0) {
            enemies[i].cool = 100 + (int)(next_rand() % 80);
            enemy_fire(i, px, py);
        }
    }
}

static void collide(s32 px, s32 py) {
    for (int b = 0; b < MAX_BULLETS; b++) {
        if (!bullets[b].active) continue;
        for (int e = 0; e < MAX_ENEMIES; e++) {
            if (!enemies[e].active) continue;
            int da = bullets[b].alt - enemies[e].alt;   // dives dodge, climbs engage
            if (da < 0) da = -da;
            if (da >= ALT_HIT_WINDOW) continue;
            s32 dx = wrap_delta(bullets[b].x - enemies[e].x) >> 8;
            s32 dy = wrap_delta(bullets[b].y - enemies[e].y) >> 8;
            if (dx * dx + dy * dy < 14 * 14) {
                bullets[b].active = 0;
                enemies[e].active = 0;
                score += KILL_SCORE;
                break;
            }
        }
    }
    if (invuln) return;
    // enemies no longer kamikaze: only their straight shots can hurt the jet
    for (int b = 0; b < MAX_EBULLETS; b++) {
        if (!ebullets[b].active) continue;
        int da = cam_alt - ebullets[b].alt;   // flying at another height dodges
        if (da < 0) da = -da;
        if (da >= ALT_HIT_WINDOW) continue;
        s32 dx = wrap_delta(px - ebullets[b].x) >> 8;
        s32 dy = wrap_delta(py - ebullets[b].y) >> 8;
        if (dx * dx + dy * dy < 14 * 14) {
            for (int k = 0; k < MAX_EBULLETS; k++) ebullets[k].active = 0;
            invuln = 120;
            health -= 10;
            if (health <= 0) {
                health = 0;
                over = 1;
            }
            return;
        }
    }
}

int game_update(s32 px, s32 py, s32 yaw, s32 camYaw, int alt) {
    frame++;
    cam_c = icos(camYaw);
    cam_s = isin(camYaw);
    cam_ox = px - (cam_c * JX - cam_s * JY);
    cam_oy = py - (cam_s * JX + cam_c * JY);
    cam_alt = alt;
    cam_zf = alt_zoom(alt);
    u16 k = (u16)(~REG_KEYINPUT & 0x3FF);
    if (over) {
        if (k & KEY_START) {
            clear_field();
            frame = 0;
            rng = 0x12345678;
            return 1;   // caller resets the jet to spawn
        }
        return 0;
    }
    if (cool) cool--;
#ifdef AUTOFIRE
    if (!cool) { fire(px, py, yaw); cool = FIRE_COOL; }  // headless test hook
#else
    if ((k & KEY_B) && !cool) {
        fire(px, py, yaw);
        cool = FIRE_COOL;
    }
#endif
    spawn(px, py);
    step_things(px, py, yaw, alt);
    collide(px, py);
    if (invuln) invuln--;
    return 0;
}

// world (8.8) -> screen pixels through the frozen camera transform,
// scaled about the jet by the zoom factor (cam_zf, 8.8 fixed, 256 = 1x)
static int w2sx(s32 wx, s32 wy) {
    s32 dx = wrap_delta(wx - cam_ox), dy = wrap_delta(wy - cam_oy);
    int ux = (int)(((cam_c * dx >> 8) + (cam_s * dy >> 8)) >> 8);
    return JX + (ux - JX) * 256 / cam_zf;
}
static int w2sy(s32 wx, s32 wy) {
    s32 dx = wrap_delta(wx - cam_ox), dy = wrap_delta(wy - cam_oy);
    int uy = (int)(((-cam_s * dx >> 8) + (cam_c * dy >> 8)) >> 8);
    return JY + (uy - JY) * 256 / cam_zf;
}

static void spr(int n, int x, int y, int tile, int sizebit, int palbank) {
    if (x < -24 || x > 240 + 24 || y < -24 || y > 160 + 24) {
        OAM[n * 4] = 0x0200;   // hide (GBA coords wrap, so clip explicitly)
        return;
    }
    OAM[n * 4] = (u16)(y & 0xFF);
    OAM[n * 4 + 1] = (u16)((x & 0x1FF) | sizebit);
    OAM[n * 4 + 2] = (u16)(tile | (palbank << 12));
}

// shadow for a plane at absolute altitude alt, drawn at its ground point:
// low = big blob just below, high = small blob far below (sun straight above)
static void draw_shadow(int n, int sx, int sy, int alt) {
    int dy = alt >> 2;
    if (dy > 48) dy = 48;
    if (alt < 85)
        spr(n, sx - 8, sy - 8 + dy, SHADOW_L_TILE, 1 << 14, 2);
    else if (alt < 170)
        spr(n, sx - 8, sy - 8 + dy, SHADOW_M_TILE, 1 << 14, 2);
    else
        spr(n, sx - 4, sy - 4 + dy, SHADOW_S_TILE, 0, 2);
}

void game_draw(void) {
    if (invuln && ((frame >> 3) & 1))   // hit blink
        OAM[0] = 0x0200;
    else
        OAM[0] = (u16)(((JY - 16) & 0xFF) | (3 << 8));   // affine, double-size 32x32 box
    OAM[1] = (u16)(((JX - 16) & 0x1FF) | (1 << 14));     // 16x16, affine group 0
    OAM[2] = 0;                                          // tile 0, palette 0
    draw_shadow(PLAYER_SHADOW_SPR, JX, JY, cam_alt);     // yours follows you
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) {
            OAM[(BULLET_SPR + i) * 4] = 0x0200;
            continue;
        }
        spr(BULLET_SPR + i, w2sx(bullets[i].x, bullets[i].y) - 4,
            w2sy(bullets[i].x, bullets[i].y) - 4, BULLET_TILE, 0, 0);
    }
    for (int i = 0; i < MAX_EBULLETS; i++) {   // enemy straight shots, red bank
        if (!ebullets[i].active) {
            OAM[(EBULLET_SPR + i) * 4] = 0x0200;
            continue;
        }
        spr(EBULLET_SPR + i, w2sx(ebullets[i].x, ebullets[i].y) - 4,
            w2sy(ebullets[i].x, ebullets[i].y) - 4, BULLET_TILE, 0, 1);
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) {
            OAM[(ENEMY_SPR + i) * 4] = 0x0200;
            OAM[(SHADOW_SPR + i) * 4] = 0x0200;
            continue;
        }
        int ex = w2sx(enemies[i].x, enemies[i].y);
        int ey = w2sy(enemies[i].x, enemies[i].y);
        draw_shadow(SHADOW_SPR + i, ex, ey, enemies[i].alt);
        spr(ENEMY_SPR + i, ex - 8, ey - 8, ENEMY_TILE, 1 << 14, 0);
    }
    int v = score;   // 5-digit score, top-left
    for (int i = 4; i >= 0; i--) {
        int d = v % 10;
        v /= 10;
        int n = SCORE_SPR + i;
        OAM[n * 4] = 4;
        OAM[n * 4 + 1] = (u16)(4 + i * 9);
        OAM[n * 4 + 2] = (u16)(DIGIT_TILE + d);
    }
    int h = health;   // health percent readout, top-right: NNN%
    for (int i = 2; i >= 0; i--) {
        int d = h % 10;
        h /= 10;
        int n = HEALTH_SPR + i;
        OAM[n * 4] = 4;
        OAM[n * 4 + 1] = (u16)(200 + i * 9);
        OAM[n * 4 + 2] = (u16)(DIGIT_TILE + d);
    }
    int pn = HEALTH_SPR + 3;
    OAM[pn * 4] = 4;
    OAM[pn * 4 + 1] = 227;
    OAM[pn * 4 + 2] = PCT_TILE;
    int my = 140 - ((cam_alt * 112) >> 8);   // altitude marker slides the bar
    OAM[MARK_SPR * 4] = (u16)(my & 0xFF);
    OAM[MARK_SPR * 4 + 1] = 3;
    OAM[MARK_SPR * 4 + 2] = MARK_TILE;
}

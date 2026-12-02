// Shooter layer on the flight demo: bullets (straight/spread via SELECT), orbiting enemies, altitude-gated hits, HUD.
// Positions are 8.8 fixed-point in the finite 4096x4096 world (edges clamp, no wrap).
//
// OAM layout (all built in shadow oam_buf during HDraw, DMA3-copied in VBlank):
//   0      : player jet (16x16 affine double-size, affine group 0, prio 1)
//   1..12  : player bullets (8x8, palbank 0, prio 1)
//   13..20 : enemies (16x16, palbank 0, prio 1)
//   21..25 : 5-digit score HUD (8x8, prio 0)
//   26..29 : 3-digit health + '%' HUD (8x8, prio 0)
//   30..45 : enemy bullets (8x8, palbank 1 red, prio 1)
//   46..60 : altitude bar track (15 x 8x8, prio 0)
//   61     : altitude marker (8x8, prio 0)
//   62..69 : enemy shadows (16x16 or 8x8, palbank 2 dark, prio 2)
//   70     : player shadow (16x16 or 8x8, palbank 2 dark, prio 2)
//   71..73 : weapon indicator (8x8 bullet icons, palbank 0, prio 0): 1 icon = straight, 3 = spread
//   74..78 : heal pickups (blue P crate, 16x16, palbank 0, prio 1)
//   79..83 : pickup arrows (16x16 affine groups 1..5, palbank 0, prio 0)
//   84..127: banner text (8x8 letters/digits, prio 0); during MISSION DONE
//            sprites 71..83 are reused as text overflow (weapon/pickups hidden)
//   pause map: 9x5 tiles in 72..116, blinking you-dot in 71 (lowest slot =
//            on top), discovered-site markers in 21..29 (score/health hidden
//            in pause, restored on resume), PAUSED in 117..122,
//            START hint in 123..127; play toast reuses 84..127
//
// OBJ tiles 16..50 and palette slots 5..11, 15 belong to this module;
// jet art keeps tiles 0..15 and palette slots 0..4.
// Text font adds tiles 51..79 (A-Z, ':', '!', '.').
#include "game.h"
#include "math_fp.h"
#include "locations.h"

#if __has_include("jet_sprite.h")
#include "jet_sprite.h"
#include "game_sprites.h"
#define HAVE_GAME_ART 1
#endif

// ── Limits & OAM / tile slots
#define MAX_BULLETS        12
#define MAX_ENEMIES        8
#define MAX_EBULLETS       16

#define BULLET_TILE        16
#define ENEMY_TILE         17   // 16x16: tiles 17..20
#define DIGIT_TILE         21   // '0'..'9' -> tiles 21..30
#define PCT_TILE           31   // '%' glyph
#define BAR_TILE           32   // altitude bar track segment
#define MARK_TILE          33   // altitude marker
#define SHADOW_L_TILE      34   // 16x16 low-altitude shadow (tiles 34..37)
#define SHADOW_M_TILE      38   // 16x16 mid-altitude shadow (tiles 38..41)
#define SHADOW_S_TILE      42   // 8x8 high-altitude shadow

#define JET_SPR            0
#define BULLET_SPR         1
#define ENEMY_SPR          13
#define SCORE_SPR          21   // 5 digits, top-left
#define HEALTH_SPR         26   // 3 digits + '%', top-right
#define EBULLET_SPR        30
#define BAR_SPR            46   // 15 segments, fixed left edge
#define MARK_SPR           61   // altitude marker
#define SHADOW_SPR         62   // 8 enemy shadows
#define PLAYER_SHADOW_SPR  70
#define WEAPON_SPR         71   // 3 bullet icons showing current weapon
#define PICKUP_SPR         74   // 5 heal crates (16x16)
#define ARROW_SPR          79   // 5 edge arrows (16x16 affine)
#define TEXT_SPR           84   // banner text pool (44 sprites: 84..127)
#define TEXT_SPR_COUNT     44
#define OAM_USED_COUNT     128  // full shadow OAM incl. banner text

#define MAX_PICKUPS        5
#define PICKUP_TILE        43   // 16x16: tiles 43..46 (blue P crate, row3 col2)
#define ARROW_TILE         47   // 16x16 pointer (row1 col4), points up at rest (tiles 47..50)
#define LETTER_BASE        51   // 'A'..'Z' -> tiles 51..76
#define TILE_COLON         77
#define TILE_EXCL          78
#define TILE_DOT           79

// ── Mission flow (one finite huge world, no level regen): MISSION X banner,
// 3-2-1 countdown, GO!, play, MISSION COMPLETE stats, A starts next mission.
// START pauses to an equipment/map screen (ST_PAUSED) with a red you-dot.
#define ST_INTRO           0
#define ST_PLAY            1
#define ST_FINISHED        2
#define ST_PAUSED          3
// Minimap: 9x5 OBJ tiles (72x40 px) + 1 red-dot tile, drawn on pause.
// All inside slots 71..127 so resume is safe (weapon/pickup/arrow slots
// are rewritten in play, 84..127 hidden). Dot MUST use the lowest slot:
// same-priority sprites with lower OAM index render on top, so the dot
// (71) draws over the map tiles (72..116). Then 117..122 (PAUSED),
// 123..127 (START hint).
#define MAP_TILES_W        9
#define MAP_TILES_H        5
#define MAP_TILE_BASE      80
#define MAP_DOT_TILE       140
#define MAP_LOC_TILE       141   // yellow location marker (pause map)
#define MARK_SLOT          21    // pause markers reuse score/health sprites
#define MAP_SPR            72
#define MAP_DOT_SPR        71
#define MAP_TEXT_SPR       117
#define MAP_HINT_SPR       123
#define MAP_X0             84
#define MAP_Y0             58
// L/R zoom: cells per map pixel (uniform, all even for shift taps).
#define MAP_ZOOM_LEVELS    4
#define INTRO_LEVEL_FRAMES 120  // "LEVEL X" shown
#define INTRO_COUNT_FRAMES 60   // each of "3", "2", "1"
#define INTRO_GO_FRAMES    60   // "GO!" shown
#define INTRO_TOTAL_FRAMES (INTRO_LEVEL_FRAMES + 3 * INTRO_COUNT_FRAMES + INTRO_GO_FRAMES)
#define HEAL_AMOUNT        25   // health per pickup, capped at 100
#define PICKUP_RADIUS_SQ   (14 * 14)
#define PICKUP_RESPAWN_FRAMES (20 * 60) // 20 seconds at 60 fps
#define LEVEL_ENEMIES      15   // kills to clear a map (max 3 at once via SPAWN_CAP)

#define ATTR0_AFFINE       (1u << 8)
#define ATTR1_AFFINE(n)    ((u16)(((n) & 31u) << 9))

// ── Gameplay tuning
#define ALT_HIT_WINDOW     48   // altitude delta threshold for bullet hits
#define BULLET_SPEED       1100 // subpixels/frame (~4.3 px)
#define BULLET_LIFE        75
#define FIRE_COOL          12
#define ENEMY_SPEED        800  // base subpixels/frame
#define ORBIT_R            (80 * 256)
#define ORBIT_RATE         200  // angle units/frame (~5.5 s per orbit)
#define SPAWN_EVERY        80   // frames between spawns
#define SPAWN_CAP          3    // max simultaneous enemies
#define SPAWN_DIST         (220 * 256)
#define EBULLET_SPEED      900
#define EBULLET_LIFE       170
#define KILL_SCORE         100
#define MAX_SCORE          99999u
#define HIT_RADIUS_SQ      (14 * 14)
#define DESPAWN_DIST_SQ    (420 * 420)

// Compact power-of-2 bullet struct (16 bytes): life == 0 means inactive.
typedef struct {
    s32 x, y;
    s16 vx, vy;
    u8  life;
    u8  alt;
    u8  pad[2];
} Bullet;

_Static_assert(sizeof(Bullet) == 16, "Bullet should be 16 bytes for fast indexing");

typedef struct {
    s32 x, y;
    s16 vx, vy;
    u16 spd;
    u16 orb;
    u8  cool;
    u8  alt;
    u8  active;
    u8  pad;
} Enemy;

// ── State (IWRAM BSS)
static ObjAttr oam_buf[128] __attribute__((aligned(4)));
static Bullet  bullets[MAX_BULLETS];
static Bullet  ebullets[MAX_EBULLETS];
static Enemy   enemies[MAX_ENEMIES];
static s32 pickup_x[MAX_PICKUPS];
static s32 pickup_y[MAX_PICKUPS];
static u8 pickup_active[MAX_PICKUPS];
static u16 pickup_timer[MAX_PICKUPS];
static int active_pickups;
static int level;
static int kills_this_level;
static u32 world_seed;
static int state;            // ST_INTRO / ST_PLAY / ST_FINISHED
static int state_timer;      // frames spent in ST_INTRO
static int level_time;       // PLAY frames this level (for TIME stat)
static int shots_fired;      // player bullets fired this level (for PRECISION stat)
static int shots_hit;        // player bullets that killed a drone this level
static int pickups_taken;    // heal crates collected this level
static int fin_prec;         // frozen PRECISION % shown on FINISHED screen
static int fin_secs;         // frozen TIME seconds shown on FINISHED screen
static int fin_pickups;      // frozen PICKUPS count shown on FINISHED screen
static char toast_buf[24];   // discovery toast text ("DISCOVERED GARAGE")
static int toast_timer;      // frames left to show it (0 = hidden)
static int heal_tick;        // garage repair throttle counter
static u8 mark_x[9];         // pause-map location markers (screen px)
static u8 mark_y[9];
static int mark_n;

static u32 score;
static int health;
static int over;
static int invuln;
static int cool;
static int spawn_timer;
static int active_bullets;
static int active_ebullets;
static int active_enemies;
static int score_dirty;
static int health_dirty;
static u32 frame;
static u32 rng = 0x12345678u;
static int weapon;          // WEAPON_STRAIGHT / WEAPON_SPREAD
static u16 prev_keys;       // for SELECT edge detection (weapon cycle)

// ── Fast PRNG (zero division)
static inline u32 next_rand(void) {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 16;
}

static inline int rand_range(u32 n) {
    return (int)((next_rand() * n) >> 16);
}

// ── Tile plotting (init-time only)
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

// 5x7 letter font (rows 0..6, row 7 blank) for banner/stats text.
static const u8 LETTERS[26][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // A
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, // B
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, // C
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, // D
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, // E
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, // F
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // H
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, // I
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, // J
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, // K
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, // L
    {0x11, 0x1B, 0x1B, 0x1B, 0x11, 0x11, 0x11}, // M
    {0x11, 0x19, 0x19, 0x15, 0x13, 0x13, 0x11}, // N
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // O
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, // Q
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, // S
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // U
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, // V
    {0x11, 0x11, 0x11, 0x1B, 0x1B, 0x1B, 0x11}, // W
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, // X
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, // Y
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, // Z
};
static const u8 GLYPH_COLON[7] = { 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00 };
static const u8 GLYPH_EXCL[7]  = { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 };
static const u8 GLYPH_DOT[7]   = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00 };

static void tile_plot(int tile, int x, int y, int col) {
    int at = tile * 16 + y * 2 + (x >> 2);
    int sh = (x & 3) * 4;
    OBJ_VRAM[at] = (u16)((OBJ_VRAM[at] & ~(15 << sh)) | (col << sh));
}

static void tile_plot16(int tile, int x, int y, int col) {
    int t = tile + (y >> 3) * 2 + (x >> 3);
    tile_plot(t, x & 7, y & 7, col);
}

static void blob16(int tile, int r2, int col) {
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int dx = 2 * x - 15;
            int dy = 2 * y - 15;
            if (dx * dx + dy * dy <= r2) {
                tile_plot16(tile, x, y, col);
            }
        }
    }
}

#ifndef HAVE_GAME_ART
static int enemy_colour(int x, int y) {
    int dx = 2 * x - 15;
    int dy = 2 * y - 15;
    int q = dx * dx + dy * dy;
    if (q > 392) return 0;
    if (q > 242) return 6;
    if (q > 50)  return 7;
    return 8;
}
#endif

static void build_pickup_tiles(void) {
    // Blue P crate 16x16 (tiles 43..46): dark outline, blue fill, highlight, white P.
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int col = 10;
            if (x == 0 || x == 15 || y == 0 || y == 15) col = 9;
            else if (y == 1 || x == 1) col = 11;
            tile_plot16(PICKUP_TILE, x, y, col);
        }
    }
    static const u8 P_GLYPH[7] = { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 };
    for (int y = 0; y < 7; y++) {
        for (int x = 0; x < 5; x++) {
            if ((P_GLYPH[y] >> (4 - x)) & 1) {
                tile_plot16(PICKUP_TILE, 5 + x, 4 + y, 15);
            }
        }
    }
    // Edge pointer 16x16 pointing up (tiles 47..50): yellow arrow, dark outline.
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int col = 0;
            int half = (y <= 9) ? (1 + (y * 7) / 9) : 2;
            int cx = (x >= 8 - half && x < 8 + half) ? 1 : 0;
            int stem = (y >= 10 && x >= 6 && x < 10) ? 1 : 0;
            if (cx || stem) col = 5;
            if (cx && (x == 8 - half || x == 8 + half - 1)) col = 4;
            if (y == 0 && (x == 7 || x == 8)) col = 4;
            if (y >= 10 && (x < 6 || x >= 10)) col = 0;
            if (y == 15 && (x >= 6 && x < 10)) col = 4;
            if (col) tile_plot16(ARROW_TILE, x, y, col);
        }
    }
    tile_plot16(ARROW_TILE, 7, 4, 15); // white highlight
    tile_plot16(ARROW_TILE, 7, 5, 15);
}

static void build_tiles(void) {
    dma3_fill32(&OBJ_VRAM[16 * 16], 0, (64 * 16) / 2); // clear tiles 16..79
#ifdef HAVE_GAME_ART
    dma3_copy16(&OBJ_VRAM[16 * 16], GAME_SPR_TILES, 256);
#else
    for (int y = 2; y < 6; y++) {
        for (int x = 2; x < 6; x++) {
            tile_plot(BULLET_TILE, x, y, 5);
        }
    }
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int c = enemy_colour(x, y);
            if (c) tile_plot16(ENEMY_TILE, x, y, c);
        }
    }
#endif
    for (int g = 0; g < 11; g++) {
        for (int y = 0; y < 7; y++) {
            for (int x = 0; x < 5; x++) {
                if ((FONT[g][y] >> (4 - x)) & 1) {
                    tile_plot(DIGIT_TILE + g, x, y, g == 10 ? 6 : 15);
                }
            }
        }
    }
    for (int g = 0; g < 26; g++) {
        for (int y = 0; y < 7; y++) {
            for (int x = 0; x < 5; x++) {
                if ((LETTERS[g][y] >> (4 - x)) & 1) {
                    tile_plot(LETTER_BASE + g, x, y, 15);
                }
            }
        }
    }
    for (int y = 0; y < 7; y++) {
        for (int x = 0; x < 5; x++) {
            if ((GLYPH_COLON[y] >> (4 - x)) & 1) tile_plot(TILE_COLON, x, y, 15);
            if ((GLYPH_EXCL[y] >> (4 - x)) & 1)  tile_plot(TILE_EXCL, x, y, 15);
            if ((GLYPH_DOT[y] >> (4 - x)) & 1)   tile_plot(TILE_DOT, x, y, 15);
        }
    }
    for (int y = 0; y < 8; y++) {
        tile_plot(BAR_TILE, 0, y, 15);
        tile_plot(BAR_TILE, 7, y, 15);
    }
    for (int y = 2; y < 6; y++) {
        for (int x = 0; x < 8; x++) {
            tile_plot(MARK_TILE, x, y, 15);
        }
    }
    // Red you-dot tile for the pause minimap (built once, reused every pause).
    for (int y = 2; y < 6; y++) {
        for (int x = 2; x < 6; x++) {
            tile_plot(MAP_DOT_TILE, x, y, 6);
        }
    }
    // Yellow location-marker tile (discovered sites on the pause map).
    for (int y = 1; y < 7; y++) {
        for (int x = 1; x < 7; x++) {
            tile_plot(MAP_LOC_TILE, x, y, 5);
        }
    }
    blob16(SHADOW_L_TILE, 200, 5);
    blob16(SHADOW_M_TILE, 100, 5);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int dx = 2 * x - 7;
            int dy = 2 * y - 7;
            if (dx * dx + dy * dy <= 40) {
                tile_plot(SHADOW_S_TILE, x, y, 5);
            }
        }
    }
    build_pickup_tiles();
}

static void spawn_pickups_at(s32 px, s32 py);
void game_build_map_tiles(s32 px, s32 py);
// Pause-map state (defined with the banner code below; tentative here
// so game_update can read/write it before its definition point).
static int map_zoom = 1;
static int map_view_ox, map_view_oy;
static int map_dot_x, map_dot_y;

static void tint_level_palette(int lvl) {
    // New palette per map: small per-channel shifts on BG slots 1..31, clamped.
    int kind = lvl & 3;
    int dr = 0, dg = 0, db = 0;
    if (kind == 1) { dr = 4; dg = 1; db = -2; }
    else if (kind == 2) { dr = -2; dg = 3; db = 1; }
    else if (kind == 3) { dr = 2; dg = -2; db = 5; }
    if (!dr && !dg && !db) return;
    for (int i = 1; i < 32; i++) {
        u16 c = BG_PAL[i];
        int r = (c & 31) + dr;
        int g = ((c >> 5) & 31) + dg;
        int b = ((c >> 10) & 31) + db;
        if (r < 0) r = 0; else if (r > 31) r = 31;
        if (g < 0) g = 0; else if (g > 31) g = 31;
        if (b < 0) b = 0; else if (b > 31) b = 31;
        BG_PAL[i] = (u16)(r | (g << 5) | (b << 10));
    }
}

static void reset_level_stats(void) {
    level_time = 0;
    shots_fired = 0;
    shots_hit = 0;
    pickups_taken = 0;
    fin_prec = 0;
    fin_secs = 0;
    fin_pickups = 0;
}

static void start_intro(void) {
    state = ST_INTRO;
    state_timer = 0;
}

// Freeze PRECISION/TIME/PICKUPS for the FINISHED screen (division-free).
static void finish_level(void) {
    int prec = 0;
    if (shots_fired > 0) {
        int num = shots_hit * 100;
        while (num >= shots_fired) {
            num -= shots_fired;
            prec++;
        }
        if (prec > 100) prec = 100;
    }
    fin_prec = prec;
    int t = level_time;
    int secs = 0;
    while (t >= 60) {
        t -= 60;
        secs++;
    }
    fin_secs = secs;
    fin_pickups = pickups_taken;
    for (int i = 0; i < MAX_BULLETS; i++) bullets[i].life = 0;
    for (int i = 0; i < MAX_EBULLETS; i++) ebullets[i].life = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) enemies[i].active = 0;
    active_bullets = 0;
    active_ebullets = 0;
    active_enemies = 0;
    state = ST_FINISHED;
}

static void advance_mission(void) {
    // One finite huge world: next mission keeps the same map, only the
    // mission counter / stats reset. No world_init, no palette re-tint.
    level++;
    kills_this_level = 0;
    for (int i = 0; i < MAX_BULLETS; i++) bullets[i].life = 0;
    for (int i = 0; i < MAX_EBULLETS; i++) ebullets[i].life = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) enemies[i].active = 0;
    active_bullets = 0;
    active_ebullets = 0;
    active_enemies = 0;
    invuln = 0;
    cool = 0;
    spawn_timer = SPAWN_EVERY;
    reset_level_stats();
    start_intro();
}

static void spawn_pickups_at(s32 px, s32 py) {
    // 5 positions near the player (huge world: world-random would strand them).
    // ±511px random offset, clamped with a 32px world margin, no division.
    for (int i = 0; i < MAX_PICKUPS; i++) {
        int ox = (int)(next_rand() & 1023u) - 512;
        int oy = (int)(next_rand() & 1023u) - 512;
        s32 x = clamp_world(px + (s32)(ox << 8));
        s32 y = clamp_world(py + (s32)(oy << 8));
        if (x < (32 << 8)) x = (32 << 8);
        else if (x >= ((WORLD_W_PX - 32) << 8)) x = ((WORLD_W_PX - 32) << 8) - 1;
        if (y < (32 << 8)) y = (32 << 8);
        else if (y >= ((WORLD_W_PX - 32) << 8)) y = ((WORLD_W_PX - 32) << 8) - 1;
        pickup_x[i] = x;
        pickup_y[i] = y;
        pickup_active[i] = 1;
        pickup_timer[i] = 0;
    }
    active_pickups = MAX_PICKUPS;
}

static void clear_field(void) {
    level = 1;
    kills_this_level = 0;
    world_seed = 7u;
    tint_level_palette(level);
    for (int i = 0; i < MAX_BULLETS; i++)  bullets[i].life = 0;
    for (int i = 0; i < MAX_ENEMIES; i++)  enemies[i].active = 0;
    for (int i = 0; i < MAX_EBULLETS; i++) ebullets[i].life = 0;
    spawn_pickups_at((s32)((WORLD_W_PX / 2) << 8), (s32)((WORLD_W_PX / 2) << 8));
    active_bullets = 0;
    active_ebullets = 0;
    active_enemies = 0;
    score = 0;
    health = 100;
    over = 0;
    invuln = 0;
    cool = 0;
    spawn_timer = SPAWN_EVERY;
    score_dirty = 1;
    health_dirty = 1;
    weapon = WEAPON_STRAIGHT;
    prev_keys = 0;
    locations_init(world_seed);
    toast_timer = 0;
    toast_buf[0] = 0;
    heal_tick = 0;
    mark_n = 0;
    reset_level_stats();
    start_intro();
}

void game_init(void) {
#ifndef HAVE_GAME_ART
    OBJ_PAL[5]  = RGB15(31, 28, 8);   // bullet: hot yellow
    OBJ_PAL[6]  = RGB15(30, 4, 4);    // enemy red / '%'
    OBJ_PAL[7]  = RGB15(13, 2, 2);    // enemy dark fill
    OBJ_PAL[8]  = RGB15(30, 15, 4);   // enemy orange core
    OBJ_PAL[15] = RGB15(31, 31, 31);  // HUD digits: white
#endif
    // Blue P crate shades (free slots 9..11, shared by pickup + arrow outline uses 4/5/15).
    OBJ_PAL[9]  = RGB15(2, 3, 10);    // crate outline
    OBJ_PAL[10] = RGB15(9, 15, 29);   // crate blue
    OBJ_PAL[11] = RGB15(16, 22, 31);  // crate highlight
    build_tiles();

    // Palette bank 1: mirror bank 0 with red slot 5 (enemy bullets).
    // Palette bank 2: mirror bank 0 with dark grey slot 5 (shadows).
    for (int i = 0; i < 16; i++) {
        u16 c = OBJ_PAL[i];
        OBJ_PAL[16 + i] = c;
        OBJ_PAL[32 + i] = c;
    }
    OBJ_PAL[16 + 5] = RGB15(30, 6, 6);
    OBJ_PAL[32 + 5] = RGB15(10, 10, 12);

    // Initialize shadow OAM: hide all 128 sprites, then place static HUD slots once.
    for (int i = 0; i < 128; i++) {
        oam_buf[i].attr0 = ATTR0_HIDE;
        oam_buf[i].attr1 = 0;
        oam_buf[i].attr2 = 0;
        oam_buf[i].fill  = 0;
    }

    // Player jet fixed attributes (affine group 0, 16x16, prio 1).
    oam_buf[JET_SPR].attr1 = (u16)(((JX - 16) & ATTR1_X_MASK) | ATTR1_SIZE_16);
    oam_buf[JET_SPR].attr2 = (u16)(0 | ATTR2_PRIO(1));

    // Score digits (5 sprites, top-left, prio 0).
    for (int i = 0; i < 5; i++) {
        oam_buf[SCORE_SPR + i].attr0 = 4;
        oam_buf[SCORE_SPR + i].attr1 = (u16)(4 + i * 9);
        oam_buf[SCORE_SPR + i].attr2 = (u16)(DIGIT_TILE | ATTR2_PRIO(0));
    }

    // Health digits + '%' (top-right, prio 0).
    for (int i = 0; i < 3; i++) {
        oam_buf[HEALTH_SPR + i].attr0 = 4;
        oam_buf[HEALTH_SPR + i].attr1 = (u16)(200 + i * 9);
        oam_buf[HEALTH_SPR + i].attr2 = (u16)(DIGIT_TILE | ATTR2_PRIO(0));
    }
    oam_buf[HEALTH_SPR + 3].attr0 = 4;
    oam_buf[HEALTH_SPR + 3].attr1 = 227;
    oam_buf[HEALTH_SPR + 3].attr2 = (u16)(PCT_TILE | ATTR2_PRIO(0));

    // Altitude bar track (15 fixed segments, left edge, prio 0).
    for (int i = 0; i < 15; i++) {
        oam_buf[BAR_SPR + i].attr0 = (u16)(30 + i * 8);
        oam_buf[BAR_SPR + i].attr1 = 3;
        oam_buf[BAR_SPR + i].attr2 = (u16)(BAR_TILE | ATTR2_PRIO(0));
    }
    oam_buf[MARK_SPR].attr1 = 3;
    oam_buf[MARK_SPR].attr2 = (u16)(MARK_TILE | ATTR2_PRIO(0));

    // Push all 128 sprites once so sprites 72..127 are hidden in hardware OAM.
    dma3_copy32(OAM, oam_buf, sizeof(oam_buf) / 4);

    frame = 0;
    rng = 0x12345678u;
    clear_field();
}

int game_is_over(void) {
    return over;
}

int game_is_playing(void) {
    return !over && state == ST_PLAY;
}

// ── Per-frame simulation helpers (inlined into IWRAM ARM game_update)
static inline void fire_one_bullet(s32 px, s32 py, s32 yaw, int palt) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (bullets[i].life) continue;
        s32 s = isin(yaw);
        s32 c = icos(yaw);
        bullets[i].x = clamp_world(px + ((s * 5120) >> 8)); // 20 px ahead of nose
        bullets[i].y = clamp_world(py - ((c * 5120) >> 8));
        bullets[i].vx = (s16)((s * BULLET_SPEED) >> 8);
        bullets[i].vy = (s16)(-((c * BULLET_SPEED) >> 8));
        bullets[i].life = BULLET_LIFE;
        bullets[i].alt = (u8)palt;
        active_bullets++;
        shots_fired++;
        return;
    }
}

static inline void fire_player_bullet(s32 px, s32 py, s32 yaw, int palt) {
    if (active_bullets >= MAX_BULLETS) return;
    fire_one_bullet(px, py, yaw, palt);
}

#define SPREAD_DELTA 2048  // ~11.25 deg fan per side

static inline void fire_player_spread(s32 px, s32 py, s32 yaw, int palt) {
    if (active_bullets >= MAX_BULLETS) return;
    fire_one_bullet(px, py, yaw, palt);
    if (active_bullets >= MAX_BULLETS) return;
    fire_one_bullet(px, py, yaw - SPREAD_DELTA, palt);
    if (active_bullets >= MAX_BULLETS) return;
    fire_one_bullet(px, py, yaw + SPREAD_DELTA, palt);
}

static inline void aim_enemy_at(Enemy *e, s32 tx, s32 ty) {
    s32 dx = tx - e->x;
    s32 dy = ty - e->y;
    aim_velocity(dx, dy, e->spd, &e->vx, &e->vy);
}

static inline void spawn_enemy(s32 px, s32 py) {
    if (--spawn_timer > 0) return;
    spawn_timer = SPAWN_EVERY;
    if (active_enemies >= SPAWN_CAP) return;
    if (kills_this_level + active_enemies >= LEVEL_ENEMIES) return;

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (enemies[i].active) continue;
        Enemy *e = &enemies[i];
        s32 a = (s32)((next_rand() & 255u) << 8);
        s32 s = isin(a);
        s32 c = icos(a);
        e->x = clamp_world(px + ((s * SPAWN_DIST) >> 8));
        e->y = clamp_world(py - ((c * SPAWN_DIST) >> 8));
        e->spd = (u16)(ENEMY_SPEED + rand_range(100));
        e->cool = (u8)(60 + rand_range(60));
        e->alt = 0;
        e->orb = (u16)next_rand();
        e->active = 1;
        aim_enemy_at(e, px, py);
        active_enemies++;
        return;
    }
}

static inline void enemy_fire(const Enemy *e, s32 px, s32 py) {
    if (active_ebullets >= MAX_EBULLETS) return;
    s32 dx = px - e->x;
    s32 dy = py - e->y;
    u32 ax = (u32)(dx < 0 ? -dx : dx);
    u32 ay = (u32)(dy < 0 ? -dy : dy);
    if ((ax > ay ? ax : ay) < 256u) return; // on top of player: hold fire

    for (int i = 0; i < MAX_EBULLETS; i++) {
        if (ebullets[i].life) continue;
        Bullet *b = &ebullets[i];
        b->x = e->x;
        b->y = e->y;
        aim_velocity(dx, dy, EBULLET_SPEED, &b->vx, &b->vy);
        b->life = EBULLET_LIFE;
        b->alt = e->alt;
        active_ebullets++;
        return;
    }
}

static inline void step_entities(s32 px, s32 py, int palt) {
    if (active_bullets > 0) {
        for (int i = 0; i < MAX_BULLETS; i++) {
            Bullet *b = &bullets[i];
            if (!b->life) continue;
            b->x += b->vx;
            b->y += b->vy;
            // Finite world: bullets die at the edge instead of wrapping.
            if (b->x < 0 || b->x >= WORLD_PX_SUB || b->y < 0 || b->y >= WORLD_PX_SUB) {
                b->life = 0;
                active_bullets--;
                continue;
            }
            if (--b->life == 0) active_bullets--;
        }
    }
    if (active_ebullets > 0) {
        for (int i = 0; i < MAX_EBULLETS; i++) {
            Bullet *b = &ebullets[i];
            if (!b->life) continue;
            b->x += b->vx;
            b->y += b->vy;
            if (b->x < 0 || b->x >= WORLD_PX_SUB || b->y < 0 || b->y >= WORLD_PX_SUB) {
                b->life = 0;
                active_ebullets--;
                continue;
            }
            if (--b->life == 0) active_ebullets--;
        }
    }
    if (active_enemies > 0) {
        for (int i = 0; i < MAX_ENEMIES; i++) {
            Enemy *e = &enemies[i];
            if (!e->active) continue;

            // Orbit around the player so drones stay visible and cross in front.
            e->orb = (u16)(e->orb + ((i & 1) ? -ORBIT_RATE : ORBIT_RATE));
            s32 ox = clamp_world(px + ((isin(e->orb) * ORBIT_R) >> 8));
            s32 oy = clamp_world(py - ((icos(e->orb) * ORBIT_R) >> 8));
            aim_enemy_at(e, ox, oy);

            // Match player's altitude at 4 units/frame.
            int ea = e->alt;
            if (ea < palt) {
                ea += 4;
                if (ea > palt) ea = palt;
            } else if (ea > palt) {
                ea -= 4;
                if (ea < palt) ea = palt;
            }
            e->alt = (u8)ea;

            e->x = clamp_world(e->x + e->vx);
            e->y = clamp_world(e->y + e->vy);

            s32 dx = (px - e->x) >> 8;
            s32 dy = (py - e->y) >> 8;
            if (dx * dx + dy * dy > DESPAWN_DIST_SQ) {
                e->active = 0;
                active_enemies--;
                continue;
            }
            if (--e->cool == 0) {
                e->cool = (u8)(100 + rand_range(80));
                enemy_fire(e, px, py);
            }
        }
    }
}

static inline void check_collisions(s32 px, s32 py, int palt) {
    if (active_bullets > 0 && active_enemies > 0) {
        for (int bi = 0; bi < MAX_BULLETS; bi++) {
            Bullet *b = &bullets[bi];
            if (!b->life) continue;
            for (int ei = 0; ei < MAX_ENEMIES; ei++) {
                Enemy *e = &enemies[ei];
                if (!e->active) continue;
                int da = (int)b->alt - (int)e->alt;
                if ((u32)(da + (ALT_HIT_WINDOW - 1)) >= (u32)(2 * ALT_HIT_WINDOW - 1))
                    continue;
                s32 dx = (b->x - e->x) >> 8;
                if ((u32)(dx + 13) > 26u) continue;
                s32 dy = (b->y - e->y) >> 8;
                if ((u32)(dy + 13) > 26u) continue;
                if (dx * dx + dy * dy < HIT_RADIUS_SQ) {
                    b->life = 0;
                    active_bullets--;
                    e->active = 0;
                    active_enemies--;
                    kills_this_level++;
                    shots_hit++;
                    score += KILL_SCORE;
                    if (score > MAX_SCORE) score = MAX_SCORE;
                    score_dirty = 1;
                    break;
                }
            }
        }
    }

    if (invuln || active_ebullets == 0) return;

    for (int bi = 0; bi < MAX_EBULLETS; bi++) {
        Bullet *b = &ebullets[bi];
        if (!b->life) continue;
        int da = palt - (int)b->alt;
        if ((u32)(da + (ALT_HIT_WINDOW - 1)) >= (u32)(2 * ALT_HIT_WINDOW - 1))
            continue;
        s32 dx = (px - b->x) >> 8;
        if ((u32)(dx + 13) > 26u) continue;
        s32 dy = (py - b->y) >> 8;
        if ((u32)(dy + 13) > 26u) continue;
        if (dx * dx + dy * dy < HIT_RADIUS_SQ) {
            for (int k = 0; k < MAX_EBULLETS; k++) ebullets[k].life = 0;
            active_ebullets = 0;
            invuln = 120;
            health -= 10;
            if (health <= 0) {
                health = 0;
                over = 1;
            }
            health_dirty = 1;
            return;
        }
    }
}

int IWRAM_CODE game_update(const PlayerState *p, u16 keys) {
    frame++;
    if (over) {
        if (keys & KEY_START) {
            rng = 0x12345678u;
            clear_field();
            frame = 0;
            prev_keys = keys;
            return 1;
        }
        prev_keys = keys;
        return 0;
    }
    if (state == ST_INTRO) {
        // Countdown banner: player frozen, no spawning or firing.
        if (++state_timer >= INTRO_TOTAL_FRAMES) {
            state = ST_PLAY;
            level_time = 0;
        }
        prev_keys = keys;
        return 0;
    }
    if (state == ST_FINISHED) {
        // Stats screen: wait for A to start the next mission (same world).
        if ((keys & KEY_A) && !(prev_keys & KEY_A)) {
            advance_mission();
        }
        prev_keys = keys;
        return 0;
    }
    if (state == ST_PAUSED) {
        // Equipment/map pause: L/R zooms the map, START or B resumes.
        if ((keys & KEY_L) && !(prev_keys & KEY_L)) {
            if (map_zoom < MAP_ZOOM_LEVELS - 1) {
                map_zoom++;
                game_build_map_tiles(p->px, p->py);
            }
        }
        if ((keys & KEY_R) && !(prev_keys & KEY_R)) {
            if (map_zoom > 0) {
                map_zoom--;
                game_build_map_tiles(p->px, p->py);
            }
        }
        if (((keys & KEY_START) && !(prev_keys & KEY_START)) ||
            ((keys & KEY_B) && !(prev_keys & KEY_B))) {
            state = ST_PLAY;
            score_dirty = 1;  // pause borrowed score/health sprites: redraw
            health_dirty = 1;
        }
        prev_keys = keys;
        return 0;
    }
    if (state == ST_PLAY && (keys & KEY_START) && !(prev_keys & KEY_START)) {
        // Enter pause: freeze sim, build the minimap tiles once.
        state = ST_PAUSED;
        prev_keys = keys;
        game_build_map_tiles(p->px, p->py);
        return 0;
    }
    // SELECT cycles weapon on press edge.
    if ((keys & KEY_SELECT) && !(prev_keys & KEY_SELECT)) {
        weapon++;
        if (weapon >= WEAPON_COUNT) weapon = WEAPON_STRAIGHT;
    }
    if (cool) cool--;
#ifdef AUTOFIRE
    if (!cool) {
        if (weapon == WEAPON_SPREAD)
            fire_player_spread(p->px, p->py, p->yaw, p->alt);
        else
            fire_player_bullet(p->px, p->py, p->yaw, p->alt);
        cool = FIRE_COOL;
    }
#else
    if ((keys & KEY_B) && !cool) {
        if (weapon == WEAPON_SPREAD)
            fire_player_spread(p->px, p->py, p->yaw, p->alt);
        else
            fire_player_bullet(p->px, p->py, p->yaw, p->alt);
        cool = FIRE_COOL;
    }
#endif
    spawn_enemy(p->px, p->py);
    step_entities(p->px, p->py, p->alt);
    check_collisions(p->px, p->py, p->alt);
    if (active_pickups > 0) {
        for (int i = 0; i < MAX_PICKUPS; i++) {
            if (!pickup_active[i]) continue;
            s32 dx = (pickup_x[i] - p->px) >> 8;
            if ((u32)(dx + 13) > 26u) continue;
            s32 dy = (pickup_y[i] - p->py) >> 8;
            if ((u32)(dy + 13) > 26u) continue;
            if (dx * dx + dy * dy < PICKUP_RADIUS_SQ) {
                pickup_active[i] = 0;
                pickup_timer[i] = PICKUP_RESPAWN_FRAMES;
                active_pickups--;
                pickups_taken++;
                health += HEAL_AMOUNT;
                if (health > 100) health = 100;
                health_dirty = 1;
            }
        }
    }
    level_time++;
    // Location discovery (96px) + garage repair (64px): 64 cheap iterations.
    {
        int n = locations_count();
        int near_garage = 0;
        for (int i = 0; i < n; i++) {
            const Location *Lc = locations_get(i);
            s32 dx = p->px - (((s32)Lc->cx << 12) + (8 << 8));
            s32 dy = p->py - (((s32)Lc->cy << 12) + (8 << 8));
            u32 ax = (u32)(dx < 0 ? -dx : dx);
            u32 ay = (u32)(dy < 0 ? -dy : dy);
            if (ax > (96u << 8) || ay > (96u << 8)) continue;
            if (ax * ax + ay * ay >= (96u << 8) * (96u << 8)) continue;
            if (!(Lc->flags & LOC_FLAG_DISCOVERED)) {
                locations_set_discovered(i);
                static const char DPRE[] = { 'D','I','S','C','O','V','E','R','E','D',' ' };
                int tn = 0;
                for (int k = 0; k < 11 && tn < 23; k++) toast_buf[tn++] = DPRE[k];
                const char *nm = location_type_name(Lc->type);
                while (*nm && tn < 23) toast_buf[tn++] = *nm++;
                toast_buf[tn] = 0;
                toast_timer = 150;
            }
            if (Lc->type == LOC_GARAGE &&
                ax * ax + ay * ay < (64u << 8) * (64u << 8)) {
                near_garage = 1;
            }
        }
        if (near_garage) {
            if (++heal_tick >= 20) {
                heal_tick = 0;
                if (health < 100) {
                    health++;
                    health_dirty = 1;
                }
            }
        } else {
            heal_tick = 0;
        }
    }
    if (toast_timer > 0) toast_timer--;
    if (kills_this_level >= LEVEL_ENEMIES && active_enemies == 0) {
        finish_level();
    }
    if (active_pickups < MAX_PICKUPS) {
        for (int i = 0; i < MAX_PICKUPS; i++) {
            if (pickup_active[i]) continue;
            if (--pickup_timer[i] != 0) continue;
            // Respawn near the player: ±511px, clamped with 32px margin.
            int ox = (int)(next_rand() & 1023u) - 512;
            int oy = (int)(next_rand() & 1023u) - 512;
            s32 x = clamp_world(p->px + (s32)(ox << 8));
            s32 y = clamp_world(p->py + (s32)(oy << 8));
            if (x < (32 << 8)) x = (32 << 8);
            else if (x >= ((WORLD_W_PX - 32) << 8)) x = ((WORLD_W_PX - 32) << 8) - 1;
            if (y < (32 << 8)) y = (32 << 8);
            else if (y >= ((WORLD_W_PX - 32) << 8)) y = ((WORLD_W_PX - 32) << 8) - 1;
            pickup_x[i] = x;
            pickup_y[i] = y;
            pickup_active[i] = 1;
            active_pickups++;
        }
    }
    if (invuln) invuln--;
    prev_keys = keys;
    return 0;
}

// ── Shadow OAM preparation (IWRAM ARM, runs during HDraw, zero divisions)
static inline s32 pickup_angle(int dx, int dy) {
    // Angle phi whose up-vector (sin phi, -cos phi) best matches (dx, dy).
    s32 best = 0;
    s32 best_dot = -dy * (s32)icos(0);
    for (int i = 1; i < 64; i++) {
        s32 phi = (s32)(i * 1024);
        s32 dot = dx * isin(phi) - dy * icos(phi);
        if (dot > best_dot) {
            best_dot = dot;
            best = phi;
        }
    }
    return best;
}

static inline void oam_set(int n, int x, int y, int tile, u16 sizebit, int prio, int palbank) {
    if (x <= -16 || x >= SCREEN_W || y <= -16 || y >= SCREEN_H) {
        oam_buf[n].attr0 = ATTR0_HIDE;
        return;
    }
    oam_buf[n].attr0 = (u16)((u32)y & ATTR0_Y_MASK);
    oam_buf[n].attr1 = (u16)(((u32)x & ATTR1_X_MASK) | sizebit);
    oam_buf[n].attr2 = (u16)((u32)tile | ATTR2_PRIO(prio) | ATTR2_PALBANK(palbank));
}

static inline void draw_shadow(int n, int sx, int sy, int alt) {
    int dy = alt >> 2;
    if (dy > 48) dy = 48;
    if (alt < 85) {
        oam_set(n, sx - 8, sy - 8 + dy, SHADOW_L_TILE, ATTR1_SIZE_16, 2, 2);
    } else if (alt < 170) {
        oam_set(n, sx - 8, sy - 8 + dy, SHADOW_M_TILE, ATTR1_SIZE_16, 2, 2);
    } else {
        oam_set(n, sx - 4, sy - 4 + dy, SHADOW_S_TILE, ATTR1_SIZE_8, 2, 2);
    }
}

// Division-free base-10 digit updates (only run when score or health changes).
static IWRAM_CODE void update_score_hud(void) {
    static const u32 POW10[4] = { 10000u, 1000u, 100u, 10u };
    u32 v = score;
    for (int i = 0; i < 4; i++) {
        u32 p10 = POW10[i];
        u32 d = 0;
        while (v >= p10) {
            v -= p10;
            d++;
        }
        oam_buf[SCORE_SPR + i].attr2 = (u16)((DIGIT_TILE + d) | ATTR2_PRIO(0));
    }
    oam_buf[SCORE_SPR + 4].attr2 = (u16)((DIGIT_TILE + v) | ATTR2_PRIO(0));
    score_dirty = 0;
}

static IWRAM_CODE void update_health_hud(void) {
    int h = health;
    int d0 = 0;
    while (h >= 100) { h -= 100; d0++; }
    int d1 = 0;
    while (h >= 10)  { h -= 10;  d1++; }
    oam_buf[HEALTH_SPR + 0].attr2 = (u16)((DIGIT_TILE + d0) | ATTR2_PRIO(0));
    oam_buf[HEALTH_SPR + 1].attr2 = (u16)((DIGIT_TILE + d1) | ATTR2_PRIO(0));
    oam_buf[HEALTH_SPR + 2].attr2 = (u16)((DIGIT_TILE + h)  | ATTR2_PRIO(0));
    health_dirty = 0;
}

// ── Banner / stats text (OBJ 8x8 glyphs, white, prio 0)
static inline int char_tile(char c) {
    if (c >= '0' && c <= '9') return DIGIT_TILE + (c - '0');
    if (c == '%') return PCT_TILE;
    if (c >= 'A' && c <= 'Z') return LETTER_BASE + (c - 'A');
    if (c == ':') return TILE_COLON;
    if (c == '!') return TILE_EXCL;
    if (c == '.') return TILE_DOT;
    return -1;
}

static inline int str_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

// Draw a centred string; consumes one OAM slot per char (hidden if space).
// Returns the first free sprite after the string (clamped to oam_end).
static inline int draw_text_raw(int oam_start, int oam_end, int cx, int y, const char *s) {
    int n = str_len(s);
    if (n <= 0) return oam_start;
    int w = n * 9 - 1;
    int x0 = cx - w / 2;
    int i;
    for (i = 0; i < n; i++) {
        int slot = oam_start + i;
        if (slot >= oam_end) break;
        int tile = char_tile(s[i]);
        if (tile < 0) {
            oam_buf[slot].attr0 = ATTR0_HIDE;
            continue;
        }
        oam_set(slot, x0 + i * 9, y, tile, ATTR1_SIZE_8, 0, 0);
    }
    return oam_start + (i < n ? i : n);
}

static inline void hide_sprites(int from, int to) {
    for (int i = from; i < to; i++) oam_buf[i].attr0 = ATTR0_HIDE;
}

// Division-free unsigned decimal into buf (no libc). Returns length.
static inline int utoa_divfree(char *buf, unsigned v) {
    char tmp[10];
    int n = 0;
    if (v == 0) {
        buf[0] = '0';
        return 1;
    }
    static const unsigned POW10[] = {
        1000000000u, 100000000u, 10000000u, 1000000u,
        100000u, 10000u, 1000u, 100u, 10u, 1u
    };
    int started = 0;
    for (int i = 0; i < 10; i++) {
        unsigned p10 = POW10[i];
        unsigned d = 0;
        while (v >= p10) {
            v -= p10;
            d++;
        }
        if (d != 0) started = 1;
        if (started) tmp[n++] = (char)('0' + d);
    }
    for (int i = 0; i < n; i++) buf[i] = tmp[i];
    return n;
}

// (Pause-map state is declared near the top; zoom step + view builder follow.)

static inline int map_zoom_step(int z) {
    if (z <= 0) return 1;
    if (z == 1) return 8;
    if (z == 2) return 32;
    return 160; // whole 6144-cell world fits: 96*160 x 40*160
}

// Division-free: how many whole steps fit in v (v >= 0).
static inline int div_step(int v, int step) {
    int q = 0;
    while (v >= step) {
        v -= step;
        q++;
    }
    return q;
}

// Build the pause minimap tiles (called on pause entry + L/R zoom change).
// Each pixel covers stepX x stepY cells, two taps ORed (catches islands
// at far zoom). Water = blue (10), land = white (15).
void game_build_map_tiles(s32 px, s32 py) {
    int step = map_zoom_step(map_zoom);
    int pcx = (int)(px >> 12); // world px (8.8) -> 16px cells
    int pcy = (int)(py >> 12);
    if (pcx < 0) pcx = 0; else if (pcx >= WORLD_CELLS) pcx = WORLD_CELLS - 1;
    if (pcy < 0) pcy = 0; else if (pcy >= WORLD_CELLS) pcy = WORLD_CELLS - 1;
    int w = MAP_TILES_W * 8;
    int h = MAP_TILES_H * 8;
    int ox = pcx - (w / 2) * step;
    int oy = pcy - (h / 2) * step;
    int lox = WORLD_CELLS - w * step;
    int loy = WORLD_CELLS - h * step;
    if (lox <= 0) ox = lox >> 1;
    else {
        if (ox < 0) ox = 0;
        else if (ox > lox) ox = lox;
    }
    if (loy <= 0) oy = loy >> 1;
    else {
        if (oy < 0) oy = 0;
        else if (oy > loy) oy = loy;
    }
    map_view_ox = ox;
    map_view_oy = oy;
    map_dot_x = div_step(pcx - ox, step);
    map_dot_y = div_step(pcy - oy, step);
    // Discovered-location markers for the pause map (cap 9, fit score/HUD
    // sprites 21..29 which are hidden while paused and restored on resume).
    mark_n = 0;
    {
        int n = locations_count();
        for (int i = 0; i < n && mark_n < 9; i++) {
            const Location *Lc = locations_get(i);
            if (!(Lc->flags & LOC_FLAG_DISCOVERED)) continue;
            int lx = (int)Lc->cx;
            int ly = (int)Lc->cy;
            if (lx < ox || ly < oy) continue;
            int rx = lx - ox;
            int ry = ly - oy;
            if (rx >= w * step || ry >= h * step) continue;
            int mx = div_step(rx, step);
            int my = div_step(ry, step);
            if (mx >= w) mx = w - 1;
            if (my >= h) my = h - 1;
            mark_x[mark_n] = (u8)mx;
            mark_y[mark_n] = (u8)my;
            mark_n++;
        }
    }
    if (map_dot_x < 0) map_dot_x = 0; else if (map_dot_x >= w) map_dot_x = w - 1;
    if (map_dot_y < 0) map_dot_y = 0; else if (map_dot_y >= h) map_dot_y = h - 1;
    int hx = step >> 1;
    int hy = step >> 1;
    for (int ty = 0; ty < MAP_TILES_H; ty++) {
        for (int tx = 0; tx < MAP_TILES_W; tx++) {
            int tile = MAP_TILE_BASE + ty * MAP_TILES_W + tx;
            for (int py8 = 0; py8 < 8; py8++) {
                int cell_y0 = oy + (ty * 8 + py8) * step;
                for (int px8 = 0; px8 < 8; px8++) {
                    int cell_x = ox + (tx * 8 + px8) * step;
                    int land = world_cell_is_land(cell_x, cell_y0) ||
                               world_cell_is_land(cell_x + hx, cell_y0 + hy);
                    tile_plot(tile, px8, py8, land ? 15 : 10);
                }
            }
        }
    }
}

// "MISSION <n>" (intro) / "MISSION <n> DONE" (stats) into buf. Returns length.
static inline int build_level_line(char *buf, int lvl, int finished) {
    static const char PRE[] = { 'M', 'I', 'S', 'S', 'I', 'O', 'N', ' ' };
    static const char POST[] = { ' ', 'D', 'O', 'N', 'E' };
    int n = 0;
    for (int i = 0; i < 8; i++) buf[n++] = PRE[i];
    n += utoa_divfree(buf + n, (unsigned)lvl);
    if (finished) {
        for (int i = 0; i < 5; i++) buf[n++] = POST[i];
    }
    buf[n] = 0;
    return n;
}

void IWRAM_CODE game_prepare_draw(const PlayerState *p) {
    // Precompute zoomed inverse-rotation basis (4.12 fixed) once for the whole frame.
    s32 cam_c = icos(p->cam_yaw);
    s32 cam_s = isin(p->cam_yaw);
    s32 inv_z = (s32)INV_ZOOM_LUT[p->alt]; // 2^23 / (256 + alt)
    s32 cz = (cam_c * inv_z) >> 11;        // [-4096..4096]
    s32 sz = (cam_s * inv_z) >> 11;
    s32 px = p->px;
    s32 py = p->py;

    // Player jet hit-blink & relative heading affine matrix (group 0).
    if (invuln && ((frame >> 3) & 1u)) {
        oam_buf[JET_SPR].attr0 = ATTR0_HIDE;
    } else {
        oam_buf[JET_SPR].attr0 = (u16)(((JY - 16) & ATTR0_Y_MASK) | ATTR0_AFFINE_DBL);
    }
    s32 phi = p->yaw - p->cam_yaw;
    s16 c2 = (s16)icos(phi);
    s16 s2 = (s16)isin(phi);
    ObjAffine *aff = (ObjAffine *)oam_buf;
    aff[0].pa = c2;
    aff[0].pb = s2;
    aff[0].pc = (s16)-s2;
    aff[0].pd = c2;

    draw_shadow(PLAYER_SHADOW_SPR, JX, JY, p->alt);

    int finished = (state == ST_FINISHED) && !over;
    int intro = (state == ST_INTRO) && !over;
    int paused = (state == ST_PAUSED) && !over;
    int stats_hide = finished || paused;

    // Player bullets (hidden on the FINISHED stats / pause map screens).
    if (stats_hide) {
        hide_sprites(BULLET_SPR, BULLET_SPR + MAX_BULLETS);
    }
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (stats_hide) break;
        const Bullet *b = &bullets[i];
        if (!b->life) {
            oam_buf[BULLET_SPR + i].attr0 = ATTR0_HIDE;
            continue;
        }
        s32 dx = b->x - px;
        s32 dy = b->y - py;
        int sx = JX + ((cz * dx + sz * dy + (1 << 19)) >> 20);
        int sy = JY + ((-sz * dx + cz * dy + (1 << 19)) >> 20);
        oam_set(BULLET_SPR + i, sx - 4, sy - 4, BULLET_TILE, ATTR1_SIZE_8, 1, 0);
    }

    // Enemy bullets (red palette bank 1).
    if (stats_hide) {
        hide_sprites(EBULLET_SPR, EBULLET_SPR + MAX_EBULLETS);
    }
    for (int i = 0; i < MAX_EBULLETS; i++) {
        if (stats_hide) break;
        const Bullet *b = &ebullets[i];
        if (!b->life) {
            oam_buf[EBULLET_SPR + i].attr0 = ATTR0_HIDE;
            continue;
        }
        s32 dx = b->x - px;
        s32 dy = b->y - py;
        int sx = JX + ((cz * dx + sz * dy + (1 << 19)) >> 20);
        int sy = JY + ((-sz * dx + cz * dy + (1 << 19)) >> 20);
        oam_set(EBULLET_SPR + i, sx - 4, sy - 4, BULLET_TILE, ATTR1_SIZE_8, 1, 1);
    }

    // Heal pickups: on-screen crate, off-screen clamped rotating arrow.
    // (slots reused for FINISHED stats / pause text, so hidden there).
    if (stats_hide) {
        hide_sprites(PICKUP_SPR, ARROW_SPR + MAX_PICKUPS);
    }
    for (int i = 0; i < MAX_PICKUPS; i++) {
        if (stats_hide) break;
        if (!pickup_active[i]) {
            oam_buf[PICKUP_SPR + i].attr0 = ATTR0_HIDE;
            oam_buf[ARROW_SPR + i].attr0 = ATTR0_HIDE;
            continue;
        }
        s32 dx = pickup_x[i] - px;
        s32 dy = pickup_y[i] - py;
        int sx = JX + ((cz * dx + sz * dy + (1 << 19)) >> 20);
        int sy = JY + ((-sz * dx + cz * dy + (1 << 19)) >> 20);
        if (sx >= 8 && sx < (SCREEN_W - 8) && sy >= 8 && sy < (SCREEN_H - 8)) {
            oam_set(PICKUP_SPR + i, sx - 8, sy - 8, PICKUP_TILE, ATTR1_SIZE_16, 1, 0);
            oam_buf[ARROW_SPR + i].attr0 = ATTR0_HIDE;
        } else {
            oam_buf[PICKUP_SPR + i].attr0 = ATTR0_HIDE;
            int cx = sx;
            if (cx < 12) cx = 12;
            else if (cx > 228) cx = 228;
            int cy = sy;
            if (cy < 16) cy = 16;
            else if (cy > 148) cy = 148;
            s32 aphi = pickup_angle(sx - JX, sy - JY);
            s16 c = (s16)icos(aphi);
            s16 s = (s16)isin(aphi);
            aff[1 + i].pa = c;
            aff[1 + i].pb = s;
            aff[1 + i].pc = (s16)-s;
            aff[1 + i].pd = c;
            oam_buf[ARROW_SPR + i].attr0 = (u16)(((u32)(cy - 8) & ATTR0_Y_MASK) | ATTR0_AFFINE);
            oam_buf[ARROW_SPR + i].attr1 = (u16)(((u32)(cx - 8) & ATTR1_X_MASK) | ATTR1_SIZE_16 | ATTR1_AFFINE(1 + i));
            oam_buf[ARROW_SPR + i].attr2 = (u16)(ARROW_TILE | ATTR2_PRIO(0));
        }
    }

    // Enemies + ground shadows.
    if (stats_hide) {
        hide_sprites(ENEMY_SPR, ENEMY_SPR + MAX_ENEMIES);
        hide_sprites(SHADOW_SPR, SHADOW_SPR + MAX_ENEMIES);
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (stats_hide) break;
        const Enemy *e = &enemies[i];
        if (!e->active) {
            oam_buf[ENEMY_SPR + i].attr0 = ATTR0_HIDE;
            oam_buf[SHADOW_SPR + i].attr0 = ATTR0_HIDE;
            continue;
        }
        s32 dx = e->x - px;
        s32 dy = e->y - py;
        int ex = JX + ((cz * dx + sz * dy + (1 << 19)) >> 20);
        int ey = JY + ((-sz * dx + cz * dy + (1 << 19)) >> 20);
        draw_shadow(SHADOW_SPR + i, ex, ey, e->alt);
        oam_set(ENEMY_SPR + i, ex - 8, ey - 8, ENEMY_TILE, ATTR1_SIZE_16, 1, 0);
    }

    // HUD updates (only reformat digits when dirty).
    if (score_dirty)  update_score_hud();
    if (health_dirty) update_health_hud();

    // Weapon indicator (top-centre): 1 bullet icon = straight, 3 = spread.
    // Hidden on FINISHED / pause (slots reused for stats / pause text).
    if (!stats_hide) {
        if (weapon == WEAPON_SPREAD) {
            oam_set(WEAPON_SPR + 0, 108, 4, BULLET_TILE, ATTR1_SIZE_8, 0, 0);
            oam_set(WEAPON_SPR + 1, 116, 4, BULLET_TILE, ATTR1_SIZE_8, 0, 0);
            oam_set(WEAPON_SPR + 2, 124, 4, BULLET_TILE, ATTR1_SIZE_8, 0, 0);
        } else {
            oam_set(WEAPON_SPR + 0, 116, 4, BULLET_TILE, ATTR1_SIZE_8, 0, 0);
            oam_buf[WEAPON_SPR + 1].attr0 = ATTR0_HIDE;
            oam_buf[WEAPON_SPR + 2].attr0 = ATTR0_HIDE;
        }
    }

    int my = 140 - ((p->alt * 112) >> 8);
    oam_buf[MARK_SPR].attr0 = (u16)((u32)my & ATTR0_Y_MASK);

    // ── Banners: intro countdown, finished stats, game over.
    if (over) {
        int s = draw_text_raw(TEXT_SPR, 128, 120, 56, "GAME OVER");
        if ((frame >> 4) & 1u) {
            s = draw_text_raw(s, 128, 120, 80, "PRESS START");
        }
        hide_sprites(s, 128);
    } else if (intro) {
        char buf[24];
        const char *s;
        int t = state_timer;
        if (t < INTRO_LEVEL_FRAMES) {
            build_level_line(buf, level, 0);
            s = buf;
        } else if (t < INTRO_LEVEL_FRAMES + INTRO_COUNT_FRAMES) {
            s = "3";
        } else if (t < INTRO_LEVEL_FRAMES + 2 * INTRO_COUNT_FRAMES) {
            s = "2";
        } else if (t < INTRO_LEVEL_FRAMES + 3 * INTRO_COUNT_FRAMES) {
            s = "1";
        } else {
            s = "GO!";
        }
        int next = draw_text_raw(TEXT_SPR, 128, 120, 70, s);
        hide_sprites(next, 128);
    } else if (paused) {
        // Pause equipment/map screen: PAUSED header, 72x40 minimap,
        // red you-dot, yellow discovered-site markers, blinking hint.
        // Slots 72..116 map, 71 dot (lowest = on top), 21..29 markers
        // (score/health hidden, restored on resume), 117..122 header,
        // 123..127 START hint.
        hide_sprites(SCORE_SPR, SCORE_SPR + 5);
        hide_sprites(HEALTH_SPR, HEALTH_SPR + 4);
        for (int i = 0; i < mark_n; i++) {
            oam_set(MARK_SLOT + i, MAP_X0 + mark_x[i] - 4, MAP_Y0 + mark_y[i] - 4,
                    MAP_LOC_TILE, ATTR1_SIZE_8, 0, 0);
        }
        int s = draw_text_raw(MAP_TEXT_SPR, MAP_HINT_SPR, 120, 38, "PAUSED");
        hide_sprites(s, MAP_HINT_SPR);
        for (int i = 0; i < MAP_TILES_W * MAP_TILES_H; i++) {
            int tx = i % MAP_TILES_W;
            int ty = i / MAP_TILES_W;
            oam_set(MAP_SPR + i, MAP_X0 + tx * 8, MAP_Y0 + ty * 8,
                    MAP_TILE_BASE + i, ATTR1_SIZE_8, 0, 0);
        }
        // Blinking red you-dot, drawn above the map (lowest OAM slot wins).
        if ((frame >> 4) & 1u) {
            oam_set(MAP_DOT_SPR, MAP_X0 + map_dot_x - 4, MAP_Y0 + map_dot_y - 4,
                    MAP_DOT_TILE, ATTR1_SIZE_8, 0, 0);
        } else {
            oam_buf[MAP_DOT_SPR].attr0 = ATTR0_HIDE;
        }
        if ((frame >> 5) & 1u) {
            s = draw_text_raw(MAP_HINT_SPR, 128, 120, 116, "START");
            hide_sprites(s, 128);
        } else {
            hide_sprites(MAP_HINT_SPR, 128);
        }
    } else if (finished) {
        char l1[24], l2[20], l3[16], l4[16];
        build_level_line(l1, level, 1);
        // PRECISION <n>%
        {
            static const char PRE[] = { 'P', 'R', 'E', 'C', 'I', 'S', 'I', 'O', 'N', ' ' };
            int n = 0;
            for (int i = 0; i < 10; i++) l2[n++] = PRE[i];
            n += utoa_divfree(l2 + n, (unsigned)fin_prec);
            l2[n++] = '%';
            l2[n] = 0;
        }
        // TIME MM:SS (division-free)
        {
            int mm = 0;
            int ss = fin_secs;
            while (ss >= 60) {
                ss -= 60;
                mm++;
            }
            while (mm >= 100) mm -= 100;
            int m1 = 0, s1 = 0;
            int mv = mm, sv = ss;
            while (mv >= 10) { mv -= 10; m1++; }
            while (sv >= 10) { sv -= 10; s1++; }
            l3[0] = 'T'; l3[1] = 'I'; l3[2] = 'M'; l3[3] = 'E'; l3[4] = ' ';
            l3[5] = (char)('0' + m1); l3[6] = (char)('0' + mv);
            l3[7] = ':';
            l3[8] = (char)('0' + s1); l3[9] = (char)('0' + sv);
            l3[10] = 0;
        }
        // PICKUPS <n>
        {
            static const char PRE[] = { 'P', 'I', 'C', 'K', 'U', 'P', 'S', ' ' };
            int n = 0;
            for (int i = 0; i < 8; i++) l4[n++] = PRE[i];
            n += utoa_divfree(l4 + n, (unsigned)fin_pickups);
            l4[n] = 0;
        }
        int s = WEAPON_SPR;
        s = draw_text_raw(s, 128, 120, 28, l1);
        s = draw_text_raw(s, 128, 120, 48, l2);
        s = draw_text_raw(s, 128, 120, 64, l3);
        s = draw_text_raw(s, 128, 120, 80, l4);
        if ((frame >> 4) & 1u) {
            s = draw_text_raw(s, 128, 120, 104, "PRESS A");
        }
        hide_sprites(s, 128);
    } else {
        // Free play: discovery toast (banner pool is idle here).
        if (toast_timer > 0) {
            int s = draw_text_raw(TEXT_SPR, 128, 120, 28, toast_buf);
            hide_sprites(s, 128);
        } else {
            hide_sprites(TEXT_SPR, 128);
        }
    }
}

// Called immediately after VBlank starts: single 32-bit DMA3 copy (~288 cycles).
void IWRAM_CODE game_commit_draw(void) {
    dma3_copy32(OAM, oam_buf, (OAM_USED_COUNT * sizeof(ObjAttr)) / 4);
}

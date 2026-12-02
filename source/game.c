// Shooter layer on the flight demo: bullets (straight/spread), hostile orbit
// drones + neutral patrols (first hit aggroes, killing one brings WANTED
// heat), altitude-gated hits, HUD.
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
//   84..127: banner text (8x8 letters/digits, prio 0); play toast reuses it
//   pause map: 9x5 tiles in 72..116, blinking you-dot in 71 (lowest slot =
//            on top), discovered-site markers in 21..29 (score/health hidden
//            in pause, restored on resume), PAUSED in 117..122,
//            START hint in 123..127
//
// OBJ tiles 16..50 and palette slots 5..11, 15 belong to this module;
// jet art keeps tiles 0..15 and palette slots 0..4.
// Text font adds tiles 51..79 (A-Z, ':', '!', '.').
#include "game.h"
#include "math_fp.h"
#include "locations.h"
#include "save.h"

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

// ── Free sandbox flow: no kill gates. Endless play on one finite huge
// world; enemies spawn forever (SPAWN_CAP at a time).
// START pauses to the map screen (ST_PAUSED) with a red you-dot.
// A near a garage (low hover) opens the garage panel (ST_GARAGE).
// A near a BASE (low hover) opens the mission board (ST_BOARD).
//
// OAM budget (all 128 slots, fixed layout, reused between screens):
//   0 jet, 1..12 player bolts, 13..20 enemies, 21..25 score, 26..29 health,
//   30..45 enemy bolts, 46..60 altitude bar, 61 marker, 62..69 shadows,
//   70 player shadow, 71..73 weapon pips, 74..78 pickups, 79..83 arrows,
//   84..127 text pool. Pause borrows 21..29 for map markers + 71..127 for
//   map/text; garage and board each borrow 21..29 (hidden) + 71..127.
// Rule: a screen that borrows HUD slots hides them and flags the HUD dirty
// on exit so score/health redraw (BAR/MARK are never borrowed: BAR is
// write-once and would not restore).
#define ST_PLAY            1
#define ST_PAUSED          3
#define ST_GARAGE          4
#define ST_BOARD           5
// Step 3 contracts (mission board at BASE sites, run-scoped, no save yet).
// Archipelago watch (region/atoll entry toasts, last seen; -1 = none yet).
#define MST_DESTROY        0   // kill N drones anywhere
#define MST_RECON          1   // discover target site
#define MST_RECOVER        2   // loot target CACHE/WRECK
#define DESTROY_NEED       3
#define RW_DESTROY         300
#define RW_RECON           200
#define RW_RECOVER         250
// Garage interaction range (px) and ceiling: low hover, landing later.
#define GARAGE_RANGE_SQ    (48 * 48)
#define GARAGE_MAX_ALT     64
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
#define MAP_LOC_R_TILE     142   // faction markers: RED / BLUE / GREEN
#define MAP_LOC_B_TILE     143
#define MAP_LOC_G_TILE     144
#define MARK_SLOT          21    // pause markers reuse score/health sprites
#define MAP_SPR            72
#define MAP_DOT_SPR        71
#define MAP_TEXT_SPR       117
#define MAP_HINT_SPR       123
#define MAP_X0             84
#define MAP_Y0             58
// L/R zoom: cells per map pixel (uniform, all even for shift taps).
#define MAP_ZOOM_LEVELS    4
#define HEAL_AMOUNT        25   // health per pickup, capped at max_hp
#define PICKUP_RADIUS_SQ   (14 * 14)
#define PICKUP_RESPAWN_FRAMES (20 * 60) // 20 seconds at 60 fps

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
    u8  kind;    // 0 = hostile drone, 1 = neutral patrol (aggroes when shot)
    u8  aggro;   // neutral only: 0 calm, 1 provoked (fights like a drone)
    u8  hp;      // hostile 1, neutral 2 (first hit provokes, second kills)
    u8  fac;     // territory faction (FACTION_*): sprite tint + map color
} Enemy;
// Heat (GTA wanted-lite): killing a neutral sets WANTED_TIME, decaying
// 1/sec. While heat > 0 the hostile spawn cap grows by one.
#define WANTED_TIME        45
#define NEUTRAL_CAP        2
#define NEUTRAL_EVERY      240   // frames between neutral patrol spawns
static int heat;
static int heat_tick;
static int neutral_timer;
// Per-faction standing (-50..+50, index by FACTION_*; 0 unused): kills cost
// 10 with the victim's faction, completed contracts pay +10 with the giver's.
// Below zero the faction's patrols spawn already aggroed (hostile on sight);
// above zero its board contracts pay +50. Death wipes the slate.
#define STAND_MIN -50
#define STAND_MAX  50
#define STAND_HIT  -10
#define STAND_PAID  10
#define STAND_BONUS 50
static int standing[FACTION_COUNT];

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
static u32 world_seed;
static int state;            // ST_PLAY / ST_PAUSED
static char toast_buf[24];   // discovery toast text ("DISCOVERED GARAGE")
static int toast_timer;      // frames left to show it (0 = hidden)
static int heal_tick;        // garage repair throttle counter
static u8 mark_x[9];         // pause-map location markers (screen px)
static u8 mark_y[9];
static u8 mark_f[9];         // marker faction (FACTION_*): tile color
static int mark_n;
static int gar_row;          // garage panel cursor (0 repair, 1 weapon)
// Step 2 loot (fixed CACHE/WRECK caches, run-scoped via LOC_FLAG_LOOTED).
// Item ids are stable per site: CACHE cycles weapon-ish, WRECK survival-ish.
#define LOOT_NONE    0
#define LOOT_SCATTER 1   // unlocks SPREAD, auto-equips
#define LOOT_PLATE   2   // +25 max HP (cap 150)
#define LOOT_MAGNET  3   // +pickup radius
#define LOOT_BELT    4   // +bullet range
#define LOOT_SALVAGE 5   // +250 score
#define LOOT_REPAIR  6   // full heal
#define CARGO_MAX    8
#define LOOT_MAX_HP  150
static u8 cargo[CARGO_MAX];
static int cargo_n;
static int spread_unlocked;
static int max_hp;
static int has_magnet;
static int has_belt;
static int last_loot;
static int loot_hint_cd;
// Active contract (0 = none). Offer is generated on board entry from giver.
static int mission_active;
static int mission_type;
static int mission_target;    // loc index, -1 for DESTROY
static int mission_progress;
static int mission_needed;
static int mission_reward;
static int mission_giver;
static int board_offer;       // offer type while board open, -1 = show active
static int last_region;
static int last_atoll;
static int board_target;
static int board_needed;
static int board_reward;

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
    // Faction marker tiles (same shape, RED / BLUE / GREEN).
    for (int y = 1; y < 7; y++) {
        for (int x = 1; x < 7; x++) {
            tile_plot(MAP_LOC_R_TILE, x, y, 12);
            tile_plot(MAP_LOC_B_TILE, x, y, 13);
            tile_plot(MAP_LOC_G_TILE, x, y, 14);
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
static int near_garage(s32 px, s32 py, int alt);
void game_save_checkpoint(const PlayerState *p);
int game_load_checkpoint(PlayerState *p);
int game_has_save(void);
static int near_base(s32 px, s32 py, int alt);
static int near_lootable(s32 px, s32 py, int alt);
static void board_make_offer(int giver);
static void mission_pay(int reward);
static int fmt_standing(char *dst, int v, int cap);
static int loot_item_for(int loc_i);
static const char *loot_name(int item);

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
    world_seed = 7u;
    tint_level_palette(1);
    for (int i = 0; i < MAX_BULLETS; i++)  bullets[i].life = 0;
    for (int i = 0; i < MAX_ENEMIES; i++)  enemies[i].active = 0;
    for (int i = 0; i < MAX_EBULLETS; i++) ebullets[i].life = 0;
    spawn_pickups_at((s32)((WORLD_W_PX / 2) << 8), (s32)((WORLD_W_PX / 2) << 8));
    active_bullets = 0;
    active_ebullets = 0;
    active_enemies = 0;
    score = 0;
    max_hp = 100;
    health = 100;
    over = 0;
    invuln = 0;
    cool = 0;
    spawn_timer = SPAWN_EVERY;
    score_dirty = 1;
    health_dirty = 1;
    weapon = WEAPON_STRAIGHT;
    spread_unlocked = 0;   // SCATTER cache unlocks SPREAD (step 2 loot)
    mission_active = 0;
    mission_type = MST_DESTROY;
    mission_target = -1;
    mission_progress = 0;
    mission_needed = DESTROY_NEED;
    mission_reward = RW_DESTROY;
    mission_giver = -1;
    board_offer = MST_DESTROY;
    board_target = -1;
    board_needed = DESTROY_NEED;
    board_reward = RW_DESTROY;
    last_region = -1;
    last_atoll = -1;
    cargo_n = 0;
    has_magnet = 0;
    has_belt = 0;
    last_loot = LOOT_NONE;
    loot_hint_cd = 0;
    heat = 0;
    heat_tick = 0;
    neutral_timer = NEUTRAL_EVERY;
    for (int i = 0; i < FACTION_COUNT; i++) standing[i] = 0;
    prev_keys = 0;
    locations_init(world_seed);
    toast_timer = 0;
    toast_buf[0] = 0;
    heal_tick = 0;
    mark_n = 0;
    gar_row = 0;
    state = ST_PLAY;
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
    // Faction colors (map land + markers; enemy tint via banks 3..5).
    OBJ_PAL[12] = RGB15(31, 5, 5);    // RED territory
    OBJ_PAL[13] = RGB15(8, 12, 31);   // BLUE territory
    OBJ_PAL[14] = RGB15(6, 26, 9);    // GREEN territory
    build_tiles();

    // Palette bank 1: mirror bank 0 with red slot 5 (enemy bullets).
    // Palette bank 2: mirror bank 0 with dark grey slot 5 (shadows).
    // Banks 3..5: mirror bank 0 with faction-tinted slot 6 (RED/BLUE/GREEN
    // enemies share the same tiles, recolored by palbank).
    for (int i = 0; i < 16; i++) {
        u16 c = OBJ_PAL[i];
        OBJ_PAL[16 + i] = c;
        OBJ_PAL[32 + i] = c;
        OBJ_PAL[48 + i] = c;
        OBJ_PAL[64 + i] = c;
        OBJ_PAL[80 + i] = c;
    }
    OBJ_PAL[16 + 5] = RGB15(30, 6, 6);
    OBJ_PAL[32 + 5] = RGB15(10, 10, 12);
    OBJ_PAL[48 + 6] = RGB15(31, 5, 5);
    OBJ_PAL[64 + 6] = RGB15(8, 12, 31);
    OBJ_PAL[80 + 6] = RGB15(6, 26, 9);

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
        bullets[i].life = (u8)(has_belt ? BULLET_LIFE + 30 : BULLET_LIFE);
        bullets[i].alt = (u8)palt;
        active_bullets++;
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
    // Hostiles orbit the player (cap grows by one while wanted).
    if (--spawn_timer <= 0) {
        spawn_timer = SPAWN_EVERY;
        // RED ground is hot: threat-2 territory adds a hostile to the cap.
        int hot = world_region_threat((int)(px >> 12), (int)(py >> 12)) >= 2;
        int cap = SPAWN_CAP + (heat > 0 ? 1 : 0) + (hot ? 1 : 0);
        int hostile_n = 0;
        for (int k = 0; k < MAX_ENEMIES; k++) {
            if (!enemies[k].active) continue;
            if (enemies[k].kind == 0 || enemies[k].aggro) hostile_n++;
        }
        if (hostile_n < cap) {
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
                e->kind = 0;
                e->aggro = 0;
                e->hp = 1;
                e->active = 1;
                e->fac = (u8)world_territory_owner((int)(e->x >> 12), (int)(e->y >> 12));
                aim_enemy_at(e, px, py);
                active_enemies++;
                break;
            }
        }
    }
    // Neutral patrols: independent world entities anchored near a site when
    // one is close (cell-space box check, no overflow), else offset spawn.
    // They cruise waypoints and never fire unless provoked.
    if (--neutral_timer > 0) return;
    neutral_timer = NEUTRAL_EVERY;
    {
        int neutral_n = 0;
        for (int k = 0; k < MAX_ENEMIES; k++) {
            if (enemies[k].active && enemies[k].kind == 1 && !enemies[k].aggro)
                neutral_n++;
        }
        if (neutral_n >= NEUTRAL_CAP) return;
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (enemies[i].active) continue;
            Enemy *e = &enemies[i];
            int pcx = (int)(px >> 12);
            int pcy = (int)(py >> 12);
            int anchored = 0;
            int n = locations_count();
            for (int li = 0; li < n; li++) {
                const Location *Lc = locations_get(li);
                int dxc = pcx - (int)Lc->cx;
                if (dxc > 50 || dxc < -50) continue;
                int dyc = pcy - (int)Lc->cy;
                if (dyc > 50 || dyc < -50) continue;
                int ox = (int)(next_rand() & 255u) - 128;
                int oy = (int)(next_rand() & 255u) - 128;
                e->x = clamp_world((((s32)Lc->cx << 12) + (8 << 8)) + (s32)(ox << 8));
                e->y = clamp_world((((s32)Lc->cy << 12) + (8 << 8)) + (s32)(oy << 8));
                anchored = 1;
                break;
            }
            if (!anchored) {
                s32 a = (s32)((next_rand() & 255u) << 8);
                e->x = clamp_world(px + ((isin(a) * SPAWN_DIST) >> 8));
                e->y = clamp_world(py - ((icos(a) * SPAWN_DIST) >> 8));
            }
            e->spd = (u16)(ENEMY_SPEED - 200);
            e->cool = (u8)(180 + rand_range(80));
            e->alt = 0;
            e->orb = (u16)next_rand();
            e->kind = 1;
            e->active = 1;
            e->fac = (u8)world_territory_owner((int)(e->x >> 12), (int)(e->y >> 12));
            if (e->fac != FACTION_NEUTRAL && standing[e->fac] < 0) {
                // Hated here: this faction's patrols open fire on sight.
                e->aggro = 1;
                e->hp = 1;
            } else {
                e->aggro = 0;
                e->hp = 2;
            }
            {
                s32 a2 = (s32)((next_rand() & 255u) << 8);
                s32 tx = e->x + ((isin(a2) * 51200) >> 8);
                s32 ty = e->y - ((icos(a2) * 51200) >> 8);
                aim_enemy_at(e, tx, ty);
            }
            active_enemies++;
            return;
        }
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

            if (e->kind == 1 && !e->aggro) {
                // Calm patrol: cruise between random waypoints, never fires.
                // Independent motion (not player-anchored); aggro flips it
                // to the hostile branch below from the next frame on.
                if (--e->cool == 0) {
                    e->cool = (u8)(180 + rand_range(80));
                    s32 a2 = (s32)((next_rand() & 255u) << 8);
                    s32 tx = e->x + ((isin(a2) * 51200) >> 8);
                    s32 ty = e->y - ((icos(a2) * 51200) >> 8);
                    aim_enemy_at(e, tx, ty);
                }
            } else {
                // Hostile (drone or provoked patrol): orbit + shoot.
                e->orb = (u16)(e->orb + ((i & 1) ? -ORBIT_RATE : ORBIT_RATE));
                s32 ox = clamp_world(px + ((isin(e->orb) * ORBIT_R) >> 8));
                s32 oy = clamp_world(py - ((icos(e->orb) * ORBIT_R) >> 8));
                aim_enemy_at(e, ox, oy);
            }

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
                    // Calm neutral soaks the first hit and turns hostile
                    // (aggro) instead of dying: provoke, then kill.
                    if (e->kind == 1 && !e->aggro && e->hp > 1) {
                        e->hp--;
                        e->aggro = 1;
                        b->life = 0;
                        active_bullets--;
                        static const char AGR[] = { 'A','G','G','R','O' };
                        int tn = 0;
                        for (int k = 0; k < 5 && tn < 23; k++) toast_buf[tn++] = AGR[k];
                        toast_buf[tn] = 0;
                        toast_timer = 120;
                        break;
                    }
                    int was_neutral = (e->kind == 1);
                    int victim_fac = e->fac;
                    b->life = 0;
                    active_bullets--;
                    e->active = 0;
                    active_enemies--;
                    // Killing a neutral is a crime: wanted heat + extra drone
                    // pressure. (DESTROY contracts still count the kill; the
                    // WANTED toast only shows when it would not hide a pay.)
                    int contract_done = 0;
                    if (was_neutral) {
                        heat = WANTED_TIME;
                        heat_tick = 0;
                    }
                    score += KILL_SCORE;
                    if (score > MAX_SCORE) score = MAX_SCORE;
                    score_dirty = 1;
                    // DESTROY contract: count kills anywhere, auto-pay.
                    if (mission_active && mission_type == MST_DESTROY) {
                        mission_progress++;
                        if (mission_progress >= mission_needed) {
                            mission_active = 0;
                            mission_target = -1;
                            mission_progress = 0;
                            mission_pay(mission_reward);
                            contract_done = 1;
                        } else {
                            static const char KPRE[] = { 'K','I','L','L',' ' };
                            int tn = 0;
                            for (int k = 0; k < 5 && tn < 23; k++) toast_buf[tn++] = KPRE[k];
                            toast_buf[tn++] = (char)('0' + (mission_progress > 9 ? 9 : mission_progress));
                            toast_buf[tn++] = '/';
                            toast_buf[tn++] = (char)('0' + (mission_needed > 9 ? 9 : mission_needed));
                            toast_buf[tn] = 0;
                            toast_timer = 90;
                        }
                    }
                    if (victim_fac != FACTION_NEUTRAL) {
                        standing[victim_fac] += STAND_HIT;
                        if (standing[victim_fac] < STAND_MIN)
                            standing[victim_fac] = STAND_MIN;
                    }
                    if (was_neutral && !contract_done) {
                        static const char WTD[] = { 'W','A','N','T','E','D' };
                        int tn = 0;
                        for (int k = 0; k < 6 && tn < 23; k++) toast_buf[tn++] = WTD[k];
                        toast_buf[tn] = 0;
                        toast_timer = 150;
                    } else if (!contract_done && victim_fac != FACTION_NEUTRAL) {
                        // Quiet drone kill: show the faction cost (RED -10).
                        int tn = 0;
                        const char *fn = faction_name(victim_fac);
                        while (*fn && tn < 23) toast_buf[tn++] = *fn++;
                        if (tn < 23) toast_buf[tn++] = ' ';
                        if (tn < 23) tn += fmt_standing(toast_buf + tn, STAND_HIT, 23 - tn);
                        toast_buf[tn] = 0;
                        toast_timer = 90;
                    }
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

int IWRAM_CODE game_update(PlayerState *p, u16 keys) {
    frame++;
    if (over) {
        // A reloads the last garage checkpoint (if any); START starts
        // fresh and wipes the checkpoint (single-life roguelite rule).
        if ((keys & KEY_A) && !(prev_keys & KEY_A)) {
            if (game_load_checkpoint(p)) {
                prev_keys = keys;
                return 0;
            }
        }
        if (keys & KEY_START) {
            save_wipe();
            rng = 0x12345678u;
            clear_field();
            frame = 0;
            prev_keys = keys;
            return 1;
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
    if (state == ST_PLAY && (keys & KEY_A) && !(prev_keys & KEY_A) &&
        near_garage(p->px, p->py, p->alt)) {
        // Enter garage: low hover at a garage site opens the panel.
        state = ST_GARAGE;
        gar_row = 0;
        prev_keys = keys;
        return 0;
    }
    if (state == ST_PLAY && (keys & KEY_A) && !(prev_keys & KEY_A)) {
        int bi = near_base(p->px, p->py, p->alt);
        if (bi >= 0) {
            // Enter board: offer when free, active contract view when busy.
            state = ST_BOARD;
            mission_giver = bi;
            if (!mission_active) board_make_offer(bi);
            prev_keys = keys;
            return 0;
        }
    }
    if (state == ST_BOARD) {
        // Board: A accepts the offer (or drops the active contract),
        // B/START leaves. One active contract at a time, auto-rewarded.
        if ((keys & KEY_A) && !(prev_keys & KEY_A)) {
            if (mission_active) {
                mission_active = 0;
                mission_target = -1;
                mission_progress = 0;
                static const char DR[] = { 'D','R','O','P','P','E','D' };
                int tn = 0;
                for (int k = 0; k < 7 && tn < 23; k++) toast_buf[tn++] = DR[k];
                toast_buf[tn] = 0;
                toast_timer = 120;
            } else {
                mission_active = 1;
                mission_type = board_offer;
                mission_target = board_target;
                mission_needed = board_needed;
                mission_reward = board_reward;
                mission_progress = 0;
                // Offer was built from live state at entry; revalidate the
                // target here in case it resolved between entry and accept.
                if (mission_type == MST_RECON && mission_target >= 0) {
                    const Location *Lt = locations_get(mission_target);
                    if (Lt->flags & LOC_FLAG_DISCOVERED) {
                        mission_type = MST_DESTROY;
                        mission_target = -1;
                        mission_needed = DESTROY_NEED;
                        mission_reward = RW_DESTROY;
                    }
                }
                if (mission_type == MST_RECOVER && mission_target >= 0) {
                    const Location *Lt = locations_get(mission_target);
                    if (Lt->flags & LOC_FLAG_LOOTED) {
                        mission_type = MST_DESTROY;
                        mission_target = -1;
                        mission_needed = DESTROY_NEED;
                        mission_reward = RW_DESTROY;
                    }
                }
                static const char ACC[] = { 'A','C','C','E','P','T','E','D' };
                int tn = 0;
                for (int k = 0; k < 8 && tn < 23; k++) toast_buf[tn++] = ACC[k];
                toast_buf[tn] = 0;
                toast_timer = 120;
            }
        }
        if (((keys & KEY_B) && !(prev_keys & KEY_B)) ||
            ((keys & KEY_START) && !(prev_keys & KEY_START))) {
            state = ST_PLAY;
            score_dirty = 1;  // board borrows score/health sprites
            health_dirty = 1;
        }
        prev_keys = keys;
        return 0;
    }
    if (state == ST_GARAGE) {
        // Garage panel: UP/DOWN cursor, LEFT/RIGHT switches weapon,
        // A repairs (row 0) or writes the SRAM checkpoint (row 2).
        if ((keys & KEY_UP) && !(prev_keys & KEY_UP)) {
            if (gar_row > 0) gar_row--;
        }
        if ((keys & KEY_DOWN) && !(prev_keys & KEY_DOWN)) {
            if (gar_row < 2) gar_row++;
        }
        if ((keys & KEY_LEFT) && !(prev_keys & KEY_LEFT)) {
            weapon = WEAPON_STRAIGHT;
        }
        if ((keys & KEY_RIGHT) && !(prev_keys & KEY_RIGHT)) {
            if (spread_unlocked) weapon = WEAPON_SPREAD;
        }
        if ((keys & KEY_A) && !(prev_keys & KEY_A)) {
            if (gar_row == 0 && health < max_hp) {
                health = max_hp;
                health_dirty = 1;
            } else if (gar_row == 2) {
                game_save_checkpoint(p);
            }
        }
        if (((keys & KEY_B) && !(prev_keys & KEY_B)) ||
            ((keys & KEY_START) && !(prev_keys & KEY_START))) {
            state = ST_PLAY;
            score_dirty = 1;  // garage borrowed score/health sprites
            health_dirty = 1;
        }
        prev_keys = keys;
        return 0;
    }
    // SELECT cycles weapon on press edge (SPREAD needs its cache loot).
    if ((keys & KEY_SELECT) && !(prev_keys & KEY_SELECT)) {
        if (spread_unlocked) {
            weapon++;
            if (weapon >= WEAPON_COUNT) weapon = WEAPON_STRAIGHT;
        } else {
            weapon = WEAPON_STRAIGHT;
        }
    }
    // A loots an unlooted CACHE/WRECK at low hover (garage checked first).
    if ((keys & KEY_A) && !(prev_keys & KEY_A)) {
        int li = near_lootable(p->px, p->py, p->alt);
        if (li >= 0) {
            int item = loot_item_for(li);
            locations_set_looted(li);
            locations_set_discovered(li);
            last_loot = item;
            if (cargo_n < CARGO_MAX) {
                cargo[cargo_n++] = (u8)item;
                if (item == LOOT_SCATTER) {
                    spread_unlocked = 1;
                    weapon = WEAPON_SPREAD;
                } else if (item == LOOT_PLATE) {
                    max_hp += 25;
                    if (max_hp > LOOT_MAX_HP) max_hp = LOOT_MAX_HP;
                    health += 25;
                    if (health > max_hp) health = max_hp;
                } else if (item == LOOT_MAGNET) {
                    has_magnet = 1;
                } else if (item == LOOT_BELT) {
                    has_belt = 1;
                } else if (item == LOOT_SALVAGE) {
                    score += 250;
                    if (score > MAX_SCORE) score = MAX_SCORE;
                } else if (item == LOOT_REPAIR) {
                    health = max_hp;
                }
                score_dirty = 1;
                health_dirty = 1;
            } else {
                // Cargo full: auto-salvage to score (no storage, no loss).
                score += 50;
                if (score > MAX_SCORE) score = MAX_SCORE;
                score_dirty = 1;
            }
            // Toast names the find (font-safe A-Z/space only).
            {
                static const char LPRE[] = { 'L','O','O','T',' ' };
                int tn = 0;
                for (int k = 0; k < 5 && tn < 23; k++) toast_buf[tn++] = LPRE[k];
                if (cargo_n >= CARGO_MAX && item != LOOT_NONE) {
                    static const char SV[] = { 'S','A','L','V','A','G','E','D' };
                    for (int k = 0; k < 8 && tn < 23; k++) toast_buf[tn++] = SV[k];
                } else {
                    const char *nm = loot_name(item);
                    while (*nm && tn < 23) toast_buf[tn++] = *nm++;
                }
                toast_buf[tn] = 0;
                toast_timer = 150;
            }
            // RECOVER contract: looting the exact target site pays out.
            if (mission_active && mission_type == MST_RECOVER &&
                mission_target == li) {
                mission_active = 0;
                mission_target = -1;
                mission_progress = 0;
                mission_pay(mission_reward);
            }
            prev_keys = keys;
            return 0;
        }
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
            {
                int pr2 = has_magnet ? (20 * 20) : PICKUP_RADIUS_SQ;
                if (dx * dx + dy * dy >= pr2) continue;
                pickup_active[i] = 0;
                pickup_timer[i] = PICKUP_RESPAWN_FRAMES;
                active_pickups--;
                health += has_magnet ? HEAL_AMOUNT + 15 : HEAL_AMOUNT;
                if (health > max_hp) health = max_hp;
                health_dirty = 1;
            }
        }
    }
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
                // Garages tell you the rule up front: repair needs low hover.
                // Caches/wrecks teach A-to-loot at discovery time.
                static const char DPRE[] = { 'D','I','S','C','O','V','E','R','E','D',' ' };
                static const char GHDR[] = { 'G','A','R','A','G','E',' ','F','L','Y',' ','L','O','W' };
                static const char CHDR[] = { 'C','A','C','H','E',' ','A',' ','L','O','O','T' };
                static const char WHDR[] = { 'W','R','E','C','K',' ','A',' ','L','O','O','T' };
                int tn = 0;
                if (Lc->type == LOC_GARAGE) {
                    for (int k = 0; k < 14 && tn < 23; k++) toast_buf[tn++] = GHDR[k];
                } else if (Lc->type == LOC_CACHE) {
                    for (int k = 0; k < 12 && tn < 23; k++) toast_buf[tn++] = CHDR[k];
                } else if (Lc->type == LOC_WRECK) {
                    for (int k = 0; k < 11 && tn < 23; k++) toast_buf[tn++] = WHDR[k];
                } else {
                    int lfac = Lc->faction;
                    if (lfac) {
                        // Territory color leads: RED BASE, BLUE BUNKER...
                        const char *fn = faction_name(lfac);
                        while (*fn && tn < 23) toast_buf[tn++] = *fn++;
                        if (tn < 23) toast_buf[tn++] = ' ';
                        const char *nm = location_type_name(Lc->type);
                        while (*nm && tn < 23) toast_buf[tn++] = *nm++;
                    } else {
                        for (int k = 0; k < 11 && tn < 23; k++) toast_buf[tn++] = DPRE[k];
                        const char *nm = location_type_name(Lc->type);
                        while (*nm && tn < 23) toast_buf[tn++] = *nm++;
                    }
                }
                toast_buf[tn] = 0;
                toast_timer = 150;
                // RECON contract: discovering the exact target site pays out.
                if (mission_active && mission_type == MST_RECON &&
                    mission_target == i) {
                    mission_active = 0;
                    mission_target = -1;
                    mission_progress = 0;
                    mission_pay(mission_reward);
                }
            }
            // Garage repair needs a low hover (landing comes with the
            // garage interface); high fly-bys don't count.
            if (Lc->type == LOC_GARAGE && p->alt < 64 &&
                ax * ax + ay * ay < (64u << 8) * (64u << 8)) {
                near_garage = 1;
            }
        }
        if (near_garage) {
            if (++heal_tick >= 20) {
                heal_tick = 0;
                if (health < max_hp) {
                    health++;
                    health_dirty = 1;
                }
            }
        } else {
            heal_tick = 0;
        }
    }
    // Archipelago entry toasts (GTA zone popups): atoll name inside one,
    // region name on region change. Polite: never stomps a live toast.
    {
        int pcx = (int)(p->px >> 12);
        int pcy = (int)(p->py >> 12);
        int ai = world_atoll_at(pcx, pcy);
        if (ai >= 0) {
            if (ai != last_atoll && toast_timer == 0) {
                const char *nm = world_atoll_name(ai);
                int tn = 0;
                while (*nm && tn < 23) toast_buf[tn++] = *nm++;
                toast_buf[tn] = 0;
                toast_timer = 90;
            }
            last_atoll = ai;
        } else {
            last_atoll = -1;
            int rg = world_region_id(pcx, pcy);
            if (rg != last_region && toast_timer == 0) {
                const char *nm = world_region_name(rg);
                int tn = 0;
                while (*nm && tn < 23) toast_buf[tn++] = *nm++;
                toast_buf[tn] = 0;
                toast_timer = 90;
            }
            last_region = rg;
        }
    }
    if (toast_timer > 0) toast_timer--;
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
    // Wanted heat decays 1/sec; hitting zero clears the extra drone.
    if (heat > 0) {
        if (++heat_tick >= 60) {
            heat_tick = 0;
            heat--;
            if (heat == 0) {
                static const char CLR[] = { 'C','L','E','A','R' };
                int tn = 0;
                for (int k = 0; k < 5 && tn < 23; k++) toast_buf[tn++] = CLR[k];
                toast_buf[tn] = 0;
                toast_timer = 120;
            }
        }
    } else {
        heat_tick = 0;
    }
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

// (Pause-map state is declared near the top; zoom step + view builder follow.)

static inline int map_zoom_step(int z) {
    if (z <= 0) return 1;
    if (z == 1) return 8;
    if (z == 2) return 32;
    return 160; // whole 6144-cell world fits: 96*160 x 40*160
}

// Garage in interaction range: any garage within 48px at low hover.
static inline int near_garage(s32 px, s32 py, int alt) {
    if (alt >= GARAGE_MAX_ALT) return 0;
    int n = locations_count();
    for (int i = 0; i < n; i++) {
        const Location *Lc = locations_get(i);
        if (Lc->type != LOC_GARAGE) continue;
        s32 dx = px - (((s32)Lc->cx << 12) + (8 << 8));
        s32 dy = py - (((s32)Lc->cy << 12) + (8 << 8));
        u32 ax = (u32)(dx < 0 ? -dx : dx);
        u32 ay = (u32)(dy < 0 ? -dy : dy);
        if (ax > (48u << 8) || ay > (48u << 8)) continue;
        if (ax * ax + ay * ay < (48u << 8) * (48u << 8)) return 1;
    }
    return 0;
}

// BASE in A-range: returns the base location index, or -1 when none.
// Same 48px low-hover rule as garages/loot so one muscle memory works.
static int near_base(s32 px, s32 py, int alt) {
    if (alt >= GARAGE_MAX_ALT) return -1;
    int n = locations_count();
    for (int i = 0; i < n; i++) {
        const Location *Lc = locations_get(i);
        if (Lc->type != LOC_BASE) continue;
        s32 dx = px - (((s32)Lc->cx << 12) + (8 << 8));
        s32 dy = py - (((s32)Lc->cy << 12) + (8 << 8));
        u32 ax = (u32)(dx < 0 ? -dx : dx);
        u32 ay = (u32)(dy < 0 ? -dy : dy);
        if (ax > (48u << 8) || ay > (48u << 8)) continue;
        if (ax * ax + ay * ay < (48u << 8) * (48u << 8)) return i;
    }
    return -1;
}

// Contract offer for a giver BASE: deterministic per base index, with
// live fallbacks (taken sites are skipped at accept time, not here).
// RECON wants any undiscovered site; RECOVER wants any unlooted cache/wreck.
static void board_make_offer(int giver) {
    int n = locations_count();
    int want = giver % 3;
    if (want < 0) want += 3;
    board_offer = want;
    board_target = -1;
    board_needed = DESTROY_NEED;
    board_reward = RW_DESTROY;
    if (want == MST_RECON) {
        // Prefer the giver's own region (local work), then anywhere.
        int gr = locations_get(giver)->region;
        for (int pass = 0; pass < 2 && board_target < 0; pass++) {
            for (int i = 0; i < n; i++) {
                if (i == giver) continue;
                const Location *Lc = locations_get(i);
                if (pass == 0 && Lc->region != gr) continue;
                if (Lc->flags & LOC_FLAG_DISCOVERED) continue;
                board_target = i;
                break;
            }
        }
        if (board_target < 0) {
            board_offer = MST_DESTROY;
            return;
        }
        board_needed = 1;
        board_reward = RW_RECON;
    } else if (want == MST_RECOVER) {
        int gr = locations_get(giver)->region;
        for (int pass = 0; pass < 2 && board_target < 0; pass++) {
            for (int i = 0; i < n; i++) {
                const Location *Lc = locations_get(i);
                if (pass == 0 && Lc->region != gr) continue;
                if (Lc->flags & LOC_FLAG_LOOTED) continue;
                if (Lc->type != LOC_CACHE && Lc->type != LOC_WRECK) continue;
                board_target = i;
                break;
            }
        }
        if (board_target < 0) {
            board_offer = MST_DESTROY;
            return;
        }
        board_needed = 1;
        board_reward = RW_RECOVER;
    }
}

// Signed -50..+50 formatter (no division): writes sign + digits, returns len.
static int fmt_standing(char *dst, int v, int cap) {
    int n = 0;
    if (v < 0) { dst[n++] = '-'; v = -v; }
    else dst[n++] = '+';
    int tens = 0;
    while (v >= 10 && n < cap) { v -= 10; tens++; }
    if (tens > 0 && n < cap) dst[n++] = (char)('0' + tens);
    if (n < cap) dst[n++] = (char)('0' + v);
    return n;
}

// Reward helper: score credit (+50 when the giver's faction likes you),
// +10 standing with the giver, done toast naming the faction when owned.
static void mission_pay(int reward) {
    int gfac = FACTION_NEUTRAL;
    if (mission_giver >= 0 && mission_giver < locations_count())
        gfac = locations_get(mission_giver)->faction;
    if (gfac != FACTION_NEUTRAL && standing[gfac] > 0)
        reward += STAND_BONUS;
    score += (u32)reward;
    if (score > MAX_SCORE) score = MAX_SCORE;
    score_dirty = 1;
    int tn = 0;
    if (gfac != FACTION_NEUTRAL) {
        standing[gfac] += STAND_PAID;
        if (standing[gfac] > STAND_MAX) standing[gfac] = STAND_MAX;
        static const char DPRE2[] = { 'D','O','N','E',' ' };
        for (int k = 0; k < 5 && tn < 23; k++) toast_buf[tn++] = DPRE2[k];
        const char *fn = faction_name(gfac);
        while (*fn && tn < 23) toast_buf[tn++] = *fn++;
        if (tn < 23) toast_buf[tn++] = ' ';
        if (tn < 23) tn += fmt_standing(toast_buf + tn, STAND_PAID, 23 - tn);
    } else {
        static const char DONE[] = { 'M','I','S','S','I','O','N',' ','D','O','N','E' };
        for (int k = 0; k < 12 && tn < 23; k++) toast_buf[tn++] = DONE[k];
    }
    toast_buf[tn] = 0;
    toast_timer = 150;
}

// ── SRAM checkpoints (116-byte blob, see save.h)
// 0..7 magic JETSAV01, 8 version, 9 cargo_n, 10..17 cargo, 18 spread,
// 19 max_hp, 20 health, 21 weapon, 22 magnet, 23 belt, 24 last_loot,
// 25..27 standing[1..3], 28..31 score, 32..95 location flags,
// 96..103 px/py, 104 alt, 108..111 seed, 115 checksum.
static void put32(u8 *d, int o, u32 v) {
    d[o] = (u8)(v & 255u);
    d[o + 1] = (u8)((v >> 8) & 255u);
    d[o + 2] = (u8)((v >> 16) & 255u);
    d[o + 3] = (u8)((v >> 24) & 255u);
}

static u32 get32(const u8 *d, int o) {
    return (u32)d[o] | ((u32)d[o + 1] << 8) |
           ((u32)d[o + 2] << 16) | ((u32)d[o + 3] << 24);
}

int game_has_save(void) {
    u8 d[SAVE_SIZE];
    return save_read(d);
}

void game_save_checkpoint(const PlayerState *p) {
    u8 d[SAVE_SIZE];
    for (int i = 0; i < SAVE_SIZE; i++) d[i] = 0;
    d[0] = 'J'; d[1] = 'E'; d[2] = 'T'; d[3] = 'S';
    d[4] = 'A'; d[5] = 'V'; d[6] = '0'; d[7] = '1';
    d[8] = 1;
    d[9] = (u8)cargo_n;
    for (int i = 0; i < CARGO_MAX; i++) d[10 + i] = cargo[i];
    d[18] = (u8)(spread_unlocked ? 1 : 0);
    d[19] = (u8)max_hp;
    d[20] = (u8)health;
    d[21] = (u8)weapon;
    d[22] = (u8)(has_magnet ? 1 : 0);
    d[23] = (u8)(has_belt ? 1 : 0);
    d[24] = (u8)last_loot;
    for (int f = 1; f < FACTION_COUNT; f++) d[24 + f] = (u8)(standing[f] & 255);
    put32(d, 28, score);
    {
        int n = locations_count();
        if (n > MAX_LOCATIONS) n = MAX_LOCATIONS;
        for (int i = 0; i < n; i++) d[32 + i] = locations_get(i)->flags & 3u;
    }
    put32(d, 96, (u32)p->px);
    put32(d, 100, (u32)p->py);
    d[104] = (u8)(p->alt < 0 ? 0 : (p->alt > ALT_MAX ? ALT_MAX : p->alt));
    put32(d, 108, world_seed);
    {
        u8 sum = 0;
        for (int i = 0; i < SAVE_SIZE - 1; i++) sum = (u8)(sum + d[i]);
        d[SAVE_SIZE - 1] = sum;
    }
    {
        static const char SVD[] = { 'S','A','V','E','D' };
        static const char SFL[] = { 'S','A','V','E',' ','F','A','I','L' };
        int tn = 0;
        if (save_write(d)) {
            for (int k = 0; k < 5 && tn < 23; k++) toast_buf[tn++] = SVD[k];
        } else {
            for (int k = 0; k < 9 && tn < 23; k++) toast_buf[tn++] = SFL[k];
        }
        toast_buf[tn] = 0;
        toast_timer = 150;
    }
}

int game_load_checkpoint(PlayerState *p) {
    u8 d[SAVE_SIZE];
    if (!save_read(d)) return 0;
    if (d[8] != 1) return 0;
    clear_field();
    cargo_n = d[9] > CARGO_MAX ? CARGO_MAX : (int)d[9];
    for (int i = 0; i < CARGO_MAX; i++) cargo[i] = d[10 + i];
    spread_unlocked = d[18] ? 1 : 0;
    max_hp = (int)d[19];
    if (max_hp < 100) max_hp = 100;
    if (max_hp > LOOT_MAX_HP) max_hp = LOOT_MAX_HP;
    health = (int)d[20];
    if (health < 0) health = 0;
    if (health > max_hp) health = max_hp;
    weapon = (int)d[21];
    if (weapon < 0 || weapon >= WEAPON_COUNT) weapon = WEAPON_STRAIGHT;
    if (weapon == WEAPON_SPREAD && !spread_unlocked) weapon = WEAPON_STRAIGHT;
    has_magnet = d[22] ? 1 : 0;
    has_belt = d[23] ? 1 : 0;
    last_loot = (int)d[24];
    for (int f = 1; f < FACTION_COUNT; f++) {
        int v = (int)(s8)d[24 + f];
        if (v < STAND_MIN) v = STAND_MIN;
        if (v > STAND_MAX) v = STAND_MAX;
        standing[f] = v;
    }
    score = get32(d, 28);
    if (score > MAX_SCORE) score = MAX_SCORE;
    {
        int n = locations_count();
        if (n > MAX_LOCATIONS) n = MAX_LOCATIONS;
        for (int i = 0; i < n; i++) {
            if (d[32 + i] & 1u) locations_set_discovered(i);
            if (d[32 + i] & 2u) locations_set_looted(i);
        }
    }
    p->px = clamp_world((s32)get32(d, 96));
    p->py = clamp_world((s32)get32(d, 100));
    p->vx = 0;
    p->vy = 0;
    p->yaw = 0;
    p->cam_yaw = 0;
    p->yaw_rate_fp = 0;
    {
        int a = (int)d[104];
        if (a < 0) a = 0;
        if (a > ALT_MAX) a = ALT_MAX;
        p->alt = a;
    }
    over = 0;
    invuln = 90;
    score_dirty = 1;
    health_dirty = 1;
    state = ST_PLAY;
    {
        static const char LDD[] = { 'L','O','A','D','E','D' };
        int tn = 0;
        for (int k = 0; k < 6 && tn < 23; k++) toast_buf[tn++] = LDD[k];
        toast_buf[tn] = 0;
        toast_timer = 150;
    }
    return 1;
}

// Fixed loot identity: stable per site index (run seed is fixed at 7 for now,
// so index-stable == run-stable). CACHE holds weapon-ish parts, WRECK holds
// survival-ish parts. Other site types hold no loot.
static int loot_item_for(int loc_i) {
    const Location *Lc = locations_get(loc_i);
    if (Lc->type == LOC_CACHE) {
        static const u8 TAB[4] = { LOOT_SCATTER, LOOT_MAGNET, LOOT_BELT, LOOT_SALVAGE };
        int k = loc_i & 3;
        if (k < 0) k = 0;
        return TAB[k];
    }
    if (Lc->type == LOC_WRECK) {
        static const u8 TAB[4] = { LOOT_PLATE, LOOT_REPAIR, LOOT_SALVAGE, LOOT_SCATTER };
        int k = loc_i & 3;
        if (k < 0) k = 0;
        return TAB[k];
    }
    return LOOT_NONE;
}

static const char *loot_name(int item) {
    switch (item) {
        case LOOT_SCATTER: return "SCATTER";
        case LOOT_PLATE:   return "PLATE";
        case LOOT_MAGNET:  return "MAGNET";
        case LOOT_BELT:    return "BELT";
        case LOOT_SALVAGE: return "SALVAGE";
        case LOOT_REPAIR:  return "REPAIR";
        default:           return "PART";
    }
}

// Lootable site in A-range: unlooted CACHE/WRECK within 48px at low hover.
// Returns the location index, or -1 when none is in range.
static int near_lootable(s32 px, s32 py, int alt) {
    if (alt >= GARAGE_MAX_ALT) return -1;
    int n = locations_count();
    for (int i = 0; i < n; i++) {
        const Location *Lc = locations_get(i);
        if (Lc->type != LOC_CACHE && Lc->type != LOC_WRECK) continue;
        if (Lc->flags & LOC_FLAG_LOOTED) continue;
        s32 dx = px - (((s32)Lc->cx << 12) + (8 << 8));
        s32 dy = py - (((s32)Lc->cy << 12) + (8 << 8));
        u32 ax = (u32)(dx < 0 ? -dx : dx);
        u32 ay = (u32)(dy < 0 ? -dy : dy);
        if (ax > (48u << 8) || ay > (48u << 8)) continue;
        if (ax * ax + ay * ay < (48u << 8) * (48u << 8)) return i;
    }
    return -1;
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
            mark_f[mark_n] = Lc->faction;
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
                    int col = 10;
                    if (land) {
                        int own = world_territory_owner(cell_x, cell_y0);
                        col = own ? 11 + own : 15;
                    }
                    tile_plot(tile, px8, py8, col);
                }
            }
        }
    }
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

    int paused = (state == ST_PAUSED) && !over;
    int garage = (state == ST_GARAGE) && !over;
    int board = (state == ST_BOARD) && !over;
    // stats_hide: gameplay sprites hidden while paused/in garage/on board.
    int stats_hide = paused || garage || board;

    // Player bullets (hidden on pause map / garage panel).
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
    // (slots reused for pause / garage text, so hidden there).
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
        {
            int ebank = e->fac ? 2 + e->fac : 0; // RED->3 BLUE->4 GREEN->5
            oam_set(ENEMY_SPR + i, ex - 8, ey - 8, ENEMY_TILE, ATTR1_SIZE_16, 1, ebank);
        }
    }

    // HUD updates (only reformat digits when dirty).
    if (score_dirty)  update_score_hud();
    if (health_dirty) update_health_hud();

    // Weapon indicator (top-centre): 1 bullet icon = straight, 3 = spread.
    // Hidden on pause / garage (slots reused for map / panel text).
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

    // ── Banners: game over, pause map. Free play shows toasts only.
    if (over) {
        int s = draw_text_raw(TEXT_SPR, 128, 120, 56, "GAME OVER");
        if ((frame >> 4) & 1u) {
            s = draw_text_raw(s, 128, 120, 80, "PRESS START");
        }
        // Checkpoint reload offer (only when SRAM holds a valid run).
        if (game_has_save()) {
            s = draw_text_raw(s, 128, 120, 98, "A LOAD");
        }
        hide_sprites(s, 128);
    } else if (paused) {
        // Pause equipment/map screen: PAUSED header, 72x40 minimap,
        // red you-dot, yellow discovered-site markers, blinking hint.
        // Slots 72..116 map, 71 dot (lowest = on top), 21..29 markers
        // (score/health hidden, restored on resume), 117..122 header,
        // 123..127 START hint.
        hide_sprites(SCORE_SPR, SCORE_SPR + 5);
        hide_sprites(HEALTH_SPR, HEALTH_SPR + 4);
        for (int i = 0; i < mark_n; i++) {
            int mtile = mark_f[i] ? MAP_LOC_TILE + mark_f[i] : MAP_LOC_TILE;
            oam_set(MARK_SLOT + i, MAP_X0 + mark_x[i] - 4, MAP_Y0 + mark_y[i] - 4,
                    mtile, ATTR1_SIZE_8, 0, 0);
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
    } else if (garage) {
        // Garage service panel (text only, slots 71..127; score/health in
        // 21..29 hidden, restored on exit). Repair row, weapon row
        // (LEFT/RIGHT switches, SPREAD needs its cache loot), cargo count
        // + last-loot lines (step 2 loot). Total ~55 slots, fits 71..127.
        hide_sprites(SCORE_SPR, SCORE_SPR + 5);
        hide_sprites(HEALTH_SPR, HEALTH_SPR + 4);
        int s = draw_text_raw(71, 128, 120, 30, "GARAGE");
        if (gar_row == 0) {
            s = draw_text_raw(s, 128, 120, 48, ">REPAIR");
        } else {
            s = draw_text_raw(s, 128, 120, 48, " REPAIR");
        }
        if (!spread_unlocked) {
            s = draw_text_raw(s, 128, 120, 66,
                              gar_row == 1 ? ">WPN LOCKED" : " WPN LOCKED");
        } else if (weapon == WEAPON_STRAIGHT) {
            s = draw_text_raw(s, 128, 120, 66,
                              gar_row == 1 ? ">WPN STRAIGHT" : " WPN STRAIGHT");
        } else {
            s = draw_text_raw(s, 128, 120, 66,
                              gar_row == 1 ? ">WPN SPREAD" : " WPN SPREAD");
        }
        {
            char cl[11];
            cl[0] = ' '; cl[1] = 'C'; cl[2] = 'A'; cl[3] = 'R'; cl[4] = 'G';
            cl[5] = 'O'; cl[6] = ' ';
            cl[7] = (char)('0' + (cargo_n > 9 ? 9 : cargo_n));
            cl[8] = '/'; cl[9] = '8'; cl[10] = 0;
            s = draw_text_raw(s, 128, 120, 84, cl);
        }
        {
            char ll[24];
            int ln = 0;
            ll[ln++] = ' '; ll[ln++] = 'L'; ll[ln++] = 'O'; ll[ln++] = 'O'; ll[ln++] = 'T';
            ll[ln++] = ' ';
            if (last_loot == LOOT_NONE) {
                ll[ln++] = '.'; ll[ln++] = '.'; ll[ln++] = '.'; ll[ln++] = '.';
            } else {
                const char *nm = loot_name(last_loot);
                while (*nm && ln < 23) ll[ln++] = *nm++;
            }
            ll[ln] = 0;
            s = draw_text_raw(s, 128, 120, 100, ll);
        }
        // SAVE row doubles as the exit-hint row budget-wise (B/START exits
        // are standard across pause/board/garage; panel must fit 71..127).
        if (gar_row == 2) {
            s = draw_text_raw(s, 128, 120, 118, ">SAVE");
        } else {
            s = draw_text_raw(s, 128, 120, 118, " SAVE");
        }
        hide_sprites(s, 128);
    } else if (board) {
        // Mission board (text only, same borrow policy as garage: 21..29
        // hidden, 71..127 text). Offer when free, active view when busy.
        hide_sprites(SCORE_SPR, SCORE_SPR + 5);
        hide_sprites(HEALTH_SPR, HEALTH_SPR + 4);
        int s = draw_text_raw(71, 128, 120, 30, "BOARD");
        int vt = mission_active ? mission_type : board_offer;
        int vg = mission_active ? mission_target : board_target;
        int vn = mission_active ? mission_needed : board_needed;
        int vr = mission_active ? mission_reward : board_reward;
        int vp = mission_active ? mission_progress : 0;
        // Objective line (+ compass direction for site targets, no division).
        {
            char ob[24];
            int on = 0;
            if (vt == MST_DESTROY) {
                static const char K3[] = { 'K','I','L','L',' ','3',' ','D','R','O','N','E','S' };
                for (int k = 0; k < 13 && on < 23; k++) ob[on++] = K3[k];
            } else {
                const char *pre = (vt == MST_RECON) ? "RECON " : "LOOT ";
                while (*pre && on < 23) ob[on++] = *pre++;
                if (vg >= 0) {
                    const Location *Lt = locations_get(vg);
                    const char *tn2 = location_type_name(Lt->type);
                    while (*tn2 && on < 18) ob[on++] = *tn2++;
                    // Compass from player to target (cells, sign + 2x rule).
                    s32 tdx = ((s32)Lt->cx - (s32)(px >> 12));
                    s32 tdy = ((s32)Lt->cy - (s32)(py >> 12));
                    u32 ax2 = (u32)(tdx < 0 ? -tdx : tdx);
                    u32 ay2 = (u32)(tdy < 0 ? -tdy : tdy);
                    if (on < 22) ob[on++] = ' ';
                    if (ax2 > ay2 + ay2) {
                        if (on < 23) ob[on++] = (tdx > 0 ? 'E' : 'W');
                    } else if (ay2 > ax2 + ax2) {
                        if (on < 23) ob[on++] = (tdy > 0 ? 'S' : 'N');
                    } else {
                        if (on < 23) ob[on++] = (tdy > 0 ? 'S' : 'N');
                        if (on < 23) ob[on++] = (tdx > 0 ? 'E' : 'W');
                    }
                }
            }
            ob[on] = 0;
            s = draw_text_raw(s, 128, 120, 48, ob);
        }
        // Reward line: total incl. +50 friend bonus, plus giver standing.
        // (RW 350 RED +10 — fits the text pool, teaches both systems.)
        {
            int gbf = FACTION_NEUTRAL;
            if (mission_giver >= 0 && mission_giver < locations_count())
                gbf = locations_get(mission_giver)->faction;
            int total = vr + ((gbf != FACTION_NEUTRAL && standing[gbf] > 0) ? STAND_BONUS : 0);
            char rl[24];
            int rn = 0;
            rl[rn++] = 'R'; rl[rn++] = 'W'; rl[rn++] = ' ';
            int h = 0;
            while (total >= 100 && rn < 23) { total -= 100; h++; }
            if (h > 0 && rn < 23) rl[rn++] = (char)('0' + h);
            int t = 0;
            while (total >= 10 && rn < 23) { total -= 10; t++; }
            if (h > 0 || t > 0) { if (rn < 23) rl[rn++] = (char)('0' + t); }
            if (rn < 23) rl[rn++] = (char)('0' + total);
            if (gbf != FACTION_NEUTRAL) {
                if (rn < 23) rl[rn++] = ' ';
                const char *fn = faction_name(gbf);
                while (*fn && rn < 22) rl[rn++] = *fn++;
                if (rn < 23) rl[rn++] = ' ';
                if (rn < 23) rn += fmt_standing(rl + rn, standing[gbf], 23 - rn);
            }
            rl[rn] = 0;
            s = draw_text_raw(s, 128, 120, 66, rl);
        }
        // Progress line.
        {
            char pg[12];
            int qn = 0;
            pg[qn++] = 'P'; pg[qn++] = 'R'; pg[qn++] = 'O'; pg[qn++] = 'G'; pg[qn++] = ' ';
            pg[qn++] = (char)('0' + (vp > 9 ? 9 : vp));
            pg[qn++] = '/';
            pg[qn++] = (char)('0' + (vn > 9 ? 9 : vn));
            pg[qn] = 0;
            s = draw_text_raw(s, 128, 120, 84, pg);
        }
        if (!mission_active) {
            s = draw_text_raw(s, 128, 120, 100, "A TAKE");
        } else {
            s = draw_text_raw(s, 128, 120, 100, "A DROP");
        }
        if ((frame >> 4) & 1u) {
            s = draw_text_raw(s, 128, 120, 118, "B BACK");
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

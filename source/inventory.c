// Cargo + wallet + loadout store. Division-free, no display code.
#include "inventory.h"

// v2 blob offsets (shared with game.c checkpoint format).
#define O_CARGO_N 9
#define O_CARGO   10
#define O_CRED    105
#define O_EQGUN   107
#define O_EQARMOR 112
#define O_EQENG   113
#define O_OWNED   114

static u8 cargo[CARGO_MAX];
static int cargo_n;
static int credits;
static u8 equipped[SLOT_COUNT];
static u8 owned_bits;   // bit (slot*2 + lvl-1) for lvl 1..2

void inv_reset(void) {
    cargo_n = 0;
    credits = 0;
    owned_bits = 0;
    for (int s = 0; s < SLOT_COUNT; s++) equipped[s] = LVL_STOCK;
}

int inv_cargo_n(void) { return cargo_n; }

u8 inv_cargo_at(int i) {
    if (i < 0 || i >= cargo_n) return 0;
    return cargo[i];
}

int inv_add(u8 item) {
    if (cargo_n >= CARGO_MAX) return 0;
    cargo[cargo_n++] = item;
    return 1;
}

int inv_credits(void) { return credits; }

void inv_earn(int n) {
    credits += n;
    if (credits > CRED_MAX) credits = CRED_MAX;
    if (credits < 0) credits = 0;
}

int inv_spend(int price) {
    if (credits < price) return 0;
    credits -= price;
    return 1;
}

u8 inv_equipped(int slot) {
    if (slot < 0 || slot >= SLOT_COUNT) return LVL_STOCK;
    return equipped[slot];
}

int inv_owned(int slot, int lvl) {
    if (lvl <= LVL_STOCK) return 1;
    if (slot < 0 || slot >= SLOT_COUNT || lvl > LVL_MAX) return 0;
    return (owned_bits >> (slot * 2 + (lvl - 1))) & 1u;
}

int inv_buy_equip(int slot, int lvl) {
    if (slot < 0 || slot >= SLOT_COUNT || lvl < 0 || lvl > LVL_MAX) return -1;
    if (equipped[slot] == (u8)lvl && inv_owned(slot, lvl)) return 0;
    if (!inv_owned(slot, lvl)) {
        int price = EQ_PRICE[slot][lvl];
        if (!inv_spend(price)) return -1;
        owned_bits = (u8)(owned_bits | (1u << (slot * 2 + (lvl - 1))));
    }
    equipped[slot] = (u8)lvl;
    return 1;
}

void inv_pack(u8 *d) {
    d[O_CARGO_N] = (u8)cargo_n;
    for (int i = 0; i < CARGO_MAX; i++) d[O_CARGO + i] = cargo[i];
    d[O_CRED] = (u8)(credits & 255);
    d[O_CRED + 1] = (u8)((credits >> 8) & 255);
    d[O_EQGUN] = equipped[SLOT_GUN];
    d[O_EQARMOR] = equipped[SLOT_ARMOR];
    d[O_EQENG] = equipped[SLOT_ENG];
    d[O_OWNED] = owned_bits;
}

void inv_unpack(const u8 *d) {
    cargo_n = d[O_CARGO_N] > CARGO_MAX ? CARGO_MAX : (int)d[O_CARGO_N];
    for (int i = 0; i < CARGO_MAX; i++) cargo[i] = d[O_CARGO + i];
    credits = (int)d[O_CRED] | ((int)d[O_CRED + 1] << 8);
    if (credits < 0) credits = 0;
    if (credits > CRED_MAX) credits = CRED_MAX;
    int g = d[O_EQGUN], a = d[O_EQARMOR], e = d[O_EQENG];
    if (g < 0 || g > LVL_MAX) g = LVL_STOCK;
    if (a < 0 || a > LVL_MAX) a = LVL_STOCK;
    if (e < 0 || e > LVL_MAX) e = LVL_STOCK;
    equipped[SLOT_GUN] = (u8)g;
    equipped[SLOT_ARMOR] = (u8)a;
    equipped[SLOT_ENG] = (u8)e;
    owned_bits = d[O_OWNED];
    // Equipped implies owned (heals bitten/edited blobs).
    for (int s = 0; s < SLOT_COUNT; s++) {
        int l = equipped[s];
        if (l > LVL_STOCK)
            owned_bits = (u8)(owned_bits | (1u << (s * 2 + (l - 1))));
    }
}

// Loot cargo + credits wallet + equipment loadout store.
// Owns the data; game.c applies effects, garage.c drives the shop UI.
#pragma once
#include "gba.h"
#include "equipment.h"

#define CARGO_MAX  8
#define CRED_MAX   9999

void inv_reset(void);
// Cargo (fixed CACHE/WRECK loot, step 2 items 1..6).
int  inv_cargo_n(void);
u8   inv_cargo_at(int i);
int  inv_add(u8 item);          // 1 stored, 0 when full (caller salvages)
// Credits (missions + salvage feed one wallet).
int  inv_credits(void);
void inv_earn(int n);           // clamped to CRED_MAX
int  inv_spend(int price);      // 1 paid, 0 denied
// Loadout: equipped lvl per slot (0 stock), owned bits for lvl 1..2.
u8   inv_equipped(int slot);
int  inv_owned(int slot, int lvl);   // lvl 0 always owned
int  inv_buy_equip(int slot, int lvl); // 1 bought+equipped, 0 equipped-owned, -1 denied
// Save blob region (offsets shared with game.c v2 format).
void inv_pack(u8 *d);
void inv_unpack(const u8 *d);

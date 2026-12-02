// Garage UI state: main panel cursor + shop browser (cursor, preview).
// Owns navigation and text building; game.c renders OAM and applies the
// repair/save/weapon effects + loadout recompute.
#pragma once
#include "gba.h"

#define GAR_MAIN_N 3   // REPAIR, SHOP, SAVE
#define GAR_SHOP_N 3   // one row per equipment slot

void gar_reset(void);          // main cursor home
void gar_move(int d);
int  gar_row(void);

void gar_shop_reset(void);     // cursor home, previews follow equipped
void gar_shop_move(int d);
void gar_shop_opt(int d);      // cycle preview lvl 0..2 on cursor row
int  gar_shop_row(void);
// Row text, e.g. "GUN AUTO 120" / "GUN MG OWN" / "GUN MG *". Fits 17 chars.
void gar_shop_text(int slot, char *buf, int cap);
// A on a shop row: 1 bought+equipped, 0 equipped-owned, -1 denied.
int  gar_buy(void);
// Credits short of the previewed price (for the NEED toast).
int  gar_lacking(void);

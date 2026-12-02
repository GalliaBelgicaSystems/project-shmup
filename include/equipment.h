// v1 equipment: one helicopter, 3 slots x (stock + 2 upgrades) = 9 defs.
// Pure definitions (no state): inventory.c owns wallet/owned/equipped,
// game.c interprets effects, garage.c renders the shop. Font-safe caps.
#pragma once
#include "gba.h"

#define SLOT_GUN   0
#define SLOT_ARMOR 1
#define SLOT_ENG   2
#define SLOT_COUNT 3
#define LVL_STOCK  0
#define LVL_MAX    2

// Purchasable count per slot (lvl 1..2) and prices in credits.
static const int EQ_PRICE[SLOT_COUNT][3] = {
    { 0, 60, 120 },   // gun:   STD / MG (fire rate) / AUTO (velocity+range)
    { 0, 60, 120 },   // armor: STD / ALLOY (every 3rd hit halved) / HEAVY (+25 max HP)
    { 0, 80, 100 },   // engine: STD / TUNED (+move cap) / NIMBLE (+turn rate)
};

static inline const char *eq_name(int slot, int lvl) {
    if (slot == SLOT_GUN) {
        if (lvl == 1) return "MG";
        if (lvl == 2) return "AUTO";
        return "STD";
    }
    if (slot == SLOT_ARMOR) {
        if (lvl == 1) return "ALLOY";
        if (lvl == 2) return "HEAVY";
        return "STD";
    }
    if (lvl == 1) return "TUNED";
    if (lvl == 2) return "NIMBLE";
    return "STD";
}

static inline const char *slot_name(int slot) {
    if (slot == SLOT_GUN) return "GUN";
    if (slot == SLOT_ARMOR) return "ARMOR";
    return "ENG";
}

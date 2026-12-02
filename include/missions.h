// Contract state machine (one active deal at a time, auto-rewarded).
// Owns offer generation + progress counting; game.c applies score, credits,
// standing and toasts from the returned rewards.
#pragma once
#include "gba.h"

#define MST_DESTROY 0   // kill N drones anywhere
#define MST_RECON   1   // discover target site
#define MST_RECOVER 2   // loot target CACHE/WRECK

#define DESTROY_NEED 3
#define RW_DESTROY   300
#define RW_RECON     200
#define RW_RECOVER   250

void mis_reset(void);
void mis_offer(int giver);   // build offer from giver BASE (local-first)
// Board views.
int mis_has(void);
int mis_type(void), mis_target(void), mis_prog(void), mis_need(void), mis_giver(void);
int mis_otype(void), mis_otarget(void), mis_oneed(void);
int mis_reward_base(int type);
void mis_accept(void);
void mis_drop(void);
// World events: score reward when one completes the contract, else 0.
int mis_on_kill(void);
int mis_on_discover(int loc);
int mis_on_loot(int loc);

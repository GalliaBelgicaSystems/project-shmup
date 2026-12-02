// Contract state machine, moved out of game.c unchanged in behavior:
// DESTROY counts kills anywhere; RECON/RECOVER name an exact site.
// Offers prefer the giver's region (local work), then fall back anywhere.
#include "missions.h"
#include "locations.h"

static int active, type, target, progress, needed, giver;
static int offer, otarget, oneed;

int mis_reward_base(int t) {
    if (t == MST_DESTROY) return RW_DESTROY;
    if (t == MST_RECOVER) return RW_RECOVER;
    return RW_RECON;
}

void mis_reset(void) {
    active = 0;
    type = MST_DESTROY;
    target = -1;
    progress = 0;
    needed = DESTROY_NEED;
    giver = -1;
    offer = MST_DESTROY;
    otarget = -1;
    oneed = DESTROY_NEED;
}

void mis_offer(int giver_in) {
    int n = locations_count();
    giver = giver_in;
    int want = giver_in % 3;
    if (want < 0) want += 3;
    offer = want;
    otarget = -1;
    oneed = DESTROY_NEED;
    if (want == MST_RECON) {
        int gr = locations_get(giver_in)->region;
        for (int pass = 0; pass < 2 && otarget < 0; pass++) {
            for (int i = 0; i < n; i++) {
                if (i == giver_in) continue;
                const Location *Lc = locations_get(i);
                if (pass == 0 && Lc->region != gr) continue;
                if (Lc->flags & LOC_FLAG_DISCOVERED) continue;
                otarget = i;
                break;
            }
        }
        if (otarget < 0) {
            offer = MST_DESTROY;
            return;
        }
        oneed = 1;
    } else if (want == MST_RECOVER) {
        int gr = locations_get(giver_in)->region;
        for (int pass = 0; pass < 2 && otarget < 0; pass++) {
            for (int i = 0; i < n; i++) {
                const Location *Lc = locations_get(i);
                if (pass == 0 && Lc->region != gr) continue;
                if (Lc->flags & LOC_FLAG_LOOTED) continue;
                if (Lc->type != LOC_CACHE && Lc->type != LOC_WRECK) continue;
                otarget = i;
                break;
            }
        }
        if (otarget < 0) {
            offer = MST_DESTROY;
            return;
        }
        oneed = 1;
    }
}

int mis_has(void) { return active; }
int mis_type(void) { return type; }
int mis_target(void) { return target; }
int mis_prog(void) { return progress; }
int mis_need(void) { return needed; }
int mis_giver(void) { return giver; }
int mis_otype(void) { return offer; }
int mis_otarget(void) { return otarget; }
int mis_oneed(void) { return oneed; }

void mis_accept(void) {
    active = 1;
    type = offer;
    target = otarget;
    needed = oneed;
    progress = 0;
    // Revalidate: the site may have resolved between offer and accept.
    if (type == MST_RECON && target >= 0) {
        if (locations_get(target)->flags & LOC_FLAG_DISCOVERED) {
            type = MST_DESTROY;
            target = -1;
            needed = DESTROY_NEED;
        }
    }
    if (type == MST_RECOVER && target >= 0) {
        if (locations_get(target)->flags & LOC_FLAG_LOOTED) {
            type = MST_DESTROY;
            target = -1;
            needed = DESTROY_NEED;
        }
    }
}

void mis_drop(void) {
    active = 0;
    target = -1;
    progress = 0;
}

int mis_on_kill(void) {
    if (!active || type != MST_DESTROY) return 0;
    progress++;
    if (progress < needed) return 0;
    int rw = mis_reward_base(type);
    active = 0;
    target = -1;
    progress = 0;
    return rw;
}

int mis_on_discover(int loc) {
    if (!active || type != MST_RECON || target != loc) return 0;
    int rw = mis_reward_base(type);
    active = 0;
    target = -1;
    progress = 0;
    return rw;
}

int mis_on_loot(int loc) {
    if (!active || type != MST_RECOVER || target != loc) return 0;
    int rw = mis_reward_base(type);
    active = 0;
    target = -1;
    progress = 0;
    return rw;
}

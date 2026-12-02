// Open-world locations foundation (GTA-heli direction): garages, bases,
// bunkers, wrecks, caches, ports, outposts with stable IDs.
//
// Placement is deterministic from the run seed: location i always lands on
// the same cell for a given seed, so revisits are stable without storage.
// State (discovered/looted) is plain flags in RAM — a roguelite run wipes
// them on death; a future save.c can persist this struct verbatim.
// `faction` is the territory owner (FACTION_* in world.h): color identity
// for sites, patrols and the pause map.
#pragma once
#include "gba.h"

typedef enum {
    LOC_GARAGE,     // repair/refuel/customise (heals a nearby helicopter)
    LOC_BASE,       // friendly base / mission board (future contracts)
    LOC_BUNKER,     // enemy installation (future assault missions)
    LOC_WRECK,      // crashed aircraft (future loot recovery)
    LOC_CACHE,      // hidden weapon cache (future looter payoff)
    LOC_PORT,       // industrial port (future cargo missions)
    LOC_OUTPOST,    // remote outpost (future recon/rescue)
    LOC_TYPE_COUNT
} LocationType;

#define MAX_LOCATIONS 64

#define LOC_FLAG_DISCOVERED 1u
#define LOC_FLAG_LOOTED     2u

typedef struct {
    u16 cx, cy;     // logical cell (0..WORLD_CELLS-1), centre of the site
    u8  type;       // LocationType
    u8  flags;      // LOC_FLAG_* (run-scoped; wiped on death for now)
    u8  faction;    // territory owner (FACTION_* in world.h)
    u8  region;     // archipelago region (0..8, world.h): local contracts
} Location;

void locations_init(u32 seed);   // deterministic placement for a run
int  locations_count(void);
const Location *locations_get(int i);
void locations_set_discovered(int i);
void locations_set_looted(int i);
const char *location_type_name(u8 type);

# Open-world status: what is IN, what is MISSING

Direction: helicopter GTA — the heli is the vehicle, the archipelago is the
sandbox. This doc tracks the gap between that vision and the ROM as of
`8f8b248`. Design proposals live in `docs/equipment.md` (not implemented).

## 1. IN (playable today)

### World — finite, huge, streamed
- 6144x6144 cells x 16px = **98304x98304 px** (~10 min to cross at full
  speed), deterministic hash generation from the run seed (nothing stored).
- Sliding 64x64-cell VRAM window with strip updates + hysteresis; 3-cell
  ocean border, clamped edges, no wrap, no overflow-wrap (backdrop past edge).
- Terrain: prefab Kenney coast tiles (grass/sand/forest), shallow water near
  land, scattered trees, guaranteed forested spawn island at world centre.

### Flight — hybrid helicopter
- Dpad thrusts (8-way, diagonals normalized), velocity drags toward hover,
  per-axis cap; terminal speed ~= old full speed. Drift/overshoot possible.
- L/R rotates airframe (yaw, smoothed), A+Up/Down climbs/dives (camera zooms
  with altitude), frozen states bleed velocity to a clean hover.

### Combat (shooter core, unchanged)
- B fires (hold), SELECT toggles straight/spread, up to 3 orbiting drones
  that match altitude; bolts only connect near your height.
- Free sandbox: no mission flow, no kill gates — drones spawn endlessly,
  score accumulates, 100 HP (-10/hit), heal crates (+25). Death = restart.

### Pause map (START)
- 72x40 minimap, white land / blue water, blinking red you-dot, L/R zooms
  through 4 levels (local 1 cell/px to whole world), discovered sites as
  yellow markers. START/B resumes.

### Locations foundation (`include/locations.h`, `source/locations.c`)
- 64 seed-deterministic sites, uniform placement, stable index IDs:
  starter GARAGE at spawn + starter BASE nearby + spread garages/bunkers/
  wrecks/caches/ports/outposts. Discovered/looted flags, faction owner
  field reserved for factions/wanted, plain structs ready for `save.c`.
- Fly-over discovery (96px) with toast (`GARAGE FLY LOW` for garages);
  garage proximity (64px) repairs +1 HP/s but only while hovering low
  (alt < 64; landing arrives with the garage interface). Roguelite death
  wipes run incl. discovery (new-game-vs-retry split parked).

## 2. MISSING (vision gap)

### Garage menu — designed, not built
- Landing at a garage only auto-repairs. No management UI yet: no refuel,
  armour/weapon/radar/engine/special/utility slots, no prices, no cockpit
  preview. The pause screen is the reserved home for it (`docs/equipment.md`
  section 7 has the panel layout).

### Missions — only one verb
- No mission boards, no radio calls, no world-event triggers, no
  objectives UI or rewards at all (the 15-kill gate is gone by design).
  Missing: search/rescue, recovery, convoy interception, base assault,
  recon, escort, sabotage, bounty — plus multi-objective chains.

### Loot + inventory — designed, not built
- No drops from drones, no lootable wrecks/caches, no cargo, no rarity,
  no perks, no 8-slot cargo, no salvage. `docs/equipment.md` sections 4-6
  are the full item/rarity spec waiting for `loot.c` / `build.c`.

### Living sandbox — not started
- No factions, no heat/wanted, no reputation, no patrols/convoys, no
  civilians/police/military behaviours, no regional consequences
  (destroyed radar weakening an area, rescued friendlies, etc.).

### Persistence — session only
- No SRAM save, no build codes. Death = full wipe (intended for now).

### Economy + progression — not started
- No money, fuel, ammo, repair kits, materials, scrap; no helicopter models
  (scout/attack/transport); no base upgrades; drone difficulty does not yet
  scale per region.

### Presentation gaps
- No audio driver (all feedback is visual). Minimap max zoom sparsely
  samples tiny islets away. No terrain collision (nothing solid yet).

## 3. Suggested build order (next slices)

1. Garage panel in pause (repair/refuel/equip using `docs/equipment.md` UI).
2. Second loot source: weapon caches at CACHE/WRECK sites + 8-slot cargo.
3. Mission board at BASE sites: destroy/recon/recover contracts with rewards.
4. Enemy variety tied to regions (patrols near BUNKERs, faster aces later).
5. Factions + heat/wanted, then SRAM save.

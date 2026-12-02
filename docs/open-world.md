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

### Archipelago identity (above the noise terrain, no storage)
- 9 named regions (2048-cell blocks, 3x3): WEST GYRE, NORTH SWELL, EAST
  GYRE, GREEN VEIL, FREE HARBOR (starter), RED REACH, SOUTH SWELL, AZURE
  CHAIN, STILL EYE. Owner/threat read the territory layer, so region 4's
  FREE ground always matches the white map paint.
- 12 hand-authored atolls with real land + sand rings (GULL REST, SALT
  CROWN, EMBER KEYS, PALE SOUND, IRON SHOALS, MIST RANKS, HOLLOW BAY, FAR
  LIGHT, CORAL GATE, WHITE WAKE, BLACK REEF, DUNE MARK) override the noise
  inside `world_material` — same function feeds streaming, map and sites.
- Felt in-game: GTA zone popups (atoll name inside, region on change,
  never stomps a live toast), RED (threat-2) ground adds +1 hostile to the
  spawn cap, board RECON/RECOVER prefers the giver's region, every site
  stores its region for local contracts. Nothing saved (all derivable).
- Still missing: shaped landmasses beyond atolls (stamped prefab islands),
  cities/airfields/roads, settlements, region-dependent prices/pay.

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

### Factions + territories (color-based, territory-based)
- 4 owners: FREE (starter/neutral, white) + RED / BLUE / GREEN. Territories
  are 1024x1024-cell blocks (6x6), owner is a pure block hash — no storage,
  never changes. Center block forced FREE so spawn is friendly ground.
- Every site carries its territory's faction; drones and patrols spawn in
  their local faction's colors (same tiles, palbank tint via banks 3..5).
- Pause map paints land by owner (white/red/blue/green, water stays blue)
  and discovered-site markers match (yellow = free, faction colors = owned).
  Discovery toasts lead with color on owned ground (`RED BASE`).
- Per-faction standing (-50..+50, RED/BLUE/GREEN; FREE tracks nothing):
  any kill costs 10 with the victim's faction (`RED -10` toast on quiet
  drone kills), completed contracts pay +10 with the giver's (`DONE RED +10`).
  Below zero that faction's patrols spawn already aggroed (hostile on sight);
  above zero its board contracts pay +50 (board shows `RW 350 RED +10`).
  Global WANTED heat still fires on neutral kills; death wipes the slate.
- Still missing: territory-dependent prices, faction HQ/airfields, standing
  decay/forgiveness, de-aggro by outrunning.
- Still missing: per-faction standing, territory-dependent prices/pay,
  faction patrol hostility by colors, HQ/airfields per territory.

### Locations foundation (`include/locations.h`, `source/locations.c`)
- 64 seed-deterministic sites, uniform placement, stable index IDs:
  starter GARAGE at spawn + starter BASE nearby + spread garages/bunkers/
  wrecks/caches/ports/outposts. Discovered/looted flags, faction owner
  field reserved for factions/wanted, plain structs ready for `save.c`.
- Fly-over discovery (96px) with toast (`GARAGE FLY LOW` for garages,
  `CACHE A LOOT` / `WRECK A LOOT` for loot sites); garage proximity
  (64px) repairs +1 HP/s but only while hovering low (alt < 64).
  Roguelite death wipes run incl. discovery (new-game-vs-retry split parked).

### Garage + equipment shop (`source/garage.c`, `ST_GARAGE`/`ST_SHOP`)
- A at a garage (low hover, 48px) opens the panel: REPAIR / SHOP / SAVE +
  `CARGO n/8` + `CR n` wallet. SHOP lists GUN/ARMOR/ENG rows: LEFT/RIGHT
  previews, A buys+equips (or equips owned), `NEED n` when short. B/START
  backs out to the garage, HUD redraws. Same OAM borrow, no new art.
- v1 set (one heli, `include/equipment.h`): MG (60, fire rate) / AUTO (120,
  velocity+range), ALLOY (60, every 3rd hit halved) / HEAVY (120, +25 max
  HP), TUNED (80, +move cap) / NIMBLE (100, +turn rate). SPREAD still needs
  its SCATTER cache loot; stock kit is free.
- Credits feed from both contracts (30/20/25 +5 friend bonus) and salvage
  (SALVAGE item +25, cargo overflow +5), cap 9999, shown in shop + garage.
- Effects read live: MG cooldown, AUTO ballistics, ALLOY hit cycle, TUNED/
  NIMBLE caps via `game_move_cap`/`game_turn_cap` in `main.c`.

### Modules (game.c is coordinator, not owner)
- `equipment.h`: slot/level/price/name defs only, no state.
- `inventory.c`: cargo 8, credits wallet, owned bits, equipped levels, save
  pack/unpack of its blob region.
- `missions.c`: contract state machine (offer/progress/drop + reward hooks).
- `garage.c`: main/shop cursor, preview cycling, row text, buy rules.
- game.c keeps rendering, score/toast/standing/heat, world queries, saves.

### Fixed loot at CACHE/WRECK sites (step 2)
- Unlooted CACHE/WRECK within 48px at low hover: A loots it, sets
  `LOC_FLAG_LOOTED` (run-scoped, persists until death), toast `LOOT <name>`.
- Stable identity per site index: CACHE cycles SCATTER/MAGNET/BELT/SALVAGE,
  WRECK cycles PLATE/REPAIR/SALVAGE/SCATTER. Cargo holds 8, overflow
  auto-salvages to score (+50). Effects: SCATTER unlocks + equips SPREAD,
  PLATE +25 max HP (cap 150), MAGNET +pickup radius and +40 heal,
  BELT +bullet range, SALVAGE +250 score, REPAIR full heal.
- Zero extra OAM: no world loot sprites, loot reuses the text pool for
  toasts and the garage panel lines (same borrow policy as pause/map).

## 2. MISSING (vision gap)

### Garage menu — real shop ships, services partial
- Shop ships (6 upgrades, credits, buy/equip, wallet display). Still missing:
  refuel, radar/special/utility slots, secondary weapons, cockpit preview,
  equip-from-cargo loadouts.

### Mission board (`ST_BOARD` in `source/game.c`)
- A at a BASE (low hover, 48px) opens the board: deterministic offer per
  base (`giver % 3` with live fallbacks) — KILL 3 DRONES (300), RECON site
  (200), LOOT cache/wreck (250). A accepts, A again drops, B/START exits.
- One active contract, auto-rewarded in-world: kills/discovery/loot hooks
  track progress (`KILL n/3`, `MISSION DONE` toasts), no return trip for v1.
  Board shows objective + compass (N/NE/E/...) + `RW n` + `PROG n/m`.
  Death wipes the contract. Same OAM borrow policy as garage/pause.
- Still missing: radio calls, world-event triggers, search/rescue, convoy
  interception, base assault, escort, sabotage, bounty, multi-objective
  chains, return-to-base turn-ins.

### Loot + inventory — fixed caches ship, drops not started
- Fixed CACHE/WRECK loot + 8-slot cargo + salvage ships (see above).
  Still missing: drone drops, rarity/perks, equip-from-cargo loadouts.
  `docs/equipment.md` sections 4-6 remain the full spec for that.

### Living sandbox — first heartbeat (neutral patrols + aggro + heat)
- Up to 2 neutral patrol helis cruise waypoints independently (anchored
  near a site within 50 cells when one is close, else offset-spawned).
  They never fire unless provoked; aggroed ones orbit + shoot like drones.
- Aggro: a calm neutral soaks the first hit and turns hostile (`AGGRO`
  toast). Killing any neutral sets 45 s `WANTED` heat (decays 1/s, `CLEAR`
  toast at zero); while wanted the hostile spawn cap grows 3 → 4.
  DESTROY contracts count neutral kills too (crime pays, literally).
- Zero extra OAM: patrols reuse the 8 enemy/shadow slots (3–4 hostile +
  2 neutral fits). They share drone art for now (tell in the manual).
- Still missing: factions, reputation, convoys/ground vehicles, military
  installations that fight back, regional consequences, suspicion meter
  (binary calm/hostile for now), de-aggro by outrunning.

### Persistence — v2 checkpoints (credits + loadout)
- 116-byte v2 blob (`JETSAV02`, old v1 rejected): adds credits u16 +
  equipped gun/armor/eng + owned bits in the former reserved bytes, same size.
  Score, hp/max-hp, unlocks, cargo 8, standings, flags, pos/alt all resume.
- Garage panel third row: A on SAVE writes the checkpoint (`SAVED` toast).
  Boot auto-loads it (`LOADED`, hover + 1.5 s grace); game over offers
  `A LOAD` when valid, START starts fresh AND wipes SRAM (single-life rule).
- Missions, heat and live drones/bullets are session-only by design (deals
  and wanted heat die with you; the world, loot and reputation persist).
- Still missing: multiple slots, build codes, SRAM wear care.

### Economy + progression — credits live
- Credits earn (contracts + salvage) and spend (garage shop) now. Still no
  fuel, ammo, repair kits, materials, scrap; no helicopter models
  (scout/attack/transport); no base upgrades.

### Presentation gaps
- No audio driver (all feedback is visual). Minimap max zoom sparsely
  samples tiny islets away. No terrain collision (nothing solid yet).

## 3. Suggested build order (next slices)

1. ~~Garage panel + equipment shop~~ ships (6 upgrades, credits, modules).
2. ~~Fixed loot at CACHE/WRECK + 8-slot cargo~~ ships (drone drops next).
3. ~~Mission board at BASE~~ ships v1 (3 contract types, auto-reward;
   chains/turn-ins/assaults next).
3. Mission board at BASE sites: destroy/recon/recover contracts with rewards.
4. Enemy variety tied to regions (patrols near BUNKERs, faster aces later).
5. Factions + heat/wanted, then SRAM save.

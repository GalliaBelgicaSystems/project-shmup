# Equipment & Loot Design (planes as looter-shooter builds)

Status: **design only — no code change**. This doc proposes an equipment /
capacity system for the jet: loot drops from drones, build-defining slots,
and how it fits the GBA constraints of this project.

Decided (per feedback):
- **Pause = equipment screen**: START pauses mid-level, swap weapon / armor /
  passives there.
- **Roguelite death**: dying wipes the run (build + cargo + level back to 1).
  May change in the future (save / keep-build), but v1 = full restart.

## 1. Goals

- Killing drones should sometimes drop **loot**, not just score (+100).
- The plane should have a readable **build**: weapon + armor + passive(s),
  with limited **capacity** so the player makes choices (looter-shooter feel).
- Pause anytime to inspect and re-equip — the build screen IS the pause menu.
- Death ends the run (roguelite): tension on every hit, no save-scumming v1.
- Must fit the existing game: 60 fps, zero-division frame loop, ~128 OBJ
  sprites, 8x8 text banners, 3-2-1-GO level flow, FINISHED stats screen.
- Keep the skill-based core (dodge by turning / altitude, aim with L/R):
  equipment modifies, never auto-plays.

## 2. Current systems this builds on (as of 327f213)

- Weapons: STRAIGHT bolts vs 3-way SPREAD (SELECT toggles), autofire builds.
- Health 100, −10 per bolt hit, heal crates (+25, 5 per map, 20 s respawn).
- Levels: 15 kills clear a map → LEVEL FINISHED (PRECISION / TIME / PICKUPS),
  A continues with a new seeded map + palette tint.
- START today = restart after game over only. Proposal below rebinds it:
  START during play = pause / equipment screen; START on game-over = restart.
- Enemies: max 3 at once, orbit the player, match altitude, red bolts.
- Text: OBJ 8x8 font (A–Z, 0–9, `%`, `:`, `!`, `.`), banner pool sprites 71–127.

## 3. Slots & capacity (proposal)

The plane gets **3 slot kinds** + a capacity budget:

| Slot | Count | What goes there |
|------|-------|-----------------|
| Weapon | 1 | The gun the plane fires (replaces STRAIGHT/SPREAD toggle) |
| Armor (hull) | 1 | HP pool, damage reduction, altitude behavior |
| Passive | 2 (unlock 2nd at level 3) | Small engines, magnets, scanners, repair bots |

Capacity rule: each item has a **cost** (1–3); the plane has **capacity 4**
(5 after level 2 FINISHED — a tiny progression reward). Total equipped cost
must fit. Rarity does NOT cost extra; rarity = bigger numbers / extra perk.

```
capacity:  ●●●●○  (4 used of 5)
[WEAPON  Scatter Mk.II .... cost 2]
[ARMOR   Light Alloy ...... cost 1]
[PASSIVE Magnet Coil ...... cost 1]
[PASSIVE ---------- empty slot (unlocks L3) ]
```

Why capacity and not just slots: lets a "2 big items" vs "4 small items"
tradeoff exist without adding more UI rows.

Starting kit (every run): `Straight Mk.I` (cost 1) + `Standard Plate`
(cost 1) + empty passives. Everything else is found as loot.

## 4. Loot drops (from enemies, like a looter-shooter)

- On drone kill: **12% common, 4% magic (1 perk), 1.2% rare (2 perks)**.
  Only one drop per kill; pity timer: guaranteed magic after 25 dry kills.
- Drops spawn as floating crates (reuse the blue-P pickup renderer with a
  color tint: white = common, blue = magic, gold = rare) and drift for
  ~12 s, then expire. Fly over (same 14 px radius as heals) to collect.
- Collect opens a **pick-1-of-3? No — keep it simple:** the drop IS the item
  (e.g. "Scatter Mk.II"). A toast banner names it (`+ SCATTER MK.II`).
- Overflow: plane carries max **8 unequipped items in cargo**; new loot past
  that is auto-salvaged into score (+25 common / +75 magic / +200 rare).
- Boss-ish source: every 3rd level's last kill is a **guaranteed rare**
  ("ace drone" — tint one drone gold, +50% speed, same HP).

## 5. Item pools (first-pass content, ~24 items)

### 5.1 Weapons (1 equipped)

| Item | Cost | Behavior |
|------|------|----------|
| Straight Mk.II / III | 1 / 2 | Current straight, +bullet speed / +1 dmg tick |
| Scatter Mk.II / III | 2 / 3 | Current spread, tighter fan / 5-way at III |
| Twin Tail | 2 | Two parallel bolts, slight −fire rate |
| Lance | 2 | Slow piercing bolt, passes through 1 drone |
| Arc Caster | 3 | Short-range wide arc, huge vs close drones, weak far |

Damage model (fits current 1-bolt-1-kill): keep kills at 1 hit for basics;
Mk.III / Lance / Arc instead add **overkill splash** (kill within 12 px also
dies) or **stagger** (drones miss their next volley). No HP bloat on drones.

### 5.2 Armor / hulls (1 equipped)

| Item | Cost | Behavior |
|------|------|----------|
| Light Alloy | 1 | −1 dmg taken every 3rd hit (rounded), +climb speed |
| Standard Plate | 1 | +25 max HP (bar shows 125) |
| Bulwark | 2 | hit costs 5 HP not 10, −10% speed |
| High Alt Frame | 2 | Bolts must match tighter altitude window (±32), +zoom-out |
| Repair Weave | 2 | Regen 1 HP / 5 s up to 50 |

### 5.3 Passives (2 slots)

| Item | Cost | Behavior |
|------|------|----------|
| Magnet Coil | 1 | +40% pickup radius (heals + loot) |
| Extended Belt | 1 | +4 bullet life (range), −1 fire cooldown at III |
| Dodge Thrusters | 1 | +turn rate (MAX_RATE 720 → 820) |
| Afterburner | 2 | +speed, wider altitude bar effect |
| Spotter Drone | 2 | Edge arrows show nearest drone too (reuse arrow renderer) |
| Salvage Rig | 1 | Auto-salvage worth +50%, drops +score on pickup |
| Lucky Charm | 1 | +3% magic / +1% rare drop rate |
| Repair Bot | 2 | Consumes a heal crate for +40 instead of +25 |

## 6. Rarity & perks (keep tiny)

- Tiers: **common (white) / magic (blue, 1 perk) / rare (gold, 2 perks)**.
- Perk examples (shared pool, numbers small): `+10% bullet speed`,
  `+1 fire rate step`, `+5 max HP`, `+1 pickup radius px`, `+2% drop luck`,
  `stagger on 4th consecutive hit`, `+25 kill score`.
- No random stats on commons (fixed cards = readable); magic/rare roll perks
  from the pool. Item names: `SCATTER MK.II`, `SCATTER MK.II *SWIFT*`.

## 7. UI — pause IS the equipment screen (GBA-feasible)

### 7.1 Opening / closing pause

- Press **START during play** → freeze simulation (enemies, bullets, timers,
  level_time all stop), dim is N/A on GBA so instead: hide world action
  sprites, show the equipment panel full-screen-center.
- Press **START again (or B)** → resume instantly, no state change.
- SELECT inside pause still cycles nothing (reserved); weapon swap is done
  via the panel, not the old SELECT toggle (toggle retired once loot exists).
- Toast queue (`+ SCATTER MK.II`) is suppressed while paused; pending toasts
  show after resume.

### 7.2 Panel layout (all text via existing 8x8 font + banner pool)

```
PAUSED . EQUIPMENT        <- header line
CAP ●●●●○  4/5            <- capacity pips (text dots, no new tiles)
>WEAPON  SCATTER MK.II *2  <- cursor row, * = magic, ** = rare, 2 = cost
 ARMOR   LIGHT ALLOY  1
 PASS 1  MAGNET COIL  1
 PASS 2  ---------- (L3)
CARGO 5/8                 <- unequipped list, scrolls
 START RESUME . B DROP     <- footer hints
```

- Rows: WEAPON, ARMOR, PASS 1, PASS 2 (locked until L3 shows `----------`),
  then CARGO list below. `UP/DOWN` moves cursor, `LEFT/RIGHT` cycles which
  cargo item is previewed for that row, `A` equips (if capacity fits —
  else an `OVERLOAD` flash line, no swap), `B` drops/salvages the hovered
  cargo item for score.
- Item icons: recolored bullet/crate tiles (no new art v1); rarity shown by
  `*` / `**` suffix (single OBJ palette limitation).
- Stats preview: one line under cursor, e.g. `DMG 1 . FAN 3 . SPD +10%` —
  fixed short tokens, letters + digits only (fits current font).

### 7.3 Hangar (between levels) = same panel, different header

- FINISHED → `A` → **HANGAR** (same equipment UI, header `HANGAR . LEVEL 2`).
  Player MUST press `A` (confirm) to launch next INTRO; START also confirms.
- This keeps one code path: `ST_PAUSE` and `ST_HANGAR` share the draw/input
  code, only the backdrop differs (frozen battlefield vs stats screen).

### 7.4 HUD + FINISHED additions

- **HUD:** weapon icons row already exists (1 vs 3 pips). Extend: armor =
  small shield pip next to health; passives = 2 dots under score.
- **FINISHED screen:** add `LOOT 2` next to PICKUPS, and best item found
  (`BEST SCATTER MK.II *`).

## 8. Balance targets (tunable, division-free friendly)

- Time-to-clear L1 (~15 kills): 90–120 s unoptimized, 60–75 s good build.
- Damage taken per level: 2–4 hits average → heals + armor matter, no
  one-shot frustration (bulwark halves worst case).
- Drop economy: ~2.5 drops/level average (15 kills × ~17%); cargo 8 means
  a salvage decision roughly every 3 levels.
- Power ceiling: best build clears ~30% faster than commons-only; drones
  scale +5% speed per level to keep pressure (existing SPAWN_CAP stays 3).

## 9. Death = roguelite restart (decided v1)

- Dying (HP 0) → GAME OVER screen → START wipes **everything**: equipped
  build, cargo, score, level → fresh run at LEVEL 1 with the starting kit.
- No SRAM save, no build codes, no keep-equipped in v1. Rationale: pausing
  to re-equip mid-run is already the strategic layer; death must have teeth.
- Future (explicitly parked): half-cargo keep, SRAM save (`jet.sav`), or
  12-char build-code password. Revisit only after pause-equip screen ships.
- Kill stats (PRECISION / TIME / PICKUPS per level) still show on FINISHED
  during the run; lifetime-run totals show on GAME OVER
  (`KILLS 47 . LOOT 6 . BEST SCATTER MK.II *`).

## 10. Implementation sketch (for later, not this doc's change)

- `item_defs.h`: ~24 `ItemDef { slot, cost, rarity weights, behavior fn id }`.
- `loot.c`: drop roll on kill, crate entity (reuse pickup arrays + tint),
  toast queue, pause/hangar states (`ST_PAUSE` freezes update, shares draw
  with `ST_HANGAR` between FINISHED and INTRO).
- `build.c`: equipped[4], cargo[8], capacity check, stat aggregation
  (all integer, precomputed on equip — zero per-frame division).
- Frame-loop impact: bullet fire path reads cached weapon def; collision
  reads cached armor def; passives are multipliers folded at equip time.
  Estimated +100–200 ARM cycles/frame worst case — fits the IWRAM budget.
- Input map: START edge toggles `ST_PLAY <-> ST_PAUSE`; game-over START =
  full `clear_field()` + starting kit (already the pattern in `game_update`).

## 11. Open questions (updated)

1. ~~Weapon as loot vs SELECT toggle~~ → decided: loot replaces toggle.
2. Heal crates vs loot crates sharing the 5-pickup renderer: separate spawn
   budget or shared? (Recommend shared cap 6, heals keep priority.)
3. Second passive slot at L3 vs capacity 5 at L2 — both, or pick one
   progression axis for v1? (Current: both, staggered; cut if UI overflows.)
4. ~~Permadeath vs keep-build~~ → decided v1: full wipe (roguelite).
5. Sound: no audio driver yet — pickup toast silent, or blip via REG_SOUND?
   (Out of scope for this doc.)

# Equipment & Loot Design (planes as looter-shooter builds)

Status: **partial — v1 shop ships** (3 slots x upgrades, credits, modules).
This doc proposes the full equipment / capacity system: loot drops from
drones, build-defining slots, and how it fits the GBA constraints.
Shipping now: 6 fixed-cache items, 8-slot cargo, SPREAD unlock, PLATE max HP,
MAGNET/BELT passives, SALVAGE/REPAIR consumables, garage cargo/loot lines.

Decided (per feedback, updated for sandbox):
- **Garage = equipment screen**: hover low at a garage, press A to open the
  service panel, swap weapon / armor / passives there. START pause is the
  map screen, not equipment.
- **Roguelite death**: dying wipes the run (build + cargo back to starter kit).
  May change in the future (save / keep-build), but v1 = full restart.

## 1. Goals

- Killing drones should sometimes drop **loot**, not just score (+100).
- The plane should have a readable **build**: weapon + armor + passive(s),
  with limited **capacity** so the player makes choices (looter-shooter feel).
- Pause anytime to inspect and re-equip — the build screen IS the pause menu.
- Death ends the run (roguelite): tension on every hit, no save-scumming v1.
- Must fit the existing game: 60 fps, zero-division frame loop, ~128 OBJ
  sprites, 8x8 text banners, free-sandbox flow (no levels, no FINISHED screen).
- Keep the skill-based core (dodge by turning / altitude, aim with L/R):
  equipment modifies, never auto-plays.

## 2. Current systems this builds on (sandbox, garage panel ships)

- Weapons: STRAIGHT bolts vs 3-way SPREAD (SELECT toggles, garage LEFT/RIGHT
  also swaps), autofire builds.
- Health 100, −10 per bolt hit, heal crates (+25, 5 near player, 20 s respawn).
- Free sandbox: no levels, no kill gates — drones spawn endlessly (max 3).
- START during play = pause map screen; A low-hover at a garage = garage
  service panel (repair + weapon swap); START on game-over = restart.
- Enemies: max 3 at once, orbit the player, match altitude, red bolts.
- Text: OBJ 8x8 font (A–Z, 0–9, `%`, `:`, `!`, `.`), banner pool sprites 84–127.
- OAM policy: fixed 128-slot layout, screens reuse slots (pause borrows
  21–29 + 71–127 for map/text, garage borrows the same range for its
  panel; HUD redraws on exit via score_dirty/health_dirty).

## 3. Slots & capacity (proposal)

The plane gets **3 slot kinds** + a capacity budget:

| Slot | Count | What goes there |
|------|-------|-----------------|
| Weapon | 1 | The gun the plane fires (replaces STRAIGHT/SPREAD toggle) |
| Armor (hull) | 1 | HP pool, damage reduction, altitude behavior |
| Passive | 2 | Small engines, magnets, scanners, repair bots |

Capacity rule: each item has a **cost** (1–3); the plane has **capacity 4**
(fixed for v1 — no level unlocks in the sandbox). Total equipped cost
must fit. Rarity does NOT cost extra; rarity = bigger numbers / extra perk.

```
capacity:  ●●●●○  (4 used of 5)
[WEAPON  Scatter Mk.II .... cost 2]
[ARMOR   Light Alloy ...... cost 1]
[PASSIVE Magnet Coil ...... cost 1]
[PASSIVE ---------- empty slot ]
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
- Ace-drone source (sandbox): an occasional gold-tinted drone (+50% speed,
  same HP) is a **guaranteed rare** drop. Spawns on a long timer, not per level.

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

- Press **START during play** → freeze simulation (enemies, bullets, timers
  all stop), hide world action sprites, show the pause map panel.
- Press **START again (or B)** → resume instantly, no state change.
- Equipment lives in the **garage panel** (A at a garage, low hover), not in
  pause. SELECT in play still cycles weapons (retire once loot exists).
- Toast queue (`+ SCATTER MK.II`) is suppressed while paused; pending toasts
  show after resume.

### 7.2 Panel layout (all text via existing 8x8 font + banner pool)

```
GARAGE . EQUIPMENT        <- header line (pause header is PAUSED . MAP)
CAP ●●●●○  4/5            <- capacity pips (text dots, no new tiles)
>WEAPON  SCATTER MK.II *2  <- cursor row, * = magic, ** = rare, 2 = cost
 ARMOR   LIGHT ALLOY  1
 PASS 1  MAGNET COIL  1
 PASS 2  ---------- (L3)
CARGO 5/8                 <- unequipped list, scrolls
 START RESUME . B DROP     <- footer hints
```

- Rows: WEAPON, ARMOR, PASS 1, PASS 2, then CARGO list below.
  `UP/DOWN` moves cursor, `LEFT/RIGHT` cycles which cargo item is previewed
  for that row, `A` equips (if capacity fits — else an `OVERLOAD` flash line,
  no swap), `B` drops/salvages the hovered cargo item for score.
- Item icons: recolored bullet/crate tiles (no new art v1); rarity shown by
  `*` / `**` suffix (single OBJ palette limitation).
- Stats preview: one line under cursor, e.g. `DMG 1 . FAN 3 . SPD +10%` —
  fixed short tokens, letters + digits only (fits current font).

### 7.3 Garage panel = pause panel, different header

- Garage (`ST_GARAGE`) reuses the pause draw/input code path with a
  different header (`GARAGE` vs `PAUSED`): same text pool slots 71–127,
  same borrowed HUD range 21–29, same B/START-to-exit.
- v1 garage rows: REPAIR + WEAPON (ships now); ARMOR / PASS rows are
  placeholders until loot (step 2) fills them.

### 7.4 HUD additions (no FINISHED screen in sandbox)

- **HUD:** weapon icons row already exists (1 vs 3 pips). Extend: armor =
  small shield pip next to health; passives = 2 dots under score.
- **Garage panel:** add `LOOT n` + best item found (`BEST SCATTER MK.II *`)
  lines once loot ships (step 2).

## 8. Balance targets (tunable, division-free friendly)

- Sandbox pacing (no clear timer): a casual sortie is 90–120 s between
  garage visits; a good build stretches that ~30% further.
- Damage taken per sortie: 2–4 hits average → heals + armor matter, no
  one-shot frustration (bulwark halves worst case).
- Drop economy: ~17% per kill (~1 drop per 6 kills); cargo 8 means a salvage
  decision roughly every 45–50 kills.
- Power ceiling: best build kills ~30% faster than commons-only; no per-level
  enemy scaling in v1 (existing SPAWN_CAP stays 3).

## 9. Death = roguelite restart with garage checkpoints (ships)

- Dying (HP 0) → GAME OVER screen → START wipes **everything** (run +
  SRAM checkpoint) → fresh run with the starting kit.
- Garage SAVE writes a 116-byte SRAM checkpoint (build, cargo, score,
  standings, discoveries, position); A on game-over reloads it, boot
  auto-loads it. Checkpoint model: the world persists, deals/heat don't.
- No build codes, no keep-equipped past a wipe in v1. Rationale: checkpoints
  at garages are the strategic layer; death must still have teeth.
- Future (explicitly parked): half-cargo keep, multiple slots, or 12-char
  build-code password.
- Lifetime-run totals show on GAME OVER
  (`KILLS 47 . LOOT 6 . BEST SCATTER MK.II *`).

## 10. Implementation sketch (for later, not this doc's change)

- `item_defs.h`: ~24 `ItemDef { slot, cost, rarity weights, behavior fn id }`.
- `loot.c`: drop roll on kill, crate entity (reuse pickup arrays + tint),
  toast queue, garage/pause states (`ST_GARAGE` shares draw with `ST_PAUSED`,
  both freeze update and borrow the same OAM ranges).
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
3. ~~Second passive slot at L3 vs capacity 5 at L2~~ → cut for sandbox v1:
   both passive slots open, capacity fixed at 4 (no level unlocks).
4. ~~Permadeath vs keep-build~~ → decided v1: full wipe (roguelite).
5. Sound: no audio driver yet — pickup toast silent, or blip via REG_SOUND?
   (Out of scope for this doc.)

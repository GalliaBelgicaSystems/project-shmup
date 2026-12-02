# Equipment & Loot Design (planes as looter-shooter builds)

Status: **design only — no code change**. This doc proposes an equipment /
capacity system for the jet: loot drops from drones, build-defining slots,
and how it fits the GBA constraints of this project.

## 1. Goals

- Killing drones should sometimes drop **loot**, not just score (+100).
- The plane should have a readable **build**: weapon + armor + passive(s),
  with limited **capacity** so the player makes choices (looter-shooter feel).
- Must fit the existing game: 60 fps, zero-division frame loop, ~128 OBJ
  sprites, 8x8 text banners, 3-2-1-GO level flow, FINISHED stats screen.
- Keep the skill-based core (dodge by turning / altitude, aim with L/R):
  equipment modifies, never auto-plays.

## 2. Current systems this builds on (as of 327f213)

- Weapons: STRAIGHT bolts vs 3-way SPREAD (SELECT toggles), autofire builds.
- Health 100, −10 per bolt hit, heal crates (+25, 5 per map, 20 s respawn).
- Levels: 15 kills clear a map → LEVEL FINISHED (PRECISION / TIME / PICKUPS),
  A continues with a new seeded map + palette tint.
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
| Bulwark | 2 | −25% bolt damage taken as now? No — simpler: hit costs 5 HP not 10, −10% speed |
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

## 7. UI (GBA-feasible, reuses today's systems)

- **Toast on pickup:** one-line banner `+ SCATTER MK.II` for 90 frames
  (same `draw_text_raw` pool as GO!/FINISHED; queued, never overlaps level
  banners — suppressed during INTRO).
- **Hangar screen** (new, between FINISHED and next INTRO): reuse the
  FINISHED stats layout. Lines: equipped weapon/armor/passives + capacity
  pips; `UP/DOWN` selects a row, `LEFT/RIGHT` cycles cargo for that row,
  `A` confirms + launches next level, `B` salvages selected cargo item.
  All text via existing 8x8 font; item icons = recolored bullet/crate tiles
  (no new art needed for v1).
- **HUD:** weapon icons row already exists (1 vs 3 pips). Extend: armor =
  small shield pip next to health; passives = 2 dots under score. Rarity =
  text color impossible (one palette) → use `*` suffix for magic, `**` rare.
- **FINISHED screen:** add one line `LOOT 2` next to PICKUPS, and list the
  best item found (`BEST SCATTER MK.II *`).

## 8. Balance targets (tunable, division-free friendly)

- Time-to-clear L1 (~15 kills): 90–120 s unoptimized, 60–75 s good build.
- Damage taken per level: 2–4 hits average → heals + armor matter, no
  one-shot frustration (bulwark halves worst case).
- Drop economy: ~2.5 drops/level average (15 kills × ~17%); cargo 8 means
  a salvage decision roughly every 3 levels.
- Power ceiling: best build clears ~30% faster than commons-only; drones
  scale +5% speed per level to keep pressure (existing SPAWN_CAP stays 3).

## 9. Persistence (proposal, not promised)

- SRAM save (`jet.sav` exists in build/ but unused): store equipped build +
  cargo (item IDs only, ~16 bytes) + unlocked passive slot + capacity.
  `SELECT+START` on title/GO screen = wipe save. No mid-level saving.
- If SRAM is cut: builds last the session; FINISHED screen shows a 12-char
  **build code** (letters only, existing font) the player can re-enter —
  password-style, zero storage needed.

## 10. Implementation sketch (for later, not this doc's change)

- `item_defs.h`: ~24 `ItemDef { slot, cost, rarity weights, behavior fn id }`.
- `loot.c`: drop roll on kill, crate entity (reuse pickup arrays + tint),
  toast queue, hangar state (`ST_HANGAR` between FINISHED and INTRO).
- `build.c`: equipped[4], cargo[8], capacity check, stat aggregation
  (all integer, precomputed on equip — zero per-frame division).
- Frame-loop impact: bullet fire path reads cached weapon def; collision
  reads cached armor def; passives are multipliers folded at equip time.
  Estimated +100–200 ARM cycles/frame worst case — fits the IWRAM budget.

## 11. Open questions

1. Weapon as loot vs SELECT toggle: remove toggle entirely once a 2nd
   weapon drops (recommended), or keep toggle as "sidearm"? 
2. Heal crates vs loot crates sharing the 5-pickup renderer: separate spawn
   budget or shared? (Recommend shared cap 6, heals keep priority.)
3. Second passive slot at L3 vs capacity 5 at L2 — both, or pick one
   progression axis for v1?
4. Permadeath of build on game over: keep equipment (friendly) or drop half
   cargo (looter stakes)? Recommend keep-equipped / drop-half-cargo.
5. Sound: no audio driver yet — pickup toast silent, or blip via REG_SOUND?
   (Out of scope for this doc.)

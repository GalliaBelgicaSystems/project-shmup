# project-shmup (jet)

Overhead fighter-jet tech demo for Game Boy Advance.

- Mode 2 affine background (hardware-rotated/scrolled terrain)
- Affine sprite jet (hardware-rotated)
- 8.8 fixed-point math, 16-bit angles (65536 = one turn)
- Hash-based procedural terrain: finite 98304x98304 px world (6144x6144 cells,
  ~10 min to fly across), nothing stored, streamed through a sliding
  64x64-cell VRAM window with ocean border

## Controls

- Dpad: thrust the helicopter (8-way, velocity + drag + drift, centred on screen)
- Fly over sites to DISCOVER them (toast + yellow marker on the pause map);
  hovering near a GARAGE slowly repairs you
- L / R: rotate left / right (aims the plane and bullet direction)
- A + Up / Down: climb / dive (camera zooms out / in with altitude)
- B: fire (hold for autofire)
- SELECT: cycle weapon (straight bolts / 3-way spread; top-centre icons show it: 1 = straight, 3 = spread)
- START: pause / resume (pause shows a bigger 96x40 world map + red you-dot).
  L / R in pause: zoom map out / in (4 levels, local to whole world).
  START on game over = restart the run.
- A: continue after MISSION DONE stats

One finite world (edges clamp, no wrap) with missions back to back: each
mission opens with a MISSION banner + 3, 2, 1, GO! countdown (player frozen).
Clearing all 15 drones shows MISSION DONE with PRECISION (hits/shots),
TIME (mm:ss) and PICKUPS taken — press A for the next mission on the same map.

The jet is centred on screen. Dpad strafes it around like a helicopter/tank,
// L/R rotate the airframe (and bullet direction), A+Up/Down changes altitude,
// B fires, SELECT cycles straight/spread. Up to 3 red drones orbit around you,
regularly crossing in front, and fire straight red bolts — faster than you,
so dodge by turning (a double-tap 180 puts you behind them) or by changing
altitude: bolts only connect near your height, so climb or dive away from
a volley to dodge it. They climb and dive to match your height: ground shadows track every plane, big and close when low, small and far when high. The left bar shows altitude (marker = current
height, top = max) and the camera zooms out as you climb. Touching a drone
is harmless — only bolts hurt. +100 per kill, health starts at 100% and
each hit costs 10%. Score top-left, health top-right, altitude bar at the
left edge. The jet is the same 16x16 size as the drones now, so more of the
screen stays visible.

## Build

Requires Nix with flakes enabled.

```sh
nix develop
make
```

Output: `build/jet.gba` (+ `build/jet.elf`). Both are tracked in git.

Other targets:

```sh
make run    # mgba build/jet.gba
make clean  # rm -rf build
python3 tools/gen_sin.py  # regenerate include/sin_lut.h
```

Headless test hook (autofire without input, for screenshots/CI):

```sh
make CFLAGS="-mthumb -mthumb-interwork -O2 -Wall -Wextra -std=gnu11 -Iinclude -ffunction-sections -fdata-sections -DAUTOFIRE"
```

Docker/devkitARM also works:

```sh
docker run --rm -v "$PWD":/work -w /work devkitpro/devkitarm make
```

## Layout

- `source/main.c` — game loop, jet sprite, camera
- `source/game.c` — shooter layer: bullets, homing enemies, collisions,
  score/lives HUD, game over/restart (`include/game.h`)
- `source/world.c` — seeded material clusters (islets → continents) resolved to coast tiles
- `source/sysbase.c` — defines `fake_heap_end` for `gba_crt0.s` (no libgba linked)
- `include/` — `gba.h` registers, `world.h`, `sin_lut.h`
- `assets/kenney/` — ship/tile PNGs + `License.txt` (CC0, see Art below)
- `tools/gen_sin.py` — generates the sine table
- `tools/kenney2gba.py` — converts Kenney ships to sprites
  (`include/jet_sprite.h`, `source/jet_sprite.c`,
  `include/game_sprites.h`, `source/game_sprites.c`;
  shared 15-colour OBJ palette; run from repo root after changing art)
- `tools/kenneyterrain.py` — converts Kenney terrain to prefabs + a
  material/coast lookup (`include/world_tiles.h`, `source/world_tiles.c`:
  5 designed + 3 mirrored 3x3 chunks, 56 Kenney tiles = 224 GBA tiles,
  19-colour shared BG palette; run from repo root after changing art)
- `flake.nix` — toolchain: `gcc-arm-embedded`, custom `gbafix` (gba-tools 1.2.0),
  `gba-toolchain` (devkitarm-crtls specs + linker script + crt0), `mgba`/`sameboy`

## Art

Ships, bullets and terrain: [Kenney Pixel Shmup](https://kenney.nl/assets/pixel-shmup)
(CC0 — free to use, no permission needed; `assets/kenney/License.txt`).
Player = blue jet, enemies = red jets, bullets = yellow bolts, all sharing
one 15-colour sprite palette built by `tools/kenney2gba.py`. The ground is a
prefab world built by `tools/kenneyterrain.py`: designed 3x3 chunks copied
verbatim from the sheet (grass island, grass pond, sand island, sand pond,
forest island, plus horizontal mirrors). `world.c` stamps their *materials*
in overlapping clusters — 6 large continents, 30 medium islands, 45 small
islets, 12 lakes — then resolves each cell to a coast/interior tile using
an edge table derived from the prefabs. Coastlines are coherent, trees are
scattered, land covers ~31% of the 64x64 logical grid of 16px cells. 56
Kenney tiles = 224 of 256 GBA charblock tiles, 19 BG colours. No snow in
the set — dropped. Road/house tiles are not used in this pass. Digits and
life pips are still procedural.

## Missing data (not in this repo)

Sprite art is resolved via `tools/kenney2gba.py`. What the ROM still
auto-uses when present (`HAVE_WORLD_DATA`, via `__has_include`) is the
web-scene terrain, which cannot be regenerated here — the contract a
future export must satisfy:
- `include/world_data.h` — `WORLD_SCALE 2`, `WORLD_NTILES`,
  `WORLD_SPAWN_X/Y` (GBA px), `WORLD_PAL[64]`,
  `WORLD_TILES_DATA[]` (8 bpp tiles, 32 halfwords each),
  `WORLD_MAP[]` (one byte per tile, packed two per halfword, low byte first);
  128x128 tiles covering 1024x1024 px at half scale
- `source/world_data.c` — the three arrays above

Salvaged from the (removed) exporter script: the 17 web-scene materials
(`MAT_TOP`, 8-bit RGB) the map/tiles reference —
deep `[36,104,180]`, mid `[44,124,198]`, shallow `[66,160,216]`,
surf `[104,204,214]`, sand `[238,220,164]`, sand speck `[222,200,140]`,
grass `[96,178,52]`, grass dark `[70,148,44]`, grass light `[134,206,76]`,
tree top `[70,158,64]`, tree `[42,122,52]`, tree edge `[28,92,46]`,
rock `[146,140,134]`, rock dark `[118,112,110]`, rock light `[178,172,162]`,
snow `[246,250,255]`, snow shade `[214,226,244]`.
Palette slots 0..16 are the materials, 32..48 a lighter variant (+16 per
channel); each tile is flat colour with the last pixel lighter.

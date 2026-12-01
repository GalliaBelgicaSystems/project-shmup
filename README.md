# project-shmup (jet)

Overhead fighter-jet tech demo for Game Boy Advance.

- Mode 2 affine background (hardware-rotated/scrolled terrain)
- Affine sprite jet (hardware-rotated)
- 8.8 fixed-point math, 16-bit angles (65536 = one turn)
- Procedural value-noise terrain (128x128 tiles, wraps)

## Controls

- Left / Right: turn
- A: thrusters (up to ~1.8x speed)
- B: fire (hold for autofire)
- START: restart after game over

Shoot the red drones (+100 each). A hit costs a life and clears the
screen; 3 hits ends the game. Score is top-left, remaining lives top-right.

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
- `source/world.c` — terrain generation into VRAM
- `source/sysbase.c` — defines `fake_heap_end` for `gba_crt0.s` (no libgba linked)
- `include/` — `gba.h` registers, `world.h`, `sin_lut.h`
- `tools/gen_sin.py` — generates the sine table
- `flake.nix` — toolchain: `gcc-arm-embedded`, custom `gbafix` (gba-tools 1.2.0),
  `gba-toolchain` (devkitarm-crtls specs + linker script + crt0), `mgba`/`sameboy`

## Missing data (not in this repo)

The ROM auto-uses exported web-scene art when present (`HAVE_JET_ART` /
`HAVE_WORLD_DATA`, via `__has_include`) and falls back to the placeholder
jet/noise terrain otherwise. No web repo or scene sources are available, so
these files cannot be regenerated here — this is the contract a future
export must satisfy:

- `include/jet_sprite.h` — `JET_SPR_PAL[16]`, `JET_SPR_TILES[256]`
  (32x32, 4 bpp, nose up, pivot at sprite centre)
- `source/jet_sprite.c` — the two arrays above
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

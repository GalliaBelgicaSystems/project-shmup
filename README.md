# project-shmup (jet)

Overhead fighter-jet tech demo for Game Boy Advance.

- Mode 2 affine background (hardware-rotated/scrolled terrain)
- Affine sprite jet (hardware-rotated)
- 8.8 fixed-point math, 16-bit angles (65536 = one turn)
- Procedural value-noise terrain (128x128 tiles, wraps)

## Controls

- Left / Right: turn
- A: thrusters (up to ~1.8x speed)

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
make clean  # rm -rf build jet.elf jet.gba
python3 tools/gen_sin.py  # regenerate include/sin_lut.h
```

Docker/devkitARM also works:

```sh
docker run --rm -v "$PWD":/work -w /work devkitpro/devkitarm make
```

## Layout

- `source/main.c` — game loop, jet sprite, camera
- `source/world.c` — terrain generation into VRAM
- `source/sysbase.c` — defines `fake_heap_end` for `gba_crt0.s` (no libgba linked)
- `include/` — `gba.h` registers, `world.h`, `sin_lut.h`
- `tools/gen_sin.py` — generates the sine table
- `tools/export-gba.ts` — exports art from the web scene repo (run with `tsx` there, see header comment); writes `include/jet_sprite.h`, `source/jet_sprite.c`, `include/world_data.h`, `source/world_data.c`. The ROM auto-uses them when present (`HAVE_JET_ART` / `HAVE_WORLD_DATA`) and falls back to placeholder art/noise otherwise.
- `flake.nix` — toolchain: `gcc-arm-embedded`, custom `gbafix` (gba-tools 1.2.0),
  `gba-toolchain` (devkitarm-crtls specs + linker script + crt0), `mgba`/`sameboy`

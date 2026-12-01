#!/usr/bin/env python3
"""Convert Kenney pixel-shmup art to GBA sprite data.

Reads assets/kenney/{ship_player,ship_enemy,tiles}.png and writes:
  include/jet_sprite.h, source/jet_sprite.c  (JET_SPR_PAL[16], JET_SPR_TILES[64],
      shared 15-colour OBJ palette + 16x16 player at tiles 0..3, same
      footprint as the enemies so more of the screen stays visible)
  include/game_sprites.h, source/game_sprites.c  (GAME_SPR_TILES[256],
      tiles 16..31: bullet tile 16, enemy tiles 17..20, rest zero for the
      runtime-drawn digit/pip font in game.c)

The three sprites share one palette so the jet path in sprite_init() and the
game sprites in game.c stay consistent. Role slots are pinned for game.c:
slot 5 = bullet yellow, 6/7/8 = enemy reds, 15 = white (digits).

Run from the repo root:  python3 tools/kenney2gba.py
Requires Pillow (provided by `nix develop`).
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ASSETS = os.path.join(ROOT, "assets", "kenney")

PLAYER_PNG = os.path.join(ASSETS, "ship_player.png")  # blue jet, 32x32
ENEMY_PNG = os.path.join(ASSETS, "ship_enemy.png")    # red jet, 32x32 -> 16x16
TILES_PNG = os.path.join(ASSETS, "tiles.png")         # 12x10 grid, 16px tiles, 1px gaps
BOLT_COL, BOLT_ROW = 1, 0                             # yellow bolt tile in the sheet

PAL_SLOTS = 16
TRANSPARENT = 0


def load_rgba(path):
    from PIL import Image
    return Image.open(path).convert("RGBA")


def bbox_centered(img, size):
    """Paste opaque bbox of img centered onto a transparent size x size canvas."""
    from PIL import Image
    bbox = img.getbbox()
    if bbox is None:
        return Image.new("RGBA", (size, size), (0, 0, 0, 0))
    w, h = bbox[2] - bbox[0], bbox[3] - bbox[1]
    if w > size or h > size:
        scale = min(size / w, size / h)
        nw, nh = max(1, int(w * scale)), max(1, int(h * scale))
        img = img.resize((nw, nh), Image.NEAREST)
        return bbox_centered(img, size)
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    canvas.paste(img.crop(bbox), ((size - w) // 2, (size - h) // 2), img.crop(bbox))
    return canvas


def merge_palette(groups):
    """Greedy weighted merge of {rgb: count} down to 15 colour groups."""
    groups = [{"rgb": list(rgb), "n": n, "ids": [rgb]} for rgb, n in groups.items()]

    def dist(a, b):
        d2 = sum((x - y) ** 2 for x, y in zip(a["rgb"], b["rgb"]))
        return d2 * ((a["n"] * b["n"]) / (a["n"] + b["n"]))

    while len(groups) > PAL_SLOTS - 1:
        bi, bj, bd = 0, 1, float("inf")
        for i in range(len(groups)):
            for j in range(i + 1, len(groups)):
                d = dist(groups[i], groups[j])
                if d < bd:
                    bd, bi, bj = d, i, j
        a, b = groups[bi], groups[bj]
        n = a["n"] + b["n"]
        groups[bi] = {
            "rgb": [(x * a["n"] + y * b["n"]) / n for x, y in zip(a["rgb"], b["rgb"])],
            "n": n,
            "ids": a["ids"] + b["ids"],
        }
        # NOTE: rgb stays float triple; rounded on emit
        groups[bi]["rgb"] = [round(v) for v in groups[bi]["rgb"]]
        groups.pop(bj)
    return groups


def main():
    from PIL import Image

    player = load_rgba(PLAYER_PNG)
    assert player.size == (32, 32), player.size
    player = player.resize((16, 16), Image.NEAREST)  # same footprint as enemies
    enemy = load_rgba(ENEMY_PNG).resize((16, 16), Image.NEAREST)

    sheet = load_rgba(TILES_PNG)
    assert sheet.size == (203, 169), sheet.size  # 12x10 of 16px + 1px gaps
    bx, by = BOLT_COL * 17, BOLT_ROW * 17
    bolt = sheet.crop((bx, by, bx + 16, by + 16)).resize((8, 8), Image.NEAREST)

    player = bbox_centered(player, 16)
    enemy = bbox_centered(enemy, 16)

    sprites = {"player": (player, 16, 16), "enemy": (enemy, 16, 16), "bolt": (bolt, 8, 8)}

    # shared palette from all opaque pixels
    counts = {}
    for img, _, _ in sprites.values():
        for r, g, b, a in img.getdata():
            if a < 128:
                continue
            counts[(r, g, b)] = counts.get((r, g, b), 0) + 1
    groups = merge_palette(counts)

    # pin role slots for game.c: 15 white, 5 bolt yellow, 6/7/8 enemy reds
    taken = set()

    def pick(key):
        best, bk = None, None
        for i, grp in enumerate(groups):
            if i in taken:
                continue
            v = key(grp)
            if best is None or v > best:
                best, bk = v, i
        taken.add(bk)
        return bk

    slot_of = {}
    slot_of[pick(lambda g: sum(g["rgb"]))] = 15
    slot_of[pick(lambda g: g["rgb"][0] + g["rgb"][1] - g["rgb"][2])] = 5
    for s in (6, 7, 8):
        slot_of[pick(lambda g: (g["rgb"][0] - g["rgb"][1]) + (g["rgb"][0] - g["rgb"][2]))] = s
    free_slots = [s for s in range(1, 16) if s not in set(slot_of.values())]
    rest = [i for i in range(len(groups)) if i not in taken]
    for grp_idx, slot in zip(rest, free_slots):
        slot_of[grp_idx] = slot
    pal = [(0, 0, 0)] * 16
    for grp_idx, slot in slot_of.items():
        pal[slot] = tuple(int(v) for v in groups[grp_idx]["rgb"])
    index_of = {}
    for grp_idx, grp in enumerate(groups):
        for rgb in grp["ids"]:
            index_of[rgb] = slot_of[grp_idx]

    def quantize(img):
        out = []
        for r, g, b, a in img.getdata():
            if a < 128:
                out.append(0)
                continue
            best, bd = 1, None
            for grp_idx, grp in enumerate(groups):
                d = sum((x - y) ** 2 for x, y in zip((r, g, b), grp["rgb"]))
                if bd is None or d < bd:
                    bd, best = d, grp_idx
            out.append(slot_of[best])
        return out

    # pack 1D 4bpp tiles: tiles 0..3 player 16x16, 16 bullet, 17..20 enemy
    jet_words, game_words = [], [0] * 256

    def pack(words, base, img, W, H):
        px = quantize(img)
        for y in range(H):
            for x in range(W):
                col = px[y * W + x]
                t = base + (y >> 3) * (W >> 3) + (x >> 3)
                at = (t - base) * 16 + (y & 7) * 2 + ((x & 7) >> 2) if base else \
                    t * 16 + (y & 7) * 2 + ((x & 7) >> 2)
                sh = (x & 3) * 4
                words[at] = (words[at] & ~(15 << sh)) | (col << sh)

    jet = [0] * 64
    pack(jet, 0, player, 16, 16)
    game = [0] * 256
    pack(game, 0, bolt, 8, 8)          # global tile 16 -> game[0..15]
    # enemy 16x16 (2x2 tiles) starts at global tile 17 -> game[16..79]
    epack = [0] * 64
    pack(epack, 0, enemy, 16, 16)
    game[16:80] = epack

    def rgb15(rgb):
        r, g, b = rgb
        return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)

    def carray(typ, name, vals, per=12):
        rows = []
        for i in range(0, len(vals), per):
            rows.append("  " + ", ".join(f"0x{v:04x}" for v in vals[i:i + per]) + ",")
        return f"const {typ} {name}[{len(vals)}] = {{\n" + "\n".join(rows) + "\n};\n"

    banner = "// generated by tools/kenney2gba.py - do not edit\n"
    pal16 = [rgb15(c) for c in pal]

    jet_h = (banner + "#pragma once\n#include \"gba.h\"\n\n"
             "// 16x16 player jet (tiles 0..3, same footprint as the enemies),\n"
             "// shared OBJ palette bank 0\n"
             "// slot 5 bullet, 6/7/8 enemy, 15 white; slot 0 transparent\n"
             "extern const u16 JET_SPR_PAL[16];\n"
             "extern const u16 JET_SPR_TILES[64];\n")
    jet_c = (banner + "#include \"jet_sprite.h\"\n\n"
             + carray("u16", "JET_SPR_PAL", pal16, 8) + "\n"
             + carray("u16", "JET_SPR_TILES", jet, 8))
    game_h = (banner + "#pragma once\n#include \"gba.h\"\n\n"
              "// tiles 16..31 for game.c: bullet tile 16, enemy tiles 17..20,\n"
              "// 21..31 left zero (runtime digit/pip font). Same palette as jet.\n"
              "extern const u16 GAME_SPR_TILES[256];\n")
    game_c = banner + "#include \"game_sprites.h\"\n\n" + carray("u16", "GAME_SPR_TILES", game, 8)

    inc = os.path.join(ROOT, "include")
    src = os.path.join(ROOT, "source")
    with open(os.path.join(inc, "jet_sprite.h"), "w") as f:
        f.write(jet_h)
    with open(os.path.join(src, "jet_sprite.c"), "w") as f:
        f.write(jet_c)
    with open(os.path.join(inc, "game_sprites.h"), "w") as f:
        f.write(game_h)
    with open(os.path.join(src, "game_sprites.c"), "w") as f:
        f.write(game_c)

    # preview: player, enemy 2x, bolt 4x, palette strip
    prev = Image.new("RGB", (32 + 8 + 32 + 32, 40), (255, 0, 255))
    prev.paste(player, (0, 4), player)
    prev.paste(enemy.resize((32, 32), Image.NEAREST), (32 + 8, 4))
    prev.paste(bolt.resize((32, 32), Image.NEAREST), (32 + 8 + 32, 4))
    px = prev.load()
    for i, c in enumerate(pal):
        for y in range(36, 40):
            for x in range(i * 5, i * 5 + 5):
                px[x, y] = c
    prev = prev.resize((prev.width * 4, prev.height * 4), Image.NEAREST)
    prev.save("/tmp/kenney_preview.png")
    print("player/enemy/bolt unique colours:",
          len({c for img, _, _ in sprites.values() for c in
               [p[:3] for p in img.getdata() if p[3] >= 128]}),
          "-> palette:", [c for c in pal])
    print("wrote jet_sprite.h/c, game_sprites.h/c + /tmp/kenney_preview.png")


if __name__ == "__main__":
    sys.exit(main())

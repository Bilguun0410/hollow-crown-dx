#!/usr/bin/env python3
"""Pixel art added by Hollow Crown DX (everything else comes from the web game).

Draws at 16px art scale and upscales x3 like tools/gen-assets.js, writing into
assets/generated/:
  stamina.png        green Stamina Draught (recoloured Red Tonic)
  tiles.png          appends the fence (id 63) and sealed rush gate (id 64)
  totem.png          the EXP Rush totem, 2 frames
  recall.png         Recall skill icon (the shrine crystal)
  ult_shadowblade.png / ult_berserker.png   ultimate skill icons

Run from the repo root:  python3 tools/gen_dx_assets.py   (needs Pillow)
"""
import math
import os

from PIL import Image

GEN = os.path.join(os.path.dirname(__file__), "..", "assets", "generated")
S = 3  # art px -> screen px
T = 48  # tile size on screen


def up(img):
    return img.resize((img.width * S, img.height * S), Image.NEAREST)


def down(img):
    return img.resize((img.width // S, img.height // S), Image.NEAREST)


def rect(px, x0, y0, x1, y1, c):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            px[x, y] = c


# ---------------------------------------------------------------- stamina potion
potion = Image.open(os.path.join(GEN, "potion.png")).convert("RGBA")
swap = {
    (168, 30, 50, 255): (40, 132, 58, 255),
    (232, 52, 74, 255): (92, 206, 88, 255),
    (255, 138, 154, 255): (196, 255, 168, 255),
}
stamina = Image.new("RGBA", potion.size)
stamina.putdata([swap.get(p, p) for p in potion.getdata()])
stamina.save(os.path.join(GEN, "stamina.png"))

# ---------------------------------------------------------------- tiles
tiles = Image.open(os.path.join(GEN, "tiles.png")).convert("RGBA")
grass = down(tiles.crop((0, 0, T, T)))  # tile 0


def fence(rail, rail_hi, post, post_hi, outline, glow=None):
    t = grass.copy()
    px = t.load()
    # soft shadow under the rails
    for x in range(16):
        r, g, b, a = px[x, 13]
        px[x, 13] = (int(r * 0.7), int(g * 0.7), int(b * 0.7), a)
    for y0 in (5, 9):
        rect(px, 0, y0 - 1, 15, y0 - 1, outline)
        rect(px, 0, y0, 15, y0 + 1, rail)
        rect(px, 0, y0, 15, y0, rail_hi)
        rect(px, 0, y0 + 2, 15, y0 + 2, outline)
    for x0 in (2, 11):
        rect(px, x0 - 1, 2, x0 + 3, 13, outline)
        rect(px, x0, 3, x0 + 2, 12, post)
        rect(px, x0, 3, x0, 12, post_hi)
        rect(px, x0, 2, x0 + 2, 2, post_hi)
    if glow:
        for x in range(4, 11):
            px[x, 7] = glow
        px[7, 3] = px[8, 3] = glow
        px[7, 12] = px[8, 12] = glow
    return up(t)


wood = dict(rail=(150, 98, 52, 255), rail_hi=(200, 146, 84, 255), post=(122, 78, 40, 255),
            post_hi=(176, 122, 66, 255), outline=(62, 38, 22, 255))
sealed = dict(rail=(92, 52, 150, 255), rail_hi=(176, 120, 255, 255), post=(54, 34, 82, 255),
              post_hi=(120, 80, 190, 255), outline=(24, 14, 38, 255), glow=(236, 210, 255, 255))

out = Image.new("RGBA", (tiles.width, T * 9), (0, 0, 0, 0))
out.paste(tiles.crop((0, 0, tiles.width, T * 8)), (0, 0))
out.paste(fence(**wood), (7 * T, 7 * T))  # id 63
out.paste(fence(**sealed), (0, 8 * T))  # id 64
out.save(os.path.join(GEN, "tiles.png"))

# ---------------------------------------------------------------- rush totem (16x24, 2 frames)
frames = []
for glow in ((150, 90, 230, 255), (214, 170, 255, 255)):
    f = Image.new("RGBA", (16, 24), (0, 0, 0, 0))
    px = f.load()
    stone, stone_hi, stone_dk = (58, 54, 72, 255), (96, 90, 116, 255), (28, 24, 36, 255)
    rect(px, 3, 20, 12, 23, stone_dk)  # plinth
    rect(px, 4, 20, 11, 22, stone)
    rect(px, 4, 20, 11, 20, stone_hi)
    rect(px, 5, 4, 10, 19, stone_dk)  # obelisk
    rect(px, 6, 5, 9, 19, stone)
    rect(px, 6, 5, 6, 19, stone_hi)
    rect(px, 6, 2, 9, 4, stone_dk)
    rect(px, 7, 1, 8, 3, stone)
    for y in (8, 11, 14):  # runes
        px[7, y] = px[8, y] = glow
    px[7, 9] = px[8, 12] = glow
    rect(px, 7, 2, 8, 2, glow)
    frames.append(f)
strip = Image.new("RGBA", (32, 24))
strip.paste(frames[0], (0, 0))
strip.paste(frames[1], (16, 0))
up(strip).save(os.path.join(GEN, "totem.png"))

# ---------------------------------------------------------------- skill icons
tiles = Image.open(os.path.join(GEN, "tiles.png")).convert("RGBA")
shrine = tiles.crop((0, 2 * T, T, 3 * T))  # tile 16: the shrine crystal on its plinth
shrine.save(os.path.join(GEN, "recall.png"))


def burst(core, mid, edge, path):
    f = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    px = f.load()
    for y in range(16):
        for x in range(16):
            dx, dy = x - 7.5, y - 7.5
            r = math.hypot(dx, dy)
            a = math.atan2(dy, dx)
            ray = 5.2 + 2.6 * max(0.0, math.cos(a * 4)) ** 3
            if r < 2.2:
                px[x, y] = core
            elif r < 3.8:
                px[x, y] = mid
            elif r < ray:
                px[x, y] = edge
    up(f).save(os.path.join(GEN, path))


burst((255, 255, 255, 255), (200, 170, 255, 255), (112, 70, 220, 255), "ult_shadowblade.png")
burst((255, 240, 220, 255), (255, 120, 110, 255), (176, 28, 44, 255), "ult_berserker.png")
print("wrote stamina, tiles (+fence, rush gate), totem, recall, ult icons")

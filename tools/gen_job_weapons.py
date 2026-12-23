#!/usr/bin/env python3
"""Exclusive weapons of the discovered jobs that had no art yet:

  flail      Dreadnought: a spiked iron ball on a chain, red-hot at the core
  runeblade  Spellblade:  a pale blade with glowing runes
  alembic    Apothecary:  a brass-necked flask of green brew

Each is drawn once, grip at the left, into assets/items/held/ (cropped) and
assets/items/icons/ (centred on 64x64).

Run from the repo root:  python3 tools/gen_job_weapons.py   (needs Pillow)
"""
import math
import os

from PIL import Image

ITEMS = os.path.join(os.path.dirname(__file__), "..", "assets", "items")
W, H = 64, 32
OUT = (22, 18, 28, 255)
IRON = [(38, 36, 46), (62, 60, 74), (92, 92, 108), (134, 136, 152), (190, 194, 206)]
LEATHER = [(52, 30, 24), (84, 50, 36), (122, 76, 50), (158, 106, 70)]
GOLD = [(98, 62, 24), (158, 106, 36), (214, 160, 62), (252, 220, 128)]
STEEL = [(74, 78, 118), (112, 120, 164), (160, 172, 208), (206, 218, 240), (244, 250, 255)]
BREW = [(18, 84, 62), (32, 132, 80), (74, 186, 96), (164, 232, 120)]


def shade(ramp, v):
    return ramp[max(0, min(len(ramp) - 1, int(v * len(ramp))))] + (255,)


class Art:
    def __init__(self):
        self.img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        self.px = self.img.load()

    def put(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.px[x, y] = c

    def rod(self, x0, x1, half, ramp, cy=16):
        """A horizontal bar lit from above; `half` is a number or a function of x."""
        for x in range(x0, x1):
            h = half(x) if callable(half) else half
            for y in range(math.ceil(cy - h), math.floor(cy + h) + 1):
                self.put(x, y, shade(ramp, 0.5 - (y - cy) / (2 * h + 1)))

    def ball(self, cx, cy, r, ramp):
        for y in range(H):
            for x in range(W):
                dx, dy = (x - cx) / r, (y - cy) / r
                d = dx * dx + dy * dy
                if d <= 1:
                    self.put(x, y, shade(ramp, 0.42 - 0.38 * (dx * 0.6 + dy) + 0.2 * (1 - d)))

    def save(self, name):
        src = self.img.copy()
        s = src.load()
        for y in range(H):
            for x in range(W):
                if not s[x, y][3] and any(0 <= x + a < W and 0 <= y + b < H and s[x + a, y + b][3]
                                          for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    self.px[x, y] = OUT
        icon = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
        art = self.img.crop(self.img.getbbox())
        icon.paste(art, ((64 - art.width) // 2, (64 - art.height) // 2))
        icon.save(os.path.join(ITEMS, "icons", name + ".png"))
        art.save(os.path.join(ITEMS, "held", name + ".png"))


def grip(a, x0, x1, half=2):
    a.rod(x0, x1, half, LEATHER)
    for x in range(x0 + 1, x1, 3):  # wrapping
        for y in range(16 - half, 16 + half + 1):
            a.put(x, y, LEATHER[0] + (255,))


def flail():
    a = Art()
    a.rod(2, 5, 3, IRON)
    grip(a, 5, 24)
    a.rod(24, 28, 3, IRON)
    for i, x in enumerate(range(29, 38, 3)):  # chain
        for dx, dy in ((0, 0), (1, -1), (2, 0), (1, 1)) if i % 2 == 0 else ((0, 0), (1, 0), (2, 0)):
            a.put(x + dx, 16 + dy, IRON[3] + (255,))
    cx, cy = 49, 16
    for k in range(8):  # spikes
        ang = k * math.pi / 4
        for t in range(8, 14):
            w = (14 - t) * (0.42 if k % 2 == 0 else 0.2)
            for o in range(-3, 4):
                if abs(o) <= w:
                    a.put(round(cx + math.cos(ang) * t - math.sin(ang) * o), round(cy + math.sin(ang) * t + math.cos(ang) * o),
                          IRON[4 if ang > math.pi else 3] + (255,))
    a.ball(cx, cy, 9.3, IRON)
    for x, y in ((46, 14), (47, 15), (48, 15), (49, 16), (50, 17), (51, 17), (52, 18), (49, 15), (50, 14), (51, 13), (48, 17), (47, 18), (46, 19)):
        a.put(x, y, (255, 96, 52, 255) if 47 <= x <= 51 else (186, 38, 36, 255))
    a.save("flail")


def runeblade():
    a = Art()
    a.ball(4, 16, 2.6, GOLD)
    grip(a, 6, 15)
    a.rod(18, 61, lambda x: 4 if x < 52 else max(0, 4 - (x - 51) * 0.45), STEEL)
    for x in range(18, 56):  # fuller
        a.put(x, 16, STEEL[1] + (255,))
    for x in range(22, 50, 7):  # runes
        for dx, dy in ((0, -2), (0, -1), (0, 0), (0, 1), (0, 2), (1, -1), (2, 0), (1, 1)):
            a.put(x + dx, 16 + dy, (72, 226, 255, 255) if dx else (30, 146, 224, 255))
    for y in range(8, 25):  # guard, swept toward the blade
        x = 15 + (abs(y - 16) // 4)
        for dx in range(3):
            a.put(x + dx, y, shade(GOLD, 0.85 - (y - 8) / 22))
    a.ball(16, 16, 2.6, [(20, 88, 170), (40, 160, 230), (170, 244, 255)])
    a.save("runeblade")


def alembic():
    a = Art()
    a.rod(3, 8, 3, LEATHER)       # cork
    a.rod(8, 11, 4, GOLD)         # lip
    a.rod(11, 27, 2.6, GOLD)      # brass neck, where the hand goes
    for x in (15, 20):
        for y in range(13, 20):
            a.put(x, y, GOLD[0] + (255,))
    a.rod(27, 32, lambda x: 3 + (x - 27), GOLD)
    a.ball(45, 16, 13.4, BREW)
    for y in range(H):            # glass rim over the brew
        for x in range(32, W):
            d = math.hypot(x - 45, y - 16)
            if 11.9 < d <= 13.4:
                a.put(x, y, (150, 214, 204, 255) if y < 14 else (70, 132, 128, 255))
    for x, y in ((38, 8), (39, 7), (40, 7), (37, 9), (37, 10), (36, 11), (41, 6)):
        a.put(x, y, (240, 255, 248, 255))
    for x, y in ((48, 19), (43, 13), (51, 12), (45, 23), (40, 18)):  # bubbles
        a.put(x, y, (214, 255, 160, 255))
        a.put(x + 1, y, (120, 214, 110, 255))
    a.save("alembic")


flail()
runeblade()
alembic()

#!/usr/bin/env python3
"""Ultimate icons for the Phase 3 jobs, which borrowed the Shadowblade and
Berserker bursts until now. Same pipeline as tools/gen_dx_assets.py: drawn at
16px art scale, dark outline, upscaled x3 into assets/generated/.

  ult_paladin.png      Aegis of Dawn: a gold-rimmed shield in a burst of dawn light
  ult_pyromancer.png   Meteor: a burning rock with its trail
  ult_priest.png       Sanctuary: a holy ring around a cross of light

Run from the repo root:  python3 tools/gen_job_icons.py   (needs Pillow)
"""
import math
import os

from PIL import Image

GEN = os.path.join(os.path.dirname(__file__), "..", "assets", "generated")
S = 3
N = 16
OUTLINE = (24, 20, 34, 255)


def new():
    return Image.new("RGBA", (N, N), (0, 0, 0, 0))


def outline(img):
    """A 1px dark outline around every opaque pixel (4-neighbour), like the other DX icons' edges."""
    src = img.load()
    out = img.copy()
    px = out.load()
    for y in range(N):
        for x in range(N):
            if src[x, y][3]:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < N and 0 <= ny < N and src[nx, ny][3] and src[nx, ny] != OUTLINE:
                    px[x, y] = OUTLINE
                    break
    return out


def save(img, name):
    img.resize((N * S, N * S), Image.NEAREST).save(os.path.join(GEN, name))


def rays(px, color, length=7.6, count=8):
    for y in range(N):
        for x in range(N):
            dx, dy = x - 7.5, y - 7.5
            r, a = math.hypot(dx, dy), math.atan2(dy, dx)
            if 4.5 < r < length and max(0.0, math.cos(a * count / 2)) ** 6 > 0.5:
                px[x, y] = color


# ---------------------------------------------------------------- Aegis of Dawn
img = new()
px = img.load()
rays(px, (255, 214, 120, 255))
gold, gold_hi, face, face_hi, sun = (214, 160, 52, 255), (255, 222, 120, 255), (90, 140, 214, 255), (150, 196, 255, 255), (255, 250, 220, 255)
for y in range(3, 14):  # kite shield: straight top, tapering to a point
    half = 4 if y < 9 else max(0, 4 - (y - 8))
    for x in range(8 - half - 1, 8 + half + 1):
        if 0 <= x < N:
            edge = x in (8 - half - 1, 8 + half) or y == 3 or (y >= 9 and x in (8 - half - 1, 8 + half))
            px[x, y] = gold if edge else face
for x in range(4, 12):
    px[x, 3] = gold_hi
for y in range(4, 12):  # a cross of light on the face
    px[7, y] = px[8, y] = sun
for x in range(5, 11):
    px[x, 6] = sun
px[5, 4] = px[6, 4] = face_hi
save(outline(img), "ult_paladin.png")

# ---------------------------------------------------------------- Meteor
img = new()
px = img.load()
trail = [(255, 236, 140, 255), (255, 168, 60, 255), (226, 84, 36, 255), (150, 40, 30, 255)]
for y in range(N):  # a fiery trail from the top-left, widening and hotter toward the rock
    for x in range(N):
        t = (x + y) / 2.0  # position along the diagonal
        d = abs(x - y)  # distance from it
        if 1 <= t <= 8.5 and d <= (1 if t > 3 else 0):
            px[x, y] = trail[3 - min(3, int((t - 1) / 2))] if d == 0 else trail[min(3, 4 - int(t / 2.5))]
rock, rock_hi, rock_dk, glow = (120, 72, 52, 255), (176, 112, 76, 255), (72, 40, 34, 255), (255, 140, 50, 255)
for y in range(N):
    for x in range(N):
        r = math.hypot(x - 10.5, y - 10.5)
        if r < 4.3:
            px[x, y] = rock_dk if (x - 10.5) + (y - 10.5) > 2.5 else rock
            if r < 4.3 and (x - 10.5) + (y - 10.5) < -2.2:
                px[x, y] = glow
for x, y in ((9, 9), (11, 10), (10, 12)):  # cracks of fire
    px[x, y] = trail[1]
px[9, 8] = rock_hi
save(outline(img), "ult_pyromancer.png")

# ---------------------------------------------------------------- Sanctuary
img = new()
px = img.load()
ring, ring_hi, holy, holy_hi = (214, 170, 60, 255), (255, 226, 130, 255), (255, 248, 210, 255), (255, 255, 255, 255)
for y in range(N):
    for x in range(N):
        r = math.hypot(x - 7.5, y - 7.5)
        if 5.2 < r < 7.0:
            px[x, y] = ring_hi if y < 7 else ring
for y in range(3, 13):  # the cross
    px[7, y] = px[8, y] = holy
for x in range(4, 12):
    px[x, 6] = px[x, 7] = holy
for x, y in ((7, 6), (8, 6), (7, 7), (8, 7)):
    px[x, y] = holy_hi
save(outline(img), "ult_priest.png")

print("wrote ult_paladin, ult_pyromancer, ult_priest")

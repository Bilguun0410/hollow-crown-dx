#!/usr/bin/env python3
"""Builds the helmeted hero bodies: one per Class plus one per hidden Archetype.

    python3 tools/gen_class_bodies.py [body ...]      (needs Pillow; run from anywhere)

Every body reuses the shared animation frames of the hero sheets, so all of them move alike
and the weapon anchors in cosmetics.json fit them all:

  1. the bald body is rebuilt from the ten hair-style sheets (see align_hero_sheets.py);
  2. each pixel is assigned to a region (chest, arm, glove, thigh, greave,
     boot) and repainted in that region's material, keeping the original shading;
  3. cloth (robe, tasset, tabard, cape) is drawn from the pose's own outline;
  4. helmets and pauldrons are small 3D shapes, rendered at the facing of each frame, then
     cut to a five-tone ramp with a dark outline so they read as pixel art.

Writes assets/characters/bodies/<id>/<clip>.png in the hero sheets' layout, and bust.png:
the armour without helmet or cape for three portrait faces (idle, attack, hurt), drawn by
the game over the player's own face and hair.
"""
import json
import math
import os
import sys
from collections import deque
from concurrent.futures import ProcessPoolExecutor

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from align_hero_sheets import HERO, REF, crown, frame, load, split  # noqa: E402

OUT = os.path.join(HERO, "..", "bodies")
INK = (18, 15, 26)
BELT = 81          # the belt line is at this row in every standing frame
BUST = [("idle", "down", 0), ("attack", "down", 0), ("hurt", "down", 0)]

# ------------------------------------------------------------------ materials

def ramp(hexes):
    return [tuple(int(h[i:i + 2], 16) for i in (0, 2, 4)) for h in hexes.split()]


# five tones, dark to light, hue-shifted (cool shadows, warm lights)
M = {
    "steel":   ramp("2b3040 4d566c 7b879c acb7c6 e6edf2"),
    "gold":    ramp("4a2a1c 8a5426 c98a34 efc05a fff0a8"),
    "blue":    ramp("151d44 22357a 3156ae 4f82d8 8fbcf4"),
    "mail":    ramp("1e222e 343b4b 505a6c 6f7b8d 97a3b2"),
    "leather": ramp("23161a 412a26 654434 8b6345 b48a60"),
    "iron":    ramp("232028 403b46 665e68 91878c c4bab8"),
    "red":     ramp("380f20 6b1a2b a62c34 d8513f f58c5c"),
    "cream":   ramp("4d3f4a 8c7a78 c4b4a0 e8dcc2 fffbea"),
    "violet":  ramp("1c1338 37246a 573a9c 8058c8 b592ec"),
    "night":   ramp("0e0c1a 1a182e 2a2746 3f3b62 5d5885"),
    "white":   ramp("4b5273 8790b0 bcc6dc e4eaf4 ffffff"),
    "teal":    ramp("0c2c38 13505a 1f807f 3fb5a4 90e6cc"),
    "black":   ramp("0b0a10 17151f 292532 433d4c 6d6574"),
    "blood":   ramp("26060f 4c0c18 7e1720 b52a28 e85a3c"),
    "jade":    ramp("0c2430 124650 1c7468 3aa883 8be0aa"),
    "scale":   ramp("111c3c 1c3a68 2a6496 4a98c0 98d8e6"),
    "indigo":  ramp("14143c 262a6c 3f48a0 646ed0 a0a8f4"),
    "bone":    ramp("3c3038 75655c b3a184 dfd2ac fbf6dc"),
    "moss":    ramp("0c1816 182c24 284638 41664e 6a9070"),
    "vermil":  ramp("40101c 7c1c24 c0352c e8603c ffa070"),
    "brown":   ramp("1e1414 382420 58392c 7c543c a87c58"),
    "green":   ramp("10281c 1e4c28 38803a 68b84c b8ec80"),
}
GLOW = {  # flat, never shaded
    "g_blue": (150, 226, 255), "g_red": (255, 84, 58), "g_violet": (226, 160, 255), "g_green": (150, 255, 130),
    "g_gold": (255, 232, 130), "g_cyan": (120, 250, 255), "slit": (16, 13, 22), "g_lens": (190, 255, 150),
}

# ------------------------------------------------------------------ 3D shapes
# Local space, in pixels: x to the hero's left (screen right when facing us), y up, z forward.

def ell(c, r, m, paint=None):
    cx, cy, cz = c
    rx, ry, rz = r
    k = min(r)

    def d(x, y, z):
        return (math.sqrt(((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 + ((z - cz) / rz) ** 2) - 1) * k
    return d, m, paint


def box(c, h, rnd, m, paint=None):
    cx, cy, cz = c
    hx, hy, hz = h

    def d(x, y, z):
        qx, qy, qz = abs(x - cx) - hx + rnd, abs(y - cy) - hy + rnd, abs(z - cz) - hz + rnd
        o = math.sqrt(max(qx, 0) ** 2 + max(qy, 0) ** 2 + max(qz, 0) ** 2)
        return o + min(max(qx, qy, qz), 0) - rnd
    return d, m, paint


def cone(a, b, ra, rb, m, paint=None):
    """A rounded limb from a to b, radius ra to rb: horns, spikes, plumes, beaks."""
    ax, ay, az = a
    bx, by, bz = b[0] - ax, b[1] - ay, b[2] - az
    n = bx * bx + by * by + bz * bz

    def d(x, y, z):
        px, py, pz = x - ax, y - ay, z - az
        t = max(0.0, min(1.0, (px * bx + py * by + pz * bz) / n))
        return math.sqrt((px - t * bx) ** 2 + (py - t * by) ** 2 + (pz - t * bz) ** 2) - (ra + (rb - ra) * t)
    return d, m, paint


def cyl(y0, y1, r0, r1, m, c=(0, 0), sz=1.0, paint=None):
    """Upright tube, radius r0 at y0 to r1 at y1; sz squashes it front to back."""
    cx, cz = c

    def d(x, y, z):
        t = max(0.0, min(1.0, (y - y0) / (y1 - y0)))
        q = math.hypot(x - cx, (z - cz) / sz) - (r0 + (r1 - r0) * t)
        e = max(y0 - y, y - y1)
        return max(q * min(1, sz) * 0.9, e) if q <= 0 or e <= 0 else math.hypot(q * min(1, sz) * 0.9, e)
    return d, m, paint


def both(fn, *a, **k):
    """The same limb on both sides of the head."""
    points = 2 if fn is cone else 1  # leading arguments that are positions
    m = [(-v[0], v[1], v[2]) if i < points else v for i, v in enumerate(a)]
    return [fn(*a, **k), fn(*m, **k)]


LIGHT = (-0.48, 0.70, 0.53)


def render(shapes, yaw, roll=0.0, pitch=10.0, half=30):
    """{(dx, dy): rgb} around the shape's origin, outline included."""
    cy, sy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    cp, sp = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))
    cr, sr = math.cos(math.radians(roll)), math.sin(math.radians(roll))

    def local(u, v, w):  # screen (right, up, toward us) -> local
        u, v = u * cr - v * sr, u * sr + v * cr
        v, w = v * cp + w * sp, -v * sp + w * cp
        return u * cy - w * sy, v, u * sy + w * cy

    def dist(u, v, w):
        x, y, z = local(u, v, w)
        best = 1e9
        who = None
        for s in shapes:
            q = s[0](x, y, z)
            if q < best:
                best, who = q, s
        return best, who, (x, y, z)

    hit = {}
    for py in range(-half, half):
        for px in range(-half, half):
            u, v, w = px + 0.5, -py - 0.5, 34.0
            who = None
            for _ in range(48):
                q, who, at = dist(u, v, w)
                if q < 0.12:
                    break
                w -= max(q * 0.85, 0.15)
                if w < -34:
                    who = None
                    break
            else:
                who = None
            if not who:
                continue
            e = 0.35
            q0 = dist(u, v, w)[0]
            nx, ny, nz = dist(u + e, v, w)[0] - q0, dist(u, v + e, w)[0] - q0, dist(u, v, w + e)[0] - q0
            ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1
            lit = (nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2]) / ln
            mat = (who[2](*at) if who[2] else None) or who[1]
            hit[px, py] = (mat, lit, w)
    out = {}
    for (px, py), (mat, lit, w) in hit.items():
        if mat in GLOW:
            out[px, py] = GLOW[mat]
            continue
        tone = 0 if lit < -0.35 else 1 if lit < 0.12 else 2 if lit < 0.58 else 3 if lit < 0.90 else 4
        # a step down to something nearer darkens this side: creases between plates
        for n in ((px + 1, py), (px - 1, py), (px, py + 1), (px, py - 1)):
            if n in hit and hit[n][2] - w > 2.6:
                tone = max(0, tone - 2)
                break
        out[px, py] = M[mat][tone]
    for (px, py) in list(hit):
        for n in ((px + 1, py), (px - 1, py), (px, py + 1), (px, py - 1)):
            if n not in hit:
                out[n] = INK
    return out


# ------------------------------------------------------------------ helmets
# The skull is about 11 wide, 13 high and 11 deep around the origin; the chin is at y -13.

def slit(y0, y1, w, eye=None, ex=(3, 6), base=None):
    """A visor opening across the front, with optional glowing eyes."""
    def paint(x, y, z):
        if z > 0 and y0 <= y <= y1 and abs(x) <= w:
            return eye if eye and ex[0] <= abs(x) <= ex[1] else "slit"
        return base(x, y, z) if base else None
    return paint


def helm_tank():
    def cross(x, y, z):
        if z > 2 and (abs(x) < 1.5 or abs(y - 0.5) < 3.4 and abs(abs(y - 0.5) - 2.9) < 0.9):
            return "gold"
        if z > 4 and y < -5 and abs(x) > 3 and int(abs(x)) % 3 == 0 and int(-y) % 3 == 0:
            return "slit"
    return [cyl(-14, 8, 12.2, 12.6, "steel", sz=1.0, paint=slit(-0.8, 1.8, 10, "g_blue", (3.5, 6.5), cross)),
            ell((0, 7, 0), (12.8, 6.8, 12.8), "steel", lambda x, y, z: "gold" if abs(x) < 1.5 else None),
            cyl(6.2, 8.4, 13.6, 13.6, "gold"), cyl(-15, -12.6, 13.4, 13.4, "gold")]


def helm_fighter():
    def face(x, y, z):
        if z > 3 and (-1 <= y <= 2.2 and abs(x) < 8.5 or abs(x) < 1.7 and y < 2):
            return "g_gold" if 3 <= abs(x) <= 6 and y > -0.4 else "slit"
        if z > 2 and 2.2 < y < 4.6:
            return "gold"
    plume = [cone((0, 11 + 3 * math.sin(i / 7 * math.pi), 9 - i * 3.0), (0, 13 + 5 * math.sin((i + 1) / 7 * math.pi) - i * 1.1, 6 - i * 3.1),
                  2.6, 2.8, "red") for i in range(7)]
    return [ell((0, 0, 0), (12.4, 14.4, 12.8), "iron", face), box((0, -9, 3), (9, 5, 8.5), 4, "iron", face),
            cone((0, 12, 8), (0, 13, -8), 1.6, 1.6, "gold")] + plume + both(ell, (11.6, 0.5, 0), (2.2, 4, 4), "gold")


def helm_caster():
    def mask(x, y, z):
        if z > 2 and -3.6 <= y <= -0.4 and 2 <= abs(x) <= 7.4 and y > -3.9 + abs(x) * 0.2:
            return "g_violet"
        if z > 3 and abs(x) < 0.9 and y < -2:
            return "gold"
    return [ell((0, -2, 0.5), (11.2, 12.5, 11.4), "night", mask), ell((0, -3, -4), (12.6, 12.5, 11), "violet"),
            cyl(3.6, 5.8, 18.5, 17, "violet", paint=lambda x, y, z: "gold" if math.hypot(x, z) > 16.8 else None),
            cyl(5.4, 14, 12, 7.4, "violet", paint=lambda x, y, z: "gold" if y < 8 else "g_violet" if z > 3 and abs(x) < 1.8 and 8.6 < y < 12 else None),
            cone((0, 13, 0), (2.5, 20, -4), 7, 4, "violet"), cone((2.5, 20, -4), (7, 23, -9), 4, 1.2, "violet")]


def helm_support():
    def face(x, y, z):
        if z > 3 and -1.4 <= y <= 0.8 and 2.4 <= abs(x) <= 7:
            return "g_gold"
        if z > 3 and (abs(x) < 1.0 and y < 9 or 2.6 < y < 4.6):
            return "gold"
        if z < -1 and y < 0:
            return "teal"
    wings = []
    for i in range(3):
        wings += both(cone, (11.5, 1 + i * 2.4, -1), (17.5 - i * 0.8, 8 + i * 4.2, -8 - i), 2.3, 0.9, "white" if i % 2 else "cream")
    return [ell((0, 0, 0), (12.2, 14.2, 12.6), "white", face), box((0, -9.5, 2.5), (8.5, 4.5, 8.2), 4, "white", face),
            ell((0, 9.5, 11), (2.4, 2.8, 2), "teal"), cyl(-15, -12.5, 12.4, 11.6, "gold")] + wings \
        + both(ell, (12, 0, 0), (2, 3.6, 3.6), "gold")


def helm_cursed():
    def face(x, y, z):
        if z > 3 and 2.2 <= abs(x) <= 8 and -1.6 + abs(x) * 0.42 <= y <= 1.2 + abs(x) * 0.42:
            return "g_red"
        if z > 5 and y < -4 and abs(x) < 7 and int(x + 40) % 3 == 0:
            return "slit"
        if z > 3 and abs(x) < 1.1:
            return "blood"
    horns = both(cone, (10, 5, 0), (18, 8, 1), 3.4, 2.7, "bone") + both(cone, (18, 8, 1), (20, 19, 4), 2.7, 0.7, "bone")
    return [ell((0, 0, 0), (13, 14.6, 13), "black", face), box((0, -9, 3), (9.6, 6, 9), 4, "black", face),
            cone((0, 13, 6), (0, 19, -2), 1.8, 0.6, "black"), cyl(-15.5, -12.5, 14, 13, "blood")] + horns


def helm_dragoon():
    def face(x, y, z):
        if z > 1 and 3.4 <= abs(x) <= 9 and -1.0 + abs(x) * 0.22 <= y <= 1.6 + abs(x) * 0.22:
            return "g_gold"
        if z > 6 and -8.2 < y < -6.8:
            return "slit"
    fins = []
    for i in range(3):
        fins += both(cone, (9.5, 8 - i * 5, -2), (13 + i, 14 - i * 8, -15 + i), 2.6, 0.7, "gold" if i == 0 else "scale")
    return [ell((0, 0, 0), (12, 14, 12.6), "scale", face), cone((0, -3, 6), (0, -7, 17), 7, 3.2, "scale", face),
            cone((0, 10, 9), (0, 15, -13), 2.2, 1, "gold"), box((0, -11, 3), (7, 2.6, 9), 2, "gold")] + fins


def helm_magic():
    def face(x, y, z):
        if z > 3 and -1.0 <= y <= 0.8 and abs(x) <= 8.6:
            return "g_cyan"
        if z > 3 and abs(x) < 0.9 and y > 0.8:
            return "g_cyan"
        if z > 4 and abs(abs(x) + y * 0.8 + 1) < 0.8 and y < -3:
            return "indigo"
    fin = [cone((0, 10 - i * 0.4, 8 - i * 4.4), (0, 21 - i * 1.6, -3 - i * 4.2), 2.4, 0.7, "scale") for i in range(4)]
    return [ell((0, 0, 0), (12, 14.2, 12.8), "steel", face), cone((0, -8, 4), (0, -11.5, 9), 7, 3.4, "steel", face),
            ell((0, 2, -3), (12.8, 13.4, 11), "indigo")] + fin + both(cone, (11.6, 1, 1), (14.4, 9, -7), 2.2, 0.7, "steel")


def helm_necro():
    def skull(x, y, z):
        if z > 2 and ((abs(x) - 4.6) / 3.1) ** 2 + ((y + 0.4) / 3.3) ** 2 < 1:
            return "g_green" if ((abs(x) - 4.6) / 1.5) ** 2 + ((y + 0.4) / 1.6) ** 2 < 1 else "slit"
        if z > 5 and abs(x) < 1.3 and -6 < y < -3:
            return "slit"
        if z > 4 and -11.5 < y < -8 and (int(x + 40) % 3 == 0 or -9.9 < y < -9.1):
            return "slit"
    hood = [ell((0, 0.5, -3.4), (14, 15.4, 12), "moss"), cone((0, 11, -4), (0, 13, -13), 6.4, 2, "moss"),
            cyl(-17, -11, 14.4, 12.6, "moss", c=(0, -2))]
    return [ell((0, 1.5, 1.4), (11.4, 12, 11.8), "bone", skull), box((0, -8, 4.6), (7, 4.6, 7.4), 3, "bone", skull)] + hood \
        + [cone((i * 4.5, 12 - abs(i), 5), (i * 6.6, 20 - abs(i) * 2.6, 3), 1.7, 0.6, "bone") for i in (-2, -1, 0, 1, 2)]


def helm_onmyoji():
    def fox(x, y, z):
        if z > 3 and 2.4 <= abs(x) <= 7.4 and -0.9 + abs(x) * 0.34 <= y - -2 <= 1.1 + abs(x) * 0.34:
            return "slit"
        if z > 3 and 5 <= abs(x) <= 9 and (abs(y + 5) < 0.7 or abs(y + 7.4) < 0.7):
            return "vermil"
        if z > 3 and math.hypot(x, y - 6) < 2.2:
            return "vermil"
        if z > 13 and abs(x) < 1.6:
            return "slit"
    ears = both(cone, (7, 8, 5), (10.4, 17, 5), 3.4, 0.8, "white", lambda x, y, z: "vermil" if z > 6.2 and y > 9 else None)
    return [ell((0, -1, 0.6), (11.6, 13, 11.8), "white", fox), cone((0, -5, 7), (0, -7, 14.5), 5, 2, "white", fox),
            ell((0, 1, -2.4), (12.4, 13.6, 11.4), "black"), cyl(6, 9, 11.4, 10.4, "vermil", c=(0, -2)),
            box((0, 15, -5), (5.4, 9, 6), 4, "black")] + ears


def helm_alchemy():
    def lens(x, y, z):
        r = math.hypot(abs(x) - 5, y - 0.4)
        if z > 3 and r < 3.9:
            return "g_lens" if r < 2.5 else "gold"
    return [ell((0, -1, 0), (11.8, 13, 12), "leather", lens), cone((0, -4, 8), (0, -10, 21), 4.8, 1.2, "bone"),
            cyl(5.4, 7.6, 18, 17.4, "brown"), cyl(7, 17, 11.4, 10, "brown", paint=lambda x, y, z: "green" if y < 10 else None),
            cyl(-15, -12, 12.6, 11.4, "brown"), ell((0, -4, 8), (5.6, 5.2, 2.6), "gold")]


def pad(m, trim, size=1.0, spikes=0):
    """One pauldron: a dome with a trimmed lower edge."""
    s = [ell((0, 0, 0), (6.4 * size, 5.6 * size, 6.4 * size), m, lambda x, y, z: trim if y < -2.6 * size else None)]
    for i in range(spikes):
        s.append(cone((0, 3 * size, 3 - i * 5), (1.5, 11 * size, 4 - i * 6), 2, 0.6, "bone"))
    return s


BODIES = {
    # chest, arm, glove, thigh, greave, boot, belt
    "tank": dict(helm=helm_tank, parts=("steel", "steel", "blue", "mail", "steel", "steel", "gold"),
                 pad=("steel", "gold", 1.25), tabard=("blue", "gold"), tasset=("steel", 90)),
    "fighter": dict(helm=helm_fighter, parts=("iron", "iron", "leather", "red", "iron", "leather", "gold"),
                    pad=("iron", "gold", 0.95), tasset=("red", 91), sash="red"),
    "caster": dict(helm=helm_caster, parts=("violet", "night", "gold", "violet", "night", "night", "gold"),
                   robe=("violet", "gold", 108), tabard=("night", "gold")),
    "support": dict(helm=helm_support, parts=("white", "white", "gold", "cream", "white", "gold", "gold"),
                    pad=("white", "gold", 0.9), robe=("white", "teal", 104), tabard=("teal", "gold")),
    "cursed-tank": dict(helm=helm_cursed, parts=("black", "black", "black", "black", "black", "black", "blood"),
                        pad=("black", "blood", 1.4, 2), cape=("blood", 106, True), tasset=("black", 92)),
    "dragoon": dict(helm=helm_dragoon, parts=("scale", "scale", "gold", "mail", "scale", "gold", "gold"),
                    pad=("scale", "gold", 1.05, 1), cape=("jade", 98, False), tasset=("scale", 89)),
    "magic-knight": dict(helm=helm_magic, parts=("steel", "steel", "indigo", "indigo", "steel", "steel", "scale"),
                         pad=("steel", "indigo", 1.0), cape=("indigo", 101, False), tabard=("indigo", "scale")),
    "necromancer": dict(helm=helm_necro, parts=("moss", "bone", "night", "moss", "night", "night", "bone"),
                        pad=("bone", "moss", 0.85), robe=("moss", "night", 109, True), tabard=("night", "bone")),
    "onmyoji": dict(helm=helm_onmyoji, parts=("white", "vermil", "white", "vermil", "vermil", "black", "vermil"),
                    robe=("vermil", "white", 107), sleeves="white", tabard=("white", "vermil")),
    "alchemy": dict(helm=helm_alchemy, parts=("brown", "leather", "green", "leather", "brown", "black", "green"),
                    robe=("brown", "green", 101), bandolier="green"),
}

# ------------------------------------------------------------------ poses

FACE_YAW = {"down": 0, "right": 90, "left": -90, "up": 180}
# frames whose head doesn't point along the facing
YAW = {("attack", "down", 1): 25, ("attack", "down", 2): 72, ("attack", "down", 3): 50}
# the death clip: head centre x, y, yaw, roll (clockwise)
DIE = [(61, 48, 55, -16), (88, 69, 80, 48), (99, 78, 80, 34), (105, 103, 85, 78)]
NAVY, SKIN, NONE = 1, 2, 0


def lum(q):
    return q[0] * 0.299 + q[1] * 0.587 + q[2] * 0.114


def kind(q):
    if not q or q[3] == 0:
        return NONE
    return SKIN if q[0] > q[2] + 18 and lum(q) > 45 else NAVY


def head_at(clip, row, f, hair):
    if clip == "die":
        return DIE[f]
    l, r, top = crown(hair[REF])
    yaw = YAW.get((clip, row, f), FACE_YAW[row])
    lean = {"left": -7, "right": 7}.get(row, 0) if clip in ("run", "attack") else 0
    if row in ("down", "up"):
        return (l + r) / 2 + 0.5, top + (13 if row == "down" else 18), yaw, lean
    return (l + 11.5 if row == "left" else r - 10.5), top + 14, yaw, lean


def geodesic(cells, seeds):
    """Steps from the seeds, walking only over `cells`."""
    dist = {s: 0 for s in seeds}
    q = deque(seeds)
    while q:
        x, y = q.popleft()
        for n in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if n in cells and n not in dist:
                dist[n] = dist[x, y] + 1
                q.append(n)
    return dist


def regions(body, clip, hx, hy, hands):
    """{xy: part index} for the body below the head (parts as listed in BODIES)."""
    k = {p: kind(q) for p, q in body.items()}
    solid = {p for p, v in k.items() if v}
    left = set(solid)  # drop specks of hair outline that float beside the head
    while left:
        blob = set(geodesic(left, [next(iter(left))]))
        left -= blob
        if len(blob) < 40:
            solid -= blob
    head = {p for p in solid if ((p[0] - hx) / 14) ** 2 + ((p[1] - hy) / 14.5) ** 2 < 1}
    part = {}
    # arms: skin outside the head, gloved around the hands
    arms = {p for p in solid - head if k[p] == SKIN}
    for p in arms:
        part[p] = 2 if any(math.hypot(p[0] - gx, p[1] - gy) < 6 for gx, gy in hands) else 1
    navy = {p for p in solid - head if k[p] == NAVY}
    if clip == "die":
        # no upright belt line: legs are the end farthest from the head
        g = geodesic(navy | arms, [min(navy, key=lambda p: (p[0] - hx) ** 2 + (p[1] - hy) ** 2)])
        for p in navy:
            t = g.get(p, 0)
            part[p] = 0 if t < 36 else 3 if t < 50 else 4 if t < 62 else 5
        return part, head
    legs = {p for p in navy if p[1] > BELT}
    g = geodesic(legs, [p for p in legs if p[1] == BELT + 1])
    for p in navy:
        if p[1] <= BELT:
            part[p] = 6 if p[1] >= BELT - 2 else 0
        else:
            t = g.get(p, 30)
            part[p] = 3 if t < 13 else 4 if t < 25 else 5
    return part, head


def shade(q, is_skin):
    v = lum(q)
    if v < 27:
        return None  # an outline or a deep fold
    steps = (92, 128, 160, 192) if is_skin else (37, 46, 54, 61)
    return sum(v >= s for s in steps)


def torso(body, part):
    """Shoulder line and torso extents from the chest pixels."""
    rows = {}
    for (x, y), v in part.items():
        if v == 0:
            rows.setdefault(y, []).append(x)
    ys = sorted(rows)
    wide = max(max(r) - min(r) for r in rows.values())
    top = next(y for y in ys if max(rows[y]) - min(rows[y]) >= wide * 0.6)
    # the waist: the widest unbroken run of cloth just above the belt (arms are cut off by their outlines)
    best = []
    for y in range(BELT - 6, BELT + 1):
        run = []
        for x in range(150):
            if part.get((x, y)) in (0, 6) and lum(body[x, y]) > 30:
                run.append(x)
                if len(run) > len(best):
                    best = list(run)
            else:
                run = []
    mid = (best[0] + best[-1]) / 2
    half = max(7, min(11, (best[-1] - best[0]) / 2 + 1))
    wl, wr = round(mid - half), round(mid + half)
    sh = [y for y in ys if top <= y <= top + 5]
    return top, wl, wr, min(min(rows[y]) for y in sh), max(max(rows[y]) for y in sh)


def cloth(px, y, x0, x1, mat, trim, hem, sway=0, ragged=False):
    """One row of hanging cloth with folds, outlined at both ends."""
    if x1 - x0 < 2:
        return
    for x in range(x0, x1 + 1):
        if ragged and y > hem - 5 and (x * 7 + 3) % 5 >= (hem - y) + 1:
            continue
        t = (x - x0) / max(1, x1 - x0)
        fold = math.sin((x + sway * (y - 70) / 30) * 0.95 + (y - 80) * 0.05)
        tone = 3 if t < 0.3 else 2 if t < 0.7 else 1
        tone += 1 if fold > 0.75 and t < 0.6 else -1 if fold < -0.55 else 0
        c = M[mat][max(0, min(4, tone))]
        if trim and y in (hem - 1, hem - 2):
            c = M[trim][max(1, min(4, tone))]
        if x in (x0, x1) or y == hem:
            c = INK
        px[x, y] = c + (255,)


def dress(spec, clip, row, f, body, hair, helm_px, pad_px, hands, bust=False):
    fw, fh = 151, 118
    out = Image.new("RGBA", (fw, fh))
    px = out.load()
    hx, hy, yaw, _ = head_at(clip, row, f, hair)
    part, _head = regions(body, clip, hx, hy, hands)
    mats = spec["parts"]
    dying = clip == "die"
    side = row in ("left", "right") and not dying
    fwd = -1 if row == "left" else 1
    sway = [0, 2, 0, -2][f % 4]
    if not dying:
        top, tl, tr, sl, sr = torso(body, part)
        cx = (tl + tr) / 2

    def cape_rows(front):
        mat, hem, ragged = spec["cape"]
        run = clip == "run"
        for y in range(top + 1, hem + 1):
            t = (y - top) / (hem - top)
            if side:
                back = cx - fwd * (3 + t * (20 if run else 7) + (sway * t * 0.8))
                near = cx - fwd * (t * (9 if run else 1))
                a, b = sorted((round(back), round(near)))
            else:
                w = 10 + t * 6.5
                a, b = round(cx - w + sway * t * 0.6), round(cx + w + sway * t * 0.6)
            cloth(px, y, a, b, mat, None if ragged else "gold", hem, sway, ragged)

    if spec.get("cape") and not dying and not bust and row != "up":
        cape_rows(False)
    # ---- the body itself
    for p, i in part.items():
        s = shade(body[p], kind(body[p]) == SKIN)
        c = INK if s is None else M[mats[i]][s]
        px[p] = c + (255,)
    if not dying:
        # plate details: the breastplate's lower rim and knee caps
        for (x, y), i in part.items():
            if i == 0 and y == BELT - 8 and shade(body[x, y], False) is not None and "pad" in spec:
                px[x, y] = M[mats[0]][0] + (255,)
        legs = {}
        for (x, y), i in part.items():
            if i in (3, 4, 5) and lum(body[x, y]) > 30:
                legs.setdefault(y, []).append(x)
        if spec.get("robe"):
            mat, trim, hem, *rag = spec["robe"]
            lo, hi = round(tl), round(tr)
            for y in range(BELT + 1, hem + 1):
                xs = legs.get(y, [round(cx)])
                grow = (y - BELT) * 0.16
                a, b = min(min(xs) - 1, round(tl - grow)), max(max(xs) + 1, round(tr + grow))
                # cloth can't jump sideways between rows
                a, b = max(lo - 1, min(lo + 1, a)), min(hi + 1, max(hi - 1, b))
                lo, hi = a, b
                cloth(px, y, a, b, mat, trim, hem, sway, bool(rag))
            for p, i in part.items():  # arms swing in front of the robe
                if i in (1, 2) and p[1] > BELT:
                    s = shade(body[p], True)
                    px[p] = (INK if s is None else M[mats[i]][s]) + (255,)
        if spec.get("tasset"):
            mat, hem = spec["tasset"]
            for y in range(BELT + 1, hem + 1):
                g = (y - BELT) * 0.3
                cloth(px, y, round(tl - g), round(tr + g), mat, None, hem, 0)
            for p, i in part.items():
                if i in (1, 2) and p[1] > BELT:
                    s = shade(body[p], True)
                    px[p] = (INK if s is None else M[mats[i]][s]) + (255,)
        arm = {p for p, i in part.items() if i in (1, 2)}
        if spec.get("tabard") and (row == "down" or row == "up" and not spec.get("cape")):
            mat, trim = spec["tabard"]
            hem = 97 if not spec.get("robe") else spec["robe"][2] - 5
            for y in range(top + 4, hem + 1):
                for x in range(round(cx) - 5, round(cx) + 6):
                    if (x, y) in arm or BELT - 2 <= y <= BELT:
                        continue
                    e = abs(x - round(cx))
                    tone = 3 if x < cx - 1 else 2 if x < cx + 3 else 1
                    c = M[trim][tone] if e == 4 or y == hem - 1 else INK if e == 5 or y == hem else M[mat][tone]
                    if row == "down" and top + 9 <= y <= top + 14 and e + abs(y - top - 11.5) < 3:
                        c = M[trim][4]
                    px[x, y] = c + (255,)
        if spec.get("sash") and not side:
            for y in range(top + 2, BELT - 2):
                c0 = round(sl + 5 + (y - top) * (tr - sl - 6) / (BELT - top))
                for x in range(c0, c0 + 5):
                    if part.get((x, y)) == 0:
                        px[x, y] = (INK if x in (c0, c0 + 4) else M[spec["sash"]][3 if x == c0 + 1 else 2]) + (255,)
        if spec.get("bandolier"):
            for y in range(top + 2, BELT - 2):
                c0 = round(sl + 6 + (y - top) * (tr - sl - 8) / (BELT - top))
                for x in range(c0, c0 + 4):
                    if part.get((x, y)) == 0:
                        vial = y % 5 < 3 and x in (c0 + 1, c0 + 2)
                        px[x, y] = (M[spec["bandolier"]][4 if y % 5 == 0 else 3] if vial else M["leather"][1]) + (255,)
        if spec.get("cape") and row == "up" and not bust:
            cape_rows(True)

    def stamp(img, x, y):
        ox, oy = int(math.floor(x)), int(math.floor(y))
        for (dx, dy), c in img.items():
            if 0 <= ox + dx < fw and 0 <= oy + dy < fh:
                px[ox + dx, oy + dy] = c + (255,)

    if spec.get("pad") and not dying:
        n = spec["pad"][2]
        y = top + 3
        if side:
            stamp(pad_px[row], cx - fwd * 1, y + 1)
        elif not (clip == "attack" and row == "down" and f == 2):
            stamp(pad_px["l"], sl + 3 * n, y)
            stamp(pad_px["r"], sr - 3 * n + 1, y)
        else:
            stamp(pad_px["right"], cx, y + 1)
    if not bust:
        stamp(helm_px, hx, hy)
    return out


def build(job):
    name, only = job
    spec = BODIES[name]
    meta = json.load(open(os.path.join(HERO, "cosmetics.json")))
    fw, fh = meta["frame"]
    helm = spec["helm"]()
    helms, pads = {}, {}
    if spec.get("pad"):
        shapes = pad(*spec["pad"])
        flip = pad(*spec["pad"])
        pads = {"l": render(mirror(flip), 0, half=18), "r": render(shapes, 0, half=18), "left": render(shapes, -90, half=18),
                "right": render(shapes, 90, half=18)}
    os.makedirs(os.path.join(OUT, name), exist_ok=True)
    bust = Image.new("RGBA", (fw * len(BUST), fh))
    for clip, info in meta["clips"].items():
        if only and clip not in only:
            continue
        n = info["framesPerDir"]
        sheets = {s: load(s, clip) for s in meta["styles"]}
        out = Image.new("RGBA", (fw * n, fh * len(info["rows"])))
        for r, row in enumerate(info["rows"]):
            for f in range(n):
                body, hair = split({s: frame(im, r, f, fw, fh) for s, im in sheets.items()}, fw, fh)
                h = meta["hands"][clip][r * n + f] if clip != "die" else []
                hands = [(h[i] + fw / 2 - 0.5, h[i + 1] + fh - 0.5) for i in range(0, len(h), 2)]
                _, _, yaw, roll = head_at(clip, row, f, hair)
                if (yaw, roll) not in helms:
                    helms[yaw, roll] = render(helm, yaw, roll)
                out.paste(dress(spec, clip, row, f, body, hair, helms[yaw, roll], pads, hands), (f * fw, r * fh))
                if (clip, row, f) in BUST:
                    bust.paste(dress(spec, clip, row, f, body, hair, None, pads, hands, bust=True), (BUST.index((clip, row, f)) * fw, 0))
        out.save(os.path.join(OUT, name, clip + ".png"), optimize=True)
    if not only:
        bust.save(os.path.join(OUT, name, "bust.png"), optimize=True)
    return name


def mirror(shapes):
    def m(s):
        return (lambda x, y, z, d=s[0]: d(-x, y, z)), s[1], ((lambda x, y, z, p=s[2]: p(-x, y, z)) if s[2] else None)
    return [m(s) for s in shapes]


def main():
    names = sys.argv[1:] or list(BODIES)
    with ProcessPoolExecutor(max(1, min(len(names), (os.cpu_count() or 2) - 1))) as pool:
        for n in pool.map(build, [(n, None) for n in names]):
            print(n, "done", flush=True)


if __name__ == "__main__":
    main()

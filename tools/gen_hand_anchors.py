#!/usr/bin/env python3
"""Finds the hero's hands in every frame of the hero sheets and writes them to
assets/characters/hero/cosmetics.json as "hands", so held weapons and shields
follow the arms instead of sitting at one fixed offset per facing.

The hair styles share one body, so the hands come from one style's sheets. Arms
are bare (short sleeves): each arm is a blob of skin-coloured pixels below the
neck, and the hand is the end of the blob farthest from the shoulder. In side
views the near arm is the lit (brighter) one.

  "hands": { "<clip>": [[mainX, mainY, offX, offY], ...] }   one entry per sheet frame

Coordinates are pixels relative to the feet point the game draws the frame at
(frame bottom-centre), so x is right of the feet and y is negative (above them).
"main" is the weapon hand: screen-right facing down, screen-left facing up, the
near (front) arm in side views. "off" is the other hand.

Run from the repo root after changing the sheets:  python3 tools/gen_hand_anchors.py
"""
import json
import math
import os
import re

from PIL import Image

HERO = os.path.join(os.path.dirname(__file__), "..", "assets", "characters", "hero")
STYLE = "slick_short"  # the least hair over the shoulders
META = os.path.join(HERO, "cosmetics.json")

# Fallbacks (the old fixed offsets) when an arm can't be found, e.g. behind the body.
DEFAULT = {"down": (13, -30, -13, -30), "up": (-13, -30, 13, -30), "left": (-9, -30, 6, -30), "right": (9, -30, -6, -30)}


def is_skin(p, ref):
    r, g, b, a = p
    return a == 255 and r > g > b and r - b > 45 and r > 110 and abs(r - ref[0]) < 70 and abs(g - ref[1]) < 70


def blobs(img, ref, top):
    w, h = img.size
    px = img.load()
    seen = set()
    out = []
    for y in range(top, h):
        for x in range(w):
            if (x, y) in seen or not is_skin(px[x, y], ref):
                continue
            stack, pts = [(x, y)], []
            seen.add((x, y))
            while stack:
                cx, cy = stack.pop()
                pts.append((cx, cy))
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        n = (cx + dx, cy + dy)
                        if top <= n[1] < h and 0 <= n[0] < w and n not in seen and is_skin(px[n], ref):
                            seen.add(n)
                            stack.append(n)
            if len(pts) >= 6:
                out.append(pts)
    return out


def hand_of(pts):
    """The blob's end farthest from its top (the shoulder), averaged over its last pixels."""
    sy = min(p[1] for p in pts)
    sx = sum(p[0] for p in pts if p[1] <= sy + 1) / max(1, sum(1 for p in pts if p[1] <= sy + 1))
    d = [math.hypot(p[0] - sx, p[1] - sy) for p in pts]
    far = max(d)
    tip = [p for p, dd in zip(pts, d) if dd >= far - 2.5]
    return sum(p[0] for p in tip) / len(tip), sum(p[1] for p in tip) / len(tip)


def main():
    meta = json.load(open(META))
    fw, fh = meta["frame"]
    ref = meta["skinRef"]
    neck = 62  # rows above this are the head and neck
    hands = {}
    stats = []
    for clip, c in meta["clips"].items():
        sheet = Image.open(os.path.join(HERO, STYLE, clip + ".png")).convert("RGBA")
        cols = sheet.width // fw
        n = cols * (sheet.height // fh)
        per = c["framesPerDir"]
        out = []
        for i in range(n):
            facing = c["rows"][min(i // per, len(c["rows"]) - 1)]
            f = sheet.crop(((i % cols) * fw, (i // cols) * fh, (i % cols) * fw + fw, (i // cols) * fh + fh))
            px = f.load()
            arms = blobs(f, ref, neck)
            big = [a for a in arms if len(a) >= 20]  # smaller blobs are neck and shoulder slivers
            arms = sorted(big or arms, key=len, reverse=True)[:2]
            found = [hand_of(a) for a in arms]
            # the near arm is lit, the far one shaded: brightness tells them apart in side views
            light = [sum(sum(px[p][:3]) for p in a) / len(a) for a in arms]
            dm = DEFAULT[facing]
            # frame pixel -> offset from the feet point (frame bottom-centre)
            rel = [(round(x + 0.5 - fw / 2, 1), round(y + 0.5 - fh, 1)) for x, y in found]
            main_h = off_h = None
            if clip == "die" or not rel:
                pass
            elif facing in ("down", "up"):
                rel_sorted = sorted(rel)
                right, left = rel_sorted[-1], rel_sorted[0]
                if len(rel) >= 2:
                    main_h, off_h = (right, left) if facing == "down" else (left, right)
                else:  # one arm hidden: keep the one we see on its own side
                    only = rel[0]
                    if (only[0] > 0) == (facing == "down"):
                        main_h = only
                    else:
                        off_h = only
            else:
                order = sorted(range(len(rel)), key=lambda k: -light[k])
                main_h = rel[order[0]]
                if len(order) > 1:
                    off_h = rel[order[1]]
            main_h = main_h or (dm[0], dm[1])
            off_h = off_h or (dm[2], dm[3])
            if facing in ("left", "right") and clip != "die":
                # When the near arm swings back the blade would cross the body: keep the weapon
                # hand on the facing side and the off hand behind it.
                side = 1 if facing == "right" else -1
                if main_h[0] * side < 3:
                    main_h = (3 * side, main_h[1])
                if off_h[0] * side > -3:
                    off_h = (-3 * side, off_h[1])
            out.append([main_h[0], main_h[1], off_h[0], off_h[1]])
            stats.append(len(found))
        hands[clip] = out
    meta["hands"] = hands
    text = json.dumps(meta, indent=1)
    # one line per frame: [mainX, mainY, offX, offY]
    text = re.sub(r"\[\s+(-?[\d.]+),\s+(-?[\d.]+),\s+(-?[\d.]+),\s+(-?[\d.]+)\s+\]", r"[\1, \2, \3, \4]", text)
    with open(META, "w") as fp:
        fp.write(text + "\n")
    print(f"wrote hands for {len(hands)} clips, {len(stats)} frames; frames with 2+ arms found: {sum(1 for s in stats if s >= 2)}")


if __name__ == "__main__":
    main()

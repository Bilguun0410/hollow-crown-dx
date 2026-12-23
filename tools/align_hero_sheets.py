#!/usr/bin/env python3
"""Seats the hair on the head and steadies the body in the hero sheets, in place.

The exported sheets stamp each hair style onto one shared body, but the stamp
landed at a different spot in each clip (up to 12 px off the head facing up), and
some walk/idle frames sit several pixels to one side. This tool:

  1. rebuilds the bald body of every frame by comparing the ten styles, which
     splits each frame into a body and a hair layer (dyeable pixels + outline);
  2. moves each hair layer so it has the same offset from the skull in every clip
     (SEAT below; "slick_short" hugs the skull and is the reference);
  3. slides whole frames of the looping clips so the head keeps one x per row.

"down" hair is already seated, and "die" has its own art per frame: both are left
alone. Running it twice changes nothing. Afterwards refresh the weapon anchors:

    python3 tools/align_hero_sheets.py && python3 tools/gen_hand_anchors.py
"""
import json
import os
import sys
from collections import Counter
from concurrent.futures import ProcessPoolExecutor

from PIL import Image

HERO = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "characters", "hero")
REF = "slick_short"
HAIR = 254             # alpha of dyeable hair pixels
SCALP = (40, 40, 40, HAIR)  # dark hair, for skull that no style's sheet shows
OUTLINE = (20, 18, 32, 255)
CLIPS = ["walk", "run", "idle", "attack", "skill", "hurt"]
STEADY = ["walk", "run", "idle"]  # looping clips whose frames share one head x
ROWS = ["down", "left", "right", "up"]

# How far each style's hair starts from REF's hair (left edge, top edge of the crown),
# in pixels. Chosen by eye to cover the skull evenly. "right" mirrors "left".
SEAT = {
    "left": {"spiky": (-4, -4), "long_wavy": (-2, 0), "ponytail": (-2, -3),
             "side_braid": (-2, 2), "bob": (-2, 0), "curly": (-2, -1),
             "twin_tails": (-2, -1), "wolf_cut": (-2, -2), "top_knot": (-1, -3)},
    "up": {"spiky": (-2, -1), "long_wavy": (-3, 5), "ponytail": (-1, 0),
             "side_braid": (-1, 0), "bob": (-3, 0), "curly": (-6, 6),
             "twin_tails": (-9, 0), "wolf_cut": (-3, 1), "top_knot": (1, 0)},
}


# The idle sheet's side-view head is a little larger: extra (forward, down) there.
IDLE_SIDE = {"long_wavy": (1, -2), "bob": (1, -2), "curly": (1, -2), "twin_tails": (1, -2), "wolf_cut": (1, -2),
             "ponytail": (1, -1), "side_braid": (1, -1), "top_knot": (0, -1)}


def load(style, clip):
    return Image.open(os.path.join(HERO, style, clip + ".png")).convert("RGBA")


def frame(img, r, f, fw, fh):
    return img.crop((f * fw, r * fh, (f + 1) * fw, (r + 1) * fh))


def split(frames, fw, fh):
    """{style: frame} -> (bald body {xy: rgba or None if never seen}, {style: hair {xy: rgba}})."""
    px = {s: im.load() for s, im in frames.items()}
    body, hair = {}, {s: {} for s in frames}
    for y in range(fh):
        for x in range(fw):
            v = {s: p[x, y] for s, p in px.items()}
            seen = [q for q in v.values() if q[3] != HAIR]
            if not seen:
                b = None
            elif sum(1 for q in seen if q[3] == 0):
                b = (0, 0, 0, 0)  # one style shows background here, so the rest is hair outline
            else:
                b = Counter(seen).most_common(1)[0][0]
            body[x, y] = b
            for s, q in v.items():
                if q[3] == HAIR or (q[3] and q != b):
                    hair[s][x, y] = q
    return body, hair


def match(a, b, reach=20):
    """The (dx, dy) that best lays hair `a` over hair `b`."""
    a = [(x, y, v[0]) for (x, y), v in a.items() if v[3] == HAIR]
    b = {k: v[0] for k, v in b.items() if v[3] == HAIR}

    def score(pts, dx, dy):
        sc = 0
        for x, y, v in pts:
            w = b.get((x + dx, y + dy))
            if w is not None:
                sc += 1 - abs(v - w) / 128
        return sc

    # a quarter of the pixels shortlists the shifts, all of them pick the winner
    some = a[::4]
    shifts = [(dx, dy) for dy in range(-14, 15) for dx in range(-reach, reach + 1)]
    shifts.sort(key=lambda d: -score(some, *d))
    return max(shifts[:12], key=lambda d: score(a, *d))


def compose(body, hair, dx, dy, slide, fw, fh):
    out = Image.new("RGBA", (fw, fh))
    p = out.load()
    for (x, y), q in body.items():
        if 0 <= x + slide < fw:
            p[x + slide, y] = SCALP if q is None else q
    for (x, y), q in hair.items():
        if 0 <= x + dx + slide < fw and 0 <= y + dy < fh:
            p[x + dx + slide, y + dy] = q
    # skull the hair no longer covers: close the outline where it meets the background
    bare = [(x + slide, y) for (x, y), q in body.items() if q is None and (x - dx, y - dy) not in hair]
    edge = [(x, y) for x, y in bare if any(p[x + i, y + j][3] == 0 for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
    for k in edge:
        p[k] = OUTLINE
    return out


def crown(hair):
    """Left edge, right edge and top of the hair around the skull (long tails don't count)."""
    pts = [k for k, v in hair.items() if v[3] == HAIR]
    top = min(y for _, y in pts)
    xs = [x for x, y in pts if y < top + 18]
    return min(xs), max(xs), top


def align(clip, meta, walk):
    """Fixes one clip's sheets. `walk`: row -> hair layers of the walk sheet's first frame."""
    fw, fh = meta["frame"]
    styles = meta["styles"]
    moved = []
    info = meta["clips"][clip]
    sheets = {s: load(s, clip) for s in styles}
    out = {s: im.copy() for s, im in sheets.items()}
    for r, row in enumerate(ROWS):
        cells, heads = [], []
        for f in range(info["framesPerDir"]):
            frames = {s: frame(im, r, f, fw, fh) for s, im in sheets.items()}
            body, hair = split(frames, fw, fh)
            cells.append((frames, body, hair))
            l, rt, _ = crown(hair[REF])
            heads.append((l + rt) / 2)
        home = 75 if row in ("down", "up") else sorted(heads)[(len(heads) - 1) // 2]
        if row == "right":  # mirror of the left row, whose median can fall on another frame
            home = sorted(heads)[len(heads) // 2]
        for f, (frames, body, hair) in enumerate(cells):
            slide = round(home - heads[f]) if clip in STEADY else 0
            ref = match(walk[row][REF], hair[REF]) if row != "down" else (0, 0)
            for s in styles:
                dx = dy = 0
                if row != "down" and s != REF:
                    want = seat(s, row, walk[row])
                    at = match(walk[row][s], hair[s])
                    if clip == "idle" and row != "up":
                        fwd, down = IDLE_SIDE.get(s, (0, 0))
                        want = want[0] + (fwd if row == "right" else -fwd), want[1] + down
                    dx, dy = want[0] - (at[0] - ref[0]), want[1] - (at[1] - ref[1])
                if not (dx or dy or slide):
                    continue
                moved.append((clip, row, f, s, dx, dy, slide))
                if dx or dy:
                    cell = compose(body, hair[s], dx, dy, slide, fw, fh)
                else:
                    cell = Image.new("RGBA", (fw, fh))
                    cell.paste(frames[s], (slide, 0))
                out[s].paste(cell, (f * fw, r * fh))
    for s in styles:
        if out[s].tobytes() != sheets[s].tobytes():
            out[s].save(os.path.join(HERO, s, clip + ".png"), optimize=True)
    return moved


def main():
    meta = json.load(open(os.path.join(HERO, "cosmetics.json")))
    fw, fh = meta["frame"]
    sheets = {s: load(s, "walk") for s in meta["styles"]}
    walk = {row: split({s: frame(im, r, 0, fw, fh) for s, im in sheets.items()}, fw, fh)[1] for r, row in enumerate(ROWS)}
    with ProcessPoolExecutor(min(len(CLIPS), os.cpu_count() or 1)) as pool:
        moved = [m for ms in pool.map(align, CLIPS, [meta] * len(CLIPS), [walk] * len(CLIPS)) for m in ms]
    if "-v" in sys.argv:
        for m in moved:
            print(*m)
    print("frames changed:", len(moved))


def seat(style, row, hair):
    """How far to move `style` in the walk template so it sits at SEAT."""
    a, b = crown(hair[style]), crown(hair[REF])
    if row == "right":
        x, y = SEAT["left"][style]
        return (b[1] - x) - a[1], b[2] + y - a[2]
    x, y = SEAT[row][style]
    return b[0] + x - a[0], b[2] + y - a[2]


if __name__ == "__main__":
    main()

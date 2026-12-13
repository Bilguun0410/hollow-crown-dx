#!/usr/bin/env python3
"""Rebuilds Shadowblade's in-game sprites from the source art.

The source frames (assets/sprites/character.png and assets/anims/*.png) are
painted at a larger size than they appear in game and were drawn at 0.75x with
nearest-neighbour sampling, which drops every fourth row and column of pixels
and makes the hero shimmer as he moves. This script does the resampling once,
offline, at the exact on-screen size, then cleans the result up as pixel art:

  * high-quality downscale, hard alpha edge, stray-pixel removal
  * a colour grade from art/color_palette.png: the coat reads as midnight navy
  * one shared palette for every sheet, so all poses use the same colours
  * a 1 px dark outline, so the dark coat reads against grass and stone
  * frames anchored on a common foot line and torso centre (no jitter)

and writes, into assets/characters/shadowblade/ (all drawn at scale 1):

  walk.png    48x84 frames, 5 per facing, rows down / left / right / up
  run.png     80x84 frames, 4 per facing (side view from the run keys)
  idle.png    48x84 frames, 2 per facing (breathing)
  attack.png  the slash pose (single image, faces right)
  die.png     the fallen pose (single image)

Run from the repo root:  python3 tools/build_shadowblade.py   (needs Pillow)
"""
import os
from collections import deque

from PIL import Image, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SRC = os.path.join(ROOT, "assets")
OUT = os.path.join(ROOT, "assets", "characters", "shadowblade")

FW, FH = 48, 84        # output frame size (walk, idle)
RUN_FW = 80            # run frames are wider: long strides and a trailing coat
FOOT = FH - 2          # row of the lowest body pixel (outline sits below it)
SHEET_SCALE = 0.75     # the in-game scale the old sheet was drawn at
OUTLINE = (14, 11, 20, 255)
PALETTE_SIZE = 48
FACINGS = ["down", "left", "right", "up"]


# ------------------------------------------------------------------ pixel helpers

def opaque_bbox(im):
    return im.getchannel("A").point(lambda a: 255 if a >= 128 else 0).getbbox()


def drop_islands(im, min_px=12):
    """Clears small detached specks (slicing leftovers, label fragments)."""
    w, h = im.size
    px = im.load()
    seen = [[False] * w for _ in range(h)]
    comps = []
    for y in range(h):
        for x in range(w):
            if seen[y][x] or px[x, y][3] < 128:
                continue
            q, comp = deque([(x, y)]), []
            seen[y][x] = True
            while q:
                cx, cy = q.popleft()
                comp.append((cx, cy))
                for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1),
                               (cx + 1, cy + 1), (cx - 1, cy - 1), (cx + 1, cy - 1), (cx - 1, cy + 1)):
                    if 0 <= nx < w and 0 <= ny < h and not seen[ny][nx] and px[nx, ny][3] >= 128:
                        seen[ny][nx] = True
                        q.append((nx, ny))
            comps.append(comp)
    if not comps:
        return im
    biggest = max(len(c) for c in comps)
    for comp in comps:
        if len(comp) < max(min_px, biggest * 0.01):
            for x, y in comp:
                px[x, y] = (0, 0, 0, 0)
    return im


def harden(im):
    """Binary alpha: pixel art has no half-transparent edges."""
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            px[x, y] = (r, g, b, 255) if a >= 128 else (0, 0, 0, 0)
    return im


def resample(im, scale):
    """Area-correct downscale (Pillow premultiplies alpha), then a light sharpen."""
    w, h = max(1, round(im.width * scale)), max(1, round(im.height * scale))
    small = im.resize((w, h), Image.LANCZOS)
    rgb = small.convert("RGB").filter(ImageFilter.UnsharpMask(radius=0.6, percent=60, threshold=2))
    out = rgb.convert("RGBA")
    out.putalpha(small.getchannel("A"))
    return grade(harden(out))


# Colour ramp for the near-greys (coat, armour, hair), taken from art/color_palette.png:
# the coat reads as midnight navy instead of flat black, and the darks open up a little.
RAMP = [(0, (12, 11, 18)), (34, (30, 32, 44)), (62, (44, 49, 66)), (110, (98, 102, 122)),
        (175, (170, 170, 182)), (255, (236, 236, 242))]


def ramp(l):
    for (l0, c0), (l1, c1) in zip(RAMP, RAMP[1:]):
        if l <= l1:
            t = (l - l0) / (l1 - l0)
            return tuple(c0[i] + (c1[i] - c0[i]) * t for i in range(3))
    return RAMP[-1][1]


def grade(im):
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            if not a:
                continue
            l = 0.299 * r + 0.587 * g + 0.114 * b
            sat = (max(r, g, b) - min(r, g, b)) / 255
            l2 = 255 * (l / 255) ** 0.82  # lift the shadows
            warm = r > b + 18  # skin, leather and buckles keep their hue
            glow = b > r + 30 and l > 100  # the blade's blue slash arc
            k = 0.0 if warm or glow else max(0.0, 1 - sat / 0.2)
            tr, tg, tb = ramp(l2)
            lift = l2 - l
            px[x, y] = (round(min(255, r + lift + (tr - r - lift) * k * 0.75)),
                        round(min(255, g + lift + (tg - g - lift) * k * 0.75)),
                        round(min(255, b + lift + (tb - b - lift) * k * 0.75)), 255)
    return im


def outline(im):
    src = im.load()
    out = im.copy()
    dst = out.load()
    for y in range(im.height):
        for x in range(im.width):
            if src[x, y][3]:
                continue
            for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if 0 <= nx < im.width and 0 <= ny < im.height and src[nx, ny][3]:
                    dst[x, y] = OUTLINE
                    break
    return out


def shift_upper(im, split, dy):
    """Moves everything above row `split` down by dy (breathing)."""
    out = Image.new("RGBA", im.size)
    out.alpha_composite(im.crop((0, split, im.width, im.height)), (0, split))
    out.alpha_composite(im.crop((0, 0, im.width, split)), (0, dy))
    return out


# ------------------------------------------------------------------ framing

def torso_cx(im, top_frac=0.45):
    """Horizontal centre of the head and torso: steadier than the bbox when legs swing."""
    bb = opaque_bbox(im)
    if not bb:
        return im.width / 2
    x0, y0, x1, y1 = bb
    y_end = y0 + int((y1 - y0) * top_frac)
    a = im.getchannel("A").load()
    xs = [x for y in range(y0, y_end) for x in range(x0, x1) if a[x, y] >= 128]
    return sum(xs) / len(xs) if xs else (x0 + x1) / 2


def place(fig, lift=0, cx=None, fw=FW):
    """Puts a figure on an fw x FH frame, feet on FOOT, torso centred."""
    frame = Image.new("RGBA", (fw, FH))
    bb = opaque_bbox(fig)
    if not bb:
        return frame
    fig = fig.crop(bb)
    if cx is None:
        cx = torso_cx(fig)
    x = round(fw / 2 - cx)
    y = FOOT + 1 - fig.height - lift
    frame.paste(fig, (x, y), fig)
    return frame


def drop_ground_shadow(im, band=6):
    """The anims frames have a cast shadow painted under the feet; the game draws its own.

    The shadow is a thin strip along the bottom, so any bottom-band column with
    nothing directly above the band is shadow, while boots continue upward."""
    px = im.load()
    bb = opaque_bbox(im)
    if not bb:
        return im
    top = bb[3] - band
    for x in range(im.width):
        if px[x, top - 1][3] < 128:
            for y in range(top, bb[3]):
                px[x, y] = (0, 0, 0, 0)
    return drop_islands(im)


def load(path):
    return drop_ground_shadow(drop_islands(Image.open(os.path.join(SRC, path)).convert("RGBA")))


def sheet_frame(sheet, i, fw=56, fh=106):
    cols = sheet.width // fw
    return sheet.crop(((i % cols) * fw, (i // cols) * fh, (i % cols) * fw + fw, (i // cols) * fh + fh))


# ------------------------------------------------------------------ build

def build():
    os.makedirs(OUT, exist_ok=True)
    src_sheet = Image.open(os.path.join(SRC, "sprites", "character.png")).convert("RGBA")

    # Walk: the authored sheet is already aligned frame to frame, so it is
    # scaled as whole frames (keeping its placement) rather than re-centred.
    walk = {}
    for fi, facing in enumerate(FACINGS):
        frames = []
        for i in range(5):
            f = drop_islands(sheet_frame(src_sheet, fi * 5 + i))
            s = resample(f, SHEET_SCALE)
            fr = Image.new("RGBA", (FW, FH))
            bb = opaque_bbox(s)
            fr.alpha_composite(s, ((FW - s.width) // 2, FOOT + 1 - bb[3] if bb else 0))
            frames.append(fr)
        walk[facing] = frames
    walk_h = opaque_bbox(walk["right"][0])
    fig_h = walk_h[3] - walk_h[1]  # target figure height for the other sources

    # The anims frames share one source scale: match their standing idle to the walk stance.
    idle_src = load("anims/idle_0.png")
    ib = opaque_bbox(idle_src)
    anim_scale = fig_h / (ib[3] - ib[1]) * 1.04  # crouched runs read small at an exact match

    # Run (side, faces right): stride, passing (lifted), stride, passing (lifted).
    def side(path, lift=0):
        im = load(path)
        bb = opaque_bbox(im)
        return place(resample(im.crop(bb), anim_scale), lift, fw=RUN_FW)

    run_right = [side("anims/run_1.png"), side("anims/walk_0.png", 2), side("anims/run_0.png"), side("anims/walk_2.png", 2)]
    run = {
        "right": run_right,
        "left": [f.transpose(Image.FLIP_LEFT_RIGHT) for f in run_right],
        # No front/back run art: the walk steps, quicker, with a bounce on the passing frames.
        "down": [_widen(walk["down"][i] if i % 2 else _lift(walk["down"][i], 2)) for i in (1, 2, 3, 4)],
        "up": [_widen(walk["up"][i] if i % 2 else _lift(walk["up"][i], 2)) for i in (1, 2, 3, 4)],
    }

    # Idle: stance frame, and the same with the upper body settled by 1 px.
    idle = {}
    for facing in FACINGS:
        base = walk[facing][0]
        bb = opaque_bbox(base)
        waist = bb[1] + int((bb[3] - bb[1]) * 0.55)
        idle[facing] = [base, shift_upper(base, waist, 1)]

    # Single poses keep their own canvas so the existing origins still apply.
    def pose(path, scale):
        im = Image.open(os.path.join(SRC, path)).convert("RGBA")
        im = drop_islands(im)
        s = resample(im, scale)
        canvas = Image.new("RGBA", (s.width + 2, s.height + 2))
        canvas.alpha_composite(s, (1, 1))
        return canvas

    poses = {"attack": pose("anims/attack.png", SHEET_SCALE), "die": pose("anims/die.png", SHEET_SCALE)}

    # One palette for the body sheets, then outline. The attack pose has its own,
    # so the blue slash arc keeps colours the body never uses.
    all_frames = [f for d in (walk, run, idle) for fs in d.values() for f in fs] + [poses["die"]]
    palette = build_palette(all_frames)

    def finish(im, pal=palette):
        return outline(quantize(im, pal))

    def write_sheet(name, anim, n):
        fw = anim["down"][0].width
        out = Image.new("RGBA", (fw * n, FH * len(FACINGS)))
        for r, facing in enumerate(FACINGS):
            for c, f in enumerate(anim[facing]):
                out.alpha_composite(finish(f), (c * fw, r * FH))
        out.save(os.path.join(OUT, name + ".png"))

    write_sheet("walk", walk, 5)
    write_sheet("run", run, 4)
    write_sheet("idle", idle, 2)
    finish(poses["die"]).save(os.path.join(OUT, "die.png"))
    finish(poses["attack"], build_palette([poses["attack"]])).save(os.path.join(OUT, "attack.png"))
    print("wrote", ", ".join(n + ".png" for n in ("walk", "run", "idle", "attack", "die")), "to", os.path.relpath(OUT, ROOT))


def _widen(frame, fw=RUN_FW):
    out = Image.new("RGBA", (fw, frame.height))
    out.alpha_composite(frame, ((fw - frame.width) // 2, 0))
    return out


def _lift(frame, dy):
    out = Image.new("RGBA", frame.size)
    out.alpha_composite(frame.crop((0, dy, frame.width, frame.height)), (0, 0))
    return out


def build_palette(frames):
    """Median-cut palette from the opaque pixels of every frame."""
    pixels = [p[:3] for f in frames for p in f.convert("RGBA").getdata() if p[3]]
    strip = Image.new("RGB", (len(pixels), 1))
    strip.putdata(pixels)
    return strip.quantize(colors=PALETTE_SIZE, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)


def quantize(im, palette):
    q = im.convert("RGB").quantize(palette=palette, dither=Image.Dither.NONE).convert("RGBA")
    q.putalpha(im.getchannel("A"))
    return harden(q)


if __name__ == "__main__":
    build()

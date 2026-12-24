#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Draws the built-in screensaver GIF, a turning mirror ball: gen_disco_gif.py OUT.gif  (needs numpy and Pillow).

It loops without a seam because everything repeats every 60 degrees: each row of mirrors has a multiple of six of them,
their small tilts repeat with that, and so do the spots of light around the ball. The colours come from lamps that stand
still. The background never moves, so it is stored once and each frame holds only what changed."""
import sys
import numpy as np
from PIL import Image, ImageDraw

S, SS, FRAMES, MS = 360, 2, 44, 90            # size, oversampling, frames, time per frame
CX, CY, R = 180.0, 158.0, 104.0
STEP = np.pi / 3
ROWS = 17
COLOURS = 63                                  # and one more: "as in the frame before"

def unit(*v):
    v = np.array(v, np.float32)
    return v / np.linalg.norm(v)

#        where the lamp is            colour                 how small its reflection is
LAMPS = [(unit(-.80, .25, .55), np.array([255, 20, 130]), 5.0),
         (unit(.85, .10, .50), np.array([0, 170, 255]), 5.0),
         (unit(.10, .95, .35), np.array([255, 170, 40]), 6.0),
         (unit(.15, -.90, .40), np.array([130, 40, 255]), 4.0),
         (unit(-.35, .55, .76), np.array([255, 235, 245]) * 1.3, 34.0),
         (unit(.55, -.15, .82), np.array([200, 240, 255]) * 1.3, 46.0),
         (unit(.42, .62, .66), np.array([255, 245, 225]) * 1.3, 60.0)]

def light(n):
    """Colour a mirror facing n shows: the lamps, seen along the reflected line of sight."""
    r = 2 * n[..., 2:3] * n - np.array([0, 0, 1], np.float32)
    c = np.zeros(n.shape[:-1] + (3,), np.float32) + np.array([20, 9, 34])
    hot = np.zeros(n.shape[:-1], np.float32)
    for d, col, k in LAMPS:
        w = np.exp(k * (r @ d - 1))
        c += w[..., None] * col
        if k > 20:
            hot = np.maximum(hot, w)
    return c, hot

def mirrors(n):
    return max(6, int(round(np.cos(n) * 40 / 6)) * 6)

rng = np.random.default_rng(5)
LAT = (np.arange(ROWS) + .5) / ROWS * np.pi - np.pi / 2
COUNT = np.array([mirrors(a) for a in LAT])
TILT = rng.normal(0, .1, (ROWS, 12, 2)).astype(np.float32)

N = S * SS
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
X, Y = (xx + .5) / SS, (yy + .5) / SS
bx, by = (X - CX) / R, (CY - Y) / R
rr = bx * bx + by * by
BALL = rr < 1
bz = np.sqrt(np.clip(1 - rr, 0, 1))
lat = np.arcsin(np.clip(by, -1, 1))
lon = np.arctan2(bx, bz)
row = np.clip(((lat + np.pi / 2) / np.pi * ROWS).astype(int), 0, ROWS - 1)
rowf = (lat + np.pi / 2) / np.pi * ROWS - row

def background():
    d = np.hypot(X - CX, Y - CY)
    g = np.exp(-(np.clip(d - R * .8, 0, None) / 62) ** 1.3)
    side = np.clip((X - CX) / 150, -1, 1)[..., None]
    c = np.array([5, 3, 12]) + g[..., None] * (np.array([46, 10, 58]) + side * np.array([-26, 12, 22]))
    c[(np.abs(X - CX) < .9) & (Y < CY - R)] = (92, 80, 110)      # the wire
    cap = (np.abs(X - CX) < 9) & (Y > CY - R - 7) & (Y < CY - R + 5)
    c[cap] = np.array([120, 105, 140]) * (1 - np.abs(X[cap] - CX)[:, None] / 14)
    return c
BG = background()

SPOTS = [((k * .382 % 1) * STEP, rad, size) for k, (rad, size) in enumerate(
         ((122, 3.4), (152, 5.6), (134, 4.4), (170, 6.8), (143, 3.6), (161, 4.4), (128, 3.0), (176, 4.6)))]

def frame(i):
    turn = STEP * i / FRAMES
    img = BG.copy()
    for a0, rad, size in SPOTS:                     # light thrown on the wall
        for k in range(6):
            a = a0 + k * STEP - STEP * (i // 2 * 2) / FRAMES     # every other frame: the ones between only touch the ball
            x, y = CX + rad * np.cos(a) * 1.02, 180 + rad * np.sin(a)
            col, _ = light(unit(np.cos(a) * .62, -np.sin(a) * .62, .78)[None])
            x0, x1, y0, y1 = [int(max(0, min(N, v * SS))) for v in (x - 9, x + 9, y - 9, y + 9)]
            px, py = X[y0:y1, x0:x1] - x, Y[y0:y1, x0:x1] - y
            u, v = px * np.cos(a) + py * np.sin(a), -px * np.sin(a) + py * np.cos(a)
            m = (np.abs(u) / size) ** 2.6 + (np.abs(v) / (size * .72)) ** 2.6 < 1
            img[y0:y1, x0:x1][m] = np.minimum(img[y0:y1, x0:x1][m] + col[0] * .85, 255)
    cnt = COUNT[row]
    f = (lon + turn) / (2 * np.pi) * cnt
    col = np.floor(f).astype(int)
    cf = f - col
    # each mirror is flat: one direction for all of it, the middle of it plus its own small tilt
    clon = (col + .5) / cnt * 2 * np.pi - turn
    t = TILT[row, np.mod(col, cnt // 6)]
    clat, clon2 = LAT[row] + t[..., 0], clon + t[..., 1]
    n = np.stack([np.cos(clat) * np.sin(clon2), np.sin(clat), np.cos(clat) * np.cos(clon2)], -1).astype(np.float32)
    c, hot = light(n)
    wide = np.cos(lat) * 2 * np.pi / cnt * R        # a mirror's size in pixels, for even gaps
    gap = (np.minimum(cf, 1 - cf) * wide * np.maximum(bz, .25) < .75) | (np.minimum(rowf, 1 - rowf) * np.pi / ROWS * R * np.maximum(np.sqrt(np.clip(1 - by * by, 0, 1)), .3) < .75)
    c = np.where(gap[..., None], c * .22 + np.array([4, 2, 8]), c)
    c *= (.35 + .65 * np.clip(bz * 1.7, 0, 1))[..., None]
    img[BALL] = np.minimum(c[BALL], 255)
    im = Image.fromarray(img.astype(np.uint8))
    d = ImageDraw.Draw(im)
    for r in range(ROWS):                           # a mirror that catches a lamp flares
        k = np.arange(COUNT[r])
        lo = (k + .5) / COUNT[r] * 2 * np.pi - turn
        t = TILT[r, k % (COUNT[r] // 6)]
        nn = np.stack([np.cos(LAT[r] + t[:, 0]) * np.sin(lo + t[:, 1]), np.full(len(k), 0.) + np.sin(LAT[r] + t[:, 0]), np.cos(LAT[r] + t[:, 0]) * np.cos(lo + t[:, 1])], -1).astype(np.float32)
        _, h = light(nn)
        for j in np.nonzero((h > .62) & (np.cos(lo) > .1))[0]:
            s = (h[j] - .62) / .38 * 34 * SS
            x, y = (CX + R * np.cos(LAT[r]) * np.sin(lo[j])) * SS, (CY - R * np.sin(LAT[r])) * SS
            w = max(1.0, s * .085)
            d.polygon([(x - s, y), (x - w, y - w), (x, y - s), (x + w, y - w), (x + s, y), (x + w, y + w), (x, y + s), (x - w, y + w)], fill=(255, 255, 255))
    return im.resize((S, S), Image.BOX)

def main(out):
    fr = [frame(i) for i in range(FRAMES)]
    sheet = Image.new('RGB', (S * 4, S * 3))
    for k in range(12):
        sheet.paste(fr[k * FRAMES // 12], (k % 4 * S, k // 4 * S))
    sheet = np.array(sheet)                         # bright colours are rare but matter: give them more weight
    lit = sheet[sheet.max(-1) > 215]
    few = np.concatenate([sheet.reshape(-1, 3)[::4], np.repeat(lit, 3, 0), np.full((20000, 3), 255, np.uint8)])
    few = few[:len(few) // 1000 * 1000].reshape(-1, 1000, 3)
    pal = Image.fromarray(few).quantize(COLOURS, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    q = [np.array(f.quantize(palette=pal, dither=Image.Dither.NONE)) for f in fr]
    rgb = np.array(pal.getpalette()[:COLOURS * 3], np.int32).reshape(-1, 3)
    im, shown = [], q[0]
    for i, f in enumerate(q):
        if i:                                       # a hardly visible change is not worth a pixel
            same = np.abs(rgb[f] - rgb[shown]).sum(-1) < 24
            shown = np.where(same, shown, f)
            f = np.where(same, COLOURS, f)
        im.append(Image.fromarray(f.astype(np.uint8), 'P'))
        im[-1].putpalette((pal.getpalette() + [0] * 768)[:COLOURS * 3] + [0, 0, 0])
    im[0].save(out, save_all=True, append_images=im[1:], duration=MS, loop=0, disposal=1, transparency=COLOURS, optimize=False)

if __name__ == '__main__':
    main(sys.argv[1])

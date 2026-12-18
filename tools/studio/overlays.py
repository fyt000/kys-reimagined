"""Caption panels and a logical pointer for footage recorded without the OS cursor."""

from functools import lru_cache

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from .graphics import (
    H,
    W,
    center,
    ease,
    new,
    paste,
    resize,
    shadow,
    soft,
    tex,
    text_art,
)
from .lettering import paper


@lru_cache(None)
def caption(txt, highlights=()):
    t = text_art(txt, 48 if len(txt) < 21 else 45, "serif", 635, 2.4, "#fffbef", 1.6, highlights)
    # A narrow, feathered strip of ink keeps the words legible on light snow and busy menus.
    ww = t.width + 235
    hh = 118
    rng = np.random.default_rng(594)
    v = paper(rng, hh, ww, 22)
    y, x = np.mgrid[:hh, :ww]
    u = x / ww
    dy = (y - hh * 0.5) + 1.95 * np.cos(x * 0.017) + 3.4 * np.sin(x * 0.002) + v * 0.82
    edge = np.clip((46 - np.abs(dy)) / 11, 0, 1)
    edge *= np.clip((u + v * 0.004) * 6.8, 0, 1) * np.clip((1 - u + v * 0.005) * 6.8, 0, 1)
    tint = (0.58 + paper(rng, hh, ww, 36) * 0.031 + paper(rng, hh, ww, 2) * 0.018) * edge
    plate = new(ww, hh, (6, 15, 19, 255))
    plate.putalpha(
        Image.fromarray(np.uint8(np.clip(tint * 255, 0, 255))).filter(ImageFilter.GaussianBlur(0.8))
    )
    center(plate, shadow(t, 3, 1, 3, 1.33), ww * 0.5 + 8, hh * 0.5)
    return tex(plate)


@lru_cache(None)
def cursor(held):
    # Small gold-edged ivory pointer, anchored to the original SDL event hotspot.
    a = new(300, 321)
    d = ImageDraw.Draw(a)
    d.polygon(
        [(69, 62), (78, 235), (116, 189), (157, 271), (188, 256), (148, 175), (210, 176)],
        fill="#24190d",
        outline="#231b0e",
        width=9,
    )
    d.polygon(
        [(78, 81), (86, 212), (117, 173), (161, 259), (176, 252), (134, 165), (188, 166)],
        fill="#ffdc80" if held else "#fffae4",
        outline="#efd79a",
        width=5,
    )
    return tex(shadow(resize(a, 53, 57), 2, 1, 1, 0.86))


@lru_cache(None)
def ring(r):
    age = r / 24
    rr = int(37 + 159 * ease(age))
    side = 446
    a = new(side, side)
    d = ImageDraw.Draw(a)
    d.ellipse(
        (223 - rr, 223 - rr, 223 + rr, 223 + rr),
        fill=(255, 218, 85, round(46 * (1 - age))),
        outline=(35, 21, 7, 138),
        width=14,
    )
    d.ellipse((225 - rr, 225 - rr, 221 + rr, 221 + rr), outline="#ffdf87", width=9)
    return tex(resize(a, 112, 112))


def pointer(x, events, src, z, cx, cy, drag=True):
    ev = [v for v in events if v[0] <= src and v[1] in ("m", "u", "d")]
    if not ev:
        return
    btn = [v for v in ev if v[1] != "m"]
    held = bool(btn and btn[-1][1] == "d")

    def screen(a, b):
        return W * 0.5 + (a - cx) * 1.5 * z, H * 0.5 + (b - cy) * 1.5 * z

    vx, vy = screen(*ev[-1][2:])
    for t, kind, a, b in btn[-2:]:
        if 0 <= src - t < 24 and (kind == "d" or drag):
            u = src - t
            paste(x, ring(u), *screen(a, b), 1 - soft(u / 24))
    if held and drag and 3 <= src - btn[-1][0]:
        vx += 17
        vy += 15
    paste(x, cursor(held), vx + 14, vy + 16, 0.98)

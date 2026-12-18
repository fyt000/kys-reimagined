import math
from functools import lru_cache

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from tools.studio.graphics import (
    CREAM,
    GOLD,
    G,
    H,
    W,
    center,
    diamond,
    ease,
    gradient,
    new,
    paste,
    phase,
    resize,
    ruled,
    sat,
    shadow,
    smoothline,
    soft,
    tex,
    text_art,
)
from tools.studio.lettering import nameparts, paper
from tools.studio.projects.promo_0223.captions import shade
from tools.studio.projects.promo_0223.timeline import CREDIT, TAG, B, invitation


@lru_cache(None)
def wordtex(ht):
    parts = nameparts(ht)
    total = parts[-1][1] + parts[-1][0].width
    return [
        (
            tex(shadow(shadow(im, 2, 0, 2, 0.86), 8, 2, 5, 1.11)),
            px + im.width * 0.5 - total * 0.5,
            py + im.height * 0.5 - ht * 0.52,
        )
        for im, px, py in parts
    ]


@lru_cache(None)
def subtext(which):
    items = {
        "intro": (TAG, 31, "serif", 585, 3.7, CREAM),
        "over": (TAG, 40, "serif", 590, 4.0, "#f5dfaf"),
        "vers": ("0.2.23", 32, "serif", 625, 4.8, GOLD),
        "credit": (CREDIT, 38, "serif", 560, 3.0, CREAM),
        "invitation": (invitation, 60, "kai", 630, 6, "#f8dda1"),
    }
    im = text_art(*items[which])
    if which in ("intro", "over", "vers"):
        im = ruled(im, 25, 106 if which != "intro" else 76)
    return tex(shadow(im, 4, 0, 3, 1.25))


def logo(x, age, ht, cx, cy, alpha, pace=1):
    for i, (glyph, xoff, yoff) in enumerate(wordtex(ht)):
        u = age / pace - (i * 5 if i != 5 else 34)
        fade = soft(u / 18)
        if fade == 0:
            continue
        lift = 1 - ease(u / 21)
        sc = 1 + lift * (0.37 if i == 5 else 0.103)
        paste(x, glyph, cx + xoff - lift * 8, cy + yoff + lift * (6 if i % 2 else 13), fade * alpha, sc)


@lru_cache(None)
def glow(r):
    v = np.linspace(-3.6, 3.6, r * 2 + 1)
    ar = np.exp(-(v**2))
    a = np.outer(ar, ar) * 175 + np.outer(ar**0.25, ar**0.25) * 61
    im = new(2 * r + 1, 2 * r + 1, (255, 212, 121, 237))
    im.putalpha(Image.fromarray(np.uint8(a)))
    return tex(im)


def motes(x, t, density=65, alpha=0.65, part=False):
    rng = np.random.default_rng(2379923)
    for i in range(density):
        cx = rng.uniform(-0.10, 1.05) * W + t * rng.uniform(0.04, 0.29) + math.sin(t * 0.014 + i) * 11
        cy = rng.uniform(-0.02, 1.09) * H - t * rng.uniform(0.04, 0.32)
        r = int(rng.choice([3, 4, 5, 5, 7, 8, 9, 10, 14]))
        a = rng.uniform(0.28, 0.87) * (0.5 + 0.5 * math.sin(rng.random() * 6.28 + t * 0.029)) * alpha
        if part:
            a *= max(0, 1.1 - cx / 1150)
        if a > 0.012:
            paste(x, glow(r), cx, cy, a)


@lru_cache(None)
def landscape(footage):
    im = Image.open(footage.directory / "v23/work/game-dev/resource/chess_ui/6.webp").convert("RGB")
    return np.array(im)[:, :, ::-1].copy()


def sampleart(art, scale, cx, cy, w=W, h=H):
    ah, aw = art.shape[:2]
    r = (aw / w) / scale
    mat = np.array([[r, 0, aw * cx - r * w * 0.5], [0, r, ah * cy - r * h * 0.5]], "f")
    return cv2.warpAffine(
        art, mat, (w, h), flags=cv2.INTER_CUBIC | cv2.WARP_INVERSE_MAP, borderMode=cv2.BORDER_REFLECT_101
    )


def card(footage, age=211, still=False):
    t = age / 360
    art = landscape(footage)
    x = sampleart(art, 1.011 + 0.056 * t, 0.5 - t * 0.015, 0.5 - t * 0.007)
    paste(x, shade("exit"), 960, 540)
    motes(x, age, 84, 0.71)
    # Light moves gently across the sky behind the lettering.
    cx = 1178
    logo(x, age - 1, 206, cx, 442, 1, 1.2)
    paste(x, subtext("over"), cx, 240, soft((age - 13) / 35))
    paste(x, subtext("credit"), cx, 628 + (1 - ease((age - 37) / 28)) * 10, soft((age - 37) / 32))
    paste(x, subtext("vers"), cx, 716, soft((age - 44) / 32))
    if not still:
        paste(
            x, subtext("invitation"), cx + 10, 882 + (1 - ease((age - 103) / 32)) * 17, soft((age - 103) / 32)
        )
    return x


def opening(x, n):
    age = n - round(9.64 * B)
    v = phase(n, 9.42 * B, 16 * B, 29, 16)
    if v < 0.001:
        return
    paste(x, shade("intro"), 686, 540, v)
    motes(x, age, 64, 0.62 * v, True)
    cx = 504
    logo(x, age, 139, cx, 486, v)
    paste(x, subtext("intro"), cx, 643, soft((age - 28) / 24) * v)


# Original portrait masters, shown at close to their native size.
masters = [
    (57, "黄药师", "东邪", "a_84", (99, 30, 599, 902)),
    (60, "欧阳锋", "西毒", "a_278", (1673, 284, 2173, 1156)),
    (129, "王重阳", "中神通", "a_193", (1289, 0, 1789, 872)),
    (65, "一灯", "南帝", "a_2", (377, 118, 877, 990)),
    (69, "洪七公", "北丐", "a_138", (1889, 367, 2389, 1239)),
]


@lru_cache(None)
def scroll(footage, i):
    head, name, title, src, box = masters[i]
    ww = 373
    hh = 820
    rng = np.random.default_rng(49121 + i)
    scene = footage.image(src, 44).crop(box).convert("RGB")
    bg = resize(scene, ww, hh).filter(ImageFilter.GaussianBlur(1.8))
    deck = np.float32(bg)
    deck = deck * np.array([0.81, 0.76, 0.75]) + np.array([3, 12, 12])
    img = Image.fromarray(np.uint8(deck.clip(0, 255))).convert("RGBA")
    img.alpha_composite(
        gradient(
            ww,
            hh,
            lambda x, y: (
                0.18 + 0.75 * np.minimum(1, (y / 0.85) ** 1.63) + 0.40 * np.clip((0.46 - y) / 0.38, 0, 1)
            ),
        )
    )
    table = Image.open(footage.directory / "media" / f"{head}.png").convert("RGBA")
    # Use the shipped faces without mirroring, generating or altering their anatomy.
    g = resize(table, 371, 371)
    center(img, shadow(g, 9, 2, 3, 1.22), ww / 2, 385)
    ink = gradient(ww, hh, lambda x, y: np.clip((y - 0.613) * 12.4, 0, 1) ** 1.6 * 0.965, (6, 18, 23))
    img.alpha_composite(ink)
    body = shadow(text_art(name, 57, "kai", 670, 6.7, CREAM), 3, 1, 2, 1.2)
    center(img, body, ww / 2, 628)
    badge = ruled(text_art(title, 32, "serif", 700, 8.2, "#ffdfa2"), 13, 38)
    center(img, shadow(badge, 3, 1, 2, 1.0), ww / 2, 165)
    a = ImageDraw.Draw(img)
    diamond(a, ww // 2, 709, 6, (*G, 182))
    smoothline(a, 67, 709, 103, alpha=145)
    smoothline(a, 202, 709, 103, alpha=145, reverse=True)
    # Dry, irregular borders against the coloured landscapes.
    yy, xx = np.mgrid[:hh, :ww]
    texture = paper(rng, hh, ww, 25)
    ed = paper(rng, hh, ww, 5)
    outer = np.minimum(xx, ww - xx) - 6 - texture * 1.85 + ed * 1.05
    mask = np.clip(outer / 2.1, 0, 1)
    mask *= np.clip((np.minimum(yy, hh - yy) - 23 - 17 * texture - 3 * ed) / 63, 0, 1)
    img.putalpha(Image.fromarray(np.uint8(mask * 255)))
    return tex(img)


@lru_cache(None)
def scrollbg(footage):
    art = sampleart(landscape(footage), 1.47, 0.58, 0.481)
    return (
        (cv2.GaussianBlur(art, (0, 0), 4).astype("f") * 0.38 + np.array([12, 8, 6]))
        .clip(0, 255)
        .astype("uint8")
    )


def portraits(footage, age):
    x = scrollbg(footage).copy()
    for i in [0, 4, 1, 3, 2]:
        t = age - [22, 12, 0, 16, 29][i]
        enter = ease(t / 34)
        after = max(0, t - 28)
        y = (
            520
            + (1 - enter) * (113 if i % 2 else -95)
            + [39, -10, -45, -12, 37][i]
            + (0.054 * after if not i % 2 else -0.039 * after)
        )
        xxx = 960 + 367 * (i - 2)
        if t > 0:
            paste(x, scroll(footage, i), xxx, y, soft(t / 23), 0.994 + 0.019 * sat(t / 252))
    motes(x, age, 68, 0.73)
    return x

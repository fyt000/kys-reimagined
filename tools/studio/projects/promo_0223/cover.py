import math

import numpy as np

from tools.studio.graphics import (
    GOLD,
    H,
    W,
    imgcv,
    paste,
    resize,
    ruled,
    shadow,
    tex,
    text_art,
)
from tools.studio.lettering import paper
from tools.studio.projects.promo_0223.captions import shade
from tools.studio.projects.promo_0223.film import arrival
from tools.studio.projects.promo_0223.timeline import TAG, invitation
from tools.studio.projects.promo_0223.titles import (
    card,
    landscape,
    logo,
    motes,
    sampleart,
)


def scene(footage, n, t, zoom, xf, yf):
    a = footage.image(n, t)
    if (n, t) == ("a_bamboo", 425):
        tiles, _ = arrival(footage)
        a.paste(imgcv(tiles[t - 203]), (1208, 508))
    w = round(1920 * zoom)
    h = round(1080 * zoom)
    b = resize(a, w, h)
    left = round(w * 0.5 - xf)
    upper = round(h * 0.5 - yf)
    return np.array(b.crop((left, upper, left + 1920, upper + 1080)))[:, :, ::-1].copy()


def heading(x, cx, cy, h=175, line=True):
    logo(x, 150, h, cx, cy, 1)
    typ = ruled(text_art(TAG, 38, "serif", 645, 3.95, "#fee9c5"), 27, 86)
    v = ruled(text_art("0.2.23", 32, "serif", 610, 5.35, GOLD), 21, 62)
    if line:
        b = text_art(invitation, 60, "kai", 660, 5, "#fff2cf")
        paste(x, tex(shadow(b, 5, 0, 4, 1.17)), cx + 8, cy + 216)
        paste(x, tex(shadow(v, 4, 0, 2, 0.91)), cx, cy + 324)
    else:
        paste(x, tex(shadow(v, 4, 0, 2, 0.91)), cx, cy + 193)
    paste(x, tex(shadow(typ, 5, 0, 4, 1.1)), cx, cy - 191)
    return x


def designed(footage, kind):
    rng = np.random.default_rng(318)
    xx, yy = np.meshgrid(np.linspace(0, 1, W, dtype="f"), np.linspace(0, 1, H, dtype="f"))
    if kind in ("ink", "card"):
        x = sampleart(landscape(footage), 1.007, 0.498, 0.50)
        paste(x, shade("exit"), W / 2, H / 2, 0.87)
        motes(x, 53, 69, 0.63)
        if kind == "card":
            return card(footage, 210)
        return heading(x, 1168, 484, 222)
    if kind == "hall":
        x = scene(footage, "c_hall", 155, 1.427, 1418, 633)
    if kind == "peach":
        x = scene(footage, "c_petal", 243, 1.29, 1374, 537)
    if kind == "dusk":
        x = scene(footage, "c_autumn", 77, 1.23, 1352, 665)
    if kind == "bamboo":
        x = scene(footage, "a_bamboo", 425, 1.53, 1162, 648)
    if kind == "snow":
        x = scene(footage, "c_pine", 77, 1.32, 1307, 543)
    if kind == "garden":
        x = scene(footage, "a_84", 32, 1.457, 1207, 622)
    if kind in ("bamboo", "garden"):
        bg = x.astype("f") * 0.255 + np.array([14, 8, 1])
        mask = np.clip(1.02 - (xx - 0.29) * 2.8, 0, 1) * (0.78 + 0.11 * np.sin(yy * math.pi))
    else:
        bg = sampleart(landscape(footage), 1.53, 0.629, 0.499).astype("f") * 0.85
        edge = 0.473 + 0.10 * (yy - 0.46) + 0.023 * np.sin(yy * 7.1)
        edge += paper(rng, H, W, 140) * 0.028 + paper(rng, H, W, 47) * 0.012 + paper(rng, H, W, 8) * 0.003
        mask = np.clip(0.55 + (edge - xx) * 6.9, 0, 1)
        mask = mask * mask * (3 - 2 * mask)
    z = 1 - 0.32 * np.abs(yy * 2 - 1) ** 3
    x = (
        (x.astype("f") * (1 - mask)[:, :, None] * z[:, :, None] + bg * mask[:, :, None])
        .clip(0, 255)
        .astype("uint8")
    )
    motes(x, 110, 76, 0.83, True)
    return heading(x, 534, 466, 159)

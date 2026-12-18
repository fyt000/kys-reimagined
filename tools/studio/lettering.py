import os
from functools import lru_cache
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.interpolate import PchipInterpolator

FONT_DIR = Path(os.getenv("KYS_STUDIO_FONTS", Path(os.getenv("WINDIR", "/usr/share")) / "Fonts"))
FONTS = {"serif": "NotoSerifSC-VF.ttf", "sans": "NotoSansSC-VF.ttf", "kai": "simkai.ttf"}


@lru_cache(None)
def font(f="serif", size=46, weight=630):
    ft = ImageFont.truetype(str(FONT_DIR / FONTS[f]), size)
    if f in ("serif", "sans"):
        ft.set_variation_by_axes([weight])
    return ft


def paper(rng, h, w, size):
    return cv2.resize(
        rng.normal(size=(max(2, round(h / size)), max(2, round(w / size)))).astype("f"),
        (w, h),
        interpolation=cv2.INTER_CUBIC,
    )


def inkstroke(mask, stroke, S, pad, rng):
    # Follow a hand-set pressure curve. An oblique brush splits into visible strands at lift-off.
    keys = np.array(stroke).reshape(-1, 3)
    u = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(keys[:, :2], axis=0).T))])
    s = np.linspace(0, u[-1], max(80, int(u[-1] * 3.8)))
    mid = PchipInterpolator(u, keys, axis=0)(s)
    p = mid[:, :2]
    press = mid[:, 2]
    grad = np.gradient(p, axis=0)
    ang = np.arctan2(grad[:, 1], grad[:, 0])
    normal = np.stack([-np.sin(ang), np.cos(ang)], axis=1)
    for passes in range(24, -1, -1):
        x = rng.uniform(-0.6, 0.6)
        w = press * (0.512 if not passes else rng.uniform(0.014, 0.094))
        off = (press * (0.0 if not passes else x)) + rng.normal() * 0.15
        off += np.sin(s * rng.uniform(0.06, 0.16) + rng.uniform(0, 6.3)) * rng.uniform(0.01, 0.24)
        if passes:
            # fine dry edge strokes travel fractionally further than the core
            off += np.maximum(0, s - s[-1] * 0.64) * rng.uniform(-0.006, 0.014)
        l = p + normal * (off + w)[:, None]
        r = p + normal * (off - w)[:, None]
        pts = np.rint((np.concatenate([l, r[::-1]]) + pad) * S).astype(np.int32)
        cv2.fillPoly(mask, [pts], int(255 if passes == 0 else rng.uniform(184, 255)), lineType=cv2.LINE_AA)


def drawn(ch, pad=15, S=7):
    strokes = {
        "金": [
            [51, 6, 0.3, 54, 10, 9, 49, 18, 10, 39, 30, 7, 24, 43, 4, 9, 52, 1.8, -1, 55, 0.15],
            [49, 15, 0.3, 55, 19, 4, 69, 29, 5.5, 82, 35, 8, 93, 38, 11, 109, 39, 0.1],
            [28, 43, 0.3, 36, 43, 6, 48, 40, 5, 62, 37, 7, 67, 38, 0.6],
            [18, 58, 0.1, 24, 59, 5.6, 40, 55, 5.5, 66, 51, 5.9, 74, 52, 1],
            [47, 43, 1, 51, 47, 9, 50, 59, 8, 48, 73, 7, 47, 86, 4],
            [22, 65, 0.3, 30, 68, 6, 35, 73, 8, 36, 79, 0.3],
            [69, 57, 0.2, 71, 61, 8.7, 66, 67, 6, 58, 75, 2, 54, 77, 0.2],
            [6, 88, 1, 14, 91, 8, 29, 88, 7, 57, 83, 6, 82, 80, 8, 93, 82, 9, 100, 86, 0.14],
        ],
        "群": [
            [11, 20, 0.4, 17, 20, 5.7, 35, 16, 5, 41, 16, 8, 40, 25, 7, 36, 45, 5, 34, 47, 0.4],
            [2, 35, 0.2, 8, 36, 5, 20, 33, 5, 44, 29, 4, 51, 29, 0.2],
            [9, 48, 0.3, 17, 49, 5, 31, 45, 6, 41, 44, 4],
            [25, 20, 0.4, 27, 23, 8, 25, 36, 8, 19, 52, 6.4, 9, 65, 3, -1, 71, 0.15],
            [14, 62, 0.15, 19, 65, 6.7, 21, 79, 6, 20, 87, 0.7],
            [18, 63, 1, 26, 61, 5, 37, 58, 5, 42, 60, 8, 38, 73, 6, 35, 80, 2],
            [19, 81, 0.35, 26, 79, 5, 35, 77, 5.6, 40, 78, 0.4],
            [50, 14, 0.1, 56, 17, 5, 62, 22, 8.4, 62, 28, 0.5],
            [82, 1, 0.3, 84, 7, 8.5, 77, 17, 5.5, 68, 26, 0.35],
            [47, 35, 0.4, 53, 36, 5.8, 62, 34, 5, 85, 29, 6.3, 92, 30, 0.8],
            [49, 50, 0.1, 56, 50, 5, 83, 44, 6, 89, 45, 0.7],
            [44, 67, 0.2, 50, 68, 6.7, 64, 64, 6, 87, 60, 7, 97, 61, 7, 101, 63, 0.4],
            [66, 34, 0.5, 69, 38, 8.5, 68, 49, 7.5, 66, 73, 8.1, 65, 90, 7, 63, 100, 0.2],
        ],
        "自": [
            [51, 4, 0.2, 55, 9, 11, 49, 17, 7, 38, 26, 0.6],
            [23, 25, 0.2, 30, 30, 9, 29, 44, 9, 28, 66, 8, 27, 86, 9, 25, 96, 0.4],
            [
                28,
                31,
                1,
                41,
                29,
                6,
                61,
                25,
                6,
                73,
                23,
                7.5,
                79,
                27,
                10,
                76,
                39,
                8.5,
                74,
                67,
                10,
                72,
                87,
                10,
                68,
                95,
                6,
                62,
                87,
                0.4,
            ],
            [29, 49, 0.1, 38, 48, 6, 52, 45, 6, 62, 45, 0.3],
            [28, 66, 0.2, 37, 65, 6.8, 55, 62, 6, 61, 63, 0.3],
            [27, 86, 1, 41, 84, 7, 59, 81, 7, 73, 82, 2],
        ],
        "走": [
            [20, 28, 0.3, 29, 29, 6.4, 47, 25, 6, 70, 21, 6.9, 77, 22, 0.5],
            [49, 2, 0.25, 55, 7, 10.3, 54, 15, 9, 50, 42, 7],
            [9, 47, 0.35, 17, 50, 7.3, 39, 46, 5.9, 72, 40, 5.4, 85, 40, 8, 92, 42, 0.25],
            [50, 45, 0.1, 54, 49, 8.5, 52, 60, 8, 50, 77, 6],
            [53, 63, 0.8, 61, 60, 6, 74, 57, 7.5, 81, 58, 0.4],
            [27, 54, 0.5, 31, 59, 9, 28, 70, 8, 17, 85, 5.6, 4, 96, 0.4],
            [26, 72, 0.3, 31, 71, 5.2, 43, 76, 6.3, 63, 83, 8, 86, 86, 12, 108, 85, 0.18],
        ],
        "棋": [
            [0, 41, 0.1, 6, 42, 5, 19, 37, 5, 34, 31, 5.5, 39, 32, 0.3],
            [20, 8, 0.4, 26, 13, 8.4, 24, 33, 7.8, 21, 63, 7, 20, 85, 7.6, 18, 98, 0.4],
            [21, 38, 1.5, 20, 45, 7, 11, 60, 5, 0, 72, 0.2],
            [22, 46, 0.5, 28, 49, 4.5, 33, 55, 6, 34, 60, 0.3],
            [34, 32, 0.1, 40, 33, 5.1, 58, 29, 5.4, 85, 23, 6.3, 94, 23, 0.4],
            [45, 13, 0.3, 51, 16, 8, 51, 38, 6.6, 49, 67, 5],
            [76, 6, 0.1, 81, 13, 9, 79, 25, 7.8, 74, 65, 6],
            [50, 43, 1.2, 57, 42, 5.2, 68, 39, 5.3, 77, 39, 0.4],
            [50, 56, 0.2, 57, 55, 5.1, 66, 53, 5, 75, 52, 0.4],
            [31, 72, 0.2, 37, 74, 6.3, 55, 70, 5.2, 83, 66, 6.7, 96, 66, 7, 101, 68, 0.2],
            [52, 75, 0.4, 55, 79, 8.3, 48, 86, 6.1, 33, 95, 0.25],
            [71, 77, 0.15, 82, 81, 5, 90, 88, 8, 94, 96, 0.55],
        ],
    }
    mask = np.zeros([(100 + 2 * pad) * S] * 2, np.uint8)
    rng = np.random.default_rng(ord(ch))
    for i, stroke in enumerate(strokes[ch]):
        if ch == "群" and i < 7:
            stroke[::3] = [x * 0.936 - 2 for x in stroke[::3]]
        inkstroke(mask, stroke, S, pad, rng)
    return mask


def brass(mask, seed):
    rng = np.random.default_rng(seed)
    h, w = mask.shape
    u, v = np.meshgrid(np.linspace(0, 1, w, dtype="f"), np.linspace(0, 1, h, dtype="f"))
    pat = (
        paper(rng, h, w, w / 5) * 0.065
        + paper(rng, h, w, w / 12) * 0.053
        + paper(rng, h, w, 3.5) * 0.063
        + paper(rng, h, w, 1.2) * 0.032
    )
    m = mask.astype("f") / 255
    a = cv2.GaussianBlur(m, (0, 0), max(0.9, w / 290))
    groove = (np.roll(a, 1, axis=0) - np.roll(a, -1, axis=0)) * 0.54
    f = np.clip(0.99 - v * 0.985 + u * 0.07 + pat - groove, 0, 1)
    c = np.array([177, 102, 36]) + np.sqrt(f[:, :, None]) * np.array([102, 146, 170])
    c += pat[:, :, None] * 18
    c += np.maximum(0, 0.53 - np.abs(v - 0.46) * 9)[:, :, None] * 23
    return Image.fromarray(np.dstack([c, mask]).clip(0, 255).astype("uint8"))


@lru_cache(None)
def glyph(ch, mode=0):
    if mode == 0:
        raw = drawn(ch)
    else:
        im = Image.new("L", (850, 850))
        ImageDraw.Draw(im).text(
            (425, 425), ch, font=font("kai", 784), anchor="mm", fill=255, stroke_width=4, stroke_fill=255
        )
        raw = np.array(im)
    h, w = raw.shape
    mat = np.float32([[1, -0.144, 0.128 * w], [-0.014, 1, 10]])
    raw = cv2.warpAffine(raw, mat, (w + 80, h), flags=cv2.INTER_CUBIC)
    img = brass(raw, ord(ch) + 10)
    return img.crop(img.getbbox())


@lru_cache(None)
def seal(sz=200):
    im = Image.new("RGBA", (200, 200))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((2, 2, 197, 197), radius=21, fill="#a62c1d")
    d.rounded_rectangle((12, 12, 187, 187), radius=12, outline="#ffdfb2", width=5)
    d.text((101, 105), "弈", font=font("serif", 149, 860), anchor="mm", fill="#ffebbc")
    a = np.array(im)
    rng = np.random.default_rng(947)
    v = paper(rng, 200, 200, 3)
    a[:, :, 3] = (a[:, :, 3] * np.clip(1.1 + 0.18 * v, 0, 1)).astype("uint8")
    return (
        Image.fromarray(a)
        .rotate(-3, resample=Image.Resampling.BICUBIC, expand=True)
        .resize((sz, sz), Image.Resampling.LANCZOS)
    )


def nameparts(ht=200, version=0):
    factors = [1.051, 0.934, 0.804, 1.015, 0.966]
    rots = [-1, 1, 5, 2, -2]
    offsets = [0.016, 0.028, 0.119, 0.022, -0.017]
    letters = []
    last = 0
    for i, ch in enumerate("金群自走棋"):
        g = glyph(ch, version)
        h = round(ht * factors[i])
        w = round(h * g.width / g.height)
        g = g.resize((w, h), Image.Resampling.LANCZOS).rotate(
            rots[i], resample=Image.Resampling.BICUBIC, expand=True
        )
        left = last - int(ht * [0, 0.096, -0.045, -0.046, 0.023][i])
        letters.append((g, left, round(ht * offsets[i])))
        last = left + g.width
    letters.append((seal(round(ht * 0.305)), last + round(ht * 0.02), round(ht * 0.645)))
    return letters

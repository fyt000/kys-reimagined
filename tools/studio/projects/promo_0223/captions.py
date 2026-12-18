from functools import lru_cache

import numpy as np
from PIL import ImageDraw

from tools.studio.graphics import (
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
    ruled,
    shadow,
    smoothline,
    soft,
    tex,
    text_art,
)
from tools.studio.overlays import caption
from tools.studio.overlays import pointer as draw_pointer
from tools.studio.projects.promo_0223.timeline import TRACKS, B, labels, lines, locate


def getcap(txt):
    highlights = (
        "柯镇恶",
        "韩宝驹",
        "南希仁",
        "二星",
        "江南七怪",
        "六逍遥",
        "六位内劲高手",
        "五绝",
        "金针囊",
        "虚竹",
        "妙手仁心",
        "三十二关",
        "八处",
        "张三丰",
        "离线",
    )
    return caption(txt, highlights)


@lru_cache(None)
def smalllabel(top, bottom):
    match = top.startswith("离线")
    if match:
        parts = bottom.split("   对   ")
        a = text_art(parts[0], 42, "serif", 695, 2.3)
        b = text_art(parts[1], 42, "serif", 695, 2.3)
        vs = text_art("对", 37, "kai", 600, 1, GOLD)
        below = new(a.width + b.width + 148, 63)
        center(below, a, a.width / 2, 31)
        center(below, b, below.width - b.width / 2, 31)
        center(below, vs, a.width + 74, 31)
        d = ImageDraw.Draw(below)
        d.line([(a.width + 33, 18), (a.width + 27, 46)], fill=(*G, 182), width=1)
        d.line([(a.width + 113, 18), (a.width + 107, 46)], fill=(*G, 182), width=1)
    else:
        below = text_art(bottom, 68, "kai", 680, 6, "#fff2c6")
    above = text_art(top, 30, "serif", 635, 5.4, GOLD)
    sizeX = max(below.width, above.width)
    whole = new(sizeX + 42, 148)
    whole.alpha_composite(above, dest=(18, 11))
    whole.alpha_composite(below, dest=(15, 62))
    d = ImageDraw.Draw(whole)
    left = above.width + 48
    diamond(d, left - 8, 28, 6)
    smoothline(d, left + 2, 28, min(139, max(28, whole.width - left - 18)), alpha=212, reverse=True)
    return tex(shadow(whole, 5, 1, 3, 1.36))


@lru_cache(None)
def venue(name, idx):
    top = text_art(name, 53, "kai", 600, 4, "#fff2d0")
    tab = new(top.width + 101, 83)
    tab.alpha_composite(top, dest=(68, round(41 - top.height * 0.5)))
    stamp = text_art("一二三四五六七八"[idx], 32, "serif", 850, 0, "#ffedb6")
    d = ImageDraw.Draw(tab)
    d.rounded_rectangle(
        (2, 18, 48, 64), radius=6, fill=(140, 37, 26, 244), outline=(224, 180, 127, 211), width=1
    )
    center(tab, stamp, 25, 41)
    return tex(shadow(tab, 4, 1, 3, 1.35))


VENUES = ["擂鼓竹庐", "芦湾渡口", "落英别院", "古刹石庭", "七星台", "孤峰雪驿", "紫禁金台", "幽谷圣堂"]


@lru_cache(None)
def shade(key):
    if key == "strip":
        return tex(
            gradient(W, 166, lambda x, y: np.clip((y - 0.192) * 4.72, 0, 1) ** 1.27 * 0.974, (5, 16, 21))
        )
    if key == "base":
        return tex(gradient(W, 312, lambda x, y: 0.74 * y**1.89))
    if key == "dock":
        return tex(gradient(W, 350, lambda x, y: np.clip((y - 0.012) * 1.52, 0, 1) ** 1.68 * 0.74))
    if key == "head":
        return tex(
            gradient(865, 399, lambda x, y: np.clip(1 - (x**1.95 + y**1.85) ** 0.72, 0, 1) ** 1.38 * 0.76)
        )
    if key == "intro":
        return tex(
            gradient(1373, H, lambda x, y: np.clip(1 - (x**2 + (y - 0.50) ** 2 * 1.47), 0, 1) ** 1.89 * 0.86)
        )
    if key == "exit":
        return tex(
            gradient(W, H, lambda x, y: 0.29 * np.clip((x - 0.07) * 2.24, 0, 1) + 0.32 * y**3 + 0.12 * x**4)
        )


framed = {"u_look", "u_lead"}
strip = {"u_buy", "u_third", "u_merge", "u_jiang", "u_pairs", "u_wujuean", "u_select", "u_gift2", "u_book"}


@lru_cache(None)
def bandcap(t):
    accents = (
        "柯镇恶",
        "韩宝驹",
        "南希仁",
        "二星",
        "江南七怪",
        "六逍遥",
        "六位内劲高手",
        "五绝",
        "金针囊",
        "虚竹",
        "妙手仁心",
        "三十二关",
        "张三丰",
    )
    art = text_art(t, 48, "serif", 645, 2.7, "#fffbef", 0, accents)
    return tex(shadow(ruled(art, 31, 112), 4, 0, 3, 0.91))


def lower(x, n):
    nm = locate(n).name
    if nm in strip:
        a, b = next(
            (a, b)
            for a, b, t in lines
            if a * B < locate(n).end
            and b * B > locate(n).start
            and max(a * B, locate(n).start) + 25 < min(b * B, locate(n).end)
        )
        v = phase(n, a * B - 5, b * B + 4, 10, 9)
        if nm in ("u_third", "u_pairs") and n > locate(n).end - 16:
            v = 1
        if nm in ("u_merge", "u_wujuean") and n < locate(n).start + 16:
            v = 1
        paste(x, shade("strip"), 960, H - 83, v)
    for a, b, t in lines:
        if a * B <= n < b * B:
            rise = soft((n - a * B) / 10)
            v = rise * soft((b * B - n) / 8)
            if nm in strip or nm in framed:
                paste(x, bandcap(t), 966, 1017 + (1 - rise) * 6, v)
                break
            py = 975 if n < 165 * B else 909
            if 61 * B <= n < 81.5 * B:
                py = 975
            if 104 * B <= n < 111 * B:
                py = 976
            if n < 165 * B:
                paste(x, shade("base"), W / 2, H - 156, v * 0.97)
            paste(x, getcap(t), W / 2, py + (1 - rise) * 10, v)
            break
    for a, b, k, t in labels:
        if a * B <= n < b * B:
            rise = ease((n - a * B) / 19)
            v = rise * soft((b * B - n) / 10)
            lab = smalllabel(k, t)
            ww = lab[0].shape[1]
            paste(x, shade("dock"), W / 2, H - 175, v)
            paste(x, lab, 61 + ww / 2 + (rise - 1) * 22, 937, v)
            break
    if 88 * B <= n < 104 * B:
        i = (n - 88 * B) // (2 * B)
        a = (88 + 2 * i) * B
        v = phase(n, a, a + 72, 8, 9)
        lab = venue(VENUES[i], i)
        ww = lab[0].shape[1]
        paste(x, shade("head"), 432.5, 199.5, phase(n, 88 * B, 104 * B, 9, 12))
        paste(x, lab, 63 + ww / 2, 92, v)


@lru_cache(None)
def events(nm):
    data = [
        (int(t), k, float(x), float(y))
        for t, k, x, y in [l.split() for l in (TRACKS / (nm + ".events")).read_text().splitlines()]
    ]
    return data


def pointer(x, shot, src, z, cx, cy):
    if shot.name != "u_lastsum":
        draw_pointer(
            x, events(shot.name), src, z, cx, cy, shot.name in ("u_buy", "u_third", "u_merge", "u_array")
        )

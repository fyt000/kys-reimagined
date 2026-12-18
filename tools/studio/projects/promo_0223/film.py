import bisect
import math
from functools import lru_cache

import cv2
import numpy as np
from scipy.interpolate import PchipInterpolator

from tools.studio.editing import inkblend, inset_board, reframe
from tools.studio.graphics import H, W, ease, paste, sat, soft
from tools.studio.overlays import ring
from tools.studio.projects.promo_0223.captions import framed, lower, pointer
from tools.studio.projects.promo_0223.timeline import TRACKS, B, N, shots
from tools.studio.projects.promo_0223.titles import card, opening, portraits, scrollbg

bounds = [s.start for s in shots]


@lru_cache(1)
def track():
    return np.loadtxt(TRACKS / "a_bamboo.steps")


@lru_cache(1)
def arrival(footage):
    with np.load(footage.directory / "media" / "arrival.npz") as data:
        return np.cumsum(data["bgr_delta"], axis=0, dtype=np.uint8), data["shadow"].astype("i2")


def turn_to_host(footage, raw, src):
    # Finish the walking cycle and turn on the title cue, before framing and grading.
    poses, shadow = arrival(footage)
    revised = raw.copy()
    revised[508:726, 1208:1354, :3] = poses[src - 203]
    if 210 <= src < 245:
        contact = revised[680:792, 1208:1492, :3]
        contact[:] = np.clip(contact + shadow, 0, 255)
    return revised


@lru_cache(2)
def lenscurve(nm):
    shot = next(s for s in shots if s.name == nm)
    a = np.array(shot.lens)
    if nm == "a_bamboo":
        return PchipInterpolator([0, 0.383, 1.0], a)
    return PchipInterpolator(np.linspace(0, 1, len(a)), a)


def framing(shot, n):
    t = sat((n - shot.start) / shot.count)
    nm = shot.name
    src = shot.time(n)
    if nm == "u_merge" and src >= 88:
        u = ease((src - 88) / 87)
        return 1.438 + 0.023 * u, 450 - 6 * u, 316 + 1.5 * u
    if nm == "u_gift2" and src >= 232:
        u = ease((src - 232) / 83)
        return 1.441 + 0.020 * u, 450 - 6 * u, 316 + 1.5 * u
    if 88 * B <= shot.start < 104 * B:
        # Keep the seated host, board and guest locked through the changing seasons.
        u = (n - 88 * B) / (16 * B)
        z = 1.32 - 0.293 * (0.15 * u + 0.85 * soft(u))
        cx = 640 + (z - 1) * 117
        cy = 360 - (z - 1) * 107
        return z, cx, cy
    if nm == "a_bamboo":
        z, cx, cy = lenscurve(nm)(t)
        # At the inward bend let the camera trail his stride for a moment.
        dx, dy = track()[src]
        cx += dx
        cy += dy
        cx += 32 * math.sin(math.pi * sat((src - 25) / 141)) - 12 * math.sin(math.pi * sat((src - 151) / 60))
    else:
        z, cx, cy = lenscurve(nm)(t * 0.31 + soft(t) * 0.69)
    return float(z), float(np.clip(cx, 640 / z, 1280 - 640 / z)), float(np.clip(cy, 360 / z, 720 - 360 / z))


@lru_cache(None)
def lut(key):
    arr = np.arange(256, dtype=float)
    # A mild S curve and restrained warm highlights retain the colours in the original tiles.
    base = arr + 2.0 * np.sin((arr - 56) / 200 * math.pi) - 0.018 * (arr - 120)
    if key == "day":
        base = base + 2.8 * np.sin(arr * np.pi / 255)
    elif key == "night":
        base = base + 7 * np.sin((arr / 255) ** 0.63 * math.pi)
    elif key == "text":
        base = arr + 1.8 * np.sin(arr * math.pi / 255)
    return (
        np.stack([base + 0.33, base + 0.19, base + 0.42], axis=1)
        .clip(0, 255)
        .round()
        .astype("uint8")
        .reshape(256, 1, 3)
    )


@lru_cache(1)
def rim():
    uu, vv = np.meshgrid(np.linspace(-1, 1, W, dtype="f"), np.linspace(-1, 1, H, dtype="f"))
    mask = np.clip(1 - 0.053 * (uu**2 + vv**2) ** 1.9, 0, 1)
    return cv2.merge([np.rint(255 * mask).astype("uint8")] * 3)


def shot_frame(footage, s, n, trial):
    nm = s.name
    if nm == "title":
        return card(footage, n - s.start)
    if nm == "portraits":
        return portraits(footage, max(0, n - s.start))
    src = s.time(n)
    raw = footage.frame(nm, src)
    if nm == "a_bamboo" and src >= 203:
        raw = turn_to_host(footage, raw, src)
    z, cx, cy = framing(s, n)
    x = reframe(raw, z, cx, cy, trial)
    group = "text" if s.ui else "night" if nm in ("c_moss", "c_final", "a_432", "a_193") else "day"
    cv2.LUT(x, lut(group), dst=x)
    if not s.ui:
        cv2.multiply(x, rim(), dst=x, scale=1 / 255)
    if s.ui and not (nm == "u_gift2" and src >= 232):
        pointer(x, s, src, z, cx, cy)
    if nm == "u_gift2" and 232 <= src < 280:
        age = (src - 232) // 2
        paste(
            x,
            ring(age),
            960 + (528 - cx) * 1.5 * z,
            540 + (220 - cy) * 1.5 * z,
            (1 - soft(age / 24)) * 0.84,
            1.41,
        )
    if nm in framed:
        x = inset_board(x, scrollbg(footage))
    if nm == "a_bamboo":
        opening(x, n)
    return x


transitions = {
    4: (7, "ink"),
    16: (7, "ink"),
    46: (5, "soft"),
    61: (5, "ink"),
    81.5: (6, "soft"),
    88: (5, "ink"),
    **{t: (9, "soft") for t in range(90, 104, 2)},
    104: (10, "soft"),
    111: (10, "ink"),
    128: (6, "soft"),
    140: (5, "soft"),
    161: (9, "ink"),
    165: (3, "soft"),
    190: (15, "ink"),
}
transition_frames = {}
for t, (w, method) in transitions.items():
    centerfr = round(t * B)
    idx = bounds.index(centerfr)
    for j in range(-w + 1, w):
        transition_frames[centerfr + j] = (idx - 1, idx, (j + w) / (w * 2), method)


def render(footage, n, overlays=True, trial=False):
    if n in transition_frames:
        l, r, u, method = transition_frames[n]
        a = shot_frame(footage, shots[l], n, trial)
        b = shot_frame(footage, shots[r], n, trial)
        if method == "soft":
            x = cv2.addWeighted(a, 1 - soft(u), b, soft(u), 0)
        else:
            x = inkblend(a, b, u)
    else:
        x = shot_frame(footage, shots[bisect.bisect_right(bounds, n) - 1], n, trial)
    if overlays:
        lower(x, n)
    if n < 15 or n >= N - 39:
        v = (0.47 + 0.53 * soft(n / 15)) * soft((N - 1 - n) / 38)
        x = cv2.convertScaleAbs(x, alpha=v)
    return x


def check(footage):
    for i, s in enumerate(shots):
        if s.name in ("title", "portraits"):
            continue
        record = footage.clips[s.name]
        handles = [n for n, (a, b, _, _) in transition_frames.items() if i in (a, b)]
        for n in [s.start, s.end - 1, *handles]:
            if not 0 <= s.time(n) - record["first"] < record["frames"]:
                raise ValueError(f"Missing transition frame {n} for {s.name}")

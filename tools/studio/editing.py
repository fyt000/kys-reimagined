from functools import lru_cache

import cv2
import numpy as np

from tools.studio.graphics import H, W, soft
from tools.studio.lettering import paper


@lru_cache(1)
def wash():
    rng = np.random.default_rng(578813)
    h, w = 270, 480
    y, x = np.mgrid[:h, :w]
    v = (
        0.625 * x / w
        + 0.169 * y / h
        + 0.064 * paper(rng, h, w, 73)
        + 0.038 * paper(rng, h, w, 23)
        + 0.017 * paper(rng, h, w, 9)
        + 0.007 * paper(rng, h, w, 2.5)
        + 0.004 * paper(rng, h, w, 1.01)
    )
    v = np.clip(0.02 + 0.96 * (v - v.min()) / (v.max() - v.min()), 0, 1)
    return cv2.resize(v.astype("f"), (W, H), interpolation=cv2.INTER_CUBIC)


def inkblend(a, b, u):
    t = soft(u)
    q = np.clip((t * 1.173 - wash()) / 0.178, 0, 1)
    k = np.uint8((q * 255).round())
    k = cv2.merge([k, k, k])
    y = cv2.add(cv2.multiply(a, 255 - k, scale=1 / 255), cv2.multiply(b, k, scale=1 / 255))
    edge = np.uint8(np.clip(255 - (q * (1 - q)) * 246, 0, 255))
    edge = cv2.merge([edge, edge, edge])
    cv2.multiply(y, edge, dst=y, scale=1 / 255)
    return y


def inset_board(frame, background=None):
    """Reserve a caption strip and keep the whole shop interface visible."""
    canvas = np.full_like(frame, (14, 21, 23)) if background is None else background.copy()
    canvas[17:953, 128:1792] = cv2.resize(frame, (1664, 936), interpolation=cv2.INTER_AREA)
    cv2.rectangle(canvas, (124, 13), (1795, 956), (81, 136, 167), 1, cv2.LINE_AA)
    return canvas


def reframe(raw, zoom, cx, cy, trial=False):
    # The timeline uses logical 1280x720 UI coordinates.
    k = (raw.shape[1] / W) / zoom
    mat = np.array(
        [
            [k, 0, raw.shape[1] * cx / 1280 - k * (W - 1) / 2 - 0.5],
            [0, k, raw.shape[0] * cy / 720 - k * (H - 1) / 2 - 0.5],
        ],
        np.float32,
    )
    flags = cv2.WARP_INVERSE_MAP | (cv2.INTER_LINEAR if trial else cv2.INTER_CUBIC)
    x = cv2.warpAffine(raw, mat, (W, H), flags=flags, borderMode=cv2.BORDER_REPLICATE)
    return cv2.cvtColor(x, cv2.COLOR_BGRA2BGR)

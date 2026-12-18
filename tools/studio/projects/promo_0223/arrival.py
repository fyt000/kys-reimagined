"""Rebuild the actor and shadow correction from the original bamboo take and walk cycle."""

from io import BytesIO
from zipfile import ZipFile

import cv2
import numpy as np
from PIL import Image

# The final camera track is stationary from source frame 203. The previous
# walk exposure lasts to frame 244. Restore the last stride at the native 7-frame cadence.
START = 203
STOP = 458
X = 1208


def clean(src, base, alpha):
    d = src.astype(np.float32) - base
    mask = np.uint8(alpha > 0)
    return base + np.stack(
        [cv2.inpaint(d[:, :, k].copy(), mask, 4, cv2.INPAINT_NS) for k in range(3)], axis=2
    )


def tint(q, orig):
    m = orig[:, :, 3] == 255
    return np.linalg.lstsq(np.c_[orig[m, :3], np.ones(m.sum())], q[m].astype(float), rcond=None)[0]


def replace(plate, light, sn, sprites):
    dx = {0: 42, 14: 42, 20: 50}[sn]
    art = sprites[sn]
    side = 1280 - X - dx
    area = plate[:, side : side + art.shape[1], :]
    a = art[:, :, 3:4] / 255.0
    area[:] = np.clip(np.rint(area * (1 - a) + (art[:, :, :3] @ light[:3] + light[3]) * a), 0, 255)
    return plate


def rebuild(footage, output):
    with ZipFile(footage.directory / "v23/work/game-dev/resource/chess-walk.zip") as archive:
        sprites = {
            n: np.asarray(Image.open(BytesIO(archive.read(f"{n}.webp"))).convert("RGBA"))
            for n in (0, 14, 19, 20)
        }
    # An earlier view of the same tile supplies unoccluded grass behind the actor.
    data = np.empty((STOP - 172, 336, 288, 3), dtype=np.uint8)
    shadows = []
    for t in range(172, STOP):
        raw = footage.frame("a_bamboo", t)
        data[t - 172] = raw[456:792, 1136:1424, 2::-1]
        if t == 172:
            grass = raw[352:594, 938:1048, 2::-1].copy()
        if t in (244, 245):
            shadows.append(raw[680:792, X : X + 284, :3].copy())
    shadows = np.stack(shadows)
    idle, mid = sprites[14], sprites[19]
    display = np.s_[52:270, 72:218]
    midplus = np.s_[40:282, 60:230]
    idleplus = np.s_[40:282, 90:200]
    edge = np.s_[12:-12, 12:-12]

    def back_idle(q):
        return clean(q[idleplus], grass, np.pad(idle[:, :, 3], 12))[edge]

    # The first idle frame reveals the earlier stride's extended hand and arm background.
    guide = data[245 - 172][midplus].copy()
    guide[12:-12, 42:128] = np.uint8(np.rint(back_idle(data[245 - 172])).clip(0, 255))
    tiles = []
    for t in range(START, STOP):
        q = data[t - 172]
        if t < 245:
            ground = clean(q[midplus], guide, np.pad(mid[:, :, 3], 12))[edge]
            gain = tint(q[display], mid)
            n = 20 if t < 210 else 14 if t < 218 else 0
        else:
            ground = q[display].copy().astype("f")
            ground[:, 30:116] = back_idle(q)
            gain = tint(q[display][:, 30:116], idle)
            n = 0
        pic = replace(ground, gain, n, sprites)
        tiles.append(np.uint8(np.clip(np.rint(pic), 0, 255))[:, :, ::-1].copy())
    tiles = np.stack(tiles)

    assert tiles.shape == (255, 218, 146, 3)
    diff = np.diff(tiles, axis=0, prepend=np.zeros_like(tiles[:1]))
    # Retiming the landing also retimes the soft contact and cast shadows.
    shadows[:, :46, :146] = tiles[41:43, 172:]
    delta = shadows[1].astype(np.int16) - shadows[0]
    delta[np.max(np.abs(delta), axis=2) <= 2] = 0
    assert np.max(np.abs(delta)) < 50

    np.savez_compressed(output, bgr_delta=diff, shadow=delta.astype(np.int8))
    print(output)

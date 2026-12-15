"""Common 4-bit isometric wall geometry. Tile-local u/v run west-east and north-south."""

from __future__ import annotations

from typing import TypeAlias

import numpy as np
from PIL import Image

from ..model import LOGICAL_TILE_W, Anchor, Sprite

Box: TypeAlias = tuple[float, float, float, float]


def connections(mask: int) -> tuple[bool, bool, bool, bool]:
    return bool(mask & 1), bool(mask & 2), bool(mask & 4), bool(mask & 8)


def arm_boxes(mask: int, half_width: float) -> list[Box]:
    """Extend connected arms to their tile edges. An isolated post has a single square base."""
    north, east, south, west = connections(mask)
    lo, hi = 0.5 - half_width, 0.5 + half_width
    boxes: list[Box] = []
    if west or east or not (north or south):
        boxes.append((0.0 if west else lo, 1.0 if east else hi, lo, hi))
    if north or south:
        boxes.append((lo, hi, 0.0 if north else lo, 1.0 if south else hi))
    return boxes


def crop_wall(canvas: np.ndarray, anchor: Anchor, scale: int = 1) -> Sprite:
    """Trim the transparent border while preserving the projected world anchor."""
    rgba = np.clip(canvas.round(), 0, 255).astype(np.uint8)
    ys, xs = np.nonzero(rgba[..., 3])
    x0, y0 = int(xs.min()), int(ys.min())
    # index.txt stores logical pixels. Keep the extra transparent texel where
    # rounding a cropped 2x pivot would offset the next bay or corner.
    x0 -= (x0 - anchor[0]) % scale
    y0 -= (y0 - anchor[1]) % scale
    return Image.fromarray(rgba[y0 : ys.max() + 1, x0 : xs.max() + 1]), (anchor[0] - x0, anchor[1] - y0)


class WallRaster:
    """Shared pixel-center grid, depth buffer and contact shadow for one wall segment."""

    def __init__(
        self, tile_w: int, tile_h: int, height: int, padding: tuple[int, int, int] = (14, 14, 10)
    ) -> None:
        self.height = height
        self.tile_w, self.tile_h = tile_w, tile_h
        side, top, bottom = padding
        ax, ay = tile_w + side, height + tile_h * 2 + top
        self.anchor = ax, ay
        w, h = ax * 2, ay + tile_h + bottom
        self.canvas = np.zeros((h, w, 4), dtype=np.float32)
        self.depth = np.full((h, w), -1e9, dtype=np.float32)
        yy, xx = np.mgrid[:h, :w].astype(np.float32)
        self.px = xx + 0.5 - ax
        # The wall diamond center (u=v=0.5, z=0) must match the ground center.
        self.py = yy + 0.5 - ay + float(tile_h)

    def contact(
        self,
        boxes: list[Box],
        *,
        offset: tuple[float, float],
        radius: float,
        opacity: float,
        color: tuple[int, int, int],
        exponent: float = 1.5,
        clip: bool = False,
    ) -> None:
        dx = self.px / float(self.tile_w)
        dy = (self.py - float(self.tile_h)) / float(self.tile_h)
        u = 0.5 * (dx + dy) + 0.5
        v = 0.5 * (dy - dx) + 0.5
        su, sv = u - offset[0], v - offset[1]
        distance = np.full_like(u, 10.0)
        for u0, u1, v0, v1 in boxes:
            du = np.maximum(0.0, np.maximum(u0 - su, su - u1))
            dv = np.maximum(0.0, np.maximum(v0 - sv, sv - v1))
            distance = np.minimum(distance, np.hypot(du, dv))
        ao = np.clip((radius - distance) / radius, 0.0, 1.0) ** exponent * opacity
        if clip:
            ao = np.where((u >= -0.25) & (u <= 1.25) & (v >= -0.25) & (v <= 1.25), ao, 0.0)
        self.canvas[..., :3] = color
        self.canvas[..., 3] = ao * 255.0

    def sprite(self) -> Sprite:
        return crop_wall(self.canvas, self.anchor, max(1, self.tile_w // LOGICAL_TILE_W))

    def side(
        self,
        sw: bool,
        start: float,
        end: float,
        fixed: float,
        z0: float,
        z1: float,
        *,
        z_margin: float = 1e-4,
    ) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray]:
        """Project a vertical face. SW varies along u, SE along v. Return coordinates, depth and visibility."""
        dx = self.px / float(self.tile_w)
        along = dx + fixed if sw else fixed - dx
        depth = along + fixed
        z = (depth * float(self.tile_h) - self.py) / float(self.height)
        visible = (
            (along >= start - 1e-4)
            & (along <= end + 1e-4)
            & (z >= z0 - z_margin)
            & (z <= z1 + z_margin)
            & (depth > self.depth)
        )
        return along, z, depth, visible

    def top(
        self,
        box: Box,
        z: float,
        rgb: np.ndarray,
        *,
        bias: float,
        rim_width: float = 0,
        rim_rgb: np.ndarray | None = None,
    ) -> None:
        """Fill a horizontal surface with an optional contrasting rim."""
        u0, u1, v0, v1 = box
        dx = self.px / float(self.tile_w)
        dy = (self.py + z * float(self.height)) / float(self.tile_h)
        u, v = 0.5 * (dx + dy), 0.5 * (dy - dx)
        depth = u + v + bias
        # Back the next tile's antialiased edge with one pixel of cap. The
        # nearer bay draws last, so this never extends a free end or corner.
        end_u = u1 + (1 / self.tile_h if u1 == 1 else 0)
        end_v = v1 + (1 / self.tile_h if v1 == 1 else 0)
        visible = (
            (u >= u0 - 1e-4) & (u <= end_u + 1e-4) & (v >= v0 - 1e-4) & (v <= end_v + 1e-4) & (depth > self.depth)
        )
        if rim_rgb is not None:
            # A connected arm ends at the tile boundary, not at an exposed edge.
            du = np.minimum(u[visible] - u0 if u0 > 0 else 1, u1 - u[visible] if u1 < 1 else 1)
            dv = np.minimum(v[visible] - v0 if v0 > 0 else 1, v1 - v[visible] if v1 < 1 else 1)
            rim = np.minimum(du, dv) < rim_width
            rgb = np.where(rim[:, None], rim_rgb, rgb)
        self.paint(visible, depth, rgb)

    def paint(self, visible: np.ndarray, depth: np.ndarray, rgb: np.ndarray) -> None:
        """Commit a solid color or one RGB sample per visible pixel."""
        self.canvas[visible, :3] = rgb
        self.canvas[visible, 3] = 255
        self.depth[visible] = depth[visible]

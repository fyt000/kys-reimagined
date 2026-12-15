"""Seeded painted meadow, drawn in isometric screen space to keep blade tips upright."""

from __future__ import annotations

import math

import numpy as np
from PIL import Image, ImageDraw

from .model import Sprite
from .sampling import sample_bilinear_wrap, smoothstep


def grass_id(x: int, y: int) -> int:
    """Match meadowGround in BiomeKit.cpp, keeping the first quadrant at IDs 0..15."""
    quadrant = x // 4 + y // 4 * 2
    base = 0 if quadrant == 0 else 272 + (quadrant - 1) * 16
    return base + x % 4 + y % 4 * 4


def _light(u: np.ndarray, v: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    # Broad pools of sunlight broken up at the edges by successively smaller brush marks.
    field = np.zeros_like(u)
    for size, weight in ((8, 0.85), (18, 0.48), (43, 0.34), (96, 0.21), (192, 0.1)):
        noise = rng.uniform(-1, 1, (size, size, 1))
        field += weight * sample_bilinear_wrap(noise, u, v)[..., 0]
    tone = 0.51 + 0.16 * field
    for level in (-0.44, 0, 0.36):
        tone += 0.075 * (smoothstep((field - level) / 0.08) - 0.5)
    return np.clip(tone, 0, 1)


def _colors(tone: np.ndarray) -> np.ndarray:
    palette = [(26, 78, 52), (53, 118, 53), (103, 153, 48), (149, 183, 49), (188, 207, 64)]
    levels = np.linspace(0, 1, len(palette))
    return np.stack([np.interp(tone, levels, channel) for channel in zip(*palette)], axis=-1).astype(np.uint8)


def _tuft(draw: ImageDraw.ImageDraw, x: float, y: float, size: float, seed: int, tone: float) -> None:
    rng = np.random.default_rng(seed)
    count = 7 if size > 23 else 4
    colors = _colors(tone + np.array([-0.34, -0.23, -0.11, 0.14, 0.32]))
    shade, dark, mid, light, tip = [tuple(c) for c in colors]
    lean = rng.uniform(-0.36, 0.36)
    draw.ellipse((x - size * 0.38, y - size * 0.09, x + size * 0.47, y + size * 0.08), fill=shade)
    for i in range(count):
        angle = (i / (count - 1) - 0.5) * 2.4 + rng.uniform(-0.14, 0.14)
        length = size * rng.uniform(0.61, 1.14)
        dx = (math.sin(angle) + lean) * length
        dy = -math.cos(angle) * length
        foot = x + 0.31 * size * math.sin(angle)
        bend = (foot + dx * 0.32, y + dy * 0.68 - 0.14 * length)
        end = (foot + dx, y + dy)
        rim = (foot + dx * 0.55, y + dy * 0.46 - 0.12 * length)
        width = size * rng.uniform(0.09, 0.18)
        draw.polygon([(foot - width, y), bend, end, rim, (foot + width, y)], fill=dark if i % 2 else mid)
        draw.polygon([(foot - width, y), bend, end, (bend[0] + width, bend[1])], fill=light if i % 3 else tip)


def daisies(scale: int, *, small: bool = False) -> Sprite:
    """Sparse flower clumps use the existing ground accent placements, outside the repeating turf."""
    s = scale * 3
    canvas = Image.new("RGBA", (48 * s, 28 * s))
    draw = ImageDraw.Draw(canvas)
    flowers = (
        ((20, 16, 1.7), (29, 11, 2.9), (25, 18, 2.1))
        if small else ((17, 8, 2.4), (10, 14, 3.6), (37, 15, 2.6), (27, 18, 3.0), (32, 21, 1.7))
    )
    for i, (x, y, r) in enumerate(flowers):
        x, y, r = x * s, y * s, r * s
        _tuft(draw, x, y + r * 1.4, r * 1.9, i, 0.34)
        for j in range(7):
            angle = math.tau * j / 7 + i
            px, py = x + 0.65 * r * math.cos(angle), y + 0.53 * r * math.sin(angle)
            color = "#fffce5" if i % 2 else "#ffe076"
            draw.ellipse((px - r * 0.34, py - r * 0.32, px + r * 0.34, py + r * 0.32), fill=color)
        draw.ellipse((x - r * 0.32, y - r * 0.26, x + r * 0.32, y + r * 0.28), fill="#e79922")
    return canvas.resize((48 * scale, 28 * scale), Image.Resampling.LANCZOS), (24 * scale, 14 * scale)


def meadow_grass(tile_w: int, tile_h: int, period: int) -> np.ndarray:
    # A diamond lattice wraps vertically with a half-width horizontal shift.
    width, height = 2 * period * tile_w, period * tile_h
    y, x = np.mgrid[:height, :width].astype(np.float32)
    u = (y + 0.5) / (2 * height) + (x + 0.5) / width
    v = (y + 0.5) / (2 * height) - (x + 0.5) / width
    rng = np.random.default_rng(1756)
    tone = _light(u, v, rng) if period > 1 else np.full_like(u, 0.49)
    scale = 3
    size = width * scale, height * scale
    canvas = Image.fromarray(_colors(tone)).resize(size, Image.Resampling.BILINEAR)
    draw = ImageDraw.Draw(canvas)
    for seed in range(period**2 * 21):
        cx = rng.integers(width)
        cy = rng.integers(height)
        length = 3 + 14 * rng.random() ** 4
        for row in (-1, 0, 1):
            px = (cx + row * width // 2) % width
            py = cy + row * height
            for left in (px - width, px, px + width):
                if -32 < left < width + 32 and -32 < py < height + 32:
                    _tuft(draw, left * scale, py * scale, length * scale, seed, tone[cy, cx])
    return np.asarray(canvas.resize((width, height), Image.Resampling.LANCZOS))

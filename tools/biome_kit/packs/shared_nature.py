"""Meadow and earth materials, transitions, decals, trees and boulders."""

from __future__ import annotations

import numpy as np
from PIL import Image

from ..meadow import daisies, grass_id
from ..model import PackSpec, Sprite, SpriteMap
from ..props import basin_frames, chroma_key_magenta, crop_scale_shadow, flip_prop, sheet_cell, visible_crop
from ..sampling import load_pixels, make_seamless_wrap
from ..terrain import EARTH_BRIGHTNESS, grass_tiles, ground_sprites, material_tiles
from ..transitions import soil_sprites


def build(spec: PackSpec) -> SpriteMap:
    sprites = {grass_id(*phase): sprite for phase, sprite in grass_tiles(*spec.tile_size).items()}
    sprites.update(ground_sprites(16, spec, "ground_dirt", brightness=EARTH_BRIGHTNESS, contrast=1.06))
    sprites.update(soil_sprites(80, spec, "ground_dirt", brightness=EARTH_BRIGHTNESS))
    _decals(spec, sprites)
    _trees(spec, sprites)
    _bamboo_floor(spec, sprites)
    _understory(spec, sprites)
    return {**sprites, 73: basin_frames(sprites[73])}


def _decals(spec: PackSpec, sprites: dict[int, Sprite]) -> None:
    scale = spec.scale
    # 248..253: Flat non-blocking ground accents.
    raw_dec = load_pixels(spec.source("ground_decals_2x2"))
    dec_std = chroma_key_magenta(raw_dec, lo=16.0, hi=85.0, foliage_mode="none")
    dec_aut = chroma_key_magenta(raw_dec, lo=14.0, hi=75.0, foliage_mode="autumn")

    def make_flat_decal(
        cell_rgba: np.ndarray,
        target_w_log: int,
        alpha_mul: float,
        rgb_tint: tuple[float, float, float] = (1.0, 1.0, 1.0),
    ) -> Sprite:
        im = Image.fromarray(visible_crop(cell_rgba, threshold=22))
        tw = max(4, int(round(target_w_log * scale)))
        th = max(4, int(round(im.height * (tw / im.width))))
        im_s = im.resize((tw, th), Image.Resampling.LANCZOS)
        tint = np.array((*rgb_tint, alpha_mul), dtype=np.float32)
        pixels = np.asarray(im_s, dtype=np.float32) * tint
        im_s = Image.fromarray(np.clip(pixels.round(), 0, 255).astype(np.uint8))
        return im_s, (tw // 2, th // 2)

    sprites[248] = make_flat_decal(
        sheet_cell(dec_std, 0), 50, 0.78, (0.90, 0.87, 0.80)
    )  # sunken weathered flagstones
    sprites[249] = make_flat_decal(
        sheet_cell(dec_aut, 1), 48, 0.82, (0.92, 0.86, 0.78)
    )  # subtle fallen autumn leaves
    sprites[250] = make_flat_decal(
        sheet_cell(dec_std, 2), 48, 0.82, (0.94, 0.91, 0.86)
    )  # courtyard gravel & pebbles
    sprites[251] = daisies(scale)
    sprites[252] = flip_prop(sprites[248])  # flipped stepping flagstones
    sprites[253] = daisies(scale, small=True)


def _trees(spec: PackSpec, sprites: dict[int, Sprite]) -> None:
    scale = spec.scale
    # 64..66: Towering courtyard pine, cypress, and autumn maple trees
    raw_t = load_pixels(spec.source("trees_2x2"))
    t_grn = chroma_key_magenta(raw_t, lo=10.0, hi=58.0, foliage_mode="green")
    t_aut = chroma_key_magenta(raw_t, lo=14.0, hi=72.0, foliage_mode="autumn")
    for index, (height, radius) in enumerate(((248, 48), (262, 42), (232, 48))):
        cell = sheet_cell(t_aut if index == 2 else t_grn, index)
        sprites[64 + index] = crop_scale_shadow(
            cell, height * scale, 0.94, radius * scale, radius * scale // 2, scale
        )

    # 67 & 256..261: Tall, slender, airy emerald bamboo grove variants (upright, arching, twin-tiered, curving + flips)
    raw_b = load_pixels(spec.source("bamboo_grove_2x2"))
    b_grn = chroma_key_magenta(raw_b, lo=18.0, hi=72.0, foliage_mode="green").astype(np.float32)
    # Rich emerald-jade color grade & anti-halo defringe on fine pointed leaves (eliminates pale magenta/grey edge fringe).
    b_rgb = b_grn[:, :, :3]
    b_a = b_grn[:, :, 3]
    b_rgb *= (0.80, 0.90, 1.04)
    edge_m = (b_a > 0.0) & (b_a < 235.0)
    if np.any(edge_m):
        b_rgb[edge_m, 0] *= 0.65
        b_rgb[edge_m, 1] *= 0.84
        b_rgb[edge_m, 2] *= 0.60
    b_grn[:, :, :3] = np.clip(b_rgb, 0.0, 255.0)
    b_grn = np.round(b_grn).astype(np.uint8)
    # Anchor the leaning crowns at the foot of the canes.
    canes = ((67, 274, 0.53), (256, 260, 0.79), (257, 282, 0.5), (258, 254, 0.34))
    for index, (sid, height, foot) in enumerate(canes):
        sprites[sid] = crop_scale_shadow(
            sheet_cell(b_grn, index), height * scale, 0.98, 28 * scale, 14 * scale, scale, foot
        )
    sprites[259] = flip_prop(sprites[256])
    sprites[260] = flip_prop(sprites[257])
    sprites[261] = flip_prop(sprites[258])


def _bamboo_floor(spec: PackSpec, sprites: dict[int, Sprite]) -> None:
    # Cool the moss in shade while keeping the fallen leaves and patches of sunlight warm.
    moss = make_seamless_wrap(load_pixels(spec.source("ground_bamboo_moss")))
    shade = np.clip((180 - moss[:, :, 1:2]) / 95, 0, 1)
    moss += shade * np.array([-34, -9, 17], dtype=np.float32)
    tiles = material_tiles(moss, *spec.tile_size, period=8)
    sprites.update({320 + x + y * 8: sprite for (x, y), sprite in tiles.items()})

    scale = spec.scale
    plants = chroma_key_magenta(load_pixels(spec.source("bamboo_understory_2x2")), foliage_mode="green")
    # Dwarf bamboo, ferns, mossy rocks and young canes, with smaller shaded clumps between them.
    for index, height in enumerate((47, 51, 54, 63)):
        cell = sheet_cell(plants, index)
        cell[:, :, :3] = cell[:, :, :3] * (0.77, 0.85, 0.93)
        sprites[384 + index] = crop_scale_shadow(cell, height * scale, 0.79, 38 * scale, 17 * scale, scale)
        shaded = cell.copy()
        shaded[:, :, :3] = cell[:, :, :3] * (0.62, 0.78, 0.88)
        sprites[388 + index] = crop_scale_shadow(
            shaded, round(height * 0.78 * scale), 0.79, 30 * scale, 14 * scale, scale
        )

    # Each entrance panel spans two cells. Anchor the near post, keeping the moss at its feet.
    gate = chroma_key_magenta(load_pixels(spec.source("bamboo_gate_2x1")), foliage_mode="green")
    gate[:, :, :3] = gate[:, :, :3] * (0.81, 0.84, 0.88)
    left, right = np.hsplit(gate, 2)
    sprites[392] = crop_scale_shadow(left, 78 * scale, 0.90, 21 * scale, 10 * scale, scale, 0.84)
    sprites[393] = crop_scale_shadow(right, 74 * scale, 0.89, 21 * scale, 10 * scale, scale, 0.69)


def _understory(spec: PackSpec, sprites: dict[int, Sprite]) -> None:
    scale = spec.scale
    # 68..73: Tall meadow grass, wildflowers & mossy boulders
    raw_n = load_pixels(spec.source("props_nature_2x2"))
    rn_g = chroma_key_magenta(raw_n, lo=10.0, hi=55.0, foliage_mode="green")
    meadow = chroma_key_magenta(load_pixels(spec.source("meadow_clumps_2x1")), foliage_mode="green")
    meadow[:, :, :3] = meadow[:, :, :3] * (0.69, 0.78, 0.89)
    for sid, tuft in zip((68, 70), np.hsplit(meadow, 2)):
        sprites[sid] = crop_scale_shadow(tuft, 42 * scale, 0.77, 31 * scale, 15 * scale, scale)
        sprites[sid + 1] = flip_prop(sprites[sid])
    sprites[72] = crop_scale_shadow(sheet_cell(rn_g, 2), 66 * scale, 0.82, 32 * scale, 16 * scale, scale)
    sprites[73] = crop_scale_shadow(sheet_cell(rn_g, 3), 64 * scale, 0.82, 32 * scale, 16 * scale, scale)

    # 74: Taihu scholar rock from props_ext_3x3 (row 1, col 0)
    raw_ext = load_pixels(spec.source("props_ext_3x3"))
    rock = chroma_key_magenta(sheet_cell(raw_ext, 3, side=3), lo=10, hi=55, foliage_mode="green")
    sprites[74] = crop_scale_shadow(rock, 92 * scale, 0.88, 26 * scale, 13 * scale, scale)

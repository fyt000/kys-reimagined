"""Compile the shared C++ terrain layout to blended banks, bridges, frozen winter ice and animated water."""

from __future__ import annotations

import io
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from PIL import Image

from ..archive import CENTER_OFFSET_Y
from ..meadow import grass_id
from ..model import LOGICAL_TILE_W, Animation, GroundTiles, PackSpec, Sprite, SpriteMap
from ..props import chroma_key_magenta, crop_scale_shadow, sheet_cell, visible_crop
from ..sampling import diamond_coordinates, load_pixels, make_seamless_wrap, sample_bilinear_wrap, smoothstep
from ..terrain import bank_materials, ground_sprite, make_seamless_ground_tiles, material_tiles, periodic_sprites

GRID = 64
NATURAL_BLEND_BASE = 32
WATER_PLANT_BASE = 4148
SHORE_CLUSTER_BASE = 4152
SNOW_BLEND_BASE = 4448
SNOW_FIELD_BASE = SNOW_BLEND_BASE + GRID * GRID
SNOW_TRACK_BASE = SNOW_FIELD_BASE + 16


def read_layout(layout_path: Path) -> np.ndarray:
    """Return the layout with a one-cell neighborhood border. Rail tiles use the bridge deck."""
    rows = layout_path.read_text(encoding="utf-8").strip().removeprefix('R"(').removesuffix(')"').splitlines()
    if len(rows) != GRID or any(len(row) != GRID or set(row) - set("GDWFBR") for row in rows):
        raise ValueError(f"[kit-riverside] Invalid {GRID}x{GRID} material grid in {layout_path}")
    if len(set(rows[:9])) != 1 or len(set(rows[-9:])) != 1:
        raise ValueError(f"[kit-riverside] The outer nine rows at each river end must match in {layout_path}")
    return np.pad(np.array([list(row.replace("R", "B")) for row in rows]), 1, mode="edge")


def wet_corner_mask(neighbors: np.ndarray) -> int:
    """Bits NW, NE, SE, SW: every cell touching a wet corner must be deep water."""
    wet = neighbors == "W"
    corners = (wet[:2, :2], wet[:2, 1:], wet[1:, 1:], wet[1:, :2])
    return sum(1 << i for i, corner in enumerate(corners) if corner.all())


def water_animation_tiles(layout: np.ndarray) -> set[tuple[int, int, int]]:
    tiles = {
        (wet_corner_mask(layout[y : y + 3, x : x + 3]), x % 4, y % 4)
        for y in range(GRID)
        for x in range(GRID)
        if layout[y + 1, x + 1] == "W"
    }
    # The ferry hub uses this pack independently of the battle layout. Its
    # straight north bank ends at row 22, with only the two north corners wet.
    tiles.update((15, x, y) for y in range(4) for x in range(4))
    tiles.update((3, x, 22 % 4) for x in range(4))
    return tiles


def make_riverside_water_frames(tile_w: int, tile_h: int, tx: int, ty: int, mask: int) -> list[Image.Image]:
    """Make six synchronized glint overlays whose alpha tapers to zero at dry edges."""
    fx, fy, inside = diamond_coordinates(tile_w, tile_h, extent=1.0)
    x, y = np.clip(fx, 0.0, 1.0), np.clip(fy, 0.0, 1.0)
    nw, ne, se, sw = (float(bool(mask & (1 << i))) for i in range(4))
    corner_depth = (nw * (1 - x) + ne * x) * (1 - y) + (sw * (1 - x) + se * x) * y
    interior = 16.0 * x * (1 - x) * y * (1 - y)
    depth = np.clip(1.45 * corner_depth + 0.42 * interior, 0.0, 1.0)
    depth *= depth * (3.0 - 2.0 * depth)

    tau = 2.0 * np.pi
    u, v = tau * (tx + fx) / 4, tau * (ty + fy) / 4
    drift = 8.0 * u + 5.0 * v + 1.25 * np.cos(2.0 * u - 2.0 * v) + 0.55 * np.sin(3.0 * u + 7.0 * v)
    broken = np.clip(0.52 + 0.32 * np.cos(2.0 * u + 3.0 * v) + 0.24 * np.sin(5.0 * u - 3.0 * v), 0.0, 1.0)
    surface_detail = 13.0 * u + 7.0 * v + 0.7 * np.sin(4.0 * u + 2.0 * v)
    rgba = np.zeros((tile_h * 2, tile_w * 2, 4), dtype=np.uint8)
    rgba[..., :3] = (161, 224, 218)
    frames = []
    for frame in range(6):
        phase = tau * frame / 6
        crest = (0.5 + 0.5 * np.cos(drift - phase)) ** 8
        fine = (0.5 + 0.5 * np.cos(surface_detail - phase)) ** 10
        alpha = depth * (0.16 * crest * broken + 0.038 * fine)
        rgba[..., 3] = np.where(inside, np.round(255.0 * alpha), 0).astype(np.uint8)
        frames.append(Image.fromarray(rgba.copy()))
    return frames


def _winter_banks(snow: GroundTiles, dirt: GroundTiles) -> tuple[GroundTiles, GroundTiles]:
    """Mute the snow drifts and retain a cooler, compacted trail to each crossing."""
    field, track = {}, {}
    for phase, (image, anchor) in snow.items():
        pixels = np.asarray(image, dtype=np.float32)
        powder = pixels[..., :3] * 0.24 + np.array([174, 181, 185], np.float32)
        grit = np.asarray(dirt[phase][0], dtype=np.float32)[..., 1:2] - 125
        packed = powder + 0.32 * grit - np.array([29, 24, 20], np.float32)
        field[phase] = ground_sprite(powder, pixels[..., 3] > 0, anchor)
        track[phase] = ground_sprite(packed, pixels[..., 3] > 0, anchor)
    return field, track


def _extract_shore_props(raw_props: np.ndarray, scale: int) -> dict[int, Sprite]:
    sprites: dict[int, Sprite] = {}
    for idx, (height, anchor_y, shadow_x, shadow_y) in enumerate(
        (
            (49, 0.91, 14, 8),
            (28, 0.80, 18, 9),
            (43, 0.89, 15, 8),
            (37, 0.85, 19, 9),
        )
    ):
        mode = "green" if idx == 0 else ("autumn" if idx == 3 else "none")
        cell = chroma_key_magenta(sheet_cell(raw_props, idx), lo=14.0, hi=74.0, foliage_mode=mode)
        sprites[4144 + idx] = crop_scale_shadow(
            cell, height * scale, anchor_y, shadow_x * scale, shadow_y * scale, scale
        )
    return sprites


def _extract_water_plants(raw_plants: np.ndarray, scale: int) -> dict[int, Sprite]:
    """Extract flat water-surface lily pads and aquatic grass decals centered on the tile diamond."""
    sprites: dict[int, Sprite] = {}
    for idx, target_w in enumerate((56, 62, 58, 60)):
        rgba = chroma_key_magenta(sheet_cell(raw_plants, idx), lo=10.0, hi=62.0, foliage_mode="green")
        cropped = Image.fromarray(visible_crop(rgba))
        w = target_w * scale
        h = max(1, round(cropped.height * (w / cropped.width)))
        resized = cropped.resize((w, h), Image.Resampling.LANCZOS)
        # Soften alpha slightly so aquatic plants sit gently in the water surface.
        arr = np.asarray(resized, dtype=np.float32)
        arr[..., 3] *= 0.92
        img = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))
        sprites[WATER_PLANT_BASE + idx] = img, (w // 2, h // 2)
    return sprites


def _shore_clusters(props: dict[int, Sprite], scale: int) -> dict[int, Sprite]:
    """Layer the small shoreline plants around stones, sharing a single ground pivot."""
    cattail, stone, sedge = 4144, 4145, 4147
    arrangements = (
        ((cattail, -15, -4, 0.74), (cattail, 3, 0, 1.12), (stone, 19, 5, 0.49)),
        ((sedge, -20, -6, 1.16), (stone, 1, 0, 1.32), (cattail, 23, 4, 0.64)),
        ((stone, 14, -2, 0.92), (sedge, -10, 0, 1.09), (sedge, 8, 4, 0.61)),
        ((sedge, 11, -4, 0.68), (sedge, -6, 0, 1.2), (stone, -21, 5, 0.47)),
    )
    result = {}
    for i, group in enumerate(arrangements):
        layers = []
        for sid, dx, dy, size in group:
            image, (ax, ay) = props[sid]
            part = image.resize((round(image.width * size), round(image.height * size)), Image.Resampling.LANCZOS)
            layers.append((part, dx * scale - round(ax * size), dy * scale - round(ay * size)))
        left = min(x for _, x, _ in layers)
        top = min(y for _, _, y in layers)
        width = max(x + image.width for image, x, _ in layers) - left
        height = max(y + image.height for image, _, y in layers) - top
        canvas = Image.new("RGBA", (width, height))
        for image, x, y in layers:
            canvas.alpha_composite(image, (x - left, y - top))
        result[SHORE_CLUSTER_BASE + i] = canvas, (-left, -top)
    return result


def build(spec: PackSpec) -> SpriteMap:
    tile_w, tile_h = spec.tile_size
    assert spec.layout is not None
    river, dirt, grass = bank_materials(spec)
    wood = make_seamless_ground_tiles(spec.source("bridge_wood"), tile_w, tile_h)
    snow = make_seamless_ground_tiles(spec.source("bank_snow"), tile_w, tile_h, brightness=1.08, contrast=1.02)
    props = _bridge_and_props(spec)
    props.update(_extract_water_plants(load_pixels(spec.source("water_plants")), spec.scale))
    return _assemble_pack(
        read_layout(spec.layout),
        spec.tile_size,
        river=river,
        ice_source=spec.source("ice_water"),
        ford_source=spec.source("ford_cobbles"),
        dirt=dirt,
        grass=grass,
        wood=wood,
        snow=snow,
        props=props,
    )


def build_from_packs(
    spec: PackSpec,
    resource_dir: Path,
    *,
    ford_source: Path | None = None,
    ice_source: Path | None = None,
    props_source: Path | None = None,
    water_plants_source: Path | None = None,
) -> tuple[SpriteMap, set[int]]:
    """Recompile riverside terrain blends directly from tracked kit-*.zip archives."""
    assert spec.layout is not None
    scale = spec.scale

    def read_zip_sprites(zip_name: str, ids: list[int]) -> dict[int, Sprite]:
        pack_path = resource_dir / zip_name
        if not pack_path.is_file():
            raise ValueError(f"[kit-riverside] Missing tracked pack for --from-packs: {pack_path}")
        with ZipFile(pack_path) as zf:
            anchors: dict[int, tuple[int, int]] = {}
            for line in zf.read("index.txt").decode("utf-8").splitlines():
                if ":" not in line:
                    continue
                key, value = line.split(":", 1)
                dx, dy = (int(part.strip()) for part in value.split(","))
                anchors[int(key.strip())] = (dx * scale, (dy - CENTER_OFFSET_Y) * scale)
            out: dict[int, Sprite] = {}
            for sid in ids:
                with Image.open(io.BytesIO(zf.read(f"{sid}.webp"))) as image:
                    out[sid] = (image.convert("RGBA"), anchors[sid])
            return out

    def read_periodic(zip_name: str, base: int) -> GroundTiles:
        loaded = read_zip_sprites(zip_name, list(range(base, base + 16)))
        return {(tx, ty): loaded[base + tx + ty * 4] for ty in range(4) for tx in range(4)}

    river = read_periodic("kit-riverside.zip", 0)
    meadow = {(x, y): grass_id(x, y) for y in range(8) for x in range(8)}
    loaded = read_zip_sprites("kit-shared-nature.zip", list(meadow.values()))
    grass = {phase: loaded[sid] for phase, sid in meadow.items()}
    dirt = read_periodic("kit-shared-nature.zip", 16)
    wood = read_periodic("kit-mountain-sect.zip", 288)
    snow = read_periodic("kit-snow-mountain.zip", 0)
    prop_ids = [4130, 4136, 4138]
    if props_source is None:
        prop_ids.extend(range(4144, 4148))
    if water_plants_source is None:
        prop_ids.extend(range(WATER_PLANT_BASE, WATER_PLANT_BASE + 4))
    props = read_zip_sprites("kit-riverside.zip", prop_ids)
    if props_source is not None:
        props.update(_extract_shore_props(load_pixels(props_source), scale))
    if water_plants_source is not None:
        props.update(_extract_water_plants(load_pixels(water_plants_source), scale))
    materials = resource_dir.parent / "biome-materials"
    return _assemble_pack(
        read_layout(spec.layout),
        spec.tile_size,
        river=river,
        ice_source=ice_source or materials / "river-ice.webp",
        ford_source=ford_source or materials / "river-shoal.webp",
        dirt=dirt,
        grass=grass,
        wood=wood,
        snow=snow,
        props=props,
    ), {*range(16), *prop_ids}


def _assemble_pack(
    layout: np.ndarray,
    tile_size: tuple[int, int],
    *,
    river: GroundTiles,
    ice_source: Path,
    ford_source: Path,
    dirt: GroundTiles,
    grass: GroundTiles,
    wood: GroundTiles,
    snow: GroundTiles,
    props: dict[int, Sprite],
) -> SpriteMap:
    tile_w, tile_h = tile_size
    powder, track = _winter_banks(snow, dirt)
    ice = make_seamless_wrap(load_pixels(ice_source))
    shoal = make_seamless_wrap(load_pixels(ford_source))
    # Keep the shared periodic gravel block for kit consumers outside the authored battlefield.
    sprites: dict[int, Sprite | Animation] = periodic_sprites(16, material_tiles(shoal, tile_w, tile_h))
    for (tx, ty), item in river.items():
        periodic = tx + ty * 4
        sprites[periodic] = item
        sprites[SNOW_FIELD_BASE + periodic] = powder[tx, ty]
        sprites[SNOW_TRACK_BASE + periodic] = track[tx, ty]

    fx, fy, inside = diamond_coordinates(tile_w, tile_h, center=0.0)
    for base, meadow, road in ((NATURAL_BLEND_BASE, grass, dirt), (SNOW_BLEND_BASE, powder, track)):
        sprites.update(_build_blends(
            layout, {"G": meadow, "D": road, "W": river, "B": wood},
            base, tile_size, fx, fy, inside, shoal, ice,
        ))

    for mask, tx, ty in sorted(water_animation_tiles(layout)):
        sprites[4160 + mask * 16 + tx + ty * 4] = (
            make_riverside_water_frames(tile_w, tile_h, tx, ty, mask),
            (tile_w, tile_h),
        )

    sprites.update(props)
    sprites.update(_shore_clusters(props, tile_w // LOGICAL_TILE_W))
    return sprites


def _build_blends(
    layout: np.ndarray,
    materials: dict[str, GroundTiles],
    blend_base: int,
    tile_size: tuple[int, int],
    fx: np.ndarray,
    fy: np.ndarray,
    inside: np.ndarray,
    shoal: np.ndarray,
    ice: np.ndarray,
) -> dict[int, Sprite]:
    # The meadow wraps after eight tiles, the winter bank and other materials after four.
    pixels = {
        kind: {phase: np.asarray(sprite[0], dtype=np.float32)[..., :3] for phase, sprite in tiles.items()}
        for kind, tiles in materials.items()
    }
    palette = {
        (x, y): {kind: tiles[x, y] if kind == "G" else tiles[x % 4, y % 4] for kind, tiles in pixels.items()}
        for x, y in pixels["G"]
    }
    period = 4 if blend_base == SNOW_BLEND_BASE else 8
    tau = 2.0 * np.pi
    sprites: dict[int, Sprite] = {}
    for y in range(GRID):
        for x in range(GRID):
            neighbors = layout[y : y + 3, x : x + 3]
            if neighbors[1, 1] not in ("W", "F") and np.all(neighbors == neighbors[1, 1]):
                continue
            phase = (x % period, y % period)
            u = tau * (x % 4 + fx) / 4
            v = tau * (y % 4 + fy) / 4
            if neighbors[1, 1] == "B":
                rgb = _bridge_wear(neighbors, palette[phase], fx, fy, u, v)
                if rgb is None:
                    continue
            else:
                rgb = _shore(neighbors, palette[phase], fx, fy, u, v, x + fx, y + fy,
                             shoal, ice, blend_base == SNOW_BLEND_BASE)
            sprites[blend_base + x + y * GRID] = ground_sprite(rgb, inside, tile_size)
    return sprites


def _bridge_wear(
    neighbors: np.ndarray,
    palette: dict[str, np.ndarray],
    fx: np.ndarray,
    fy: np.ndarray,
    u: np.ndarray,
    v: np.ndarray,
    *,
    dry_keys: tuple[str, ...] = ("D", "G"),
) -> np.ndarray | None:
    if not any(bank in dry_keys for bank in (neighbors[1, 0], neighbors[1, 2], neighbors[0, 1], neighbors[2, 1])):
        return None
    rgb = palette["B"].copy()
    end_wear = 0.55 + 0.09 * np.sin(3.0 * v + 0.6) + 0.04 * np.sin(7.0 * v + 2.0 * u)
    side_wear = 0.46 + 0.07 * np.sin(3.0 * u - 0.4) + 0.04 * np.sin(7.0 * u + 2.0 * v)
    edges = (
        (neighbors[:, 0], fx + 0.5, fy, end_wear),
        (neighbors[:, 2], 0.5 - fx, fy, end_wear),
        (neighbors[0, :], fy + 0.5, fx, side_wear),
        (neighbors[2, :], 0.5 - fy, fx, side_wear),
    )
    for (before, bank, after), distance, along, wear_depth in edges:
        if bank not in dry_keys:
            continue
        # Keep the bank surface under the rail on dry ground, and taper it where the bank ends under the deck.
        dust = smoothstep(1.0 - distance / wear_depth)
        if before not in dry_keys:
            dust *= smoothstep((along + 0.5) / 0.50)
        if after not in dry_keys:
            dust *= smoothstep((0.5 - along) / 0.50)
        rgb = rgb * (1.0 - dust[..., None]) + palette[bank] * dust[..., None]
    return rgb


def _shore(
    neighbors: np.ndarray,
    palette: dict[str, np.ndarray],
    fx: np.ndarray,
    fy: np.ndarray,
    u: np.ndarray,
    v: np.ndarray,
    x: np.ndarray,
    y: np.ndarray,
    shoal: np.ndarray,
    ice: np.ndarray,
    frozen: bool,
) -> np.ndarray:
    nearby_materials = np.unique(neighbors)
    # World-space warping and interpolation give both sides of every shore seam the same weights.
    # Paper repeats whole material periods beyond the bank. Fade the warp out before that join.
    edge = 3.6 if frozen else 7.6
    interior = smoothstep((np.minimum(y, GRID - 1 - y) - edge) / 4)
    ripple = np.sin(5.3 * x + 3.2 * y) + 0.55 * np.sin(13.4 * y - 9.1 * x)
    sx = fx + 0.12 * np.sin(v + 0.3) + 0.06 * np.sin(2.0 * u + 3.0 * v)
    sy = fy + 0.12 * np.sin(u - 0.5) + 0.05 * np.cos(3.0 * u - 2.0 * v)
    sx += interior * (0.11 * np.sin(1.03 * y + x * 0.73) + 0.045 * ripple)
    sy += interior * (0.16 * np.sin(1.27 * x - y * 0.43) - 0.055 * ripple)
    ix = np.clip(np.floor(sx).astype(np.int32), -1, 0)
    iy = np.clip(np.floor(sy).astype(np.int32), -1, 0)
    wx = smoothstep(sx - ix)
    wy = smoothstep(sy - iy)
    weights = {kind: np.zeros_like(fx) for kind in nearby_materials}
    for ox, oy, sample_weight in (
        (0, 0, (1 - wx) * (1 - wy)),
        (1, 0, wx * (1 - wy)),
        (0, 1, (1 - wx) * wy),
        (1, 1, wx * wy),
    ):
        sampled = neighbors[iy + oy + 1, ix + ox + 1]
        for kind in nearby_materials:
            weights[kind] += sample_weight * (sampled == kind)

    # The deck casts a contact shadow in the water.
    board = np.minimum(weights.pop("B", 0.0), 0.98)
    for kind in weights:
        weights[kind] /= 1.0 - board

    dry = sum(palette[k] * weights[k][..., None] for k in ("G", "D") if k in weights)
    if "W" not in weights and "F" not in weights:
        return dry

    # Keep the entire channel in the same coordinate system, including the mixed shore tiles.
    # The painted stones already have sunlit tops and ripples, so sample in projected space.
    water = palette["W"]
    shoal_weight = weights.get("F", 0.0)
    wet = weights.get("W", 0.0) + shoal_weight
    bank = 4 * wet * (1 - wet)
    drift = np.sin(0.82 * x + 0.37 * y) + 0.52 * np.cos(1.26 * y - 0.42 * x)
    if frozen:
        cracks = sample_bilinear_wrap(ice, (x + 0.62 * drift + 0.32 * y) / 16,
                                     (y + 0.48 * np.sin(x * 0.77) - 0.38 * x) / 19)
        edge = np.array([50, 89, 107], np.float32) + (water - [12, 72, 76]) * 0.4
        water = edge + interior[..., None] * (cracks - edge + (8 * drift)[..., None])
        water += (bank * 0.54)[..., None] * (palette["G"] - water)
    else:
        water = water + (interior * (drift * 5 + ripple * 1.4))[..., None] * [0.55, 1.0, 0.85]
        water += bank[..., None] * [12, 32, 23]

    rgb = dry + water * wet[..., None]
    if "W" in weights and ("D" in weights or "G" in weights):
        # A broken strand of gravel and silt follows the waterline, thinning at the landings.
        gravel = sample_bilinear_wrap(shoal, (x - y) / 4.7, (x + y) / 5.7)
        strand = interior * bank * np.clip(0.53 + 0.27 * drift + 0.16 * ripple, 0, 1)
        if frozen:
            gravel = 0.64 * palette["G"] + 0.36 * gravel[..., 1:2]
        rgb += strand[..., None] * (gravel - rgb)
    if "F" in weights:
        stones = sample_bilinear_wrap(shoal, (y - x - 6.5) / 9.6 + 0.5, (x + y - 66.5) / 11.6 + 0.5)
        # Expose the raised stones, letting ribbons of moving water show between them.
        height = smoothstep((stones[..., 0] - 55) / 100)
        current = np.sin(2.8 * x + 0.76 * y + 1.35 * np.sin(y * 1.5) + 0.21 * ripple)
        exposed = np.clip(0.48 + 0.46 * height + 0.19 * current, 0.22, 1.0)
        if frozen:
            frost = 0.60 * palette["G"] + 0.40 * stones[..., 1:2]
            crossing = water + (0.48 + 0.4 * exposed)[..., None] * (frost - water)
        else:
            crossing = water + exposed[..., None] * (stones - water)
        rgb += shoal_weight[..., None] * (crossing - water)
    rgb *= np.expand_dims(1.0 - 0.42 * smoothstep(board) * wet, axis=-1)
    return rgb


def _bridge_and_props(spec: PackSpec) -> dict[int, Sprite]:
    sprites: dict[int, Sprite] = {}
    tile_w, _ = spec.tile_size
    scale = spec.scale
    # Paper projects the open timber face down the bridge axis. Each section has a centered post.
    rail_raw = load_pixels(spec.source("bridge_rail"))
    rail = Image.fromarray(chroma_key_magenta(rail_raw, lo=18.0, hi=85.0))
    rail_height = 52 * scale
    bay = rail.crop((78, 178, 434, 366)).resize((2 * tile_w, 44 * scale), Image.Resampling.LANCZOS)
    post = rail.crop((41, 164, 76, 373)).resize((15 * scale, rail_height), Image.Resampling.LANCZOS)
    for mask in (2, 8, 10):
        face = Image.new("RGBA", (2 * tile_w, rail_height))
        if mask & 8:
            face.alpha_composite(bay.crop((0, 0, tile_w, bay.height)), (0, 6 * scale))
        if mask & 2:
            face.alpha_composite(bay.crop((tile_w, 0, bay.width, bay.height)), (tile_w, 6 * scale))
        face.alpha_composite(post, (tile_w - post.width // 2, 0))
        sprites[32 + GRID * GRID + mask] = face, (tile_w, rail_height)

    sprites.update(_extract_shore_props(load_pixels(spec.source("shore_props")), scale))
    return sprites

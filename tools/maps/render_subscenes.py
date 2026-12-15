#!/usr/bin/env python3
from __future__ import annotations

import argparse
import sys
from pathlib import Path

from PIL import Image

from tools.art.sprite_archive import ArchiveAccessor, load_image_variants, load_offsets
from tools.maps.battle_maps import CONFIG_DIR, SIZE, BattleMap, Battlefield, SubMap, load_battle_maps, load_submaps

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUTPUT_DIR = ROOT / "output" / "subscenes"

TILE_W = 18
TILE_H = 9
CANVAS_WIDTH = SIZE * TILE_W * 2
CANVAS_HEIGHT = SIZE * TILE_H * 2

SUBSCENE_DRAW_LAYERS = ("earth", "building", "event", "decoration")
BATTLE_DRAW_LAYERS = ("earth", "building")
LAYER_ALIASES = {
    "earth": "earth",
    "floor": "earth",
    "building": "building",
    "buildings": "building",
    "event": "event",
    "events": "event",
    "decoration": "decoration",
    "decorations": "decoration",
}


class SmapArchive:
    def __init__(self, source_path: Path) -> None:
        self.source_path = source_path
        self.accessor = ArchiveAccessor(source_path)
        try:
            self.offsets = load_offsets(self.accessor)
        except Exception:
            self.accessor.close()
            raise
        self.cache: dict[int, list[Image.Image] | None] = {}
        self.missing_ids: set[int] = set()

    def close(self) -> None:
        self.accessor.close()

    def _load_variants(self, index: int) -> list[Image.Image] | None:
        if index <= 0 or index >= len(self.offsets):
            self.missing_ids.add(index)
            return None

        variants = load_image_variants(self.accessor, index)
        if not variants:
            self.missing_ids.add(index)
            return None
        return variants

    def draw(self, canvas: Image.Image, index: int, anchor_x: int, anchor_y: int, variant_frame: int) -> bool:
        variants = self.cache.get(index)
        if variants is None and index not in self.cache:
            variants = self._load_variants(index)
            self.cache[index] = variants

        if not variants:
            return False

        dx, dy = self.offsets[index]
        image = variants[variant_frame % len(variants)]
        alpha_composite_clipped(canvas, image, anchor_x - dx, anchor_y - dy)
        return True


def parse_args(argv=None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(prog="kys-tools render-map",
        description="Preview map YAML using separately supplied historical SMAP artwork."
    )
    parser.add_argument(
        "output_dir",
        nargs="?",
        default=str(DEFAULT_OUTPUT_DIR),
        help="Directory to write PNGs to. Defaults to output/subscenes.",
    )
    parser.add_argument(
        "--submap-id",
        dest="submap_ids",
        action="append",
        type=int,
        help="Submap ID to render. Repeat to render multiple IDs. If omitted, renders all submaps.",
    )
    parser.add_argument(
        "--battle-id",
        dest="battle_ids",
        action="append",
        type=int,
        help="Battle ID to render with its mapped battlefield. Repeat to render multiple battles.",
    )
    parser.add_argument(
        "--battlefield-id",
        dest="battlefield_ids",
        action="append",
        type=int,
        help="Battlefield ID to render directly. If no battle selectors are given, battle mode renders all referenced battlefields.",
    )
    parser.add_argument(
        "--mode",
        choices=("subscene", "battle", "both"),
        default="subscene",
        help="What to render. Default: subscene.",
    )
    parser.add_argument(
        "--layers",
        default="earth",
        help="Comma-separated subscene layers to draw: earth, building, event, decoration, or all. Default: earth.",
    )
    parser.add_argument(
        "--battle-layers",
        default="earth",
        help="Comma-separated battle-map layers to draw: earth, building, or all. Default: earth.",
    )
    parser.add_argument(
        "--smap-zip",
        type=Path,
        required=True,
        help="Path to a historical smap.zip or extracted tile directory. Bootstrap does not stage these files.",
    )
    parser.add_argument(
        "--config-dir",
        type=Path,
        default=CONFIG_DIR,
        help="Directory containing submap and battle YAML (default: config/).",
    )
    parser.add_argument(
        "--variant-frame",
        type=int,
        default=0,
        help="Frame index to use for animated smap tiles. Default: 0.",
    )
    parser.add_argument(
        "--opaque-background",
        action="store_true",
        help="Fill the canvas with opaque black instead of transparency.",
    )
    return parser.parse_args(argv)


def parse_layers(raw: str, allowed_layers: tuple[str, ...]) -> tuple[str, ...]:
    parts = [part.strip().lower() for part in raw.split(",") if part.strip()]
    if not parts:
        raise ValueError("at least one layer must be specified")
    if "all" in parts:
        return allowed_layers

    resolved: list[str] = []
    for part in parts:
        layer = LAYER_ALIASES.get(part)
        if layer is None or layer not in allowed_layers:
            valid = ", ".join(sorted(set(LAYER_ALIASES) | {"all"}))
            raise ValueError(f"unknown layer '{part}'. Valid values: {valid}")
        if layer not in resolved:
            resolved.append(layer)
    return tuple(resolved)


def whole_earth_position(x: int, y: int) -> tuple[int, int]:
    return (-y * TILE_W + x * TILE_W + SIZE * TILE_W, y * TILE_H + x * TILE_H + 2 * TILE_H)


def alpha_composite_clipped(canvas: Image.Image, overlay: Image.Image, left: int, top: int) -> None:
    if left >= canvas.width or top >= canvas.height:
        return
    if left + overlay.width <= 0 or top + overlay.height <= 0:
        return

    src_left = max(0, -left)
    src_top = max(0, -top)
    dest_left = max(0, left)
    dest_top = max(0, top)
    width = min(canvas.width - dest_left, overlay.width - src_left)
    height = min(canvas.height - dest_top, overlay.height - src_top)
    if width <= 0 or height <= 0:
        return

    cropped = overlay.crop((src_left, src_top, src_left + width, src_top + height))
    canvas.alpha_composite(cropped, (dest_left, dest_top))


def iter_diagonal_tiles() -> list[tuple[int, int]]:
    out: list[tuple[int, int]] = []
    for sum_xy in range(0, SIZE * 2 - 1):
        x_start = max(0, sum_xy - (SIZE - 1))
        x_end = min(SIZE - 1, sum_xy)
        for x in range(x_start, x_end + 1):
            out.append((x, sum_xy - x))
    return out


DIAGONAL_TILES = iter_diagonal_tiles()


def render_submap(
    snapshot: SubMap,
    smap: SmapArchive,
    layers: tuple[str, ...],
    variant_frame: int,
    opaque_background: bool,
) -> Image.Image:
    background_alpha = 255 if opaque_background else 0
    canvas = Image.new("RGBA", (CANVAS_WIDTH, CANVAS_HEIGHT), (0, 0, 0, background_alpha))
    enabled = set(layers)

    if "earth" in enabled:
        for x, y in DIAGONAL_TILES:
            earth = snapshot.earth(x, y)
            if earth <= 0:
                continue
            if snapshot.heights[y * SIZE + x] > 2:
                continue
            anchor_x, anchor_y = whole_earth_position(x, y)
            smap.draw(canvas, earth, anchor_x, anchor_y, variant_frame)

    for x, y in DIAGONAL_TILES:
        anchor_x, anchor_y = whole_earth_position(x, y)
        building_height = snapshot.heights[y * SIZE + x]

        if "earth" in enabled:
            earth = snapshot.earth(x, y)
            if earth > 0 and building_height > 2:
                smap.draw(canvas, earth, anchor_x, anchor_y, variant_frame)

        if "building" in enabled:
            building = snapshot.building(x, y)
            if building > 0:
                smap.draw(canvas, building, anchor_x, anchor_y - building_height, variant_frame)

        if "event" in enabled:
            event_pic = snapshot.event_tiles.get((x, y), 0)
            if event_pic > 0:
                smap.draw(canvas, event_pic, anchor_x, anchor_y - building_height, variant_frame)

        if "decoration" in enabled:
            decoration, height = snapshot.decorations.get((x, y), (0, 0))
            if decoration > 0:
                smap.draw(canvas, decoration, anchor_x, anchor_y - height, variant_frame)

    return canvas


def render_battlefield(
    snapshot: Battlefield,
    smap: SmapArchive,
    layers: tuple[str, ...],
    variant_frame: int,
    opaque_background: bool,
) -> Image.Image:
    background_alpha = 255 if opaque_background else 0
    canvas = Image.new("RGBA", (CANVAS_WIDTH, CANVAS_HEIGHT), (0, 0, 0, background_alpha))
    enabled = set(layers)

    if "earth" in enabled:
        for x in range(SIZE):
            for y in range(SIZE):
                earth = snapshot.earth(x, y)
                if earth <= 0:
                    continue
                anchor_x, anchor_y = whole_earth_position(x, y)
                smap.draw(canvas, earth, anchor_x, anchor_y, variant_frame)

    if "building" in enabled:
        for x, y in DIAGONAL_TILES:
            building = snapshot.building(x, y)
            if building <= 0:
                continue
            anchor_x, anchor_y = whole_earth_position(x, y)
            smap.draw(canvas, building, anchor_x, anchor_y, variant_frame)

    return canvas


def layer_suffix(layers: tuple[str, ...]) -> str:
    if tuple(layers) == SUBSCENE_DRAW_LAYERS or tuple(layers) == BATTLE_DRAW_LAYERS:
        return "all"
    return "-".join(layers)


def select_submap_rows(rows: list[SubMap], requested_ids: set[int]) -> list[SubMap]:
    selected_rows = [row for row in rows if not requested_ids or row.submap_id in requested_ids]
    if requested_ids:
        found_ids = {row.submap_id for row in selected_rows}
        missing_ids = sorted(requested_ids - found_ids)
        if missing_ids:
            raise ValueError(f"unknown submap IDs: {', '.join(str(value) for value in missing_ids)}")
    return selected_rows


def select_battle_targets(
    battle_rows: list[BattleMap],
    battle_ids: set[int],
    battlefield_ids: set[int],
    available_fields: set[int],
) -> tuple[list[BattleMap], list[int]]:
    selected_battles: list[BattleMap] = []
    if battle_ids:
        selected_battles = [row for row in battle_rows if row.battle_id in battle_ids]
        found_battle_ids = {row.battle_id for row in selected_battles}
        missing_battle_ids = sorted(battle_ids - found_battle_ids)
        if missing_battle_ids:
            raise ValueError(f"unknown battle IDs: {', '.join(str(value) for value in missing_battle_ids)}")

    if battlefield_ids:
        invalid_field_ids = sorted(battlefield_ids - available_fields)
        if invalid_field_ids:
            raise ValueError(f"unknown battlefield IDs: {', '.join(str(value) for value in invalid_field_ids)}")
        selected_fields = sorted(battlefield_ids)
    elif not selected_battles:
        selected_fields = sorted({row.battlefield_id for row in battle_rows})
    else:
        selected_fields = []

    return selected_battles, selected_fields


def main(argv=None) -> int:
    args = parse_args(argv)
    try:
        subscene_layers = parse_layers(args.layers, SUBSCENE_DRAW_LAYERS)
        battle_layers = parse_layers(args.battle_layers, BATTLE_DRAW_LAYERS)
        output_dir = Path(args.output_dir).resolve()
        output_dir.mkdir(parents=True, exist_ok=True)

        smap_source = args.smap_zip.resolve()
        smap = SmapArchive(smap_source)
        try:
            written_files: list[Path] = []
            summary_parts: list[str] = []

            if args.mode in {"subscene", "both"}:
                rows = load_submaps(args.config_dir)
                requested_ids = set(args.submap_ids or [])
                selected_rows = select_submap_rows(rows, requested_ids)
                suffix = layer_suffix(subscene_layers)
                for row in selected_rows:
                    image = render_submap(row, smap, subscene_layers, args.variant_frame, args.opaque_background)
                    output_path = output_dir / f"{row.submap_id:03d}_{suffix}.png"
                    image.save(output_path)
                    written_files.append(output_path)
                summary_parts.append(f"{len(selected_rows)} submap PNG(s) layers={suffix}")

            if args.mode in {"battle", "both"}:
                battle_rows, fields = load_battle_maps(args.config_dir)
                selected_battles, selected_fields = select_battle_targets(
                    battle_rows,
                    set(args.battle_ids or []),
                    set(args.battlefield_ids or []),
                    set(fields),
                )

                suffix = layer_suffix(battle_layers)

                for row in selected_battles:
                    snapshot = fields[row.battlefield_id]
                    image = render_battlefield(snapshot, smap, battle_layers, args.variant_frame, args.opaque_background)
                    output_path = output_dir / f"battle_{row.battle_id:03d}_field_{row.battlefield_id:03d}_{suffix}.png"
                    image.save(output_path)
                    written_files.append(output_path)

                for battlefield_id in selected_fields:
                    snapshot = fields[battlefield_id]
                    image = render_battlefield(snapshot, smap, battle_layers, args.variant_frame, args.opaque_background)
                    output_path = output_dir / f"battlefield_{battlefield_id:03d}_{suffix}.png"
                    image.save(output_path)
                    written_files.append(output_path)

                summary_parts.append(
                    f"{len(selected_battles)} battle PNG(s) + {len(selected_fields)} battlefield PNG(s) layers={suffix}"
                )

            print(f"rendered {', '.join(summary_parts)} to {output_dir} using smap={smap_source.name}")
            if smap.missing_ids:
                sample = ", ".join(str(value) for value in sorted(smap.missing_ids)[:10])
                print(
                    f"skipped {len(smap.missing_ids)} missing smap tile id(s): {sample}",
                    file=sys.stderr,
                )
        finally:
            smap.close()
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())

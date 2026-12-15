#!/usr/bin/env python3
"""Pack optional historical tiles for YAML previews with render-map."""
from __future__ import annotations

import argparse
import tempfile
import zipfile
from pathlib import Path

from tools.maps.battle_maps import CONFIG_DIR, load_battle_maps, load_submaps

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SOURCE = ROOT / "tmp" / "asset-sources" / "smap"
DEFAULT_OUTPUT = ROOT / "output" / "assets" / "smap.chess-battle.zip"


def submap_tiles(config_dir: Path) -> set[int]:
    tiles = set()
    for scene in load_submaps(config_dir):
        tiles.update(scene.ground)
        tiles.update(scene.buildings)
        tiles.update(tile for tile, height in scene.decorations.values())
        tiles.update(scene.event_tiles.values())
    tiles.discard(0)
    return tiles


def rotation_tiles(config_dir: Path) -> tuple[set[int], int, int]:
    battles, fields = load_battle_maps(config_dir)
    rotation = [battle.battlefield_id for battle in battles if battle.in_rotation]
    field_ids = set(rotation)
    tiles = set()
    for field_id in field_ids:
        tiles.update(fields[field_id].ground)
        tiles.update(fields[field_id].buildings)
    tiles.discard(0)
    return tiles, len(rotation), len(field_ids)


def resolve_texture_file(source_dir: Path, base_name: str) -> Path | None:
    for suffix in (".webp", ".png"):
        candidate = source_dir / f"{base_name}{suffix}"
        if candidate.is_file():
            return candidate
    return None


def gather_texture_files(source_dir: Path, ids: set[int]) -> list[Path]:
    files: list[Path] = []
    seen: set[Path] = set()
    for texture_id in sorted(ids):
        base_name = str(texture_id)
        texture = resolve_texture_file(source_dir, base_name)
        if texture and texture not in seen:
            seen.add(texture)
            files.append(texture)
        for variant_index in range(10):
            variant_base = f"{base_name}_{variant_index}"
            texture = resolve_texture_file(source_dir, variant_base)
            if texture and texture not in seen:
                seen.add(texture)
                files.append(texture)
    return sorted(files, key=lambda path: path.name.lower())


def write_zip(output_path: Path, index_path: Path, texture_files: list[Path]) -> None:
    output_path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(delete=False, dir=output_path.parent, suffix=".tmp") as temp_file:
        temp_path = Path(temp_file.name)

    try:
        with zipfile.ZipFile(temp_path, "w", compression=zipfile.ZIP_STORED) as archive:
            archive.write(index_path, arcname=index_path.name)
            for texture_file in texture_files:
                archive.write(texture_file, arcname=texture_file.name)
        temp_path.replace(output_path)
    except Exception:
        temp_path.unlink(missing_ok=True)
        raise


def parse_args(argv=None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(prog="kys-tools pack-smap", description="Pack optional historical SMAP tiles for render-map")
    parser.add_argument(
        "--source-dir", type=Path, default=DEFAULT_SOURCE,
        help="Full SMAP source directory (default: tmp/asset-sources/smap)",
    )
    parser.add_argument(
        "--config-dir",
        type=Path,
        default=CONFIG_DIR,
        help="Directory containing submap and battle YAML (default: config/).",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=DEFAULT_OUTPUT,
        help="Output zip path (default: output/assets/smap.chess-battle.zip)",
    )
    return parser.parse_args(argv)


def main(argv=None) -> int:
    args = parse_args(argv)
    source_dir = args.source_dir.resolve()
    index_path = source_dir / "index.txt"
    if not index_path.is_file():
        index_path = source_dir / "index.ka"

    if not source_dir.is_dir():
        raise SystemExit(f"SMAP source directory not found: {source_dir}")
    if not index_path.is_file():
        raise SystemExit(f"Missing index.txt or index.ka in {source_dir}")

    selected_ids, battle_count, field_count = rotation_tiles(args.config_dir)
    selected_ids.update(submap_tiles(args.config_dir))

    texture_files = gather_texture_files(source_dir, selected_ids)
    missing_ids = sorted(
        texture_id
        for texture_id in selected_ids
        if resolve_texture_file(source_dir, str(texture_id)) is None
        and not any(resolve_texture_file(source_dir, f"{texture_id}_{variant_index}") for variant_index in range(10))
    )

    output_path = args.output.resolve()
    write_zip(output_path, index_path, texture_files)

    print(f"curated battles: {battle_count}")
    print(f"battlefields included: {field_count}")
    print(f"selected texture ids: {len(selected_ids)}")
    print(f"packed texture files: {len(texture_files)}")
    print(f"wrote zip: {output_path}")
    if missing_ids:
        print(f"missing texture ids: {', '.join(map(str, missing_ids[:50]))}")
        if len(missing_ids) > 50:
            print(f"missing texture ids truncated: {len(missing_ids) - 50} more")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

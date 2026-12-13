#!/usr/bin/env python3
"""Pack only the SMAP assets needed for chess battle into a zip archive.

The packer derives its input set from the live game data used by chess battle:
- rotation and terrain IDs from ``config/chess_battle_maps.yaml``
- ground and building tiles from ``config/chess_battlefields.yaml``
- main scene submap 53 from ``build/content/game/save/allsin.grp`` + ``alldef.grp``

The output zip keeps the original file names so the runtime can use it as a
drop-in ``smap.zip`` replacement.
"""
from __future__ import annotations

import argparse
import array
import struct
import sys
import tempfile
import zipfile
from pathlib import Path

from tools.content.chess_yaml_data import load_submaps
from tools.maps.battle_maps import CONFIG_DIR, load_battle_maps

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_WORK_ROOT = ROOT / "build/content/game"
DEFAULT_SOURCE = ROOT / "tmp" / "asset-sources" / "smap"
DEFAULT_OUTPUT = ROOT / "output" / "assets" / "smap.chess-battle.zip"
DEFAULT_MAIN_SUBMAP_ID = 53

SUBMAP_COORD_COUNT = 64
SUBMAP_LAYER_COUNT = 6
SUBMAP_EVENT_COUNT = 200
SUBMAP_CELL_COUNT = SUBMAP_COORD_COUNT * SUBMAP_COORD_COUNT

SUBMAP_EXTRA_IDS = {1, *range(2501, 2529)}


def read_packaged_bytes(path: Path) -> bytes:
    zip_path = path.with_suffix(path.suffix + ".zip")
    if zip_path.is_file() and zipfile.is_zipfile(zip_path):
        with zipfile.ZipFile(zip_path, "r") as archive:
            return archive.read(path.name)
    return path.read_bytes()


def read_int16_array(payload: bytes) -> array.array:
    values = array.array("h")
    values.frombytes(payload)
    if sys.byteorder != "little":
        values.byteswap()
    return values


def collect_ids_from_submap(work_root: Path, submap_id: int, config_dir: Path) -> set[int]:
    save_root = work_root / "save"
    submap_count = len(load_submaps(config_dir))
    if submap_id < 0 or submap_id >= submap_count:
        raise RuntimeError(f"Submap {submap_id} is out of range for {config_dir / 'chess_submaps.yaml'} (count={submap_count})")

    sdata = read_packaged_bytes(save_root / "allsin.grp")
    ddata = read_packaged_bytes(save_root / "alldef.grp")
    if len(sdata) % submap_count != 0:
        raise RuntimeError(f"{save_root / 'allsin.grp'} size {len(sdata)} is not divisible by submap count {submap_count}")
    if len(ddata) % submap_count != 0:
        raise RuntimeError(f"{save_root / 'alldef.grp'} size {len(ddata)} is not divisible by submap count {submap_count}")

    sdata_record_size = len(sdata) // submap_count
    ddata_record_size = len(ddata) // submap_count
    sdata_offset = submap_id * sdata_record_size
    ddata_offset = submap_id * ddata_record_size
    sdata_record = sdata[sdata_offset : sdata_offset + sdata_record_size]
    ddata_record = ddata[ddata_offset : ddata_offset + ddata_record_size]

    if len(sdata_record) != sdata_record_size or len(ddata_record) != ddata_record_size:
        raise RuntimeError(f"Submap {submap_id} record could not be read from packaged save data")

    ids: set[int] = set(SUBMAP_EXTRA_IDS)

    layer_values = read_int16_array(sdata_record)
    layer_limit = SUBMAP_LAYER_COUNT * SUBMAP_CELL_COUNT
    for value in layer_values[:layer_limit]:
        if value > 0:
            ids.add(value // 2)

    event_record_size = ddata_record_size // SUBMAP_EVENT_COUNT
    current_pic_offset = 5 * 2
    for event_index in range(SUBMAP_EVENT_COUNT):
        event_offset = event_index * event_record_size + current_pic_offset
        current_pic = struct.unpack_from("<h", ddata_record, event_offset)[0]
        if current_pic > 0:
            ids.add(current_pic // 2)

    return ids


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
    parser = argparse.ArgumentParser(prog="kys-tools pack-smap", description="Pack the chess-battle SMAP subset into a zip archive")
    parser.add_argument(
        "--source-dir", type=Path, default=DEFAULT_SOURCE,
        help="Full SMAP source directory (default: tmp/asset-sources/smap)",
    )
    parser.add_argument(
        "--work-root",
        type=Path,
        default=DEFAULT_WORK_ROOT,
        help="Base game working directory (default: build/content/game)",
    )
    parser.add_argument(
        "--config-dir",
        type=Path,
        default=CONFIG_DIR,
        help="Directory containing submap and battle YAML (default: config/).",
    )
    parser.add_argument(
        "--main-submap-id",
        type=int,
        default=DEFAULT_MAIN_SUBMAP_ID,
        help="Main scene submap ID to include (default: 53)",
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
    work_root = args.work_root.resolve()
    source_dir = args.source_dir.resolve()
    index_path = source_dir / "index.txt"
    if not index_path.is_file():
        index_path = source_dir / "index.ka"

    if not source_dir.is_dir():
        raise SystemExit(f"SMAP source directory not found: {source_dir}")
    if not index_path.is_file():
        raise SystemExit(f"Missing index.txt or index.ka in {source_dir}")

    selected_ids, battle_count, field_count = rotation_tiles(args.config_dir)
    selected_ids.update(collect_ids_from_submap(work_root, args.main_submap_id, args.config_dir))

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

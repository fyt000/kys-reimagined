"""Compile authored battle map YAML into the compact binary runtime catalog (chess_maps.bin)."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import struct
import sys
import tempfile
import zlib

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tools.content import chess_yaml_data
from tools.maps import battle_maps
from tools.maps.battle_maps import CONFIG_DIR, RIVERSIDE_ID, SIZE, BattleMap, Battlefield, load_battle_maps

MAGIC = b"KMAP"
FORMAT_VERSION = 1
HEADER_STRUCT = struct.Struct("<4sIII")
PAYLOAD_HEADER_STRUCT = struct.Struct("<HII")
FIELD_HEADER_STRUCT = struct.Struct("<i")
LAYER_STRUCT = struct.Struct(f"<{SIZE * SIZE}h")
BATTLE_HEADER_STRUCT = struct.Struct("<iiiBH")
COUNT_STRUCT = struct.Struct("<H")
POS_STRUCT = struct.Struct("<BB")
OUTPUT_FILENAME = "chess_maps.bin"


def serialize_battle_maps(battles: list[BattleMap], fields: dict[int, Battlefield]) -> bytes:
    """Serialize validated battlefields and battle layouts into a deterministic KMAP v1 blob."""
    if not fields:
        raise ValueError("Empty battlefield catalog")
    if not battles:
        raise ValueError("Empty battle catalog")

    sorted_field_ids = sorted(fields)
    sorted_battles = sorted(battles, key=lambda battle: battle.battle_id)

    parts: list[bytes] = [
        PAYLOAD_HEADER_STRUCT.pack(SIZE, len(sorted_field_ids), len(sorted_battles))
    ]

    for field_id in sorted_field_ids:
        if field_id < 0 or field_id == RIVERSIDE_ID:
            raise ValueError(f"Invalid battlefield ID {field_id}")
        field = fields[field_id]
        if len(field.ground) != SIZE * SIZE or len(field.buildings) != SIZE * SIZE:
            raise ValueError(f"Battlefield {field_id}: expected {SIZE * SIZE} tiles per layer")
        parts.append(FIELD_HEADER_STRUCT.pack(field_id))
        for layer_name, layer in (("ground", field.ground), ("buildings", field.buildings)):
            doubled: list[int] = []
            for tile in layer:
                if tile < 0 or tile > 16383:
                    raise ValueError(f"Battlefield {field_id} {layer_name}: tile ID {tile} out of range")
                doubled.append(tile * 2)
            parts.append(LAYER_STRUCT.pack(*doubled))

    seen_battle_ids: set[int] = set()
    for battle in sorted_battles:
        if battle.battle_id < 0 or battle.battle_id == RIVERSIDE_ID or battle.battle_id in seen_battle_ids:
            raise ValueError(f"Invalid or duplicate battle ID {battle.battle_id}")
        seen_battle_ids.add(battle.battle_id)
        if battle.battlefield_id not in fields:
            raise ValueError(f"Battle {battle.battle_id} references missing battlefield {battle.battlefield_id}")
        name_bytes = battle.name.encode("utf-8")
        if len(name_bytes) > 0xFFFF:
            raise ValueError(f"Battle {battle.battle_id}: name too long")
        flags = 1 if battle.in_rotation else 0
        parts.append(
            BATTLE_HEADER_STRUCT.pack(
                battle.battle_id,
                battle.battlefield_id,
                battle.music_id,
                flags,
                len(name_bytes),
            )
        )
        parts.append(name_bytes)
        for group_name, group, required in (
            ("allies", battle.allies, True),
            ("enemies", battle.enemies, True),
            ("ally_clones", battle.ally_clones, False),
            ("enemy_clones", battle.enemy_clones, False),
        ):
            if required and not group:
                raise ValueError(f"Battle {battle.battle_id}: expected positions for {group_name}")
            if len(group) > 0xFFFF:
                raise ValueError(f"Battle {battle.battle_id}: too many positions for {group_name}")
            parts.append(COUNT_STRUCT.pack(len(group)))
            for x, y in group:
                if not (0 <= x < SIZE and 0 <= y < SIZE):
                    raise ValueError(f"Battle {battle.battle_id}: invalid {group_name} position ({x}, {y})")
                parts.append(POS_STRUCT.pack(x, y))

    payload = b"".join(parts)
    compressed = zlib.compress(payload, level=9)
    header = HEADER_STRUCT.pack(MAGIC, FORMAT_VERSION, len(payload), len(compressed))
    return header + compressed


def compiler_input_paths(config_dir: Path) -> tuple[Path, ...]:
    """Return all source and compiler files that affect chess_maps.bin."""
    return (
        config_dir / "chess_battlefields.yaml",
        config_dir / "chess_battle_maps.yaml",
        Path(chess_yaml_data.__file__).resolve(),
        Path(battle_maps.__file__).resolve(),
        Path(__file__).resolve(),
    )


def is_output_fresh(config_dir: Path, output_path: Path) -> bool:
    if not output_path.is_file():
        return False
    inputs = compiler_input_paths(config_dir)
    if any(not path.is_file() for path in inputs):
        return False
    output_mtime = output_path.stat().st_mtime_ns
    return all(output_mtime >= path.stat().st_mtime_ns for path in inputs)


def _write_atomic(output_path: Path, data: bytes) -> None:
    output_path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=".chess_maps.", suffix=".tmp", dir=output_path.parent)
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
        os.replace(tmp_path, output_path)
    except BaseException:
        tmp_path.unlink(missing_ok=True)
        raise


def compile_battle_maps(config_dir: Path, output_path: Path, *, only_if_stale: bool = False) -> bool:
    """Compile battle map YAML from config_dir into output_path. Returns True if written."""
    if only_if_stale and is_output_fresh(config_dir, output_path):
        return False
    battles, fields = load_battle_maps(config_dir)
    blob = serialize_battle_maps(battles, fields)
    _write_atomic(output_path, blob)
    return True


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="kys-tools compile-maps", description=__doc__)
    parser.add_argument("--config-dir", type=Path, default=CONFIG_DIR, help="Directory containing chess_battle*.yaml")
    parser.add_argument("--output", type=Path, help="Output path (default: <config-dir>/chess_maps.bin)")
    parser.add_argument("--if-stale", action="store_true", help="Skip compilation when output is newer than inputs")
    args = parser.parse_args(argv)
    output_path = args.output or (args.config_dir / OUTPUT_FILENAME)
    written = compile_battle_maps(args.config_dir, output_path, only_if_stale=args.if_stale)
    if written:
        size = output_path.stat().st_size
        print(f"Compiled {output_path} ({size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

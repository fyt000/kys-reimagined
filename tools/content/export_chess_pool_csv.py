#!/usr/bin/env python3
from __future__ import annotations

import argparse
import csv
import sys
from pathlib import Path
from typing import NamedTuple

from tools.content.chess_yaml_data import load_magics, load_roles

from .chess_pool_io import PoolEntry as PoolRow
from .chess_pool_io import load_synergy_members, parse_pool_entries


class MagicExportData(NamedTuple):
    magic_id: int
    name: str
    power: int
    slot_order: int


class RoleExportData(NamedTuple):
    name: str
    magics: tuple[MagicExportData, ...]


def parse_pool_rows(pool_path: Path) -> list[PoolRow]:
    return parse_pool_entries(pool_path)


def ordered_role_magics(role_entry: dict, magic_names: dict[int, str]) -> tuple[MagicExportData, ...]:
    by_id: dict[int, MagicExportData] = {}
    slots = role_entry.get("武功", [[0, 0]] * 6)
    for slot_order, pair in enumerate(slots):
        magic_id = int(pair[0] or 0)
        if magic_id <= 0:
            continue
        power = int(pair[1] or 0)
        existing = by_id.get(magic_id)
        if existing is None or power > existing.power:
            by_id[magic_id] = MagicExportData(magic_id, magic_names[magic_id], power, slot_order)

    return tuple(sorted(by_id.values(), key=lambda magic: (-magic.power, magic.slot_order))[:2])


def load_role_export_data(config_dir: Path) -> dict[int, RoleExportData]:
    magics = load_magics(config_dir)
    magic_names = {magic_id: str(entry["名稱"]).strip() for magic_id, entry in magics.items()}
    roles = load_roles(config_dir)

    result: dict[int, RoleExportData] = {}
    for role_id, entry in roles.items():
        result[role_id] = RoleExportData(
            str(entry["名稱"]).strip(),
            ordered_role_magics(entry, magic_names),
        )
    return result


def load_role_names(config_dir: Path) -> dict[int, str]:
    return {role_id: role.name for role_id, role in load_role_export_data(config_dir).items()}


def write_csv(
    rows: list[PoolRow],
    output_path: Path,
    role_data: dict[int, RoleExportData],
    synergies: dict[int, list[str]],
) -> None:
    max_synergies = max((len(synergies.get(row.role_id, [])) for row in rows), default=0)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.writer(handle)
        writer.writerow(["id", "name", "star", "ult", "normal"] + [f"synergy_{index}" for index in range(1, max_synergies + 1)])
        for row in rows:
            data = role_data.get(row.role_id, RoleExportData(row.comment_name, ()))
            magic_names = [magic.name for magic in data.magics]
            role_synergies = synergies.get(row.role_id, [])
            writer.writerow(
                [
                    row.role_id,
                    data.name,
                    row.star,
                    magic_names[0] if len(magic_names) > 0 else "",
                    magic_names[1] if len(magic_names) > 1 else "",
                    *role_synergies,
                    *([""] * (max_synergies - len(role_synergies))),
                ]
            )


def parse_args(argv=None) -> argparse.Namespace:
    repo_root = Path(__file__).resolve().parents[2]

    parser = argparse.ArgumentParser(prog="kys-tools export-pool", description="Export chess_pool.yaml to an id,name,star CSV.")
    parser.add_argument(
        "--pool",
        type=Path,
        help="Pool YAML to export. Defaults to config/chess_pool.yaml.",
    )
    parser.add_argument(
        "--config-dir",
        type=Path,
        default=repo_root / "config",
        help="Config directory containing chess_roles.yaml and chess_magics.yaml.",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="CSV output path. Defaults to output/<pool>.csv.",
    )
    parser.add_argument(
        "--combos",
        type=Path,
        help="Combo YAML used to append synergy columns.",
    )
    parser.add_argument(
        "--allow-comment-names",
        action="store_true",
        help="Use YAML comment names when role YAML is missing or lacks a role.",
    )
    args = parser.parse_args(argv)
    args.pool = args.pool or args.config_dir / "chess_pool.yaml"
    args.combos = args.combos or args.config_dir / "chess_combos.yaml"
    args.output = args.output or repo_root / "output" / args.pool.with_suffix(".csv").name
    return args


def main(argv=None) -> int:
    args = parse_args(argv)
    output_path = args.output

    rows = parse_pool_rows(args.pool)
    if not rows:
        print(f"No role rows found in {args.pool}", file=sys.stderr)
        return 1

    role_data: dict[int, RoleExportData] = {}
    if (args.config_dir / "chess_roles.yaml").exists():
        role_data = load_role_export_data(args.config_dir)
    elif not args.allow_comment_names:
        print(f"Role config not found in: {args.config_dir}", file=sys.stderr)
        return 1

    missing_names = [row.role_id for row in rows if row.role_id not in role_data and not (args.allow_comment_names and row.comment_name)]
    if missing_names:
        print(
            "Missing names for role IDs: " + ", ".join(str(role_id) for role_id in missing_names),
            file=sys.stderr,
        )
        return 1

    synergies = load_synergy_members(args.combos) if args.combos.exists() else {}
    write_csv(rows, output_path, role_data, synergies)
    print(f"Wrote {len(rows)} rows to {output_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

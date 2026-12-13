#!/usr/bin/env python3
from __future__ import annotations

import argparse
from pathlib import Path

from tools.content.chess_yaml_data import load_roles, load_yaml_file, repo_root

from .chess_pool_io import parse_pool_entries


def parse_args(argv=None) -> argparse.Namespace:
    root = repo_root()
    parser = argparse.ArgumentParser(prog="kys-tools check-pool", description="Validate a chess pool YAML against config/chess_roles.yaml.")
    parser.add_argument("--pool", type=Path, help="Defaults to chess_pool.yaml under --config-dir.")
    parser.add_argument("--config-dir", type=Path, default=root / "config")
    parser.add_argument("--strict-names", action="store_true")
    parser.add_argument("--check-synergies", action="store_true", help="Check whether each represented synergy can reach its highest threshold.")
    args = parser.parse_args(argv)
    args.pool = args.pool or args.config_dir / "chess_pool.yaml"
    return args


def parse_pool(pool_path: Path) -> dict[int, list[tuple[int, str]]]:
    pool: dict[int, list[tuple[int, str]]] = {}
    for entry in parse_pool_entries(pool_path):
        pool.setdefault(entry.star, []).append((entry.role_id, entry.comment_name))
    return pool


def validate_pool(pool: dict[int, list[tuple[int, str]]], config_dir: Path, strict_names: bool) -> int:
    if not pool:
        print("ERROR: No tier entries were parsed from the pool YAML.")
        return 1

    seen_ids: set[int] = set()
    duplicate_ids: set[int] = set()
    for entries in pool.values():
        for role_id, _ in entries:
            if role_id in seen_ids:
                duplicate_ids.add(role_id)
            seen_ids.add(role_id)

    if duplicate_ids:
        print("ERROR: Duplicate role IDs in pool:", ", ".join(str(role_id) for role_id in sorted(duplicate_ids)))
        return len(duplicate_ids)

    roles = load_roles(config_dir)
    errors = 0
    for tier in sorted(pool):
        print(f"\n=== Tier {tier} ({len(pool[tier])} roles) ===")
        for role_id, expected_name in pool[tier]:
            role = roles.get(role_id)
            if role is None:
                print(f"  ERROR: ID {role_id} not found in chess_roles.yaml (expected: {expected_name})")
                errors += 1
                continue
            actual_name = str(role["名稱"]).strip()
            if not expected_name or actual_name == expected_name:
                print(f"  OK: {role_id} = {actual_name}")
            else:
                level = "MISMATCH" if strict_names else "WARNING"
                print(f"  {level}: ID {role_id} comment name differs from chess_roles.yaml value")
                if strict_names:
                    errors += 1
    return errors


def main(argv=None) -> int:
    args = parse_args(argv)
    if not args.pool.exists():
        print(f"ERROR: Pool YAML not found: {args.pool}")
        return 1
    pool = parse_pool(args.pool)
    errors = validate_pool(pool, args.config_dir, args.strict_names)
    if args.check_synergies:
        members = {role_id for entries in pool.values() for role_id, _ in entries}
        combos = load_yaml_file(args.config_dir / "chess_combos.yaml")["羈絆"]
        for combo in combos:
            count = len(members.intersection(combo["成員"]))
            required = max((tier["人數"] for tier in combo.get("閾值", [])), default=0)
            if 0 < count < required:
                print(f"ERROR: {combo['名稱']} has {count} members but needs {required}")
                errors += 1
    print(f"\n{'ALL GOOD' if errors == 0 else f'{errors} ERRORS FOUND'}!")
    return 0 if errors == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
from __future__ import annotations

import argparse
import sys
from pathlib import Path

from chess_pool_io import parse_pool_entries
from chess_yaml_data import load_roles, repo_root

sys.stdout.reconfigure(encoding="utf-8")


def parse_args() -> argparse.Namespace:
    root = repo_root()
    parser = argparse.ArgumentParser(description="Validate a chess pool YAML against config/chess_roles.yaml.")
    parser.add_argument("--pool", type=Path, default=root / "config" / "chess_pool.yaml")
    parser.add_argument("--config-dir", type=Path, default=root / "config")
    parser.add_argument("--strict-names", action="store_true")
    return parser.parse_args()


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
            if actual_name == expected_name:
                print(f"  OK: {role_id} = {actual_name}")
            else:
                level = "MISMATCH" if strict_names else "WARNING"
                print(f"  {level}: ID {role_id} comment name differs from chess_roles.yaml value")
                if strict_names:
                    errors += 1
    return errors


def main() -> int:
    args = parse_args()
    if not args.pool.exists():
        print(f"ERROR: Pool YAML not found: {args.pool}")
        return 1
    pool = parse_pool(args.pool)
    errors = validate_pool(pool, args.config_dir, args.strict_names)
    print(f"\n{'ALL GOOD' if errors == 0 else f'{errors} ERRORS FOUND'}!")
    return 0 if errors == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())

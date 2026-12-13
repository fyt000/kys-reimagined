"""Export role and synergy membership for both pools using canonical names."""

import argparse
import csv
from pathlib import Path

from .chess_pool_io import load_synergy_members
from .chess_yaml_data import load_roles, load_yaml_file, repo_root


def write_table(path: Path, headers: list[str], prefix: str, rows: list[tuple[list, list[str]]]) -> None:
    width = max((len(values) for _, values in rows), default=0)
    with path.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(headers + [f"{prefix}_{i+1}" for i in range(width)])
        for fields, values in rows:
            writer.writerow(fields + [len(values)] + values + [""] * (width - len(values)))
    print(f"Wrote {path}")


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(prog="kys-tools export-synergies", description=__doc__)
    parser.add_argument("--config-dir", type=Path, default=repo_root() / "config")
    parser.add_argument("--output", type=Path, default=repo_root() / "output")
    args = parser.parse_args(argv)
    roles = load_roles(args.config_dir)
    membership = load_synergy_members(args.config_dir / "chess_combos.yaml")
    args.output.mkdir(parents=True, exist_ok=True)
    for label, filename in (("full", "chess_pool.yaml"), ("easy", "chess_pool_easy.yaml")):
        ids = load_yaml_file(args.config_dir / filename)["角色"]
        by_role = []
        by_synergy: dict[str, list[str]] = {}
        for role_id in sorted(ids):
            name = roles[role_id]["名稱"]
            groups = membership.get(role_id, [])
            by_role.append(([role_id, name], groups))
            for group in groups:
                by_synergy.setdefault(group, []).append(name)
        write_table(args.output / f"synergy_per_character_{label}.csv",
                    ["id", "name", "synergy_count"], "synergy", by_role)
        write_table(args.output / f"characters_per_synergy_{label}.csv",
                    ["synergy", "member_count"], "member", [([group], names) for group, names in by_synergy.items()])

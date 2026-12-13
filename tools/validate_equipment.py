#!/usr/bin/env python3
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from chess_yaml_data import load_items, repo_root

sys.stdout.reconfigure(encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate chess_equipment.yaml against config/chess_items.yaml.")
    parser.add_argument("--config-dir", type=Path, default=repo_root() / "config")
    args = parser.parse_args()

    equipment = []
    with (args.config_dir / "chess_equipment.yaml").open("r", encoding="utf-8") as f:
        current: dict = {}
        for line in f:
            if "裝備ID:" in line:
                if current:
                    equipment.append(current)
                match = re.search(r"裝備ID:\s*(\d+)\s*#\s*(.+)", line)
                current = {"id": int(match.group(1)), "name": match.group(2).strip()} if match else {}
            elif "裝備類型:" in line and current:
                match = re.search(r"裝備類型:\s*(\d+)", line)
                if match:
                    current["type"] = int(match.group(1))
        if current:
            equipment.append(current)

    if not equipment:
        raise RuntimeError("未從 chess_equipment.yaml 讀取到任何裝備")

    items = load_items(args.config_dir)
    errors = []
    for eq in equipment:
        item_id = eq["id"]
        yaml_name = eq.get("name", "?")
        yaml_type = eq.get("type", -1)
        row = items.get(item_id)
        if row is None:
            errors.append(f"ID {item_id}: Not found in chess_items.yaml")
            continue
        item_name = str(row["名稱"])
        item_equip_type = int(row["裝備類型"])
        item_type = int(row["物品類型"])
        if item_type != 1:
            errors.append(f"ID {item_id} ({item_name}): Not equipment (物品類型={item_type})")
        if item_equip_type != yaml_type:
            errors.append(f"ID {item_id} ({item_name}): Type mismatch - YAML={yaml_type}, items={item_equip_type}")
        if yaml_name != item_name:
            errors.append(f"ID {item_id}: Name mismatch - YAML='{yaml_name}', items='{item_name}'")

    if errors:
        print("\n=== ERRORS ===")
        for err in errors:
            print(err)
        return 1
    print(f"All {len(equipment)} equipment validated successfully!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

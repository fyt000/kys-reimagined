"""Validate named equipment overrides and references to base items."""

import argparse
from pathlib import Path

from .chess_yaml_data import load_items, load_yaml_file, repo_root


def check_equipment(config_dir: Path) -> list[str]:
    equipment = load_yaml_file(config_dir / "chess_equipment.yaml")["裝備列表"]
    if not equipment:
        return ["No equipment entries found"]
    items = load_items(config_dir)
    errors = []
    for item_id, item in items.items():
        icon = item.get("圖示ID")
        if type(icon) is not int or icon < 0:
            errors.append(f"ID {item_id}: invalid inventory icon {icon!r}")
    seen = set()
    for entry in equipment:
        item_id = int(entry["裝備ID"])
        if item_id in seen:
            errors.append(f"ID {item_id}: duplicate equipment ID")
        seen.add(item_id)
        if "裝備類型" not in entry or "層級" not in entry:
            errors.append(f"ID {item_id}: missing type or tier")
            continue

        # A named override can inherit the inventory painting or supply its own.
        if "圖示ID" in entry or item_id not in items and "名稱" in entry:
            icon = entry.get("圖示ID")
            if type(icon) is not int or icon < 0:
                errors.append(f"ID {item_id}: invalid equipment icon {icon!r}")
        if "名稱" in entry:
            if not (entry["名稱"] or "").strip():
                errors.append(f"ID {item_id}: empty name")
            continue
        # Chess equipment supplies the slot type even for repurposed ordinary items.
        if item_id not in items:
            errors.append(f"ID {item_id}: missing base item and no explicit name")
    return errors


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(prog="kys-tools check-equipment", description=__doc__)
    parser.add_argument("--config-dir", type=Path, default=repo_root() / "config")
    errors = check_equipment(parser.parse_args(argv).config_dir)
    if errors:
        print(*errors, sep="\n")
        return 1
    print("Equipment references validated.")
    return 0

"""Build the versioned runtime role table from chess_roles.yaml."""
import argparse
from pathlib import Path
import struct
import zlib

import yaml

if __package__:
    from .chess_yaml_data import write_atomic
else:
    from chess_yaml_data import write_atomic


# KROL v1, in the same order as ChessRoleDefinition and its content fingerprint.
FIELDS = (
    "角色ID", "頭像ID", "費用", "性別", "生命", "內力性質", "內力", "攻擊", "輕功", "防禦",
    "醫療", "用毒", "解毒", "抗毒", "拳掌", "御劍", "耍刀", "特殊", "暗器", "武學常識",
    "品德", "攻擊帶毒", "左右互搏", "聲望", "資質",
)
REQUIRED = {"角色ID", "頭像ID", "費用", "生命", "內力", "攻擊", "輕功", "防禦"}
SLOTS = 6


def serialize_roles(entries: list) -> bytes:
    if not isinstance(entries, list):
        raise ValueError("角色列表 must be a list")
    seen = set()
    payload = bytearray(struct.pack("<I", len(entries)))
    for entry in entries:
        values = [entry[key] if key in REQUIRED else entry.get(key, 0) for key in FIELDS]
        role = values[0]
        if role in seen:
            raise ValueError(f"Duplicate role ID {role}")
        seen.add(role)
        slots = entry.get("武功", [[0, 0]] * SLOTS)
        if not isinstance(slots, list) or len(slots) != SLOTS or any(
            not isinstance(pair, list) or len(pair) != 2 for pair in slots
        ):
            raise ValueError(f"Role {role} must have {SLOTS} magic pairs")
        values.extend(n for pair in slots for n in pair)
        if not all(type(n) is int for n in values):
            raise ValueError(f"Expected integer fields for role {role}")
        payload.extend(struct.pack(f"<{len(values)}i", *values))
        for text in (entry["名稱"], entry.get("稱號", "")):
            encoded = text.encode("utf8")
            payload.extend(struct.pack("<H", len(encoded)))
            payload.extend(encoded)
    compressed = zlib.compress(payload, 9)
    return struct.pack("<4sIII", b"KROL", 1, len(payload), len(compressed)) + compressed


def compile_roles(config_dir: Path, output: Path, only_if_stale: bool = False, print_heads: bool = False) -> None:
    source = config_dir / "chess_roles.yaml"
    current = only_if_stale and output.exists() and output.stat().st_mtime_ns >= max(
        source.stat().st_mtime_ns, Path(__file__).stat().st_mtime_ns,
        Path(__file__).with_name("chess_yaml_data.py").stat().st_mtime_ns,
    )
    if current and not print_heads:
        return
    entries = yaml.safe_load(source.read_text(encoding="utf8"))["角色列表"]
    data = serialize_roles(entries)
    if not current or output.read_bytes() != data:
        write_atomic(output, data)
    if print_heads:
        for head in sorted({row["頭像ID"] for row in entries}):
            print(head)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--if-stale", action="store_true")
    parser.add_argument("--print-heads", action="store_true", help="List all assigned fighter IDs for asset staging")
    args = parser.parse_args()
    compile_roles(args.config_dir, args.output, args.if_stale, args.print_heads)

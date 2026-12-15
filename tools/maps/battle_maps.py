"""Load terrain and placement data for battlefield analysis and optional legacy tile previews."""
from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from tools.content.chess_yaml_data import load_yaml_file, repo_root

CONFIG_DIR = repo_root() / "config"
SIZE = 64
RIVERSIDE_ID = 140  # Both the battle and its terrain are generated in the game.
Position = tuple[int, int]


@dataclass(frozen=True)
class BattleMap:
    battle_id: int
    battlefield_id: int
    name: str
    in_rotation: bool
    allies: tuple[Position, ...]
    enemies: tuple[Position, ...]
    ally_clones: tuple[Position, ...]
    enemy_clones: tuple[Position, ...]
    music_id: int = 0


@dataclass(frozen=True)
class Battlefield:
    ground: tuple[int, ...]
    buildings: tuple[int, ...]

    def earth(self, x: int, y: int) -> int:
        return self.ground[y * SIZE + x]

    def building(self, x: int, y: int) -> int:
        return self.buildings[y * SIZE + x]


@dataclass(frozen=True)
class SubMap(Battlefield):
    submap_id: int
    heights: tuple[int, ...]
    decorations: dict[Position, tuple[int, int]]
    event_tiles: dict[Position, int]


def _layer(entry: dict, key: str, max_value: int = 16383) -> tuple[int, ...]:
    rows = entry[key].splitlines()
    label = f"Map {entry.get('場景ID', entry.get('地形ID'))} {key}"
    if len(rows) != SIZE:
        raise ValueError(f"{label}: expected {SIZE} rows, got {len(rows)}")
    tiles = []
    for y, row in enumerate(rows):
        values = row.split()
        if len(values) != SIZE or any(not v.isascii() or not v.isdecimal() for v in values):
            raise ValueError(f"{label}: expected {SIZE} tile IDs in row {y + 1}")
        row_ids = list(map(int, values))
        if max(row_ids) > max_value:
            raise ValueError(f"{label}: tile ID out of range in row {y + 1}")
        tiles.extend(row_ids)
    return tuple(tiles)


def load_submaps(config_dir: Path = CONFIG_DIR) -> list[SubMap]:
    rows = load_yaml_file(config_dir / "chess_submaps.yaml")["場景列表"]
    return [
        SubMap(
            _layer(row, "地面"), _layer(row, "建築"), row["場景ID"], _layer(row, "建築高度", 32767),
            {tuple(item["座標"]): (item["圖塊"], item["高度"]) for item in row["裝飾"]},
            {tuple(item["座標"]): item["圖塊"] for item in row["事件"] if "圖塊" in item},
        )
        for row in rows
    ]


def _positions(entry: dict, key: str, optional: bool = False) -> tuple[Position, ...]:
    pairs = entry.get(key, []) if optional else entry[key]
    if not isinstance(pairs, list) or (not optional and not pairs):
        raise ValueError(f"Battle {entry['戰場ID']}: expected positions for {key}")
    for pair in pairs:
        if not isinstance(pair, list) or len(pair) != 2 or any(type(v) is not int or not 0 <= v < SIZE for v in pair):
            raise ValueError(f"Battle {entry['戰場ID']}: invalid {key} position {pair}")
    return tuple((x, y) for x, y in pairs)


def load_battle_maps(config_dir: Path = CONFIG_DIR) -> tuple[list[BattleMap], dict[int, Battlefield]]:
    fields = {}
    for entry in load_yaml_file(config_dir / "chess_battlefields.yaml")["地形列表"]:
        field_id = entry["地形ID"]
        if type(field_id) is not int or field_id < 0 or field_id == RIVERSIDE_ID or field_id in fields:
            raise ValueError(f"Invalid or duplicate battlefield ID {field_id}")
        fields[field_id] = Battlefield(_layer(entry, "地面"), _layer(entry, "建築"))
    if not fields:
        raise ValueError("Empty battlefield catalog")

    battles = []
    seen = set()
    for entry in load_yaml_file(config_dir / "chess_battle_maps.yaml")["戰場列表"]:
        battle_id, field_id = entry["戰場ID"], entry["地形ID"]
        if type(battle_id) is not int or battle_id < 0 or battle_id == RIVERSIDE_ID or battle_id in seen:
            raise ValueError(f"Invalid or duplicate battle ID {battle_id}")
        seen.add(battle_id)
        if type(field_id) is not int:
            raise ValueError(f"Battle {battle_id}: invalid battlefield ID {field_id}")
        if field_id not in fields:
            raise ValueError(f"Battle {battle_id} references missing battlefield {field_id}")
        if not isinstance(entry.get("名稱"), str):
            raise ValueError(f"Battle {battle_id}: expected a string for 名稱")
        if type(entry.get("音樂ID")) is not int:
            raise ValueError(f"Battle {battle_id}: expected an integer for 音樂ID")
        rotation = entry.get("輪替", False)
        if not isinstance(rotation, bool):
            raise ValueError(f"Battle {battle_id}: invalid 輪替 flag")
        battles.append(BattleMap(
            battle_id, field_id, entry["名稱"], rotation,
            _positions(entry, "我方站位"), _positions(entry, "敵方站位"),
            _positions(entry, "我方分身", True), _positions(entry, "敵方分身", True),
            entry["音樂ID"],
        ))
    if not battles:
        raise ValueError("Empty battle catalog")
    return battles, fields

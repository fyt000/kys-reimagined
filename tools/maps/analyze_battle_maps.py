"""Check YAML formations and suggest open terrain near the existing ranks for 10v10 battles.

This is a tile-level design aid. Run the native CLI's validate-content to check
actual campaign spawns against the resolved biome kit.
"""
import argparse
from collections import deque
from itertools import combinations
from pathlib import Path

from tools.maps.battle_maps import CONFIG_DIR, SIZE, BattleMap, Battlefield, Position, load_battle_maps

WATER_TILES = {179, 180, 181, 261, 511, 662, 663, 664, 665, 674}


def projected_distance_squared(a: Position, b: Position) -> int:
    """Squared separation in half-tile heights under the classic 2:1 projection."""
    dx, dy = a[0] - b[0], a[1] - b[1]
    return 4 * (dx - dy) ** 2 + (dx + dy) ** 2


def close_pairs(battle: BattleMap) -> int:
    # A grid step projects to (2, 1). Diagonal neighbors can appear even closer.
    return sum(projected_distance_squared(a, b) <= 5
               for a, b in combinations(battle.allies + battle.enemies, 2))


def terrain_symbol(field: Battlefield, x: int, y: int) -> str:
    if field.building(x, y) or not field.earth(x, y):
        return "#"
    return "~" if field.earth(x, y) in WATER_TILES else "."


def nearby_positions(field: Battlefield, battle: BattleMap) -> list[tuple[int, int, int]]:
    occupied = set(battle.allies + battle.enemies + battle.ally_clones + battle.enemy_clones)
    visited = set(battle.allies)
    queue = deque((x, y, 0) for x, y in battle.allies)
    candidates = []
    while queue:
        x, y, distance = queue.popleft()
        if distance == 3:
            continue
        for pos in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            nx, ny = pos
            if pos in visited or not (0 <= nx < SIZE and 0 <= ny < SIZE):
                continue
            visited.add(pos)
            if terrain_symbol(field, nx, ny) != ".":
                continue
            queue.append((nx, ny, distance + 1))
            if pos not in occupied:
                candidates.append((nx, ny, distance + 1))
    return candidates


def suggest_positions(field: Battlefield, battle: BattleMap) -> list[Position]:
    """Favor visible gaps under a 2:1 isometric projection, breaking ties by distance."""
    needed = max(0, 10 - len(battle.allies))
    if not needed:
        return []
    candidates = nearby_positions(field, battle)
    occupied = list(battle.allies + battle.enemies + battle.ally_clones + battle.enemy_clones)

    def score(candidate: tuple[int, int, int]) -> tuple[int, int]:
        clearance = min(projected_distance_squared(candidate[:2], other) for other in occupied)
        return clearance, -candidate[2]

    suggestions = []
    while candidates and len(suggestions) < needed:
        best = max(candidates, key=score)
        candidates.remove(best)
        occupied.append(best[:2])
        suggestions.append(best[:2])
    return suggestions


def visualize_battle_map(battle: BattleMap, field: Battlefield, suggestions: list[Position]) -> str:
    marks = {p: "+" for p in suggestions}
    marks.update(dict.fromkeys(battle.ally_clones, "t"))
    marks.update(dict.fromkeys(battle.enemy_clones, "e"))
    marks.update(dict.fromkeys(battle.allies, "T"))
    marks.update(dict.fromkeys(battle.enemies, "E"))
    xs, ys = zip(*marks)
    columns = range(max(0, min(xs) - 2), min(SIZE, max(xs) + 3))
    rows = range(max(0, min(ys) - 2), min(SIZE, max(ys) + 3))
    lines = ["    " + "".join(str(x % 10) if x % 5 == 0 else " " for x in columns)]
    for y in rows:
        line = f"{y:2d} |"
        for x in columns:
            line += marks.get((x, y), terrain_symbol(field, x, y))
        lines.append(line + "|")
    return "\n".join(lines)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(prog="kys-tools analyze-maps", description=__doc__)
    parser.add_argument("--config-dir", type=Path, default=CONFIG_DIR)
    parser.add_argument("--battle-id", type=int, help="Show a single formation, including smaller battles.")
    args = parser.parse_args(argv)
    battles, fields = load_battle_maps(args.config_dir)
    if args.battle_id is not None:
        battles = [b for b in battles if b.battle_id == args.battle_id]
        if not battles:
            parser.error(f"unknown battle ID {args.battle_id}")
    print("T/E = allies/enemies, t/e = clones, + = suggested ally, # = structure or void, ~ = water")
    suitable = []
    for battle in battles:
        if len(battle.enemies) < 10 and args.battle_id is None:
            continue
        field = fields[battle.battlefield_id]
        suggestions = suggest_positions(field, battle)
        if len(battle.allies) + len(suggestions) >= 10 and len(battle.enemies) >= 10:
            suitable.append(battle.battle_id)
        elif args.battle_id is None:
            continue
        print(f"\nBattle {battle.battle_id}: {battle.name} (field {battle.battlefield_id})")
        print(f"Allies: {len(battle.allies)}, enemies: {len(battle.enemies)}, rotation: {battle.in_rotation}")
        print(f"Pairs within one projected grid step at full deployment: {close_pairs(battle)}")
        print(visualize_battle_map(battle, field, suggestions))
        if suggestions:
            print(f"Suggested ally positions: {suggestions}")
    print(f"\n10v10 candidates including suggested positions: {suitable}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

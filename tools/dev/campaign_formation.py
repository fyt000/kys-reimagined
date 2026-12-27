"""Choose a formation from revealed information and enumerate legal alternatives."""

from itertools import combinations, islice, permutations
from math import dist, sqrt


def point(unit):
    return unit["x"], unit["y"]


def allies(board):
    return [p for p in board["units"] if p["team"] == "我方"]


def enemies(board):
    return [p for p in board["units"] if p["team"] == "敵方"]


def blocked_tiles(board):
    rows = board["board"].split("圖例：")[0].splitlines()
    columns = list(map(int, rows[0].split()))
    blocked = set()
    for row in rows[1:]:
        y, *tiles = row.split()
        blocked.update((x, int(y)) for x, tile in zip(columns, tiles) if tile in ("#", "~"))
    return blocked


def reach(unit):
    skill = next((a for a in unit["abilities"] if not a["ultimate"]), None)
    # One grid step moves by (36, 36) in the isometric simulation.
    return skill["attack_reach_units"] / (36 * sqrt(2)) if skill else 1


def approach(start, target, blocked):
    """Estimate a detour when the straight approach crosses water or a building."""
    steps = max(abs(start[0] - target[0]), abs(start[1] - target[1]))
    obstacles = sum((round(start[0] + i * (target[0] - start[0]) / steps),
                     round(start[1] + i * (target[1] - start[1]) / steps)) in blocked
                    for i in range(1, steps))
    return dist(start, target) + 1.5 * obstacles


def tactical_order(board, plan, attempt=0):
    """Return battle unit IDs in desired slot order. No trial combat is involved."""
    team = allies(board)
    slots = [point(p) for p in team]
    targets = enemies(board)
    blocked = blocked_tiles(board)
    pressure = [0.0] * len(slots)
    for enemy in targets:
        times = [max(0, approach(pos, point(enemy), blocked) - reach(enemy)) for pos in slots]
        first = min(times)
        for i, time in enumerate(times):
            # Account for every approach lane, including ties for the closest target.
            pressure[i] += enemy["preview_stats"]["attack"] / (1 + time - first) / (2 + time)

    def front_value(unit):
        stats = unit["preview_stats"]
        bulk = stats["max_hp"] + 6 * stats["defence"]
        fragile = unit["name"] in plan.support or (unit["name"] in plan.carries and reach(unit) > 3)
        return bulk / (1 + reach(unit) / 6) * (0.75 if fragile else 1)

    ordered = sorted(team, key=front_value, reverse=True)
    # On a retry, change who absorbs the first volley.
    if attempt and len(team) > 1:
        other = 1 + (attempt - 1) % (len(team) - 1)
        ordered[0], ordered[other] = ordered[other], ordered[0]
    positions = sorted(range(len(team)), key=lambda i: (-pressure[i], i))
    assigned = [None] * len(team)
    for i, unit in zip(positions, ordered):
        assigned[i] = unit["unit_id"]
    return tuple(assigned)


def swaps(current, target):
    """Decompose a permutation into legal swaps of battle IDs, never roster IDs."""
    order = list(current)
    for i, desired in enumerate(target):
        if order[i] == desired:
            continue
        j = order.index(desired, i + 1)
        yield dict(type="swap_positions", first_unit_id=order[i], second_unit_id=desired)
        order[i], order[j] = order[j], order[i]


def layout_score(positions, opponents):
    # A group able to focus a single nearby enemy avoids leaving one lane unsupported.
    focus = min(sum(dist(enemy, pos) for pos in positions) for enemy in opponents)
    isolation = max(min((dist(x, y) for y in positions if x != y), default=0) for x in positions)
    return focus / len(positions) + isolation


def map_order(maps, candidates, slots, enemy_count):
    def score(mid):
        layout = maps[mid]
        positions = [p for p, instance in zip(layout["ally_slots"], slots) if instance >= 0]
        return layout_score(positions, layout["enemy_slots"][:enemy_count])
    return sorted(candidates, key=score)


def slot_patterns(slots, layout, board):
    """Try the existing footprint first, then regroup using the revealed battlefield.

    Preserve roster order across gaps so battle IDs and actor order are unchanged.
    """
    yield tuple(slots)
    occupied = tuple(i for i, instance in enumerate(slots) if instance >= 0)
    opponents = [point(p) for p in enemies(board)]
    masks = combinations(range(len(slots)), len(occupied))
    positions = layout["ally_slots"]
    def score(mask):
        return layout_score([positions[i] for i in mask], opponents)
    for mask in sorted(masks, key=score):
        if mask != occupied:
            pieces = iter(slots[i] for i in occupied)
            yield tuple(next(pieces) if i in mask else -1 for i in range(len(slots)))


def batches(iterable, size):
    entries = iter(iterable)
    while batch := list(islice(entries, size)):
        yield batch


def orders(ids):
    yield ids
    # Move everyone through all the lanes before the longer permutation sweep.
    rotations = {ids[i:] + ids[:i] for i in range(1, len(ids))} if len(ids) > 2 else set()
    yield from sorted(rotations)
    for i, j in combinations(range(len(ids)), 2):
        moved = list(ids)
        moved[i], moved[j] = moved[j], moved[i]
        yield tuple(moved)
    for order in permutations(ids):
        if order not in rotations and sum(a != b for a, b in zip(order, ids)) > 2:
            yield order


def formation_branches(slots, layout, board, choose_map, challenge=""):
    """Enumerate all 11Pn distinct placements, including empty slots, lazily.

    Interleave footprints with permutations so a small search budget moves more
    than the last pair of fighters. Within each group common actions are shared.
    """
    units = allies(board)
    ids = tuple(p["unit_id"] for p in units)
    previous = {p["unit_id"]: point(p) for p in units}
    prepare = [dict(type="start_challenge", challenge_name=challenge) if challenge else dict(type="prepare_battle")]
    if choose_map:
        prepare.append(dict(type="choose_map", map_id=board["chosen_map_id"]))
    # At most 462 footprints. Rotate through all of them instead of spending
    # millions of trials permuting the first few before visiting an empty lane.
    patterns = []
    for mask in slot_patterns(slots, layout, board):
        coords = [tuple(pos) for instance, pos in zip(mask, layout["ally_slots"]) if instance >= 0]
        change = [] if mask == tuple(slots) else [dict(type="set_formation", chess_instance_ids=mask)]
        patterns.append((coords, change + prepare))
    for group in batches(orders(ids), 8):
        moves = [(order, list(swaps(ids, order))) for order in group]
        for masks in batches(patterns, 8):
            for order, actions in moves:
                for coords, prefix in masks:
                    if any(previous[uid] != pos for uid, pos in zip(order, coords)):
                        yield prefix + actions

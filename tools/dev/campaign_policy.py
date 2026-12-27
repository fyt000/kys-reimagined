"""Player decisions for repeatable Hard campaigns. No access to the seed or future rolls."""

from collections import Counter
from dataclasses import dataclass
from itertools import combinations, zip_longest


@dataclass(frozen=True)
class Plan:
    synergy: str
    discipline: str
    carries: tuple[str, ...]
    support: tuple[str, ...]
    bridge: tuple[str, ...]

    def priority(self, name):
        for weight, names in enumerate((self.bridge, self.support, self.carries), 1):
            if name in names:
                return weight
        return 0


# Priorities, not purchase sequences. Keep a cheaper transition for each end board.
PLANS = {
    "strategists": Plan("智將", "劍客",
        ("郭靖", "黃蓉", "小龍女", "周伯通", "黃藥師", "楊過", "洪七公"),
        ("朱聰", "趙敏", "韋小寶", "楊逍", "王語嫣", "張松溪"),
        ("柯鎮惡", "程英", "韓小瑩", "全金發", "游坦之", "霍都")),
    "qimen": Plan("奇門", "奇門",
        ("柯鎮惡", "韓寶駒", "南希仁", "霍都", "李文秀", "石破天", "黃裳"),
        ("王元霸", "岳老三", "慕容復", "袁冠南", "劉處玄"),
        ("朱聰", "全金發", "韓小瑩", "張阿生", "程英", "黃蓉")),
}


def wanted_copies(plan, name, fight):
    priority = plan.priority(name)
    if priority == 3:
        return 9
    if priority == 2 or (priority == 1 and fight < 8):
        return 3
    return 0


def choose_purchase(plan, state, slots, reserve, roles, retired=(), merges_only=False):
    """Re-rank the entire current shop, including same-shop pairs, after each merge."""
    offers = [s for s in slots if s["occupied"]]
    available = Counter(s["role_id"] for s in offers)
    owned = {p["role_id"] for p in state["roster"]}
    opening = state["fight"] < 4
    need = state["maximum_deployment"] - len(owned)
    choices = []
    for slot in offers:
        name, role = slot["name"], slot["role_id"]
        copies = slot["owned_copies"]
        if not slot["purchase_legal"] or copies >= 9:
            continue
        priority = plan.priority(name)
        fills = need > 0 and role not in owned
        merge = copies % 3 == 2
        if not merge and (merges_only or role in retired):
            continue
        pair = copies % 3 + available[role] >= 2
        target = wanted_copies(plan, name, state["fight"])
        if copies >= target and not fills and not merge and not (opening and pair and copies < 3):
            continue
        if not (fills or merge) and (slot["projected_gold_after"] < reserve or
                                   not copies and priority == 1 and not pair):
            continue
        # Compare the actual starting stats, including off-plan frontliners.
        closes = any(c.get("count_to_next_threshold") == 1 and
                     any(t["name"] == c["name"] for t in slot["synergies"]) for c in state["combos"])
        stats = roles[role]["base_stats"]
        immediate = (stats["max_hp"] + 6 * stats["attack"] + 4 * stats["defence"] +
                     2 * stats["speed"] + 130 * closes + 120 * pair)
        rank = (copies == 8, merge, fills, immediate if opening and fills else priority,
                opening and pair, pair, priority, copies, -slot["slot"])
        reason = ("complete 3-star" if copies == 8 else "merge" if merge else
                  "fill deployment" if fills else "collect pair" if pair else "build target")
        choices.append((rank, slot, reason))
    return max(choices, key=lambda x: x[0])[1:] if choices else None


def bench_candidates(plan, state):
    active = {p["role_id"] for p in state["roster"] if p["deployed"]}
    copies = Counter(p["role_id"] for p in state["roster"])
    expendable = []
    for p in state["roster"]:
        role = p["role_id"]
        priority = plan.priority(p["name"])
        if p["deployed"] or p["late_bloomer_chosen"] or priority == 3:
            continue
        if priority >= 2 and (role in active or copies[role] >= 2):
            continue
        expendable.append(p)
    return sorted(expendable, key=lambda p: (copies[p["role_id"]] > 1, plan.priority(p["name"]), strength(p)))


def ban_targets(plan, state, groups, excluded, forced):
    held = {p["role_id"] for p in state["roster"]}
    candidates = []
    for group in groups:
        tier = group["cost"]
        if not forced and tier < (1 if plan.synergy == "奇門" and state["fight"] < 6 else 4):
            continue
        for role in group["roles"]:
            if role["id"] in held or role["id"] in excluded or plan.priority(role["name"]):
                continue
            # Narrow the cheap reroll pool early, then concentrate on expensive upgrades.
            order = (1, 2, 3, 4, 5) if forced or state["fight"] < 8 else (4, 5, 3, 2, 1)
            candidates.append((order.index(tier), role["id"], role))
    return [role for _, _, role in sorted(candidates)]


def strength(piece):
    return (piece["star"] - 1) * 3 + piece["cost"] + min(20, piece["fights_won"]) / 10


def rolling_reserve(state, economy, reserve, paid_xp):
    """Protect only the next useful paid XP, keeping excess gold available for upgrades."""
    xp = economy["購買經驗數量"]
    needed = min(paid_xp, max(0, state["experience_for_next_level"] - state["experience"]))
    return reserve + ((needed + xp - 1) // xp) * economy["購買經驗費用"]


def lineups(plan, state, roles, challenge):
    """Propose distinct-role teams. The native preview decides bonus capacity and combat stats."""
    pieces = sorted(state["roster"], key=strength, reverse=True)
    best = {}
    for piece in pieces:
        best.setdefault(piece["role_id"], piece)
        if piece["late_bloomer_chosen"]:
            best[piece["role_id"]] = piece
    required = {p["role_id"] for p in best.values() if p.get("protagonist") or p["late_bloomer_chosen"]}
    if challenge == "五絕論劍" and state["talent"] == "protagonist":
        required.update([r for r in best if r and plan.discipline in roles[r]["combos"]][:2])
    size = state["base_deployment"]
    proposals = set()
    # Early on, a temporary pairing can beat a higher-priority endgame unit.
    # Compare all small opening teams using the actual projected combat stats.
    if state["fight"] < 4 and len(best) <= 7:
        for team in combinations(best, min(size, len(best))):
            if not required.issubset(team):
                continue
            ids = tuple(sorted(best[r]["instance_id"] for r in team))
            proposals.add(ids)
            yield ids
    tags = Counter(tag for r in best for tag in roles[r]["combos"])
    targets = [(None, 0), (plan.synergy, size + 1), ("智將", 5), ("江南七怪", 3)]
    if state["fight"] < 8:
        targets.extend((tag, 2) for tag, n in tags.most_common(3) if n >= 2)
    for focus, cap in targets:
        def rank(p):
            return (strength(p) + plan.priority(p["name"]) / 2, p["deployed"], -p["instance_id"])
        ordered = sorted(best.values(), key=rank, reverse=True)
        if focus:
            points = int(state.get("talent_synergy", {}).get("name") == focus)
            members = [p["role_id"] for p in ordered if focus in roles[p["role_id"]]["combos"]]
            selected = set(members[:cap - points])
            ordered.sort(key=lambda p: p["role_id"] not in selected)
        ordered.sort(key=lambda p: p["role_id"] not in required)
        ordered.extend(p for p in pieces if p is not best[p["role_id"]])
        for count in (size, size + 1):
            ids = tuple(sorted(p["instance_id"] for p in ordered[:count]))
            if ids not in proposals:
                proposals.add(ids)
                yield ids


def score_preview(preview):
    """A comparison heuristic, not a simulation. Only value thresholds the engine activated."""
    state = preview["next_observation"]
    if preview["accepted_count"] != preview["requested_count"] or state["deployment_overflow"]:
        return None
    combat = 0
    for unit in preview["projected_units"]:
        stats = unit["preview_stats"]
        combat += stats["max_hp"] + 5 * stats["attack"] + 3 * stats["defence"] + 2 * stats["speed"]
    active = {c["name"]: c["active_threshold"] for c in state["combos"] if "active_threshold" in c}
    return combat + 220 * sum(active.values()), active


def gear_priority(item, piece, roles):
    exclusive = any(piece["name"] in b["roles"] for b in item.get("character_bonuses", []))
    added = set(item.get("counts_as_combos", [])) - set(roles[piece["role_id"]]["combos"])
    return exclusive, bool(added), strength(piece)


def equip_actions(state, ids, equipment, roles):
    team = [p for p in state["roster"] if p["instance_id"] in ids]
    occupied = set()
    for gear in sorted(state["equipment_inventory"], key=lambda e: -e["equipment"]["tier"]):
        item = equipment[gear["equipment"]["item_id"]]
        eligible = [p for p in team if (item["type"], p["instance_id"]) not in occupied]
        if not eligible:
            continue
        holder = max(eligible, key=lambda p: gear_priority(item, p, roles))["instance_id"]
        occupied.add((item["type"], holder))
        if holder != gear["assigned_chess_instance_id"]:
            yield dict(type="equip", equipment_instance_id=gear["instance_id"], target_chess_instance_id=holder)


def substitutions(state, equipment, roles):
    """Enumerate increasingly large changes to the deployed team, retaining mandatory pieces."""
    field = sorted((p for p in state["roster"] if p["deployed"]), key=strength)
    bench = sorted((p for p in state["roster"] if not p["deployed"]), key=strength, reverse=True)
    current = {p["instance_id"] for p in field}
    movable = [p["instance_id"] for p in field if not p.get("protagonist") and not p["late_bloomer_chosen"]]
    incoming = [p["instance_id"] for p in bench]
    for size in range(1, min(len(movable), len(incoming)) + 1):
        for leaving in combinations(movable, size):
            for joining in combinations(incoming, size):
                ids = sorted(current.difference(leaving).union(joining))
                yield [dict(type="set_deployment", chess_instance_ids=ids),
                       *equip_actions(state, ids, equipment, roles)]


def equipment_moves(state):
    """Start with cheap transfers, then enumerate full on-field gear assignments."""
    ids = sorted(p["instance_id"] for p in state["roster"] if p["deployed"])
    holders = {(e["equipment"]["type"], e["assigned_chess_instance_id"]): e["instance_id"]
               for e in state["equipment_inventory"] if e["assigned_chess_instance_id"] in ids}
    for item in state["equipment_inventory"]:
        kind = item["equipment"]["type"]
        source, gear = item["assigned_chess_instance_id"], item["instance_id"]
        for target in ids:
            other = holders.get((kind, target))
            if source == target or (other is not None and source in ids and source > target):
                continue
            moves = [dict(type="equip", equipment_instance_id=gear, target_chess_instance_id=target)]
            if other is not None and source in ids:
                moves.append(dict(type="equip", equipment_instance_id=other, target_chess_instance_id=source))
            yield moves

    # A weapon and armor can move together. Generate the Cartesian product
    # lazily, with at most one piece of each type per fighter. Setting the new
    # holder unequips the displaced item, so cycles need no temporary holder.
    worn = [(kind, source, gear) for (kind, source), gear in holders.items()]
    occupied = set()
    changed = []

    def assign(index):
        if index == len(worn):
            if len(changed) < 2:
                return
            if len(changed) == 2:
                (kind, a, _, to_a), (other, b, _, to_b) = changed
                if kind == other and (a, b) == (to_b, to_a):
                    return  # Already covered by the single exchange above.
            yield [dict(type="equip", equipment_instance_id=gear, target_chess_instance_id=target)
                   for _, _, gear, target in changed]
            return
        kind, source, gear = worn[index]
        for target in ids:
            slot = kind, target
            if slot in occupied:
                continue
            occupied.add(slot)
            if source != target:
                changed.append((kind, source, gear, target))
            yield from assign(index + 1)
            if source != target:
                changed.pop()
            occupied.remove(slot)

    yield from assign(0)


def lineup_branches(state, equipment, roles):
    for pair in zip_longest(substitutions(state, equipment, roles), equipment_moves(state)):
        for moves in pair:
            if moves:
                yield [*moves, dict(type="prepare_battle")]


def combat_changed(before, after):
    def field(state):
        active = {p["instance_id"]: p for p in state["roster"] if p["deployed"]}
        equipment = [g for g in state["equipment_inventory"] if g["assigned_chess_instance_id"] in active]
        return active, equipment, state["formation_slots"]
    return field(before) != field(after)


def challenge_value(plan, state, info):
    """Prefer an attainable promotion on the active board or gold when funds are low."""
    def value(reward):
        kind, amount = reward["type"], reward["value"]
        if kind in ("star_up_1_to_2", "star_up_2_to_3"):
            star = 1 if kind == "star_up_1_to_2" else 2
            eligible = [p for p in state["roster"] if p["deployed"] and not p.get("protagonist")
                        and p["cost"] <= amount and p["star"] == star]
            return max((10 * star + plan.priority(p["name"]) for p in eligible), default=0)
        if kind == "gold":
            return amount / 2 if state["money"] < 10 else amount / 4
        if kind == "get_specific_equipment":
            # The value is an item ID, not a tier.
            return 6
        return amount * 2
    threat = sum(p["star"] ** 2 for p in info["enemies"])
    # For 入局 the 五絕論劍 promotion replaces its normal menu.
    return max(map(value, info["rewards"]), default=23) - threat / 5


def choose_reward(plan, state):
    reward = state["pending_reward"]
    options = [o for o in reward["options"] if o["gold_cost"] <= state["money"]]
    if reward["id"] == "opening_talent_synergy":
        return next(o for o in options if o["label"] == plan.synergy)
    if reward["id"] == "opening_backbone_conversion":
        return max(options, key=lambda o: (plan.priority(o["label"]), o.get("printed_cost", 0)))
    if "challenge_reward_type" in options[0]:
        order = ["star_up_2_to_3", "star_up_1_to_2", "gold", "get_piece", "get_internal_skill", "get_equipment"]
        if reward["id"].endswith("慕容世家") or (reward["id"].endswith("聚賢莊內") and plan.synergy == "智將"):
            order.insert(0, "get_piece")
        return min(options, key=lambda o: order.index(o["challenge_reward_type"])
                   if o["challenge_reward_type"] in order else len(order))
    if "equipment" in options[0]:
        def value(o):
            item = o["equipment"]
            bonus = any(p["name"] in b["roles"] for p in state["roster"]
                        for b in item.get("character_bonuses", []))
            return (item["tier"] + bonus - o["gold_cost"] / 4,
                    plan.synergy in item.get("counts_as_combos", []), item["type"] == "武器")
        return max(options, key=value)
    if options[0]["id"].startswith("neigong:"):
        preferred = ("九陰神功", "易筋神功", "龍象般若功", "小無相功", "逆運真經", "先天功", "太玄神功",
                     "九陽神功", "葵花神功", "聖火神功", "混元功", "獅子吼", "純陽無極功")
        return max(options, key=lambda o: (len(preferred) - preferred.index(o["label"])
                   if o["label"] in preferred else 0) - o["gold_cost"])
    owned = {p["instance_id"]: p for p in state["roster"]}
    copies = Counter(p["name"] for p in state["roster"] if p["star"] == 1)
    names = {p["name"] for p in state["roster"]}
    def priority(o):
        name = o["label"]
        piece = owned.get(o["chess_instance_id"], {})
        return (piece.get("late_bloomer_chosen", False), piece.get("deployed", False), plan.priority(name),
                not piece and copies[name] == 2, name not in names, o.get("cost", 0), piece.get("fights_won", 0))
    return max(options, key=priority)

"""Optional local search. Only the selected branch is submitted to the live run."""

from collections import defaultdict
from itertools import islice
from time import monotonic

from tools.dev.campaign_formation import batches, formation_branches
from tools.dev.campaign_policy import choose_reward, equip_actions, strength


def run_search(request, state, prefix, options, kind, branches, budget, preferred_map=None, progress=None):
    if prefix["state_hash"] != state["state_hash"]:
        raise ValueError("Search is based on a stale observation")
    record = dict(stage=state["fight"] + 1, kind=kind, **prefix, trials=0, wins=0,
                  rejected=0, requested_actions=0, evaluated_actions=0, simulated_battles=0)
    rewards = defaultdict(lambda: dict(trials=0, wins=0))

    def simulate(batch):
        result = request("simulate_battles", prefix=prefix, branches=batch, jobs=options.search_jobs)
        if result["prefix"] != prefix or not result["unverified"]:
            raise ValueError("Unexpected simulation prefix")
        for counter in ("evaluated_actions", "requested_actions", "simulated_battles"):
            record[counter] += result[counter]
        return result["trials"]

    winner = None
    pending = iter(branches)
    next_update = monotonic() + 15
    # An illegal substitution can remove a deployment slot. Keep it in the
    # rejection count and put the unused combat trial back into the budget.
    while batch := list(islice(pending, min(budget - record["trials"], options.search_batch))):
        trials = simulate(batch)
        # A substitution or a new piece can unlock map choice. Supply it only
        # on the branches where the engine actually requested it.
        missing = []
        for i, trial in enumerate(trials):
            if candidates := trial.get("map_candidates"):
                mid = preferred_map if preferred_map in candidates else candidates[0]
                batch[i] = [*batch[i], dict(type="choose_map", map_id=mid)]
                missing.append(i)
        if missing:
            for i, trial in zip(missing, simulate([batch[i] for i in missing]), strict=True):
                trials[i] = trial
        for actions, trial in zip(batch, trials, strict=True):
            if "failed_index" in trial:
                # Removing a deployment synergy can reduce capacity mid-branch.
                if kind in ("lineup", "reward") and trial["error_code"] in ("deployment_limit_exceeded", "bench_full"):
                    record["rejected"] += 1
                    continue
                raise ValueError(f"Invalid {kind} branch {actions}: {trial}")
            record["trials"] += 1
            won = trial["outcome"] == "player_victory"
            if kind == "reward":
                path = tuple(a["reward_id"] for a in actions if a["type"] == "choose_reward")
                rewards[path]["trials"] += 1
                rewards[path]["wins"] += int(won)
            if won:
                record["wins"] += 1
                if not winner or trial["allies_alive"] > winner[1]["allies_alive"]:
                    winner = actions, trial
        if winner and not options.sweep:
            break
        if progress and monotonic() >= next_update:
            progress(record)
            next_update = monotonic() + 15
    if request("search_prefix") != prefix:
        raise ValueError("Simulation changed the live timeline")
    record["reward_options"] = len(rewards)
    record["winning_rewards"] = sum(r["wins"] > 0 for r in rewards.values())
    breakdown = [dict(reward_ids=path, **counts) for path, counts in rewards.items()]
    return winner, record, breakdown


def load_equipment(request, state, equipment):
    missing = {g["equipment"]["item_id"] for g in state["equipment_inventory"]} - equipment.keys()
    if missing:
        items = request("inspect_catalog", item_ids=sorted(missing))["equipment"]
        equipment.update((item["item_id"], item) for item in items)


def gold_purchases(plan, state, economy):
    """Try the cash alone, a useful level, and immediate buys/merges from the visible shop."""
    yield [], None
    xp = economy["購買經驗數量"]
    count = (state["experience_for_next_level"] - state["experience"] + xp - 1) // xp
    if ("buy_exp" in state["legal_action_types"] and 0 < count <= state["money"] // economy["購買經驗費用"]
            and len(state["roster"]) > state["deployed_count"]):
        yield [dict(type="buy_exp") for _ in range(count)], None
    groups = defaultdict(list)
    for slot in state["shop"]:
        if slot["occupied"]:
            groups[slot["role_id"]].append(slot)
    for role, offers in sorted(groups.items(), key=lambda pair: -plan.priority(pair[1][0]["name"])):
        owned = sum(p["role_id"] == role and p["star"] == 1 for p in state["roster"])
        count = 3 - owned if owned + len(offers) >= 3 else 1
        yield [dict(type="buy_shop_slot", slot=s["slot"]) for s in offers[:count]], role


def reward_team(state, role):
    """Keep trained pieces and field the new upgrade, including the result of a recursive merge."""
    team = [p for p in state["roster"] if p["deployed"]]
    targets = [p for p in state["roster"] if p["role_id"] == role]
    if targets:
        target = max(targets, key=strength)
        if not target["deployed"]:
            if len(team) >= state["maximum_deployment"]:
                replaceable = [p for p in team if not p.get("protagonist") and not p["late_bloomer_chosen"]]
                if not replaceable:
                    return None
                team.remove(min(replaceable, key=strength))
            team.append(target)
    if len(team) < state["maximum_deployment"]:
        bench = sorted((p for p in state["roster"] if p not in team), key=strength, reverse=True)
        team.extend(bench[:state["maximum_deployment"] - len(team)])
    return [p["instance_id"] for p in team]


def preview(request, actions, detail="compact"):
    result = request("preview_actions", actions=actions, detail=detail)
    if result["accepted_count"] != len(actions):
        if result["actions"][-1]["error_code"] in ("insufficient_gold", "deployment_limit_exceeded", "bench_full"):
            return None
        raise ValueError(f"Invalid search preview: {result['actions']}")
    return result["next_observation"]


def reward_choices(request, state, plan, roles, equipment, economy):
    """Interleave categories so a long recruit menu cannot starve promotions or skills."""

    def choose(option):
        return dict(type="choose_reward", reward_id=option["id"])

    def ranked(options):
        first = choose_reward(plan, state | {"pending_reward": options})
        return sorted((o for o in options["options"] if o["gold_cost"] <= state["money"]),
                      key=lambda o: (o != first, -plan.priority(o["label"]), -o.get("cost", 0)))

    def purchases(category):
        root = [choose(category)]
        after = preview(request, root, "full")
        if menu := after.get("pending_reward"):
            for option in ranked(menu):
                yield [*root, choose(option)], option["role_id"]
        elif category["challenge_reward_type"] == "gold":
            for extra, role in gold_purchases(plan, after, economy):
                yield root + extra, role
        else:
            yield root, None

    def followups(category):
        for actions, role in purchases(category):
            projected = preview(request, actions)
            if not projected or not (ids := reward_team(projected, role)):
                continue
            if set(ids) != {p["instance_id"] for p in projected["roster"] if p["deployed"]}:
                actions.append(dict(type="set_deployment", chess_instance_ids=ids))
            load_equipment(request, projected, equipment)
            actions.extend(equip_actions(projected, ids, equipment, roles))
            yield actions

    menus = [followups(choice) for choice in ranked(state["pending_reward"])]
    while menus:
        remaining = []
        for menu in menus:
            if actions := next(menu, None):
                yield actions
                remaining.append(menu)
        menus = remaining


def reward_branches(request, choices, preferred_map, maps):
    """Try each reward on the current footprint and again with different starting positions."""
    def placements(moves):
        prepared = [*moves, dict(type="prepare_battle")]
        projected = preview(request, prepared)
        if not projected:
            return
        board = projected["prepared_battle"]
        choose = "choose_map" in projected["legal_action_types"]
        if choose:
            candidates = [m["map_id"] for m in board["map_candidates"]]
            mid = preferred_map if preferred_map in candidates else candidates[0]
            prepared.append(dict(type="choose_map", map_id=mid))
        yield prepared
        if choose or board["chosen_map_id"] not in maps:
            board = preview(request, prepared, "full")["prepared_battle"]
            maps.update((m["map_id"], m) for m in board["map_candidates"] if "ally_slots" in m)
        layout = maps[board["chosen_map_id"]]
        for branch in formation_branches(projected["formation_slots"], layout, board, choose):
            yield moves + branch

    # A small budget still samples all categories. A large one explores deeper
    # combinations on every option, without materializing the permutation space.
    variants = []
    for group in batches(choices, 8):
        fresh = [placements(moves) for moves in group]
        for _ in range(2):
            for moves in fresh:
                if branch := next(moves, None):
                    yield branch
        variants.extend(fresh)
    while variants:
        remaining = []
        for moves in variants:
            if branch := next(moves, None):
                yield branch
                remaining.append(moves)
        variants = remaining

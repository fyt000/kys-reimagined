"""Play reproducible Hard campaigns through an isolated native JSONL session."""

import argparse
import csv
import json
import tempfile
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

import yaml

from tools.dev.campaign_formation import (allies, enemies, formation_branches, map_order,
                                          point, slot_patterns, swaps, tactical_order)
from tools.dev.campaign_policy import (PLANS, ban_targets, bench_candidates, challenge_value, choose_purchase,
                                       choose_reward, combat_changed, equip_actions, lineup_branches, lineups,
                                       rolling_reserve, score_preview)
from tools.dev.campaign_search import load_equipment, reward_branches, reward_choices, run_search
from tools.kys_chess_mcp.kys_chess_mcp.server import CliSession


TALENTS = ("divine_arms", "late_bloomer", "gambler", "backbone", "alliance", "protagonist")
# (First scheduled attempt, latest planned use). Adaptive play can spend a
# reserved expedition sooner to break a losing streak.
EXPEDITIONS = {"大勝關外": (3, 4), "聚賢莊內": (4, 6), "慕容世家": (6, 8), "江南七怪": (8, 11),
               "五絕論劍": (11, 15), "江湖俠客": (16, 20), "武林至尊": (21, 24), "萬劍齊發": (23, 26),
               "六大宗師": (26, 28), "五費神通": (28, 30)}


def write_csv(path, rows):
    with path.open("w", encoding="utf-8-sig", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)


def stage_summary(runs):
    """Use the runs that reached a stage as the denominator, including stalled runs."""
    stages = defaultdict(list)
    for battles in runs:
        for battle in battles:
            if not battle["challenge"]:
                stages[battle["stage"]].append(battle)
    rows = []
    for stage, battles in sorted(stages.items()):
        winners = [b for b in battles if b["won"]]
        reached = sum(b["attempt"] == 1 for b in battles)
        row = dict(stage=stage, reached=reached, cleared=len(winners), stalled=reached - len(winners),
                   attempts=len(battles), first_wins=sum(b["attempt"] == 1 for b in winners))
        for kind in ("formation", "lineup", "challenge", "upgrades", "enemy"):
            row[f"{kind}_wins"] = sum(b["retry"] == kind for b in winners)
        row["reward_search_wins"] = sum(b["retry"] == "challenge" and b["searched"] for b in winners)
        rows.append(row)
    return rows


class Player:
    def __init__(self, cli, plan, trace, economy, options):
        self.cli, self.plan, self.trace, self.economy = cli, plan, trace, economy
        self.options = options
        self.maps = {}
        self.equipment = {}
        self.battles = []
        self.retired = set()
        self.searches = []
        self.lost_board = None
        self.challenges = {}
        self.tried = set()
        self.picks = []
        self.prefix = None

    def request(self, method, **params):
        reply = self.cli.request(method, params)
        if not reply["ok"]:
            raise ValueError(f"{method}: {reply['error_message']}")
        return reply["result"]

    def log(self, **entry):
        print(json.dumps(entry, ensure_ascii=False, separators=(",", ":")), file=self.trace)

    def act(self, reason, **action):
        before = self.state
        if action["type"] == "choose_reward" and before.get("pending_reward"):
            reward = before["pending_reward"]
            if "options" not in reward:
                reward = self.request("observe", detail="full")["game_state"]["pending_reward"]
            label = next(o["label"] for o in reward["options"] if o["id"] == action["reward_id"])
            self.picks.append(label)
            reason = f"{reward['id']} · {label}"
        result = self.request("act", action=action, detail="compact")
        if not result["accepted"]:
            raise ValueError(f"F{before['fight']+1} {action}: {result['error_code']} {result['description']}")
        self.state = result["next_observation"]
        self.prefix = dict(replay_sequence=result["replay_sequence"], state_hash=self.state["state_hash"])
        if "evidence_hash" in result:
            self.prefix["evidence_hash"] = result["evidence_hash"]
        self.log(**self.prefix, cleared=before["fight"], reason=reason,
                 action=action, gold_before=before["money"], gold_after=self.state["money"])

    def ban(self, forced=False):
        info = self.request("inspect_bans")
        count = (self.state["pending_reward"]["remaining_selections"] if forced
                 else info["remaining_ban_capacity"])
        targets = ban_targets(self.plan, self.state, info["eligible_bans_by_cost"],
                              set(info["auto_excluded_role_ids"]), forced)
        for role in targets[:count]:
            self.act(f"narrow pool · {role['name']}", type="add_ban", role_id=role["id"])
        if forced and len(targets) < count:
            self.act("protect remaining targets", type="skip_forced_bans")

    def rewards(self):
        while reward := self.state.get("pending_reward"):
            if "remaining_selections" in reward:
                self.ban(forced=True)
                continue
            if "options" not in reward:
                self.state = self.request("observe", detail="full")["game_state"]
            choice = choose_reward(self.plan, self.state)
            self.act("reward", type="choose_reward", reward_id=choice["id"])

    def level(self, reserve):
        if "buy_exp" not in self.state["legal_action_types"]:
            return
        plan = self.request("inspect_plan")
        cost, xp = self.economy["購買經驗費用"], self.economy["購買經驗數量"]
        remaining = plan["paid_experience_needed"]
        while remaining > 0:
            s = self.state
            to_level = max(1, (s["experience_for_next_level"] - s["experience"] + xp - 1) // xp)
            if s["money"] - reserve < cost * to_level or (to_level - 1) * xp >= remaining:
                break
            for _ in range(to_level):
                self.act(f"buy a level · {remaining} paid XP remaining", type="buy_exp")
                remaining -= xp

    def sell(self, piece, reason):
        self.retired.add(piece["role_id"])
        self.act(f"{reason} · {piece['name']}", type="sell_chess", chess_instance_id=piece["instance_id"])

    def buy(self, reserve, merges_only=False):
        while True:
            offers = self.request("inspect_shop")["slots"]
            pick = choose_purchase(self.plan, self.state, offers, reserve, self.roles, self.retired, merges_only)
            if not pick:
                # A completed upgrade can free its own bench space. Fund a visible merge
                # before buying XP or rerolling past it.
                pending = [o for o in offers if o["occupied"] and o["owned_copies"] in (2, 5, 8)
                           and o["purchase_error"] == "insufficient_gold"
                           and (self.plan.priority(o["name"]) >= 2 or self.state["fight"] < 4)]
                if pending:
                    target = max(pending, key=lambda o: (o["owned_copies"], self.plan.priority(o["name"])))
                    spares = [p for p in bench_candidates(self.plan, self.state)
                              if p["role_id"] != target["role_id"]]
                    if sum(p["cost"] for p in spares) >= -target["projected_gold_after"]:
                        self.sell(spares[0], f"fund {target['name']} merge")
                        continue
                if merges_only:
                    return
                self.log(cleared=self.state["fight"], gold=self.state["money"], reserve=reserve,
                         shop=[(o["slot"], o["name"], o["owned_copies"], o["gold_cost"], o["purchase_error"])
                               for o in offers if o["occupied"]])
                break
            slot, why = pick
            self.act(f"{why} · {slot['name']} ({slot['owned_copies']} copies)", type="buy_shop_slot",
                     slot=slot["slot"])

    def trim_bench(self, liquidate=False):
        for p in bench_candidates(self.plan, self.state):
            used = len(self.state["roster"]) - self.state["deployed_count"]
            if used < self.capacity - 1 and (not liquidate or self.state["money"] >= 8):
                break
            self.sell(p, "release bench")

    def manage(self, losses):
        s = self.state
        stage = s["fight"] + 1
        if s["talent"] == "protagonist" and not s["fight"] and not losses:
            choices = self.request("legal_actions", action_type="choose_reward")["candidates_by_field"][0]
            choice = next(c for c in choices["candidates"] if c["label"].endswith(self.plan.discipline))
            self.act(choice["label"], type="choose_reward", reward_id=choice["value"])
        reserve = 0 if losses or stage >= 28 else min(30, max(0, (stage - 5) * 3))
        if not s["fight"]:
            self.buy(self.economy["購買經驗費用"])
        else:
            self.buy(reserve, merges_only=True)
        self.trim_bench(liquidate=losses >= 2)
        if self.state["remaining_ban_capacity"]:
            self.ban()
        stable = any(p["star"] >= 2 for p in self.state["roster"])
        opening = stage <= 4 and self.state["level"] >= 2 and not stable
        if not opening and (self.plan.synergy != "奇門" or stage <= 4 or stage >= 8 or losses):
            self.level(max(0, reserve - 10))
        self.buy(reserve)
        roll_cost = self.economy["刷新費用"]
        paid = self.request("inspect_plan")["paid_experience_needed"]
        roll_reserve = reserve
        if not opening and not losses and stage < 28 and (self.plan.synergy != "奇門" or stage >= 8):
            roll_reserve = rolling_reserve(self.state, self.economy, reserve, paid)
        while "refresh_shop" in self.state["legal_action_types"]:
            s = self.state
            free = s["free_shop_refresh_available"]
            if not free and (s["money"] < roll_reserve + roll_cost + (2 if losses else 4) or
                             not (losses or stage >= 12 or stage == 4 and opening or
                                  self.plan.synergy == "奇門" and stage >= 4)):
                break
            self.act("free refresh" if free else f"roll above {roll_reserve} gold", type="refresh_shop")
            self.trim_bench()
            self.buy(reserve)
            if self.state["remaining_ban_capacity"]:
                self.ban()
        if "choose_late_bloomer" in self.state["legal_action_types"] and stage >= 5:
            s = self.state
            viable = [p for p in s["roster"] if p["fights_won"] + s["remaining_victory_battles"] >= s["evolution_wins"]]
            if viable and (stage >= 9 or any(p["name"] in self.plan.carries for p in viable)):
                target = max(viable, key=lambda p: (self.plan.priority(p["name"]), p["star"], p["fights_won"]))
                self.act(f"train · {target['name']}", type="choose_late_bloomer", chess_instance_id=target["instance_id"])

    def deploy(self, challenge, exclude=()):
        s = self.state
        load_equipment(self.request, s, self.equipment)
        current = sorted(p["instance_id"] for p in s["roster"] if p["deployed"])
        candidates = []
        for ids in lineups(self.plan, s, self.roles, challenge):
            if ids == exclude:
                continue
            actions = [dict(type="set_deployment", chess_instance_ids=ids)]
            actions.extend(equip_actions(s, ids, self.equipment, self.roles))
            preview = self.request("preview_actions", actions=actions, detail="compact")
            score = score_preview(preview)
            if score:
                value, active = score
                candidates.append((value, actions, active))
        if exclude and not candidates:
            return False
        value, actions, active = max(candidates, key=lambda x: x[0])
        self.log(cleared=s["fight"], boards=[dict(score=v, ids=a[0]["chess_instance_ids"], synergies=c)
                                             for v, a, c in candidates], chosen=value)
        if list(actions[0]["chess_instance_ids"]) == current:
            actions = actions[1:]
        for action in actions:
            self.act(f"best preview · {value}", **action)
        actual = {c["name"]: c["active_threshold"] for c in self.state["combos"] if "active_threshold" in c}
        if actual != active or self.state["deployment_overflow"]:
            raise ValueError("Deployment diverged from native preview")
        return True

    def search(self, branches, budget, kind, preferred_map=None):
        def progress(record):
            self.log(search_progress=record)
            self.trace.flush()
            print(f"{Path(self.trace.name).parent.name} F{record['stage']} · {kind} at decision "
                  f"{record['replay_sequence']} · {record['trials']:,}/{budget:,} trials · {record['wins']:,} wins",
                  flush=True)

        winner, record, rewards = run_search(self.request, self.state, self.prefix, self.options,
                                              kind, branches, budget, preferred_map, progress)
        self.searches.append(record)
        self.log(search=record, selected=winner, alternatives=rewards)
        if not winner:
            return None
        actions, prediction = winner
        for action in actions:
            self.act(f"search · {kind}", **action)
        return prediction

    def search_enabled(self):
        stages = self.options.search_stages
        return not stages or self.state["fight"] + 1 in stages

    def retry_formation(self, challenge, attempt, *, defer_rewards=False):
        """Return None when there is no placement worth submitting on the live timeline."""
        if self.options.formation == "fixed":
            return None
        board = self.lost_board
        mid = board["chosen_map_id"]
        slots, layout = self.state["formation_slots"], self.maps[mid]
        prediction = None
        if self.options.search and self.search_enabled():
            choices = formation_branches(slots, layout, board, self.can_choose_map, challenge)
            prediction = self.search(choices, self.options.search, "expedition" if challenge else "formation")
            if not prediction:
                return None
        elif attempt <= 3:
            patterns = slot_patterns(slots, layout, board)
            different = next((mask for i, mask in enumerate(patterns) if i == attempt - 1), None)
            if different:
                self.act("regroup on revealed map", type="set_formation", chess_instance_ids=different)
            self.prepare(challenge, 0 if different and attempt == 2 else attempt - 1, mid)
        else:
            return None
        return self.resolve(challenge, attempt, "formation", prediction, defer_rewards=defer_rewards)

    def prepare(self, challenge, variation, retry_map=None):
        if challenge:
            self.act(challenge, type="start_challenge", challenge_name=challenge)
        else:
            self.act("campaign", type="prepare_battle")
        board = self.state["prepared_battle"]
        self.can_choose_map = "choose_map" in self.state["legal_action_types"]
        if self.can_choose_map:
            maps = [m["map_id"] for m in board["map_candidates"]]
            if any(mid not in self.maps for mid in maps):
                full = self.request("observe", detail="full")["game_state"]["prepared_battle"]
                self.maps.update((m["map_id"], m) for m in full["map_candidates"])
            ranked = map_order(self.maps, maps, self.state["formation_slots"], len(enemies(board)))
            self.act("keep map" if retry_map is not None else "concentrate lanes",
                     type="choose_map", map_id=retry_map if retry_map is not None else ranked[0])
        if self.options.formation == "fixed":
            return
        board = self.request("inspect_prepared_battle", detail="full")
        self.maps.update((m["map_id"], m) for m in board["map_candidates"] if "ally_slots" in m)
        ids = [p["unit_id"] for p in allies(board)]
        target = tactical_order(board, self.plan, variation)
        for action in swaps(ids, target):
            self.act("assign pressure lanes", **action)

    def resolve(self, challenge, attempt, retry="", prediction=None, *, defer_rewards=False, expedition=""):
        s = self.state
        board = s["prepared_battle"]
        team, opponent = allies(board), enemies(board)
        stage = s["fight"] + 1
        positions = tuple(point(p) for p in team)
        if retry == "formation":
            before = self.lost_board
            if (any(board[k] != before[k] for k in ("battle_seed", "chosen_map_id")) or
                    enemies(before) != opponent or
                    any({k: v for k, v in p.items() if k not in ("x", "y")} !=
                        {k: v for k, v in q.items() if k not in ("x", "y")}
                        for p, q in zip(allies(before), team, strict=True)) or
                    positions == tuple(point(p) for p in allies(before))):
                raise ValueError("Formation retry changed combat inputs or repeated the same placement")
        growth = {p["instance_id"]: p["fights_won"] for p in s["roster"]}
        def describe(units):
            return " ".join(f"{p['name']}{p['star']}@{p['x']},{p['y']}[{p['weapon']}/{p['armor']}]" for p in units)
        self.log(stage=stage, challenge=challenge, attempt=attempt, retry=retry, map=board["chosen_map_id"],
                 seed=board["battle_seed"], slots=s["formation_slots"], units=board["units"], growth=growth)
        self.act("fight", type="start_battle")
        result = self.request("inspect_last_battle", sections=["survivors"])
        won = result["outcome"] == "player_victory"
        survivors = [u for u in result["survivors"] if u["team"] == "我方" and not u["summoned"]]
        if prediction and (result["outcome"], result["end_frame"], len(survivors)) != (
                prediction["outcome"], prediction["end_frame"], prediction["allies_alive"]):
            raise ValueError("Live battle diverged from the selected trial")
        self.battles.append(dict(stage=stage, challenge=challenge, attempt=attempt, won=int(won),
            retry=retry, formation_rescue=int(won and not challenge and retry == "formation"),
            expedition=expedition, reward=" / ".join(self.picks) if expedition else "", searched=int(bool(prediction)),
            level=s["level"], gold=s["money"], income=self.state["money"] - s["money"],
            allies=len(team), survivors=len(survivors), enemies=len(opponent), frames=result["end_frame"],
            map=board["chosen_map_name"], seed=board["battle_seed"], team=describe(team),
            opponent=describe(opponent), slots=" ".join(map(str, s["formation_slots"])),
            synergies=" ".join(f"{c['name']}{c['active_threshold']}" for c in s["combos"] if "active_threshold" in c)))
        if won and challenge == "五絕論劍" and s["talent"] == "protagonist":
            hero = next(p for p in self.state["roster"] if p.get("protagonist"))
            self.picks.append(f"{hero['name']} {hero['star']}★")
        if not defer_rewards:
            self.rewards()
        if challenge and won:
            self.battles[-1]["reward"] = " / ".join(self.picks)
        self.lost_board = None if won else board
        return won

    def expedition(self, rescue):
        mode = self.options.challenges
        if mode == "off" or (rescue and mode == "early") or (not rescue and mode == "rescue"):
            return None
        s = self.state
        choices = []
        for name, (start, deadline) in EXPEDITIONS.items():
            due = start - 2 if rescue else start if mode == "early" else deadline
            if s["fight"] < due or name in self.tried or name in s["completed_challenges"]:
                continue
            if name == "五絕論劍" and s["talent"] == "protagonist":
                natural = {p["role_id"] for p in s["roster"] if not p.get("protagonist")
                           and self.plan.discipline in self.roles[p["role_id"]]["combos"]}
                if len(natural) < 2:
                    continue
            if name not in self.challenges:
                self.challenges[name] = self.request("inspect_challenge", challenge_name=name)
            choices.append((name, challenge_value(self.plan, s, self.challenges[name])))
        if rescue:
            choices.sort(key=lambda pair: pair[1], reverse=True)
        if choices:
            self.log(cleared=s["fight"], expedition_options=choices, rescue=rescue)
        for name, _ in choices:
            self.tried.add(name)
            self.picks.clear()
            self.deploy(name)
            self.prepare(name, 0)
            won = self.resolve(name, 1, "rescue" if rescue else "", defer_rewards=rescue)
            if not won:
                won = self.retry_formation(name, 2, defer_rewards=rescue)
                if won is False and rescue:
                    won = self.retry_formation(name, 3, defer_rewards=True)
            if won:
                if rescue:
                    return name
                self.manage(0)
        return None

    def campaign(self, limit):
        self.deploy("")
        self.prepare("", 0)
        if self.resolve("", 1):
            return True
        lineup_budget = self.options.lineup_search if self.search_enabled() else 0
        reward_budget = self.options.reward_search if self.search_enabled() else 0
        tried_substitution = False
        for attempt in range(2, limit + 1):
            s, board = self.state, self.lost_board
            mid = board["chosen_map_id"]
            outcome = self.retry_formation("", attempt)
            if outcome is not None:
                if outcome:
                    return True
                continue

            if lineup_budget:
                alternatives = lineup_branches(s, self.equipment, self.roles)
                if prediction := self.search(alternatives, lineup_budget, "lineup", mid):
                    return self.resolve("", attempt, "lineup", prediction)

            # A challenge win advances growth and can change the map and battle seed.
            # Keep this recovery path separate from strictly position-only retries.
            name = self.expedition(rescue=True)
            if name:
                challenge_result = self.battles[-1]
                if reward_budget and self.state.get("pending_reward"):
                    self.state = self.request("observe", detail="full")["game_state"]
                    choices = reward_choices(self.request, self.state, self.plan, self.roles, self.equipment, self.economy)
                    options = reward_branches(self.request, choices, mid, self.maps)
                    if prediction := self.search(options, reward_budget, "reward", mid):
                        challenge_result["reward"] = " / ".join(self.picks)
                        return self.resolve("", attempt, "challenge", prediction, expedition=name)
                self.rewards()
                challenge_result["reward"] = " / ".join(self.picks)
            elif not lineup_budget and not tried_substitution and attempt < limit:
                tried_substitution = True
                current = tuple(sorted(p["instance_id"] for p in s["roster"] if p["deployed"]))
                if self.deploy("", exclude=current):
                    self.prepare("", 0, mid)
                    if self.resolve("", attempt, "lineup"):
                        return True
                    continue
            self.manage(0 if name else max(2, attempt - 1))
            self.deploy("")
            retry = "challenge" if name else "upgrades"
            if not name and not combat_changed(s, self.state):
                if "reroll_enemy_seed" not in self.state["legal_action_types"]:
                    return False
                self.act("no new upgrades · change opponent", type="reroll_enemy_seed")
                retry = "enemy"
            self.prepare("", attempt - 1)
            if self.resolve("", attempt, retry, expedition=name or ""):
                return True
        return False

    def play(self, talent, seed, pool, through, limit, output):
        self.state = self.request("new", difficulty="hard", talent=talent, seed=hex(seed))["game_state"]
        self.rewards()
        catalog = self.request("inspect_catalog", role_ids=[0, *pool])
        self.roles = {r["role_id"]: r for r in catalog["roles"]}
        self.capacity = self.request("inspect_plan")["bench_capacity"]
        total = self.state["total_campaign_rounds"]
        goal = min(total, through or total)
        while self.state["fight"] < goal:
            self.retired.clear()
            self.tried.clear()
            self.manage(0)
            self.expedition(rescue=False)
            if not self.campaign(limit):
                break
        self.request("save_game", slot="end")
        self.request("export_save_file", slot="end", path=str(output / "save.json"))
        cleared = self.state["fight"]
        if self.state["campaign_complete"]:
            self.act("campaign complete", type="finish_run")
        replay = self.request("export_replay")["replay_jsonl"]
        (output / "replay.jsonl").write_bytes(replay.encode("utf-8"))
        verified = self.request("verify_replay", replay_jsonl=replay)
        if not verified["valid"]:
            raise ValueError(f"Replay verification failed: {verified}")
        write_csv(output / "battles.csv", self.battles)
        if self.searches:
            write_csv(output / "searches.csv", self.searches)
        losses = [b for b in self.battles if not b["won"]]
        return dict(cleared=cleared, goal=goal, complete=self.state["campaign_complete"],
                    campaign_losses=sum(not b["challenge"] for b in losses),
                    challenges=len(self.state["completed_challenges"]), challenge_losses=sum(bool(b["challenge"]) for b in losses),
                    formation_rescues=sum(b["formation_rescue"] for b in self.battles),
                    challenge_followup_wins=sum(int(b["won"]) for b in self.battles if b["retry"] == "challenge"),
                    reward_search_wins=sum(b["searched"] for b in self.battles if b["retry"] == "challenge"),
                    trials=sum(record["trials"] for record in self.searches),
                    verified=verified["valid"], fingerprint=catalog["content_fingerprint"])


def main(argv=None):
    parser = argparse.ArgumentParser(prog="kys-tools campaign-bot", description=__doc__)
    parser.add_argument("--cli", type=Path, default=Path("x64/Release/kys_chess_cli.exe"))
    parser.add_argument("--config-root", type=Path, default=Path("config"))
    parser.add_argument("--data-root", type=Path, default=Path("build/content/game"))
    parser.add_argument("--output", type=Path, required=True, help="New directory for logs, replays and summary")
    parser.add_argument("--seeds", type=lambda n: int(n, 0), nargs="+", default=[1])
    parser.add_argument("--talents", choices=TALENTS, nargs="+", default=["divine_arms"])
    parser.add_argument("--plans", choices=PLANS, nargs="+", default=["strategists"])
    parser.add_argument("--through", type=int, help="Stop after this campaign victory")
    parser.add_argument("--attempts", type=int, default=6, help="Maximum attempts per campaign fight")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--formation", choices=("tactical", "fixed"), default="tactical")
    parser.add_argument("--challenges", choices=("adaptive", "early", "rescue", "off"), default="adaptive",
                        help="Reserve expeditions for losses, take them early, use only after losses, or skip")
    parser.add_argument("--search", type=int, default=0, metavar="N",
                        help="After a loss, try up to N alternative placements per fight")
    parser.add_argument("--lineup-search", type=int, default=0, metavar="N",
                        help="Also try N roster substitutions and equipment transfers after a loss")
    parser.add_argument("--reward-search", type=int, metavar="N",
                        help="Try N challenge reward, purchase and placement combinations (defaults to --search)")
    parser.add_argument("--search-jobs", type=int, default=1, help="Native workers per simultaneous campaign")
    parser.add_argument("--search-batch", type=int, default=32, help="Trials per request, up to 4096")
    parser.add_argument("--search-stages", type=int, nargs="+", metavar="F",
                        help="Use the search budgets only at these campaign stages, including their challenges")
    parser.add_argument("--sweep", action="store_true", help="Finish the trial budget even after finding a win")
    args = parser.parse_args(argv)
    if args.reward_search is None:
        args.reward_search = args.search
    if min(args.attempts, args.jobs, args.through if args.through is not None else 1) < 1:
        parser.error("attempts, jobs and through must be positive")
    if any(n < 0 or n >= 2**64 for n in args.seeds):
        parser.error("seeds must be unsigned 64-bit integers")
    budgets = (args.search, args.lineup_search, args.reward_search)
    if min(budgets) < 0 or not 1 <= args.search_batch <= 4096 or not 1 <= args.search_jobs <= 64:
        parser.error("search must be nonnegative, search-batch 1..4096 and search-jobs 1..64")
    if ((args.search or args.reward_search) and args.formation == "fixed") or (args.sweep and not any(budgets)):
        parser.error("search requires tactical formation and sweep requires search")
    if args.search_stages and (not any(budgets) or min(args.search_stages) < 1):
        parser.error("search-stages requires a search budget and positive stages")
    def config(name):
        return yaml.safe_load((args.config_root / f"chess_{name}.yaml").read_text(encoding="utf-8"))
    pool = config("pool")["角色"]
    economy = config("balance_hard")["經濟"]
    args.output.mkdir(parents=True)
    Path("build").mkdir(exist_ok=True)
    (args.output / "settings.json").write_text(json.dumps(vars(args), default=str, indent=2) + "\n", encoding="utf-8")
    def run(case):
        plan, talent, seed = case
        folder = (args.output / f"{plan}-{talent}-{seed:x}").resolve()
        folder.mkdir()
        options = ["--data-root", str(args.data_root), "--config-root", str(args.config_root)]
        if any(budgets):
            options.append("--search")
        with tempfile.TemporaryDirectory(dir="build") as save_dir, CliSession(args.cli, options, save_dir) as cli, \
                (folder / "decisions.jsonl").open("w", encoding="utf-8") as trace:
            player = Player(cli, PLANS[plan], trace, economy, args)
            result = player.play(talent, seed, pool, args.through, args.attempts, folder)
        print(f"{folder.name} F{result['cleared']}/{result['goal']} · {result['campaign_losses']} losses", flush=True)
        return dict(plan=plan, talent=talent, seed=hex(seed), **result), player.battles
    cases = dict.fromkeys(product(args.plans, args.talents, args.seeds))
    with ThreadPoolExecutor(max_workers=args.jobs) as workers:
        summaries, battles = zip(*workers.map(run, cases))
    write_csv(args.output / "summary.csv", summaries)
    write_csv(args.output / "stages.csv", stage_summary(battles))

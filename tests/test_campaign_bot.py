"""Player policy and search tests with synthetic shops, formations and reward menus."""

import unittest
from itertools import permutations, product
from types import SimpleNamespace

from tools.dev.campaign_bot import stage_summary
from tools.dev.campaign_formation import formation_branches, orders, tactical_order
from tools.dev.campaign_policy import (PLANS, choose_purchase, choose_reward, equipment_moves, lineups,
                                       score_preview, substitutions)
from tools.dev.campaign_search import gold_purchases, reward_branches, reward_choices, reward_team, run_search


PLAN = PLANS["strategists"]
ECONOMY = {"購買經驗數量": 5, "購買經驗費用": 5}


def piece(uid, name, cost=1, deployed=True, **kwargs):
    fields = dict(instance_id=uid, role_id=uid, name=name, cost=cost, star=1, deployed=deployed,
                  late_bloomer_chosen=False, fights_won=0)
    return fields | kwargs


class FormationTests(unittest.TestCase):
    def test_ordering_visits_rotations_and_swaps_only_once(self):
        for n in range(1, 7):
            with self.subTest(size=n):
                ids = tuple(range(1, n + 1))
                self.assertCountEqual(orders(ids), permutations(ids))

    def test_permutations_include_empty_slots_and_exclude_only_the_last_battle(self):
        layout = dict(ally_slots=[[i, 0] for i in range(5)])
        slots = [41, -1, 92, 17, -1]
        # Unit IDs follow the formation slots. The last fight swapped units 1 and 3.
        prior = (3, 2, 0)
        units = [dict(team="我方", unit_id=i, x=x, y=0) for i, x in enumerate(prior, 1)]
        board = dict(units=units + [dict(team="敵方", x=1, y=3)], chosen_map_id=9)
        seen = []
        for branch in formation_branches(slots, layout, board, True, "試煉"):
            moves = iter(branch)
            first = next(moves)
            mask = slots
            if first["type"] == "set_formation":
                mask = first["chess_instance_ids"]
                first = next(moves)
            self.assertEqual([x for x in mask if x >= 0], [41, 92, 17])
            self.assertEqual(first, dict(type="start_challenge", challenge_name="試煉"))
            self.assertEqual(next(moves), dict(type="choose_map", map_id=9))
            positions = [i for i, value in enumerate(mask) if value >= 0]
            for move in moves:
                self.assertEqual(move["type"], "swap_positions")
                a, b = move["first_unit_id"] - 1, move["second_unit_id"] - 1
                positions[a], positions[b] = positions[b], positions[a]
            seen.append(tuple(positions))
        self.assertCountEqual(seen, set(permutations(range(5), 3)) - {prior})

    def test_strong_front_guards_a_ranged_carry_and_changes_lane_on_retry(self):
        def unit(uid, x, hp, reach, team="我方"):
            return dict(unit_id=uid, name="黃蓉" if uid == 1 else "前鋒", x=x, y=0, team=team,
                        preview_stats=dict(max_hp=hp, defence=10, attack=100),
                        abilities=[dict(ultimate=False, attack_reach_units=reach)])
        board = dict(board="  0 1 2 3 4 5 6\n0 A2 . # . A1 . E1\n圖例：\n",
                     units=[unit(1, 4, 400, 240), unit(2, 0, 1200, 56), unit(3, 6, 600, 56, "敵方")])
        self.assertEqual(tactical_order(board, PLAN), (2, 1))
        self.assertEqual(tactical_order(board, PLAN, 1), (1, 2))


class PolicyTests(unittest.TestCase):
    def test_shop_checks_late_slots_and_respects_a_merge_even_at_the_reserve(self):
        def offer(i, name, copies):
            return dict(slot=i, occupied=True, name=name, role_id=i, owned_copies=copies,
                        purchase_legal=True, projected_gold_after=0, synergies=[])
        state = dict(fight=15, roster=[piece(2, "趙敏")], maximum_deployment=1, combos=[])
        slots = [offer(1, "黃蓉", 0), dict(occupied=False), offer(2, "趙敏", 2), offer(3, "郭靖", 8)]
        stats = dict(max_hp=300, attack=100, defence=55, speed=70)
        roles = {i: dict(base_stats=stats) for i in range(1, 4)}
        choice, reason = choose_purchase(PLAN, state, slots, 30, roles)
        self.assertEqual((choice["slot"], reason), (3, "complete 3-star"))
        self.assertIsNone(choose_purchase(PLAN, state, slots[:2], 30, roles))

    def test_required_pieces_and_distinct_discipline_companions_survive_team_selection(self):
        roster = [piece(1, "主角", protagonist=True, role_id=0), piece(2, "甲"),
                  piece(3, "乙"), piece(4, "丙", 5), piece(5, "甲", role_id=2, deployed=False)]
        state = dict(talent="protagonist", fight=12, roster=roster, base_deployment=3)
        roles = {i: dict(combos=[PLAN.discipline] if i in (2, 3) else []) for i in (0, 2, 3, 4)}
        teams = list(lineups(PLAN, state, roles, "五絕論劍"))
        self.assertTrue(teams)
        self.assertTrue(all({1, 2, 3}.issubset(ids) for ids in teams))
        self.assertIsNone(score_preview(dict(next_observation=dict(deployment_overflow=1),
                                             requested_count=1, accepted_count=1)))

    def test_bench_and_equipment_transfers_protect_the_training_target(self):
        roster = [piece(1, "甲", late_bloomer_chosen=True), piece(2, "乙"), piece(3, "丙", deployed=False)]
        state = dict(roster=roster, equipment_inventory=[])
        self.assertEqual(list(substitutions(state, {}, {})),
                         [[dict(type="set_deployment", chess_instance_ids=[1, 3])]])
        state["equipment_inventory"] = [dict(instance_id=10 + i, assigned_chess_instance_id=uid,
                                             equipment=dict(type="武器")) for i, uid in enumerate((1, 2, -1, 3))]
        moves = list(equipment_moves(state))
        self.assertEqual(len(moves), 5)
        self.assertEqual([m["target_chess_instance_id"] for m in moves[0]], [2, 1])
        self.assertEqual({m[0]["equipment_instance_id"] for m in moves[1:]}, {12, 13})

    def test_gear_sweep_covers_joint_weapon_and_armor_assignments_once(self):
        fighters = (1, 2, 3)
        original = (1, 2, 1)
        kinds = ("武器", "武器", "防具")
        gear = [dict(instance_id=i, assigned_chess_instance_id=holder, equipment=dict(type=kinds[i]))
                for i, holder in enumerate(original)]
        state = dict(roster=[piece(i, "甲") for i in fighters], equipment_inventory=gear)
        seen = []
        for moves in equipment_moves(state):
            holders = list(original)
            for move in moves:
                item, target = move["equipment_instance_id"], move["target_chess_instance_id"]
                for i, holder in enumerate(holders):
                    if kinds[i] == kinds[item] and holder == target:
                        holders[i] = -1
                holders[item] = target
            seen.append(tuple(holders))
        expected = {(*weapons, armor) for weapons, armor in product(permutations(fighters, 2), fighters)}
        self.assertCountEqual(seen, expected - {original})

    def test_reward_team_fills_an_empty_slot_before_replacing_anyone(self):
        state = dict(roster=[piece(1, "甲", late_bloomer_chosen=True), piece(2, "乙"),
                             piece(3, "丙", 5, deployed=False)], maximum_deployment=3)
        self.assertEqual(reward_team(state, 3), [1, 2, 3])
        state["maximum_deployment"] = 2
        self.assertEqual(reward_team(state, 3), [1, 3])

    def test_gold_can_buy_a_level_or_complete_a_visible_pair(self):
        state = dict(money=10, experience=2, experience_for_next_level=8, legal_action_types=["buy_exp"],
                     deployed_count=1, roster=[piece(1, "甲"), piece(2, "乙", deployed=False)],
                     shop=[dict(occupied=True, role_id=2, slot=i, name="乙") for i in (2, 5)])
        self.assertEqual(list(gold_purchases(PLAN, state, ECONOMY)), [
            ([], None), ([dict(type="buy_exp"), dict(type="buy_exp")], None),
            ([dict(type="buy_shop_slot", slot=2), dict(type="buy_shop_slot", slot=5)], 2)])

    def test_no_expensive_reward_or_duplicate_category_grant(self):
        def option(key, label, **extra):
            return dict(id=key, label=label, gold_cost=0, role_id=-1, chess_instance_id=-1) | extra
        hero = piece(1, "甲")
        category = option("upgrade", "升星", challenge_reward_type="star_up_1_to_2")
        reward = dict(id="expedition", options=[category, option("cash", "金幣", challenge_reward_type="gold")])
        state = dict(pending_reward=reward, roster=[hero], money=0, equipment_inventory=[],
                     maximum_deployment=1, experience=0, experience_for_next_level=0,
                     legal_action_types=[], shop=[])
        nested = dict(id="promote", options=[option("star:1", "甲", role_id=1, chess_instance_id=1),
                                            option("paid", "乙", gold_cost=4)])
        self.assertEqual(choose_reward(PLAN, state | dict(pending_reward=nested))["id"], "star:1")

        def request(method, actions, detail):
            self.assertEqual(method, "preview_actions")
            pending = nested if [a["reward_id"] for a in actions] == ["upgrade"] else None
            return dict(accepted_count=len(actions), next_observation=state | dict(pending_reward=pending))
        choices = list(reward_choices(request, state, PLAN, {}, {}, ECONOMY))
        self.assertEqual([[a["reward_id"] for a in path] for path in choices], [["upgrade", "star:1"], ["cash"]])


class SearchTests(unittest.TestCase):
    def test_rejected_lineups_do_not_consume_the_battle_budget(self):
        prefix = dict(state_hash="a", evidence_hash="b", replay_sequence=18)
        options = SimpleNamespace(search_jobs=1, search_batch=2, sweep=True)
        attempted = []

        def request(method, **params):
            if method == "search_prefix":
                return prefix
            trials = []
            for branch in params["branches"]:
                attempted.append(branch)
                trials.append(dict(failed_index=0, error_code="deployment_limit_exceeded") if not branch
                              else dict(outcome="player_defeat"))
            return dict(prefix=prefix, unverified=True, requested_actions=len(trials), evaluated_actions=len(trials),
                        simulated_battles=sum("outcome" in trial for trial in trials), trials=trials)
        prepare = [dict(type="prepare_battle")]
        _, record, _ = run_search(request, dict(state_hash="a", fight=19), prefix, options, "lineup",
                                  [[], prepare, prepare, prepare], 2)
        self.assertEqual(attempted, [[], prepare, prepare])
        self.assertEqual((record["trials"], record["rejected"], record["simulated_battles"]), (2, 1, 2))

    def test_reward_positions_use_the_post_challenge_map_and_merged_instance(self):
        slots = [8, -1, 30]
        units = [dict(unit_id=1, team="我方", x=0, y=0), dict(unit_id=2, team="我方", x=2, y=0),
                 dict(unit_id=3, team="敵方", x=1, y=4)]
        layout = dict(map_id=7, ally_slots=[[0, 0], [1, 0], [2, 0]])
        moves = [dict(type="choose_reward", reward_id="promote"), dict(type="choose_reward", reward_id="star:8")]
        def request(method, actions, detail):
            self.assertEqual(method, "preview_actions")
            self.assertEqual(actions, [*moves, dict(type="prepare_battle")])
            board = dict(units=units, chosen_map_id=7, map_candidates=[layout])
            projected = dict(prepared_battle=board, formation_slots=slots, legal_action_types=["start_battle"])
            return dict(accepted_count=len(actions), next_observation=projected)
        maps = {}
        branches = list(reward_branches(request, [moves], 11, maps))
        self.assertEqual(maps, {7: layout})
        self.assertEqual(len(branches), 6)
        self.assertTrue(all(branch[:2] == moves for branch in branches))
        self.assertTrue(any(a["type"] == "set_formation" and 30 in a["chess_instance_ids"]
                            for branch in branches for a in branch))

    def test_sweep_chooses_the_strongest_win_and_detects_a_changed_journal(self):
        prefix = dict(state_hash="a", evidence_hash="b", replay_sequence=5)
        options = SimpleNamespace(search_jobs=2, search_batch=1, sweep=True)
        state = dict(fight=3, state_hash="a")
        branches = [[dict(type="prepare_battle")], [dict(type="choose_map", map_id=2)]]
        def request(method, **args):
            if method == "search_prefix":
                return live
            trial = dict(outcome="player_victory", allies_alive=1 + branches.index(args["branches"][0]))
            return dict(prefix=prefix, unverified=True, requested_actions=1, evaluated_actions=1,
                        simulated_battles=1, trials=[trial])
        live = prefix
        winner, record, _ = run_search(request, state, prefix, options, "formation", branches, 2)
        self.assertEqual(winner[0], branches[1])
        self.assertEqual(record["wins"], 2)
        live = prefix | dict(evidence_hash="changed")
        with self.assertRaisesRegex(ValueError, "timeline"):
            run_search(request, state, prefix, options, "formation", branches, 2)

    def test_search_handles_new_map_choice_skips_illegal_team_and_stops_at_first_winning_batch(self):
        prefix = dict(state_hash="a", evidence_hash="b", replay_sequence=20)
        options = SimpleNamespace(search_jobs=3, search_batch=2, sweep=False)
        first = dict(type="choose_reward", reward_id="star:1")
        branches = [[first, dict(type="prepare_battle")], [dict(type="set_deployment")], []]
        calls = []

        def request(method, **args):
            if method == "search_prefix":
                return prefix
            self.assertEqual((method, args["prefix"], args["jobs"]), ("simulate_battles", prefix, 3))
            calls.append(args["branches"])
            trials = ([dict(map_candidates=[1, 2], failed_index=2),
                       dict(failed_index=0, error_code="deployment_limit_exceeded")] if len(calls) == 1
                      else [dict(outcome="player_victory", allies_alive=2)])
            return dict(prefix=prefix, unverified=True, requested_actions=3, evaluated_actions=2,
                        simulated_battles=int(len(calls) == 2), trials=trials)
        winner, record, alternatives = run_search(request, dict(fight=4, state_hash="a"), prefix,
                                                  options, "reward", branches, 3, 2)
        self.assertEqual(winner[0][-1], dict(type="choose_map", map_id=2))
        self.assertEqual([len(c) for c in calls], [2, 1])
        self.assertEqual((record["trials"], record["wins"], record["rejected"]), (1, 1, 1))
        self.assertEqual(alternatives, [dict(reward_ids=("star:1",), trials=1, wins=1)])

    def test_stage_counts_include_losses_but_exclude_expedition_fights(self):
        loss = dict(stage=13, attempt=1, challenge="", retry="", won=0, searched=0)
        runs = [[loss, loss | dict(challenge="試煉", won=1),
                 loss | dict(attempt=2, retry="challenge", won=1, searched=1)], [loss], [loss | dict(won=1)]]
        row, = stage_summary(runs)
        self.assertEqual([row[k] for k in ("reached", "cleared", "stalled", "attempts", "first_wins",
                                           "challenge_wins", "reward_search_wins")], [3, 2, 1, 4, 1, 1, 1])

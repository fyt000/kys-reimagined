#!/usr/bin/env python3
"""產生目前版本的整備畫面測試資料與隔離的 WASM 注入頁面。"""

import argparse
import html
import json
import os
import subprocess
from copy import deepcopy
from itertools import cycle, islice
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
NEW_GAME = {"difficulty": "hard", "seed": "0x0000000000000001", "detail": "compact"}


def native_checkpoint(args, new_game=NEW_GAME, *, actions=(), source=None, label=""):
    """Run the native game once and return its compact view and exported checkpoint."""
    slot = {"slot": "ui"}
    requests = [("new", new_game)]
    if source is not None:
        requests.extend([("import_save", {**slot, "checkpoint": source}), ("load_game", slot)])
    requests.extend(("act", {"action": action, "detail": "compact"}) for action in actions)
    requests.extend([("observe", {"detail": "compact"}), ("save_game", {**slot, "label": label}), ("export_save", slot)])
    completed = subprocess.run(
        [str(args.cli.resolve()), "--jsonl", "--data-root", str(args.data_root.resolve())],
        input="".join(json.dumps({"id": index, "method": method, "params": params},
                                 ensure_ascii=False) + "\n"
                      for index, (method, params) in enumerate(requests)),
        capture_output=True, text=True, encoding="utf-8", check=True, cwd=ROOT,
    )
    responses = [json.loads(line) for line in completed.stdout.splitlines()]
    if len(responses) != len(requests):
        raise RuntimeError(f"CLI 回應數量不符：{completed.stderr}")
    for (method, _), response in zip(requests, responses):
        if not response["ok"]:
            raise RuntimeError(json.dumps(response, ensure_ascii=False))
        if method == "act" and not response["result"]["accepted"]:
            raise RuntimeError(response["result"]["description"])
    return responses[-3]["result"]["game_state"], responses[-1]["result"]["checkpoint"]


def fixture_page(shell, checkpoint, slug, asset_base):
    # 測試頁完全使用記憶體存檔，包含後續自動存檔也不碰 IndexedDB。
    mount = "FS.mount(IDBFS, {}, '/persist');"
    if shell.count(mount) != 1:
        raise RuntimeError("WASM 持久化掛載已變更，請更新測試頁產生器")
    page = shell.replace(mount, "FS.mount(MEMFS, {}, '/persist');")
    page = page.replace("<head>", f'<head>\n    <base href="{html.escape(asset_base, quote=True)}">', 1)
    settings = {"preparationGuideSeen": True, "simplifiedChinese": False,
                "musicVolume": 0, "soundVolume": 0}
    injection = """<script>
        const initializeGame = Module.onRuntimeInitialized;
        Module.onRuntimeInitialized = function() {
            FS.writeFile('/persist/4.json', SAVE_PAYLOAD);
            FS.writeFile('/persist/setting.json', SETTINGS_PAYLOAD);
            document.documentElement.dataset.chessUiFixture = FIXTURE_NAME;
            initializeGame.call(this);
        };
    </script>
    <script src="kyschess.js" async></script>"""
    slot = {"scene": {"inSubMap": 53, "subMapX": 21, "subMapY": 54, "faceTowards": 1},
            "checkpoint": checkpoint}
    for token, value in (("SAVE_PAYLOAD", json.dumps(slot, ensure_ascii=False)),
                         ("SETTINGS_PAYLOAD", json.dumps(settings)),
                         ("FIXTURE_NAME", slug)):
        injection = injection.replace(token, json.dumps(value, ensure_ascii=False).replace("<", "\\u003c"))
    marker = "{{{ SCRIPT }}}"
    if page.count(marker) != 1:
        raise RuntimeError("WASM 指令碼標記已變更，請更新測試頁產生器")
    return page.replace(marker, injection)


def write_fixture(output, shell, asset_base, slug, checkpoint):
    (output / f"{slug}.json").write_text(json.dumps(checkpoint, ensure_ascii=False, indent=2), encoding="utf-8")
    (output / f"{slug}.html").write_text(fixture_page(shell, checkpoint, slug, asset_base), encoding="utf-8")


def backbone_fixtures(args, write, combos, pool_roles):
    new_game = {**NEW_GAME, "talent": "backbone"}
    opening, checkpoint = native_checkpoint(args, new_game)
    if opening["shop"] or opening["pending_reward"]["id"] != "opening_backbone_conversion":
        raise RuntimeError("中堅開局情境缺少轉換選擇或已生成商店")
    write("backbone-opening", checkpoint)
    choice = next(option for option in opening["pending_reward"]["options"] if option.get("printed_cost") == 5)
    role_id = choice["role_id"]
    tier = choice["cost"]
    _, checkpoint = native_checkpoint(args, new_game, actions=[{"type": "choose_reward", "reward_id": choice["id"]}])
    state = checkpoint["state"]
    state["shop"][0] = {"roleId": role_id, "tier": tier}
    state["level"] = 4
    # 帶齊一個羈絆的成員，讓戰前及戰後畫面都能從同一份整備存檔檢視。
    pool = set(pool_roles)
    combo = min((entry for entry in combos
                 if role_id in entry["成員"] and not entry.get("NPC專用")
                 and entry["閾值"][0]["人數"] <= min(5, len(pool.intersection(entry["成員"])))),
                key=lambda entry: entry["閾值"][0]["人數"])
    companions = [member for member in combo["成員"] if member != role_id and member in pool]
    team = [role_id] + companions[:combo["閾值"][0]["人數"] - 1]
    state["seenRoleIds"] = sorted(set(state["seenRoleIds"] + team))
    for index, member in enumerate(team, 1):
        state["roster"][str(index)] = {
            "instanceId": index, "roleId": member, "star": 2 if member == role_id else 1, "deployed": True,
            "weaponInstanceId": -1, "armorInstanceId": -1, "fightsWon": 2 if member == role_id else 0,
            "luckStacks": 0, "lateBloomerChosen": False}
        state["formationSlots"][index - 1] = index
    state["nextChessInstanceId"] = len(team) + 1
    view, checkpoint = native_checkpoint(args, new_game, source=checkpoint, label="UI 合成測試：中堅轉換")
    if view["shop"][0]["cost"] != tier or view["roster"][0]["cost"] != tier:
        raise RuntimeError("中堅商店或陣容的費用不符")
    write("backbone-management", checkpoint)
    return [{"case": "backbone-opening"}, {"case": "backbone-management", "role_id": role_id, "tier": tier}]


def protagonist_fixtures(args, write, combos, pool_roles):
    new_game = {**NEW_GAME, "seed": "0x000000000000022d", "talent": "protagonist"}
    opening, checkpoint = native_checkpoint(args, new_game, label="UI 測試：入局開局")
    write("protagonist-opening", checkpoint)
    # Seed 557 Hard protagonist starts with 3 copies of 閻基 in slots 0, 1, 5.
    _, teacher_cp = native_checkpoint(
        args, new_game,
        actions=[{"type": "buy_shop_slot", "slot": slot} for slot in (0, 1, 5)],
        label="UI 測試：入局拜師",
    )
    write("protagonist-teacher", teacher_cp)

    wujue_cp = deepcopy(teacher_cp)
    state = wujue_cp["state"]
    state["fight"] = 4
    state["level"] = 3
    hero = state["roster"]["1"]
    hero["star"] = 2
    hero["fightsWon"] = 4
    hero["protagonist"]["disciplineId"] = 20
    pool = set(pool_roles)
    knife = next(combo for combo in combos if combo["羈絆ID"] == 20)
    companions = [member for member in knife["成員"] if member in pool][:2]
    state["roster"] = {"1": hero}
    state["formationSlots"] = [1] + [-1] * (len(state["formationSlots"]) - 1)
    for index, role_id in enumerate(companions, 2):
        state["roster"][str(index)] = {
            "instanceId": index, "roleId": role_id, "star": 2, "deployed": True,
            "weaponInstanceId": -1, "armorInstanceId": -1, "fightsWon": 2,
            "luckStacks": 0, "lateBloomerChosen": False,
        }
        state["formationSlots"][index - 1] = index
    state["nextChessInstanceId"] = len(companions) + 2
    state["seenRoleIds"] = sorted(set(state["seenRoleIds"] + companions))
    _, wujue_cp = native_checkpoint(args, new_game, source=wujue_cp, label="UI 測試：入局五絕論劍")
    write("protagonist-wujue", wujue_cp)
    return [
        {"case": "protagonist-opening"},
        {"case": "protagonist-teacher"},
        {"case": "protagonist-wujue"},
    ]


def main(argv=None):
    parser = argparse.ArgumentParser(prog="kys-tools ui-fixtures", description=__doc__)
    parser.add_argument("--cli", type=Path, default=ROOT / "x64/Debug/kys_chess_cli.exe")
    parser.add_argument("--data-root", type=Path, default=ROOT / "build/content/game")
    parser.add_argument("--output", type=Path, default=ROOT / "tmp/chess-ui-fixtures")
    args = parser.parse_args(argv)
    output = args.output.resolve()
    build = ROOT / "wasm/build"
    if not (build / "kyschess.wasm").is_file():
        raise RuntimeError("請先執行 wasm/build.ps1")
    shell = (ROOT / "wasm/shell.html").read_text(encoding="utf-8")
    combos = yaml.safe_load((ROOT / "config/chess_combos.yaml").read_text(encoding="utf-8"))["羈絆"]
    capacity_combo = next(combo for combo in combos if any(
        rule["類型"] == "出戰加員" for threshold in combo["閾值"]
        for rule in threshold.get("管理規則", [])))
    members = capacity_combo["成員"]
    threshold = next(level["人數"] for level in capacity_combo["閾值"] if any(
        rule["類型"] == "出戰加員" for rule in level.get("管理規則", [])))
    partial = capacity_combo["閾值"][0]["人數"]
    balance = yaml.safe_load((ROOT / "config/chess_balance_hard.yaml").read_text(encoding="utf-8"))
    equipment = yaml.safe_load((ROOT / "config/chess_equipment.yaml").read_text(encoding="utf-8"))["裝備列表"]
    challenges = yaml.safe_load((ROOT / "config/chess_challenge.yaml").read_text(encoding="utf-8"))["遠征挑戰"]

    _, base = native_checkpoint(args)
    roles = list(reversed(yaml.safe_load((ROOT / "config/chess_pool.yaml").read_text(encoding="utf-8"))["角色"]))
    others = [role_id for role_id in roles if role_id not in members]
    # 先由原生規則取得滿級容量，再產生門檻兩側及失效超員的畫面。
    base["state"]["level"] = balance["最高等級"]
    at_max, _ = native_checkpoint(args, source=base)
    capacity = at_max["base_deployment"]
    cases = [("no-zhijiang", 0, capacity, 0),
             ("partial-zhijiang", partial, capacity, 0),
             ("active-zhijiang", threshold, capacity + 1, 1),
             ("lost-zhijiang", threshold - 1, capacity + 1, 0),
             ("equipment-dense", threshold - 1, capacity + 1, 0)]
    output.mkdir(parents=True, exist_ok=True)
    asset_base = Path(os.path.relpath(build, output)).as_posix() + "/"
    def write(slug, checkpoint):
        write_fixture(output, shell, asset_base, slug, checkpoint)

    summaries = []
    for slug, member_count, deployed, bonus in cases:
        checkpoint = deepcopy(base)
        state = checkpoint["state"]
        team = members[:member_count] + others[:deployed - member_count]
        bench = [role_id for role_id in roles if role_id not in team][:balance["背包上限"]]
        state.update(money=100, fight=12, roster={}, formationSlots=list(range(1, deployed + 1)),
                     seenRoleIds=sorted(set(team + bench)), nextChessInstanceId=len(team + bench) + 1)
        state["formationSlots"] += [-1] * (len(base["state"]["formationSlots"]) - deployed)
        for index, role_id in enumerate(team + bench, 1):
            state["roster"][str(index)] = {
                "instanceId": index, "roleId": role_id, "star": 3, "deployed": index <= deployed,
                "weaponInstanceId": -1, "armorInstanceId": -1, "fightsWon": 12,
                "luckStacks": 0, "lateBloomerChosen": False}
        if slug == "equipment-dense":
            # Overflow both four-row grids with a partial last row, including duplicate item types.
            inventory = state["equipmentInventory"] = {}
            for equipment_type, field in ((0, "weaponInstanceId"), (1, "armorInstanceId")):
                entries = [entry for entry in equipment if entry["裝備類型"] == equipment_type]
                for index, entry in enumerate(islice(cycle(entries), 17)):
                    instance_id = len(inventory) + 1
                    wearer = index + 1 if index < 2 else -1
                    inventory[str(instance_id)] = {
                        "instanceId": instance_id, "itemId": entry["裝備ID"],
                        "assignedChessInstanceId": wearer}
                    if wearer >= 0:
                        state["roster"][str(wearer)][field] = instance_id
            state["nextEquipmentInstanceId"] = len(inventory) + 1
            neigong = yaml.safe_load((ROOT / "config/chess_neigong.yaml").read_text(encoding="utf-8"))
            state["obtainedNeigongIds"] = [magic for tier in neigong["層級分配"] for magic in tier["武功"]]
            state["completedChallengeNames"] = [challenges[0]["名稱"]]
        # 重新保存，讓狀態雜湊、重播 footer 與序列化欄位由目前的原生程式產生。
        observed, checkpoint = native_checkpoint(args, source=checkpoint, label=f"UI 合成測試：{slug}")
        expected = (deployed, capacity + bonus, bonus, max(0, deployed - capacity - bonus))
        actual = tuple(observed[key] for key in (
            "deployed_count", "maximum_deployment", "deployment_bonus", "deployment_overflow"))
        if actual != expected:
            raise RuntimeError(f"{slug} 情境不符：預期 {expected}，實際 {actual}")
        write(slug, checkpoint)
        summaries.append({"case": slug, "deployed": deployed, "capacity": capacity + bonus,
                          "bonus": bonus, "overflow": actual[3],
                          "bonus_sources": observed["deployment_bonus_sources"]})
        print(f"{slug}: {deployed}/{capacity + bonus}, +{bonus}, 超員 {actual[3]}")
    summaries.extend(backbone_fixtures(args, write, combos, roles))
    summaries.extend(protagonist_fixtures(args, write, combos, roles))
    glossary = deepcopy(base)
    glossary["state"]["obtainedNeigongIds"] = [97, 102]
    _, checkpoint = native_checkpoint(args, source=glossary, label="UI 合成測試：詞條說明")
    write("glossary-neigong", checkpoint)
    summaries.append({"case": "glossary-neigong"})
    (output / "manifest.json").write_text(json.dumps(summaries, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"輸出：{output}")
    print("從專案根目錄啟動 HTTP server，再開啟輸出目錄中的 HTML；選擇繼續棋局進入整備，收起後可按 Q 重開。")


if __name__ == "__main__":
    main()

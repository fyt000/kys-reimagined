#!/usr/bin/env python3
"""建構《金群自走棋》宣傳單 + 玩法指南單頁（簡體 / 繁體切換）。

繁體正文為來源，簡體版本由 OpenCC t2s 自動轉換；兩個版本同頁內嵌、前端切換。
先以 .github/build-command.ps1 建構 kys_chess_cli，再執行本工具。
用法：python tools/promo/build_page.py --cli x64/Debug/kys_chess_cli.exe [--game-dir 路徑] [--config-dir 路徑] [--output 路徑] [--play-url 網址]
"""
import argparse
import base64
import io
import json
import re
import subprocess
import sys
from html import escape as html_escape
from pathlib import Path

import yaml
from jinja2 import Environment, FileSystemLoader, StrictUndefined
from jinja2.ext import Extension
from jinja2.lexer import Token
from opencc import OpenCC
from PIL import Image

if __package__:
    from .traditional_text import PROMO_TRADITIONAL_REPLACEMENTS, to_traditional
else:  # The Windows and WASM packaging scripts run this file directly.
    from traditional_text import PROMO_TRADITIONAL_REPLACEMENTS, to_traditional

ROOT = Path(__file__).resolve().parents[2]
TEMPLATES = Path(__file__).parent
SHOTS_DIR = ROOT / "tools/promo/shots"
APP_ICON = ROOT / "assets/app_icon.png"

ICON_SIZE, ICON_QUALITY = 180, 88
HEAD_SIZE, HEAD_QUALITY = 120, 82

BALANCE_FILES = {
    "eb": "chess_balance_easy.yaml",
    "nb": "chess_balance_normal.yaml",
    "hb": "chess_balance_hard.yaml",
}

DIFFICULTIES = {"eb": ("easy", "簡單"), "nb": ("normal", "標準"), "hb": ("hard", "困難")}

def data_uri(mime: str, raw: bytes) -> str:
    return "data:" + mime + ";base64," + base64.b64encode(raw).decode()


def format_battle_seconds(frames: int) -> str:
    hundredths = (frames * 100 + 30) // 60 if frames >= 0 else -((-frames * 100 + 30) // 60)
    whole, frac = divmod(abs(hundredths), 100)
    sign = "-" if hundredths < 0 else ""
    if frac == 0:
        return f"{sign}{whole}秒"
    if frac % 10 == 0:
        return f"{sign}{whole}.{frac // 10}秒"
    return f"{sign}{whole}.{frac:02d}秒"


def load_shot(key):
    path = SHOTS_DIR / f"{key}.webp"
    with Image.open(path) as im:
        return {"uri": data_uri("image/webp", path.read_bytes()), "width": im.width, "height": im.height}


def render_icon_uri() -> str:
    im = Image.open(APP_ICON).convert("RGBA")
    im.thumbnail((ICON_SIZE, ICON_SIZE), Image.LANCZOS)
    buf = io.BytesIO()
    im.save(buf, "WEBP", quality=ICON_QUALITY)
    return data_uri("image/webp", buf.getvalue())


def head_uri(role_id: int, heads_dir: Path) -> str:
    with Image.open(heads_dir / f"{role_id}.webp") as source:
        im = source.convert("RGBA")
    im.thumbnail((HEAD_SIZE, HEAD_SIZE), Image.LANCZOS)
    buf = io.BytesIO()
    im.save(buf, "WEBP", quality=HEAD_QUALITY)
    return data_uri("image/webp", buf.getvalue())


def load_role_table(config_dir: Path):
    """從 config/chess_roles.yaml 與 config/chess_magics.yaml 讀取武功名稱與角色四圍/武功。"""
    magics_doc = load_yaml(config_dir, "chess_magics.yaml")
    magics = {entry["武功ID"]: entry["名稱"] for entry in magics_doc["武功列表"]}
    roles_doc = load_yaml(config_dir, "chess_roles.yaml")
    roles = {}
    for entry in roles_doc["角色列表"]:
        slots = entry.get("武功", [[0, 0]] * 6)
        roles[entry["角色ID"]] = {
            "hp": entry["生命"],
            "atk": entry["攻擊"],
            "def": entry["防禦"],
            "spd": entry["輕功"],
            "skills": [pair[0] for pair in slots],
        }
    return roles, magics


def load_yaml(config_dir: Path, name: str):
    return yaml.safe_load((config_dir / name).read_text(encoding="utf-8"))


def load_catalog(cli: Path, game_dir: Path, config_dir: Path, role_ids):
    """完整目錄用於判定各星級絕招；精簡目錄提供遊戲共用的短描述。"""
    requests = [{"id": "new", "method": "new", "params": {
        "difficulty": "hard", "seed": "0x0000000000000001",
    }}]
    requests.extend({"id": detail, "method": "inspect_catalog", "params": {
        "role_ids": list(role_ids), "detail": detail,
    }} for detail in ("full", "compact"))
    completed = subprocess.run(
        [str(cli), "--jsonl", "--data-root", str(game_dir), "--config-root", str(config_dir)],
        input="".join(json.dumps(request, ensure_ascii=False) + "\n" for request in requests),
        text=True, encoding="utf-8", capture_output=True, check=True, timeout=60,
    )
    responses = [json.loads(line) for line in completed.stdout.splitlines()]
    if len(responses) != len(requests):
        raise RuntimeError("遊戲目錄回覆不完整，請重新建構 kys_chess_cli")
    catalogs = {}
    for request, response in zip(requests, responses):
        if response["id"] != request["id"] or not response["ok"]:
            raise RuntimeError(f'遊戲目錄查詢失敗：{response}')
        if request["method"] == "inspect_catalog":
            catalogs[request["id"]] = response["result"]
    return catalogs


def ultimate_owners(roles):
    """與 chessRoleMagicsForStar / BattleSetupFactory 同按（威力，武功 ID）取最大值。"""
    owners = {}
    for role in roles:
        selected_stars = {}
        for star in (1, 2, 3):
            candidates = [(power["power"], ability["magic_id"])
                          for ability in role["abilities"] for power in ability["power_by_star"]
                          if power["star"] == star]
            if candidates:
                magic_id = max(candidates)[1]
                selected_stars.setdefault(magic_id, []).append(star)
        for magic_id, stars in selected_stars.items():
            owners.setdefault(magic_id, []).append({"name": role["name"], "stars": stars})
    return owners


def ultimate_abilities(roles):
    return {ability["magic_id"]: ability for role in roles for ability in role["abilities"]
            if ability["ultimate"]}


def highlighted_text(text, convert_text):
    parts = re.split(r"([+-]?\d+(?:\.\d+)?(?:%|幀|格|層|次)?)", convert_text(text))
    return "".join(f'<strong>{html_escape(part)}</strong>' if index % 2 else html_escape(part)
                   for index, part in enumerate(parts))


def effect_paragraphs(effects, convert_text):
    return "".join(
        f'<p>{highlighted_text(row["text"], convert_text)}</p>'
        for section in effects["sections"] for block in section["blocks"] for row in block["rows"]
    )


def render_ultimate(definition, abilities, owners, convert_text):
    magic_id = definition["武功"]
    effects = abilities.get(magic_id, {}).get("effects")
    name = html_escape(convert_text(definition["名稱"]))
    caster_chips = []
    for owner in owners.get(magic_id, []):
        stars = "" if owner["stars"] == [1, 2, 3] else '<small>' + "／".join(f'{star}★' for star in owner["stars"]) + '</small>'
        caster_chips.append(f'<span>{html_escape(convert_text(owner["name"]))}{stars}</span>')
    casters = (
        f'<div class="ultimate-owners"><span class="owner-label">{html_escape(convert_text("絕招使用者"))}</span>'
        + "".join(caster_chips) + '</div>'
        if caster_chips else f'<p class="ultimate-owners">{html_escape(convert_text("目前棋池無絕招使用者"))}</p>'
    )
    return (
        f'<article class="card ultimate-card"><h3>{name}</h3>'
        + casters
        + (effect_paragraphs(effects, convert_text) if effects else "")
        + '</article>'
    )


def render_metrics(metrics, text):
    return '<div class="talent-metrics">' + "".join(
        f'<div><b>{text(value)}</b><span>{text(label)}</span></div>' for value, label in metrics
    ) + '</div>'


def render_chips(values, text, class_name="talent-chips"):
    return f'<div class="{class_name}">' + "".join(f'<span>{text(value)}</span>' for value in values) + '</div>'


def render_flow(values, text):
    return '<ol class="talent-flow">' + "".join(f'<li>{text(value)}</li>' for value in values) + '</ol>'


def render_talents(talents, balances, convert_text):
    def text(value):
        return html_escape(convert_text(str(value)))

    cards = []
    for name, definition in talents.items():
        scope = next(scope for scope in reversed(balances) if name in balances[scope]["棋手天賦"]["可選"])
        balance = balances[scope]
        if name == "神兵":
            route = "裝備優先"
            rewards = balance["玩家裝備獎勵"]["天賦額外"][name]
            shop = balance["神兵商店"]
            shop_unlock = f'{shop["通關後"]}關後' if shop["通關後"] > 0 else "未開放"
            content = render_metrics([(f'+{len(rewards)}次', "額外裝備獎勵"),
                                      (shop_unlock, "神兵商店（所有天賦）"),
                                      (f'{shop["價格"]}金', "每件神兵")], text)
            content += render_flow(["推進主線", "多選裝備", "終局買神兵"], text)
            content += f'<div class="talent-caption">{text("額外裝備獎勵關卡")}</div>'
            content += render_chips([f'{reward["關卡"]}關' for reward in rewards], text, "reward-stages")
        elif name == "晚成":
            route = "四星突破"
            wins = definition["突破勝場"]
            content = render_metrics([("1枚", "整局培養名額"), (f'{wins}勝', "正常勝場累積"), ("4★", "突破星級")], text)
            content += render_flow(["任選已擁有棋子", f'達到3★與{wins}勝', "自動突破4★"], text)
            content += render_chips([f'{tier}費：{format_battle_seconds(shield)}狀態護盾'
                                     for tier, shield in enumerate(definition["各費開場狀態護盾"], 1) if shield], text)
            content += f'<p class="talent-note">{text("四星沿用一般升星加成；選擇隨合成保留，不套用另一枚同名棋子。突破後每戰開場獲得對應護盾。")}</p>'
        elif name == "賭徒":
            route = "戰鬥重擲"
            bans, luck = definition["開局額外禁棋"], definition["賭運"]
            content = render_metrics([(f'+{bans["次數"]}', "開局禁棋"),
                                      (f'{luck["目標最低費用"]}～{luck["目標最高費用"]}費', "賭運棋子"),
                                      (f'{luck["累積截止關卡"]}關', "累積截止")], text)
            content += render_flow(["付費刷新", "優先上場棋子", f'+{luck["每次增加層數"]}層賭運'], text)
            content += f'<div class="talent-caption">{text("層數 → 重擲與免死機率")}</div><div class="luck-ladder">'
            for stack in range(1, luck["層數上限"] + 1):
                chance = min(100, stack * luck["每層觸發機率百分點"])
                content += f'<div><b>{chance}%</b><span>{text(f"{stack}層")}</span></div>'
            content += '</div>' + render_chips([f'免死後{luck["觸發後生命"]}生命', f'{format_battle_seconds(luck["無敵幀數"])}無敵', "嘗試絕招"], text)
            note = f'戰鬥機率判定失敗時，可依賭運以原成功率重擲一次。額外禁棋限{bans["最低費用"]}～{bans["最高費用"]}費。'
            content += f'<p class="talent-note">{text(note)}</p>'
        elif name == "中堅":
            route = "三費核心"
            tier = definition["目標費用"]
            bonus, guarantee = definition["額外星級加成"], definition["刷新保證"]
            content = render_metrics([(f'{tier}費', "加成對象"),
                                      (f'+{bonus["每顆開場內力"] * bonus["計算上限"]}', "開場內力上限"),
                                      (f'{bonus["每顆強化次數"] * bonus["計算上限"]}次', "攻防各自上限")], text)
            content += render_flow([f'非{tier}費友軍的額外星級', f'{tier}費核心開場加成'], text)
            content += render_chips([f'增傷 +{bonus["強化傷害百分比"]}%', f'減傷 {bonus["強化傷害百分比"]}%', "攻防次數獨立"], text)
            per_star = f'+{bonus["每顆開場內力"]}內力 · 攻防各+{bonus["每顆強化次數"]}次'
            counting = f'已上陣 · 最多{bonus["計算上限"]}顆'
            content += f'<div class="talent-rule"><span>{text("每顆額外星")}</span><b>{text(per_star)}</b></div>'
            content += f'<div class="talent-rule"><span>{text("計算範圍")}</span><b>{text(counting)}</b></div>'
            content += render_flow([f'{tier}費升至{guarantee["觸發星級"]}★', f'下次刷新保證{guarantee["每次數量"]}枚同名'], text)
            content += f'<p class="talent-note">{text("升至3★取消未使用保證")}</p>'
        elif name == "合縱":
            route = "羈絆結盟"
            thresholds = definition["高階門檻"]
            content = render_metrics([(f'+{definition["開局羈絆加點"]}人', "開局任選羈絆"),
                                      (f'{thresholds["最低門檻"]}人以上', "適用原始門檻"),
                                      (f'-{thresholds["降低人數"]}人', "所有高階門檻")], text)
            content += render_flow(["開局選擇羈絆", "永久增加羈絆人數", "高階效果提前啟用"], text)
            content += f'<p class="talent-note">{text("兩項效果可以疊加；獨行羈絆不適用")}</p>'
        elif name == "入局":
            route = "拜師學藝"
            content = render_metrics([("小蝦米", "必出戰 · 不可出售"),
                                      ("2倍", "個人勝場成長"),
                                      ("各1次", "普攻／絕招拜師")], text)
            content += render_flow(["整備任選本門", "向二星以上同伴拜師學藝", "第3關升2★ · 五絕論劍破3★"], text)
            content += render_chips(["立即換招保留威力", "普攻羈絆2★生效", "絕招羈絆3★生效"], text)
            note = "二星後與兩名不同本門原生成員出戰並戰勝五絕論劍可升至三星（取代該關一般遠征獎勵，錯過可重挑）。"
            content += f'<p class="talent-note">{text(note)}</p>'
        else:
            raise ValueError(f"未知天賦：{name}")
        cards.append(f'<article class="card talent-card"><h3>{text(name)}<span class="tag">{text(route)}</span></h3>'
                     + content + f'<span class="talent-scope">{text(DIFFICULTIES[scope][1])}</span></article>')
    return "".join(cards)


def render_talent_choices(balances, convert_text):
    rows = []
    for scope, balance in balances.items():
        selection = balance["棋手天賦"]
        cells = [DIFFICULTIES[scope][1], "、".join(selection["可選"]), selection["預設"]]
        rows.append('<tr>' + "".join(f'<td>{html_escape(convert_text(cell))}</td>' for cell in cells) + '</tr>')
    return "".join(rows)


def render_equipment_rewards(balances, convert_text):
    def text(value):
        return html_escape(convert_text(str(value)))

    schedules = []
    for scope, balance in balances.items():
        rewards = balance["玩家裝備獎勵"]
        entries = [("全體天賦", entry) for entry in rewards["基本"]]
        for talent, extras in rewards["天賦額外"].items():
            entries.extend((talent, entry) for entry in extras)
        rows = []
        for source, entry in sorted(entries, key=lambda pair: pair[1]["關卡"]):
            cells = [entry["關卡"], source, f'{entry["最低層級"]}～{entry["最高層級"]}',
                     entry["選項數量"], entry["追加選項費用"]]
            rows.append('<tr>' + "".join(f'<td>{text(cell)}</td>' for cell in cells) + '</tr>')
        headers = ["通關後", "適用天賦", "裝備層級", "免費候選", "追加候選價格（金）"]
        schedules.append(
            f'<details class="reward-schedule"><summary>{text(DIFFICULTIES[scope][1])} · {text("裝備獎勵時程")}</summary>'
            '<div class="table-scroll"><table><thead><tr>'
            + "".join(f'<th>{text(header)}</th>' for header in headers)
            + '</tr></thead><tbody>' + "".join(rows) + '</tbody></table></div></details>'
        )
    return "".join(schedules)


class LocalizeCopy(Extension):
    """Translate literal HTML without changing Jinja expressions or canonical YAML keys."""

    def filter_stream(self, stream):
        ui = self.environment.globals["ui"]
        for token in stream:
            yield Token(token.lineno, "data", ui(token.value)) if token.type == "data" else token


def page_environment(ui, convert_data):
    env = Environment(loader=FileSystemLoader(TEMPLATES), autoescape=True, undefined=StrictUndefined,
                      keep_trailing_newline=True, extensions=[LocalizeCopy])
    env.globals["ui"] = ui
    env.filters["localize"] = lambda value: convert_data(
        "、".join(map(str, value)) if isinstance(value, list) else str(value))
    return env


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(prog="kys-tools promo", description="建構《金群自走棋》宣傳與玩法指南頁面")
    parser.add_argument("--game-dir", type=Path, default=ROOT / "build/content/game")
    parser.add_argument("--config-dir", type=Path, default=ROOT / "config")
    parser.add_argument("--cli", type=Path, required=True, help="Explicit path to kys_chess_cli executable")
    parser.add_argument("--output", type=Path, default=ROOT / "金群自走棋.html")
    parser.add_argument("--play-url", default="https://tiexuedanxin.net/kys/kyschess.html")
    args = parser.parse_args(argv)

    game_dir = args.game_dir.resolve()
    config_dir = args.config_dir.resolve()
    cli_path = args.cli.resolve()
    if not cli_path.is_file():
        raise FileNotFoundError(f"CLI executable not found: {cli_path}")
    output = args.output.resolve()
    heads_dir = game_dir / "resource/head"

    balances = {k: load_yaml(config_dir, v) for k, v in BALANCE_FILES.items()}
    neigong = load_yaml(config_dir, "chess_neigong.yaml")
    pool = load_yaml(config_dir, "chess_pool.yaml")
    pool_easy = load_yaml(config_dir, "chess_pool_easy.yaml")
    combos = load_yaml(config_dir, "chess_combos.yaml")
    equipment = load_yaml(config_dir, "chess_equipment.yaml")
    challenge = load_yaml(config_dir, "chess_challenge.yaml")
    talents = load_yaml(config_dir, "chess_talents.yaml")["棋手天賦"]
    playable = {name for balance in balances.values() for name in balance["棋手天賦"]["可選"]}
    talents = {name: definition for name, definition in talents.items() if name in playable}
    ultimates = load_yaml(config_dir, "chess_magic_effects.yaml")["絕招"]
    catalogs = load_catalog(args.cli.resolve(), game_dir, config_dir,
                            dict.fromkeys(pool["角色"] + pool_easy["角色"]))
    abilities = ultimate_abilities(catalogs["compact"]["roles"])
    owners = ultimate_owners(catalogs["full"]["roles"])

    counts = {
        "pool": len(pool["角色"]),
        "pool_easy": len(pool_easy["角色"]),
        "combos": len(combos["羈絆"]),
        "equip": len(equipment["裝備列表"]),
        "neigong": sum(len(t["武功"]) for t in neigong["層級分配"]),
        "challenge": len(challenge["遠征挑戰"]),
        "talents": len(talents),
        "ultimates": len(ultimates),
    }

    shots = {key: load_shot(key) for key in ("shop", "battle")}
    roles, magics = load_role_table(config_dir)
    icon_uri = render_icon_uri()
    simplified = OpenCC("t2s")
    traditional = OpenCC("s2t")
    id2combo = {}
    for c in combos["羈絆"]:
        for member in c["成員"]:
            id2combo.setdefault(member, []).append(c["名稱"])

    def render_language(ui, convert_data):
        def skills_for(role_id):
            names = (convert_data(magics[mid]) for mid in roles[role_id]["skills"] if mid > 0)
            return list(dict.fromkeys(name for name in names if name))

        template = page_environment(ui, convert_data).get_template("page_template.html")
        return template.render(
            **balances, ng=neigong, talents=talents, counts=counts, roles=roles, combos=id2combo,
            shots=shots, icon_uri=icon_uri, play_url=args.play_url, skills_for=skills_for,
            head=lambda role_id: head_uri(role_id, heads_dir),
            talents_html=render_talents(talents, balances, convert_data),
            talent_choices_html=render_talent_choices(balances, convert_data),
            equipment_rewards_html=render_equipment_rewards(balances, convert_data),
            ultimate_catalog_html="".join(render_ultimate(entry, abilities, owners, convert_data) for entry in ultimates),
        )

    shell = Environment(loader=FileSystemLoader(TEMPLATES), autoescape=True, undefined=StrictUndefined,
                        keep_trailing_newline=True).get_template("page_shell.html")
    final = shell.render(
        icon_uri=icon_uri,
        simplified=render_language(simplified.convert, simplified.convert),
        traditional=render_language(
            lambda text: text, lambda text: to_traditional(text, traditional, PROMO_TRADITIONAL_REPLACEMENTS)),
    )
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(final, encoding="utf-8", newline="\n")
    print(f"OK {output}: {output.stat().st_size // 1024} KB")


if __name__ == "__main__":
    sys.exit(main())

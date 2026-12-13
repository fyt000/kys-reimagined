from __future__ import annotations

import argparse
import json
import re
import zipfile
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from PIL import Image

from tools.content.chess_pool_io import parse_pool_entries
from tools.content.chess_yaml_data import load_magics, load_roles

ROOT = Path(__file__).resolve().parents[2]


@dataclass
class RoleAudit:
    role_id: int
    pool_name: str
    role_name: str | None
    head_id: int | None
    sexual: int | None
    cost: int | None
    magic_types: list[int]
    fight_zip_exists: bool
    fightframe: dict[int, int]
    missing_styles: list[int]
    empty: bool


def normalize_int(value: Any) -> int | None:
    if value is None:
        return None
    try:
        return int(value)
    except Exception:
        return None


def collect_magic_types(row: dict[str, Any], magics: dict[int, dict[str, Any]]) -> list[int]:
    slots = row.get("武功", [])
    magic_ids = {int(pair[0]) for pair in slots if pair and int(pair[0]) > 0}
    if not magic_ids:
        return []
    return sorted({int(magics[mid]["武功類型"]) for mid in magic_ids if mid in magics})


def read_fightframe(fight_dir: Path, head_id: int | None) -> tuple[bool, dict[int, int]]:
    if head_id is None:
        return False, {}
    zip_path = None
    for name in (f"fight{head_id}.zip", f"fight{head_id:03}.zip", f"fight{head_id:04}.zip"):
        candidate = fight_dir / name
        if candidate.exists():
            zip_path = candidate
            break
    if zip_path is None:
        return False, {}
    with zipfile.ZipFile(zip_path) as zf:
        if "fightframe.txt" not in zf.namelist():
            return True, {}
        content = zf.read("fightframe.txt").decode("utf-8", "ignore")
    nums = [int(n) for n in re.findall(r"-?\d+", content)]
    frame_map: dict[int, int] = {}
    for idx in range(0, len(nums) - 1, 2):
        frame_map[nums[idx]] = nums[idx + 1]
    return True, frame_map


def average_hash(path: Path, size: int = 8) -> list[int] | None:
    if not path.exists():
        return None
    with Image.open(path) as image:
        image = image.convert("L").resize((size, size))
        pixels = image.tobytes()
    avg = sum(pixels) / len(pixels)
    return [1 if px >= avg else 0 for px in pixels]


def hash_distance(lhs: list[int] | None, rhs: list[int] | None) -> int | None:
    if lhs is None or rhs is None or len(lhs) != len(rhs):
        return None
    return sum(1 for a, b in zip(lhs, rhs) if a != b)


def audit_roles(pool: Path, config_dir: Path, game_dir: Path) -> dict[str, Any]:
    pool_roles = [(row.role_id, row.comment_name) for row in parse_pool_entries(pool)]
    if not pool_roles:
        raise ValueError(f"No roles found in {pool}")
    heads = game_dir / "resource/head"
    fights = game_dir / "resource/fight"
    work_roles = load_roles(config_dir)
    magics = load_magics(config_dir)

    all_head_hashes: dict[int, list[int] | None] = {}
    for row in work_roles.values():
        head_id = normalize_int(row.get("頭像ID"))
        if head_id is None or head_id in all_head_hashes:
            continue
        all_head_hashes[head_id] = average_hash(heads / f"{head_id}.webp")

    audits: list[RoleAudit] = []
    by_head: dict[int, list[int]] = {}

    for role_id, pool_name in pool_roles:
        row = work_roles.get(role_id, {})
        head_id = normalize_int(row.get("頭像ID"))
        magic_types = collect_magic_types(row, magics) if row else []
        fight_zip_exists, fightframe = read_fightframe(fights, head_id)
        missing_styles = [style for style in range(5) if fightframe.get(style, 0) <= 0]
        audit = RoleAudit(
            role_id=role_id,
            pool_name=pool_name,
            role_name=str(row.get("名稱")) if row else None,
            head_id=head_id,
            sexual=normalize_int(row.get("性別")) if row else None,
            cost=normalize_int(row.get("費用")) if row else None,
            magic_types=magic_types,
            fight_zip_exists=fight_zip_exists,
            fightframe=fightframe,
            missing_styles=missing_styles,
            empty=not fightframe or all(v <= 0 for v in fightframe.values()),
        )
        audits.append(audit)
        if head_id is not None:
            by_head.setdefault(head_id, []).append(role_id)

    candidate_rows: list[dict[str, Any]] = []
    for row in work_roles.values():
        head_id = normalize_int(row.get("頭像ID"))
        if head_id is None:
            continue
        fight_zip_exists, fightframe = read_fightframe(fights, head_id)
        candidate_rows.append(
            {
                "role_id": normalize_int(row.get("角色ID")),
                "name": row.get("名稱"),
                "head_id": head_id,
                "sexual": normalize_int(row.get("性別")),
                "fight_zip_exists": fight_zip_exists,
                "fightframe": fightframe,
            }
        )

    suggestions = []
    for a in audits:
        missing_magic_styles = [style for style in a.magic_types if a.fightframe.get(style, 0) <= 0]
        if not missing_magic_styles:
            continue
        src_hash = all_head_hashes.get(a.head_id)
        candidates = []
        for cand in candidate_rows:
            if cand["head_id"] == a.head_id or not cand["fight_zip_exists"]:
                continue
            cand_frame = cand["fightframe"]
            covered = sum(1 for style in a.magic_types if cand_frame.get(style, 0) > 0)
            if covered <= 0:
                continue
            if a.sexual is not None and cand["sexual"] is not None and a.sexual != cand["sexual"]:
                continue
            distance = hash_distance(src_hash, all_head_hashes.get(cand["head_id"]))
            candidates.append(
                {
                    "candidate_role_id": cand["role_id"],
                    "candidate_name": cand["name"],
                    "candidate_head_id": cand["head_id"],
                    "covered_styles": [style for style in a.magic_types if cand_frame.get(style, 0) > 0],
                    "fightframe": cand_frame,
                    "hash_distance": distance,
                }
            )
        candidates.sort(
            key=lambda item: (
                -len(item["covered_styles"]),
                999 if item["hash_distance"] is None else item["hash_distance"],
                item["candidate_head_id"],
            )
        )
        suggestions.append(
            {
                "role_id": a.role_id,
                "name": a.pool_name,
                "head_id": a.head_id,
                "missing_magic_styles": missing_magic_styles,
                "candidates": candidates[:8],
            }
        )

    summary = {
        "pool_count": len(audits),
        "missing_fight_zip": [a.role_id for a in audits if not a.fight_zip_exists],
        "empty_fightframe": [a.role_id for a in audits if a.empty],
        "missing_required_style": [
            {
                "role_id": a.role_id,
                "name": a.pool_name,
                "head_id": a.head_id,
                "magic_types": a.magic_types,
                "missing_magic_styles": [style for style in a.magic_types if a.fightframe.get(style, 0) <= 0],
                "fightframe": a.fightframe,
            }
            for a in audits
            if any(a.fightframe.get(style, 0) <= 0 for style in a.magic_types)
        ],
        "special_role_ids": [a.role_id for a in audits if a.role_id >= 500],
        "head_reuse": {str(head): ids for head, ids in sorted(by_head.items()) if len(ids) > 1},
        "candidate_suggestions": suggestions,
        "roles": [
            {
                "role_id": a.role_id,
                "pool_name": a.pool_name,
                "role_name": a.role_name,
                "head_id": a.head_id,
                "sexual": a.sexual,
                "cost": a.cost,
                "magic_types": a.magic_types,
                "fight_zip_exists": a.fight_zip_exists,
                "fightframe": a.fightframe,
                "missing_styles": a.missing_styles,
                "empty": a.empty,
            }
            for a in audits
        ],
    }
    return summary


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(prog="kys-tools audit-fighters", description="Audit roster frames and find substitute portraits in a full stage.")
    parser.add_argument("--pool", type=Path, help="Defaults to chess_pool.yaml under --config-dir.")
    parser.add_argument("--config-dir", type=Path, default=ROOT / "config")
    parser.add_argument("--game-dir", type=Path, help="Defaults to build/content/game when full, otherwise assets.")
    args = parser.parse_args(argv)
    stage = ROOT / "build/content/game"
    game_dir = args.game_dir or (stage if (stage / "resource/fight").is_dir() else ROOT / "assets")
    if not (game_dir / "resource/fight").is_dir():
        parser.error(f"No resource/fight directory in {game_dir}")
    result = audit_roles(args.pool or args.config_dir / "chess_pool.yaml", args.config_dir, game_dir)
    result["game_dir"] = str(game_dir)
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()

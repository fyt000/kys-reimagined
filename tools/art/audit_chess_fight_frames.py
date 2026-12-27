from __future__ import annotations

import argparse
from contextlib import closing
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
    fighter_id: int | None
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


def read_fightframe(fight_dir: Path, fighter_id: int | None) -> tuple[bool, dict[int, int]]:
    if fighter_id is None:
        return False, {}
    zip_path = None
    for name in (f"fight{fighter_id}.zip", f"fight{fighter_id:03}.zip", f"fight{fighter_id:04}.zip"):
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


def archived_roles(path: Path) -> list[tuple[int, int, str]]:
    """Read an isolated copy. The RPG and chess databases order the name column differently."""
    import sqlite3

    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as archive:
            entries = [name for name in archive.namelist() if name.lower().endswith(".db")]
            if len(entries) != 1:
                raise ValueError(f"Expected a single role database in {path}")
            data = archive.read(entries[0])
    else:
        data = path.read_bytes()
    if not data.startswith(b"SQLite format 3\0"):
        raise ValueError(f"Expected a SQLite database in {path}")
    with closing(sqlite3.connect(":memory:")) as db:
        db.deserialize(data)
        return db.execute("SELECT 编号, 头像, 名字 FROM role ORDER BY 编号").fetchall()


def fighter_ownership(fights: Path, roles: dict, legacy_archive: Path | None = None, databases=()) -> dict:
    """Keep archived head numbers separate from the current fighter IDs."""
    fighters = {int(m[1]) for f in fights.glob("fight*.zip") if (m := re.fullmatch(r"fight(\d+)\.zip", f.name))}
    owners = {}
    for role_id, row in roles.items():
        owners.setdefault(row["戰鬥圖ID"], {})[role_id] = row["名稱"]
    result = {
        "pack_count": len(fighters),
        "unassigned": sorted(fighters - owners.keys()),
        "missing": sorted(owners.keys() - fighters),
        "placeholder_only": {str(i): sorted(owners[i]) for i in sorted(fighters & owners.keys())
                             if set(owners[i].values()) == {"無用"}},
    }
    head_ids = fighters
    if legacy_archive:
        with zipfile.ZipFile(legacy_archive) as archive:
            head_ids = {int(m[1]) for name in archive.namelist()
                        if (m := re.fullmatch(r"resource/fight/fight(\d+)\.zip", name))}
        result["legacy"] = {"head_ids": sorted(head_ids), "same_number_as_current": sorted(head_ids & fighters)}
    if databases:
        history = []
        remaining = head_ids.copy()
        for path in databases:
            rows = archived_roles(path)
            matches = [{"head_id": h, "role_id": i, "name": name} for i, h, name in rows if h in head_ids]
            remaining.difference_update(h for _, h, _ in rows)
            history.append({"source": path.name, "role_count": len(rows), "former_owners": matches})
        result.update(history=history, no_historical_owner=sorted(remaining))
    return result


def audit_roles(pool: Path, config_dir: Path, game_dir: Path, legacy_archive=None, databases=()) -> dict[str, Any]:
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
    by_fighter: dict[int, list[int]] = {}

    for role_id, pool_name in pool_roles:
        row = work_roles.get(role_id, {})
        head_id = normalize_int(row.get("頭像ID"))
        magic_types = collect_magic_types(row, magics) if row else []
        fighter_id = normalize_int(row.get("戰鬥圖ID"))
        fight_zip_exists, fightframe = read_fightframe(fights, fighter_id)
        missing_styles = [style for style in range(5) if fightframe.get(style, 0) <= 0]
        audit = RoleAudit(
            role_id=role_id,
            pool_name=pool_name,
            role_name=str(row.get("名稱")) if row else None,
            head_id=head_id,
            fighter_id=fighter_id,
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
        if fighter_id is not None:
            by_fighter.setdefault(fighter_id, []).append(role_id)

    candidate_rows: list[dict[str, Any]] = []
    for row in work_roles.values():
        head_id = normalize_int(row.get("頭像ID"))
        if head_id is None:
            continue
        fighter_id = normalize_int(row.get("戰鬥圖ID"))
        fight_zip_exists, fightframe = read_fightframe(fights, fighter_id)
        candidate_rows.append(
            {
                "role_id": normalize_int(row.get("角色ID")),
                "name": row.get("名稱"),
                "head_id": head_id,
                "fighter_id": fighter_id,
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
            if cand["fighter_id"] == a.fighter_id or not cand["fight_zip_exists"]:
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
                    "candidate_fighter_id": cand["fighter_id"],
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
                "fighter_id": a.fighter_id,
                "missing_magic_styles": missing_magic_styles,
                "candidates": candidates[:8],
            }
        )

    summary = {
        "ownership": fighter_ownership(fights, work_roles, legacy_archive, databases),
        "pool_count": len(audits),
        "missing_fight_zip": [a.role_id for a in audits if not a.fight_zip_exists],
        "empty_fightframe": [a.role_id for a in audits if a.empty],
        "missing_required_style": [
            {
                "role_id": a.role_id,
                "name": a.pool_name,
                "head_id": a.head_id,
                "fighter_id": a.fighter_id,
                "magic_types": a.magic_types,
                "missing_magic_styles": [style for style in a.magic_types if a.fightframe.get(style, 0) <= 0],
                "fightframe": a.fightframe,
            }
            for a in audits
            if any(a.fightframe.get(style, 0) <= 0 for style in a.magic_types)
        ],
        "special_role_ids": [a.role_id for a in audits if a.role_id >= 500],
        "head_reuse": {str(head): ids for head, ids in sorted(by_head.items()) if len(ids) > 1},
        "fighter_reuse": {str(i): ids for i, ids in sorted(by_fighter.items()) if len(ids) > 1},
        "candidate_suggestions": suggestions,
        "roles": [
            {
                "role_id": a.role_id,
                "pool_name": a.pool_name,
                "role_name": a.role_name,
                "head_id": a.head_id,
                "fighter_id": a.fighter_id,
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
    parser = argparse.ArgumentParser(prog="kys-tools audit-fighters", description="Audit roster frames and find substitute moves in a full stage.")
    parser.add_argument("--pool", type=Path, help="Defaults to chess_pool.yaml under --config-dir.")
    parser.add_argument("--config-dir", type=Path, default=ROOT / "config")
    parser.add_argument("--game-dir", type=Path, help="Defaults to build/content/game when full, otherwise assets.")
    parser.add_argument("--legacy-archive", type=Path, help="List legacy ZIP numbers separately from current fighter ownership.")
    parser.add_argument("--legacy-db", type=Path, action="append", default=[],
                        help="Check former owners in a game.db, 0.db or single-DB ZIP. Repeat for other revisions.")
    args = parser.parse_args(argv)
    stage = ROOT / "build/content/game"
    game_dir = args.game_dir or (stage if (stage / "resource/fight").is_dir() else ROOT / "assets")
    if not (game_dir / "resource/fight").is_dir():
        parser.error(f"No resource/fight directory in {game_dir}")
    result = audit_roles(args.pool or args.config_dir / "chess_pool.yaml", args.config_dir, game_dir,
                         args.legacy_archive, args.legacy_db)
    result["game_dir"] = str(game_dir)
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()

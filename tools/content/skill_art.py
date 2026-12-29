"""Check the shared skill illustrations selected by chess_magics.yaml."""

from __future__ import annotations

if __package__:
    from .chess_yaml_data import load_magics, load_yaml_file, repo_root
else:
    from chess_yaml_data import load_magics, load_yaml_file, repo_root


SKILL_PATH = "assets/resource/chess-magic-icons"


def skill_groups(magics):
    """Return each illustration's move IDs, including same-name combat variants."""
    groups = {}
    for move, definition in sorted(magics.items()):
        icon = definition.get("圖示ID")
        name = definition["名稱"].strip()
        if type(icon) is not int or not (0 <= icon <= 999 if name else icon == -1):
            raise ValueError(f"M{move:03} has invalid 圖示ID {icon!r}.")
        if not name:
            continue
        owners = groups.setdefault(icon, [])
        if owners and magics[owners[0]]["名稱"].strip() != name:
            raise ValueError(f"W{icon:03} identifies unrelated moves M{owners[0]:03} and M{move:03}.")
        owners.append(move)
    return groups


def validate(root):
    from PIL import Image

    cfg = root / "config"
    groups = skill_groups(load_magics(cfg))
    tiers = load_yaml_file(cfg / "chess_neigong.yaml")["層級分配"]
    internal = {move for tier in tiers for move in tier["武功"]}
    missing = internal.difference(move for moves in groups.values() for move in moves)
    if missing:
        raise ValueError(f"Unknown 內功 moves {sorted(missing)}.")
    folder = root / SKILL_PATH
    expected = {f"{icon}.webp" for icon in groups}
    actual = {path.name for path in folder.glob("*.webp")}
    if expected != actual:
        raise ValueError(f"{SKILL_PATH} missing {sorted(expected - actual)}, unused {sorted(actual - expected)}.")
    for icon, moves in groups.items():
        path = folder / f"{icon}.webp"
        with Image.open(path, formats=["WEBP"]) as image:
            if image.size != (320, 320) or image.n_frames != 1:
                raise ValueError(f"Expected a single 320×320 painting in {path}.")
            image.load()
            alpha = image.getchannel("A").getextrema() if "A" in image.getbands() else (255, 255)
            for move in moves:
                expected_alpha = (0, 255) if move in internal else (255, 255)
                if alpha != expected_alpha:
                    raise ValueError(f"Check transparency for M{move:03} in {path}.")
    return len(groups)


if __name__ == "__main__":
    try:
        print(f"[skills] Verified {validate(repo_root())} paintings")
    except (OSError, ValueError) as exc:
        raise SystemExit(str(exc)) from exc

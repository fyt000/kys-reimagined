"""Match a committed game pack to its editable drawings and pose metadata."""

from __future__ import annotations

import json
import re
from functools import cache
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from tools.content.skill_art import SKILL_PATH

from .art_svn import ICON_FOLDERS, git
from .bake_sprites import DEAD_IMAGES, DEAD_POSES, fighter_mirrors
from .convert_index_ka_to_txt import parse_index_pairs


def commit(root, ref):
    return git(root, "rev-parse", "--verify", "--end-of-options", ref + "^{commit}")


def icon_path(kind, number):
    directory = SKILL_PATH if kind == "skill" else "assets/resource/item"
    return f"{directory}/{number}.webp"


def game_paths(kind, head, scope):
    if kind in ICON_FOLDERS:
        return [icon_path(kind, int(Path(folder).name)) for folder in scope]
    if kind == "portrait":
        return [f"assets/avatar-masters/{head}.png", f"assets/resource/head/{head}.webp"]
    result = ["assets/resource/fight/fight" + s.split("/")[-1] + ".zip" for s in scope]
    owner = scope[0].split("/")[-1]
    return result + [
        f"assets/fighter-calibration/fight{owner}.json",
        f"assets/fighter-calibration/coverage/fight{owner}.npz",
        "assets/fighter-calibration/catalog.json",
        "assets/fighter-calibration/trails.json",
    ]


def archive_files(repo, ref, names):
    if not names:
        return {}
    raw = git(repo, "archive", "--format=zip", "-0", ref, "--", *names, binary=True)
    with ZipFile(BytesIO(raw)) as z:
        return {name: z.read(name) for name in names}


def game_files(game, ref, kind, head, scope):
    paths = game_paths(kind, head, scope)
    present = git(game, "ls-tree", "-r", "--name-only", ref, "--", *paths).splitlines()
    required = f"assets/resource/fight/fight{head:03}.zip" if kind == "fighter" else paths[0]
    if required not in present:
        raise ValueError(f"{required} is absent from this game revision.")
    return archive_files(game, ref, present)


def snapshot(folder, files):
    for name, data in files.items():
        dest = folder / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        if name.endswith(".zip"):
            with ZipFile(BytesIO(data)) as z:
                frames = folder / Path(name).stem
                frames.mkdir()
                for n in z.namelist():
                    if n in DEAD_IMAGES or re.fullmatch(
                        r"\d+\.webp|(?:index|fightframe|melee-contact)\.(?:ka|txt)|idle-style\.txt|mirror-x|sprites@2x",
                        n,
                    ):
                        (frames / n).write_bytes(z.read(n))


def layout(data):
    """Keep motion IDs stable even when the two reflected directions have no files."""
    with ZipFile(BytesIO(data)) as z:
        mirrored = "mirror-x" in z.namelist()
        mirrors = fighter_mirrors(z.namelist(), z.read)
        density = 2 if "sprites@2x" in z.namelist() else 1
        hashes = {
            int(n[:-5]): sha256(z.read(n)).hexdigest()
            for n in z.namelist()
            if re.fullmatch(r"[0-9]+\.webp", n)
        }
        dead = {name: sha256(z.read(f"{name}.webp")).hexdigest()
                for name in DEAD_POSES if f"{name}.webp" in z.namelist()}
        pivots = {}
        if "index.txt" in z.namelist():
            for line in z.read("index.txt").decode("utf-8-sig").splitlines():
                if line.strip():
                    i, xy = line.split(":")
                    pivots[int(i)] = list(map(int, xy.split(",")))
        else:
            # Early index.ka archives can carry unused trailing offsets.
            pairs = parse_index_pairs(z.read("index.ka"), "game pack")
            pivots = {i: list(xy) for i, xy in enumerate(pairs) if i in hashes}
        if hashes.keys() != pivots.keys() or not hashes:
            raise ValueError("Numbered WebPs and pivots disagree. Check the game pack.")
        strips = z.read("fightframe.txt").decode("utf-8-sig").splitlines()
    frames = {}
    start = 0
    styles = (tuple(map(int, line.split(","))) for line in strips if line.strip())
    for style, count in sorted(styles):
        for direction, label in enumerate(("right-up", "right-down", "left-up", "left-down")):
            for step in range(count):
                i = start + direction * count + step
                stored = mirrors.get(i, i)
                if stored not in hashes:
                    raise ValueError(f"Frame {i} disagrees with fightframe.txt or mirror-x.")
                frames[i] = {
                    "stored": stored,
                    "style": style,
                    "facing": label,
                    "step": step,
                    "right": i - 2 * count if direction >= 2 else i,
                }
        start += 4 * count
    # Early packs sometimes carry unassigned action strips. Never compact their IDs.
    for i in sorted(hashes.keys() - frames.keys()):
        frames[i] = {"stored": i, "unassigned": True}
    return {
        "format": "mirror-x" if mirrored else "four-facing",
        "density": density,
        "hashes": hashes,
        "pivots": pivots,
        "frames": frames,
        **dead,
    }


def source_records(folder, files):
    """Discover independent revisions. A new source.json can name an explicit priority."""
    records = []
    for name, raw in files.items():
        if not name.startswith(folder + "/") or not name.endswith("/source.json"):
            continue
        base = name.removesuffix("/source.json")
        part = base.removeprefix(folder + "/")
        source = json.loads(raw)
        priority = source.get("priority", {"base": 0, "edits": 10, "dead": 10, "moves": 20}.get(Path(part).name))
        if type(priority) is not int:
            raise ValueError(f"Set an integer priority in {name}.")
        playback = json.loads(files.get(base + "/playback.json", b"null"))
        report = json.loads(files.get(base + "/report.json", b"{}"))
        poses = {row["k"]: row for row in report.get("poses", [])}
        records.append((priority, part, source, playback, poses))
    return sorted(records, key=lambda record: record[:2], reverse=True)


def drawing(folder, frame, records, names, *, latest=False):
    i = frame["stored"]
    for _, part, source, playback, poses in records:
        digest = source["webpSha256"].get(str(i))
        if not digest or (not latest and digest != frame["sha256"]):
            continue
        base = f"{folder}/{part}/"
        key = i
        reflect = frame.get("facing", "").startswith("left") and source.get("mirrorSource")
        if reflect:
            key = frame["right"]
        result = {"part": part, "mirror": i != frame["id"] or bool(reflect), "sourceSha256": digest}
        if isinstance(playback, list):
            if key >= len(playback):
                # Unused strips in old packs can have export hashes and no editable layers.
                continue
            k = playback[key]
            result["body"] = base + f"layers/body/{k}.png"
            physical = base + f"layers/physical/{key}.png"
            if physical in names:
                result["physical"] = physical
            layer = base + f"layers/fx/{key}.png"
            if layer in names:
                result["fx"] = layer
            if key in source.get("behind", ()):
                if layer not in names:
                    raise ValueError(f"Missing rear effect in the art sources: {layer}")
                result["behind"] = True
            pose = poses.get(k, {})
            if "offset" in pose:
                result["offset"] = pose["offset"]
            if "native" in pose:
                result["native"] = base + pose["native"]
            if "goldFrom" in pose:
                result["goldFrom"] = pose["goldFrom"]
        elif isinstance(playback, dict):
            result["body"] = base + playback[f"{key}.webp"]["png"]
        else:
            result["body"] = base + f"frames/{key}.png"
        for field in ("native", "body"):
            if field in result and result[field] not in names:
                raise ValueError(f"Missing {field} in the art sources: {result[field]}")
        return result
    return {"part": "unmatched"}


def dead_poses(asset):
    return ((key, asset[key]) for key in DEAD_POSES if key in asset)


def dead_drawing(folder, key, digest, records, names, *, latest=False):
    for _, part, source, playback, _ in records:
        source_digest = source["webpSha256"].get(key)
        if not source_digest or (not latest and source_digest != digest):
            continue
        base = f"{folder}/{part}/"
        if isinstance(playback, dict) and f"{key}.webp" in playback:
            body = base + playback[f"{key}.webp"]["png"]
        else:
            body = base + f"{key}.png"
        if body not in names:
            raise ValueError(f"Missing body in the art sources: {body}")
        result = {"part": part, "body": body, "sourceSha256": source_digest}
        native = base + ("native.png" if key == "dead" else "native-right.png")
        if native in names:
            result["native"] = native
        return result
    return {"part": "unmatched"}


def resolve_fighter(folder, pack, records, names, *, latest=False):
    matches, frames = {}, {}
    for i, position in pack["frames"].items():
        stored = position["stored"]
        frame = dict(
            position, id=i, sha256=pack["hashes"][stored], storedPivot=pack["pivots"][stored]
        )
        frame.update(drawing(folder, frame, records, names, latest=latest))
        if stored == i:
            matches.setdefault(frame["part"], []).append(i)
        frames[i] = frame
    result = {
        "format": pack["format"],
        "density": pack["density"],
        "matches": matches,
        "frames": frames,
        "different": [i for i, f in frames.items() if i == f["stored"]
                      and f.get("sourceSha256") != f["sha256"]],
    }
    for key in DEAD_POSES:
        if key in pack or (latest and any(key in source["webpSha256"] for _, _, source, _, _ in records)):
            digest = pack.get(key)
            result[key] = dict(dead_drawing(folder, key, digest, records, names, latest=latest), sha256=digest)
    return result


def lookup(root, scope, files, *, latest=False, game_ids=None):
    """Read only source files under the selected paths, in an export or working copy."""
    @cache
    def drawing_hash(name):
        return sha256((root / name).read_bytes()).hexdigest()

    result = {}
    for folder in scope:
        number = game_ids[folder] if game_ids is not None else int(folder.split("/")[-1])
        group = folder.split("/")[0]
        if group == "Portraits" or group in ICON_FOLDERS.values():
            kind = next((k for k, v in ICON_FOLDERS.items() if v == group), "portrait")
            name = folder + ("/master.png" if kind == "portrait" else "/master.webp")
            if not (root / name).is_file():
                raise ValueError(f"Missing {kind} {name}")
            game_master = game_paths(kind, number, [folder])[0]
            if game_master not in files:
                raise ValueError(f"Missing game {kind} {game_master}.")
            original = folder + "/reference.png"
            result[folder] = {
                "gameId": number, "master": name, "same": (root / name).read_bytes() == files[game_master],
                "original": original if kind == "portrait" and (root / original).is_file() else name,
            }
            registration = folder + "/registration.json"
            if (root / registration).is_file():
                result[folder]["registration"] = registration
                source = json.loads((root / registration).read_bytes()).get("source", {})
                if "sheet" in source:
                    result[folder]["sheet"] = source["sheet"]
            continue
        pack = files.get(f"assets/resource/fight/fight{number:03}.zip")
        if pack is None:
            result[folder] = {"gameId": number, "absent": True}
            continue
        paths = {p.relative_to(root).as_posix() for p in (root / folder).rglob("*") if p.is_file()}
        metadata = {
            name: (root / name).read_bytes() for name in paths
            if name.endswith(("/source.json", "/report.json", "/playback.json"))
        }
        parts = source_records(folder, metadata)
        if not parts:
            raise ValueError(f"Missing source records in {folder}")
        asset = resolve_fighter(folder, layout(pack), parts, paths, latest=latest)
        # Several distinct pose names may be byte-identical held drawings.
        for frame in asset["frames"].values():
            if "body" in frame:
                frame["drawingSha256"] = drawing_hash(frame.get("native", frame["body"]))
        for _, dead in dead_poses(asset):
            if "body" in dead:
                dead["drawingSha256"] = drawing_hash(dead.get("native", dead["body"]))
        asset["gameId"] = number
        result[folder] = asset
    return result


def matched(result):
    return bool(result) and all(
        item.get("same", True) and item.get("runtimeSame", True)
        and not item.get("absent") and not item.get("different")
        and "unmatched" not in item.get("matches", {})
        and all(dead.get("part") != "unmatched" and dead.get("sourceSha256") == dead.get("sha256")
                for _, dead in dead_poses(item))
        for item in result.values()
    )


def show_sources(result):
    for folder, item in result.items():
        if "same" in item:
            print(" ", folder, "matching master" if item["same"] else "game master differs")
            if "runtimeSame" in item:
                print("  Matching game WebP" if item["runtimeSame"] else "  Game WebP differs")
            label = "Full-size original" if item["original"] != item["master"] else "Original"
            print(f"  {label}  {item['original']}")
            if "registration" in item:
                print("  Registration", item["registration"], item.get("sheet", ""))
        elif item.get("absent"):
            print(" ", folder, "absent from this game commit")
        else:
            counts = ", ".join(f"{key} {len(ids)}" for key, ids in item["matches"].items())
            stored = sum(map(len, item["matches"].values()))
            mirrored = len(item["frames"]) - stored
            dead_note = "".join(f" | {key} {dead['part']}" for key, dead in dead_poses(item))
            print(f"  {folder} | {item['density']}x {item['format']} | {stored} stored, "
                  f"{mirrored} mirrored | {counts}{dead_note}")
            if "unmatched" in item["matches"]:
                print("  REFERENCE ONLY for unmatched frames. Use the game reference.")
            elif item.get("different"):
                print("  Game WebPs differ from the latest originals at", *item["different"])
            for key, dead in dead_poses(item):
                if dead.get("part") == "unmatched":
                    print(f"  REFERENCE ONLY for unmatched {key} pose. Use the game reference.")
                elif dead.get("sourceSha256") != dead.get("sha256"):
                    print(f"  Game {key}.webp differs from the latest original")


def show_frame(asset, number):
    frames = asset["frames"]
    if number not in frames:
        raise ValueError(f"No frame {number} in this game pack.")
    frame = frames[number]
    label = (
        "unassigned"
        if "unassigned" in frame
        else (f"style {frame['style']}, {frame['facing']}, step {frame['step']}")
    )
    print(
        f"  Frame {number} ({label}) uses {frame['stored']}.webp, stored pivot {frame['storedPivot']}"
    )
    if frame["part"] == "unmatched":
        print("  No matching source. Use the game image as a reference.")
        return
    if frame["mirror"]:
        print("  Mirror the source horizontally. Do not paint a second direction.")
    for field in ("native", "body", "fx", "physical"):
        if field in frame:
            label = {
                "native": "Native drawing",
                "body": "Body layer" if "/layers/body/" in frame[field] else "Frame PNG",
                "fx": "Rear FX layer" if frame.get("behind") else "FX layer",
                "physical": "Physical coverage",
            }[field]
            print(f"  {label}  {frame[field]}")
    if "goldFrom" in frame:
        print("  Gold silhouette derived from pose", frame["goldFrom"])
    related = [str(i) for i, f in frames.items() if f.get("drawingSha256") == frame["drawingSha256"]]
    if len(related) > 1:
        print("  Frames with this drawing", ", ".join(related))

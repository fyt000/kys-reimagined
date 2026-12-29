"""Validate take descriptions and stream real SDL frames into lossless RGB clips."""

from argparse import Namespace
import json
import math
import os
import subprocess
import tempfile
from pathlib import Path

from .delivery import verify_movie
from .media import sha256, verify_file

BIN = Path("x64/Debug")
GAME = Path("work/game-dev")
DEMO = Path("output/studio/demo")
WORKFLOWS = {
    None: ("talents",),
    "local": ("shop", "inspector", "catalogue", "expedition", "progression", "ui", "slots", "formation", "character", "log"),
    "backbone": ("backbone", "keyboard", "conversion"),
    "alliance": ("alliance",),
    "gambler": ("gambler",),
    "lineup": ("lineup",),
    "neigong": ("neigong",),
}


def add_commands(commands):
    demo = commands.add_parser(
        "demo", help="Export shop, opening and post-battle reward checkpoints using the game CLI"
    )
    demo.add_argument("--cli", type=Path, default=BIN / "kys_chess_cli.exe")
    demo.add_argument("--output", type=Path, default=DEMO)
    take = commands.add_parser("capture", help="Record a YAML take using the developer-only native host")
    take.add_argument("script", type=Path)
    batch = commands.add_parser("regress", help="Record the screen workflows and optionally check an earlier set")
    batch.add_argument("--saves", type=Path, default=DEMO)
    batch.add_argument("--reference", type=Path, help="Directory of earlier takes to compare")
    for command in (take, batch):
        command.add_argument("--host", type=Path, default=BIN / "kys_studio.exe")
    batch.add_argument("--output", type=Path, required=True, help="Directory for new recordings")
    take.add_argument("--output", type=Path, required=True, help="Lossless .mkv destination")
    take.add_argument("--save", type=Path, help="Verified checkpoint for every scene except title")
    take.add_argument("--opponent", type=Path, help="Second hard-mode save for offline PvP")
    for command in (demo, take, batch):
        command.add_argument("--data-root", type=Path, default=GAME)


def demo(args):
    from tools.dev.generate_chess_ui_fixtures import native_checkpoint

    args.output.mkdir(exist_ok=True, parents=True)

    def save(name, checkpoint):
        target = args.output / f"{name}.json"
        target.write_text(json.dumps(checkpoint, ensure_ascii=False), encoding="utf-8")
        print(target)

    for name in ("local", "opponent", "backbone", "alliance", "gambler", "lineup"):
        seed = 2 if name == "opponent" else 1
        new = {"difficulty": "easy" if name == "lineup" else "hard", "seed": f"0x{seed:016x}", "detail": "compact"}
        actions = []
        if name in ("local", "opponent", "lineup"):
            actions.extend({"type": "buy_shop_slot", "slot": i} for i in (0, 1))
            if name == "lineup":
                # Reach the first equipment choice with a deployed team and enough gold for paid offers.
                for fight in range(3):
                    if fight:
                        actions.append({"type": "buy_exp"})
                    if fight == 1:
                        actions.append({"type": "buy_shop_slot", "slot": 0})
                    actions.extend(({"type": "prepare_battle"}, {"type": "start_battle"}))
        else:
            new["talent"] = name
        _, checkpoint = native_checkpoint(args, new, actions=actions)
        save(name, checkpoint)
        if name == "lineup":
            # Win the fourth fight through the CLI, retaining enough gold to buy the fourth choice.
            _, reward = native_checkpoint(args, new, source=checkpoint, actions=[
                {"type": "choose_reward", "reward_id": "equipment:47"},
                {"type": "buy_exp"}, {"type": "buy_exp"},
                {"type": "buy_shop_slot", "slot": 0}, {"type": "buy_shop_slot", "slot": 2},
                {"type": "equip", "equipment_instance_id": 1, "target_chess_instance_id": 5},
                {"type": "prepare_battle"}, {"type": "start_battle"},
            ])
            save("neigong", reward)


def regress(args):
    from .review import check_takes, sheet

    differences = []
    for fixture, names in WORKFLOWS.items():
        save = args.saves / f"{fixture}.json" if fixture else None
        for name in names:
            script = Path(__file__).with_name("examples") / f"{name}.yaml"
            path = args.output / f"{name}.mkv"
            capture(Namespace(script=script, save=save, opponent=None, output=path, host=args.host, data_root=args.data_root))
            if args.reference:
                before = args.reference / path.name
                sheet(before, args.output / "checks" / f"{name}.png", other=path)
                try:
                    check_takes(before, path)
                except ValueError as error:
                    differences.append(f"{name}: {error}")
    if differences:
        raise RuntimeError("\n".join(differences))


def numeric(value):
    return type(value) in (int, float) and math.isfinite(value)


def framing(keys, view, frames):
    if not keys:
        return []
    previous = -1
    track = []
    for key in keys:
        if (
            not isinstance(key, list)
            or len(key) not in ((3, 6) if view == "paper" else (3,))
            or len(key) != len(keys[0])
        ):
            raise ValueError(
                "Each camera key needs [frame, x, y] with optional distance, height, degrees for paper"
            )
        at, *values = key
        if (
            type(at) != int
            or not previous < at < frames
            or (previous == -1 and at != 0)
            or not all(map(numeric, values))
            or any(v <= 0 for v in values[2:4])
        ):
            raise ValueError(
                "Camera keys must start at zero, increase inside the take and use finite numbers"
            )
        if previous >= 0:
            start = track[-1]
            for index in range(previous + 1, at):
                t = (index - previous) / (at - previous)
                track.append([a + (b - a) * t for a, b in zip(start, values)])
        track.append(values)
        previous = at
    return track


def expand_events(rows):
    """Expand clicks and smooth drags before checking event order and button state."""
    for row in rows:
        if isinstance(row, list) and len(row) == 4 and row[1] == "click" and type(row[0]) == int:
            start, _, x, y = row
            yield [start, "down", x, y]
            yield [start + 1, "up", x, y]
            continue
        if not isinstance(row, list) or len(row) != 7 or row[1] != "drag":
            yield row
            continue
        start, _, x, y, end, tx, ty = row
        if (
            type(start) != int
            or type(end) != int
            or not 2 <= end - start <= 216000
            or not all(map(numeric, (x, y, tx, ty)))
        ):
            raise ValueError("Invalid drag coordinates or duration")
        yield [start, "down", x, y]
        for frame in range(start + 1, end):
            t = (frame - start) / (end - start - 1)
            t = t * t * (3 - 2 * t)
            yield [frame, "move", x + (tx - x) * t, y + (ty - y) * t]
        yield [end, "up", tx, ty]


def validate(script):
    if not isinstance(script, dict) or not script:
        raise ValueError("Expected a YAML mapping")
    job = {
        "width": 1280,
        "hud": "full",
        "view": "classic",
        "fog": True,
        "simplified": True,
        "pose": "spawn",
        "events": [],
        "camera": [],
        "until_end": False,
    }
    unknown = script.keys() - job.keys() - {"scene", "frames", "seed", "map"}
    if unknown:
        raise ValueError(f"Unknown take options {unknown}")
    job.update(script)
    scene = job.get("scene")
    frames = job.get("frames")
    if scene not in ("title", "hub", "shop", "reward", "formation", "battle", "offline") or type(frames) != int or not 1 <= frames <= 216000:
        raise ValueError("Specify a scene and 1–216000 frames")
    if type(job["width"]) != int or job["width"] not in (1280, 1920, 2560, 3840):
        raise ValueError("Use a 16:9 width of 1280, 1920, 2560 or 3840")
    if not all(isinstance(job[k], bool) for k in ("fog", "simplified")):
        raise ValueError("Use booleans for fog and simplified")
    if type(job["until_end"]) != bool or job["until_end"] and scene not in ("battle", "offline"):
        raise ValueError("until_end is a boolean for battle and offline scenes")
    if job["pose"] not in ("spawn", "table") or ("pose" in script and scene != "hub"):
        raise ValueError("Only hubs offer spawn and table poses")
    if (
        job["view"] not in ("classic", "paper")
        or job["hud"] not in ("none", "bars", "full")
        or (scene not in ("battle", "offline") and (job["view"] == "paper" or job["hud"] == "bars" or job["camera"]))
        or (scene not in ("battle", "offline", "hub") and job["hud"] != "full")
    ):
        raise ValueError("Invalid HUD or camera for this scene")
    if scene == "offline":
        if type(job.get("seed")) != int or not 0 <= job["seed"] < 2**32:
            raise ValueError("Offline battles require a uint32 seed")
    elif "seed" in job:
        raise ValueError("Only offline battles can set a seed")
    if "map" in job and (scene not in ("battle", "formation") or type(job["map"]) != int):
        raise ValueError("Only campaign battles can request a map ID")
    if not all(isinstance(job[k], list) for k in ("camera", "events")):
        raise ValueError("Expected lists for camera and events")
    job["camera"] = framing(job["camera"], job["view"], frames)
    previous = 0
    held = False
    events = list(expand_events(job["events"]))
    for row in events:
        if not isinstance(row, list) or len(row) < 2:
            raise ValueError("Events need a frame and an action")
        frame, action, *args = row
        if type(frame) != int or not previous < frame < frames:
            raise ValueError("Order events from frame 1, one per frame")
        previous = frame
        if action == "key":
            if len(args) != 1 or args[0] not in (
                "Tab", "Shift+Tab", "Return", "Escape", "Space", "Up", "Down", "Left", "Right",
                "PageUp", "PageDown", "Home", "End",
            ):
                raise ValueError("Expected a navigation key")
            continue
        if action not in ("move", "down", "up", "wheel-up", "wheel-down") or len(args) != 2 or not all(map(numeric, args)):
            raise ValueError("Expected a move, click, down, up, drag or wheel event with coordinates")
        if not (0 <= args[0] < 1280 and 0 <= args[1] < 720):
            raise ValueError("Use 1280×720 coordinates")
        if action in ("down", "up"):
            if held == (action == "down"):
                raise ValueError("Unpaired button event")
            held = not held
    if held:
        raise ValueError("Missing button release")
    job["events"] = events
    return job


def load_take(path):
    if path.suffix.lower() != ".mkv":
        raise ValueError("Expected a recorded MKV take")
    report = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
    if report.get("fps") != 60:
        raise ValueError("Use a 60 fps studio take")
    verify_file(path, report["sha256"])
    return report, validate(report["script"])


def capture(args):
    import yaml

    script = yaml.safe_load(args.script.read_text(encoding="utf-8-sig"))
    job = validate(script)
    if bool(args.save) != (job["scene"] != "title"):
        raise ValueError("Title starts without a save. Other scenes require --save.")
    if bool(args.opponent) != (job["scene"] == "offline"):
        raise ValueError("Offline takes require --opponent. Other scenes take one save.")
    path = args.output.resolve()
    if path.suffix.lower() != ".mkv":
        raise ValueError("Choose a .mkv destination")
    sources = {"save": args.save} if args.save else {}
    if args.opponent:
        sources["opponent"] = args.opponent
    sidecar = path.with_suffix(".json")
    if path.exists() or sidecar.exists():
        raise ValueError("Take already exists. Choose a new name for the MKV and JSON")
    if not args.host.is_file():
        raise ValueError("Build the kys_studio desktop target or pass --host")
    if not (args.data_root / "resource").is_dir():
        raise ValueError("Pass --data-root pointing to staged game assets")
    job["data"] = args.data_root.resolve().as_posix()
    path.parent.mkdir(exist_ok=True, parents=True)
    Path("tmp").mkdir(exist_ok=True)
    width = job["width"]
    info = {"script": script, "fps": 60, "host_sha256": sha256(args.host)}
    head = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True, check=False)
    if head.returncode == 0:
        info["checkout"] = head.stdout.strip()
    with tempfile.TemporaryDirectory(dir="tmp") as directory:
        scratch = Path(directory)
        (scratch / "save").mkdir()
        for key, source in sources.items():
            # Read exactly the bytes audited by the native process, even for live slots.
            job[key] = key + ".json"
            snapshot = scratch / job[key]
            snapshot.write_bytes(source.read_bytes())
            info[key + "_sha256"] = sha256(snapshot)
        (scratch / "job.json").write_text(json.dumps(job, ensure_ascii=False), encoding="utf-8")
        # Stage the encoded stream on the destination volume, including for an external library.
        with tempfile.TemporaryDirectory(dir=path.parent) as stage:
            clip = Path(stage) / path.name
            ffmpeg = [
                "ffmpeg",
                "-nostdin",
                "-v",
                "error",
                "-f",
                "rawvideo",
                "-pix_fmt",
                "bgra",
                "-s",
                f"{width}x{width * 9 // 16}",
                "-r",
                "60",
                "-i",
                "pipe:0",
                "-c:v",
                "libx264rgb",
                "-preset",
                "veryfast",
                "-qp",
                "0",
                "-g",
                "240",
                "-pix_fmt",
                "bgr0",
                str(clip),
            ]
            with (
                (scratch / "log").open("wb") as log,
                subprocess.Popen(
                    [str(args.host.resolve()), "--pipe"], cwd=scratch, stdout=subprocess.PIPE, stderr=log
                ) as native,
            ):
                try:
                    result = subprocess.run(ffmpeg, stdin=native.stdout, check=False)
                finally:
                    native.stdout.close()
                code = native.wait()
            if code:
                detail = (scratch / "log").read_text(encoding="utf-8", errors="replace")
                raise RuntimeError(f"kys_studio exited with {code}\n{detail[-1600:]}")
            result.check_returncode()
            report = yaml.safe_load((scratch / "report.yaml").read_text(encoding="utf-8"))
            verify_movie(clip, report["frames"] if job["until_end"] else job["frames"])
            info.update(report, sha256=sha256(clip))
            metadata = clip.with_suffix(".json")
            metadata.write_text(json.dumps(info, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
            os.rename(clip, path)
            os.rename(metadata, sidecar)
    print(sidecar)

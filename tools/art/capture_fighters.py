"""Compare matching fixed poses through the native battle renderers."""

import argparse
from hashlib import sha256
import json
import math
from pathlib import Path
import subprocess
import tempfile

FALLEN = -2


def make_job(plan, data):
    view = plan["view"]
    if view not in ("classic", "paper"):
        raise ValueError("Choose classic or paper")
    camera, poses = [], []
    impacts = any("impactFrom" in shot for shot in plan["shots"])
    for shot in plan["shots"]:
        row = shot["camera"]
        if len(row) != (5 if view == "paper" else 2):
            raise ValueError("Use [x,y] for Classic or [x,y,distance,height,angle] for Paper")
        camera.append(row)
        group = []
        if impacts and not math.isfinite(shot.get("impactFrom", math.nan)):
            raise ValueError("Supply a finite impactFrom angle for every shot in an impact comparison")
        if "impactStep" in shot and (not impacts or shot["impactStep"] not in range(-32, 13)):
            raise ValueError("Use impactStep -32 through 12 with impactFrom")
        for fighter, facing, style, frame, x, y in shot["fighters"]:
            if (fighter < 0 or facing not in range(4) or style not in range(FALLEN, 5)
                    or frame < 0 or (style < 0 and frame)):
                raise ValueError("Invalid fighter pose")
            group.append(dict(fighter=fighter, facing=facing, style=style, frame=frame, x=x, y=y))
            if impacts:
                group[-1]["impactFrom"] = shot["impactFrom"]
                group[-1]["impactStep"] = shot.get("impactStep", 2)
        if not group:
            raise ValueError("Expected at least one fighter in each shot")
        poses.append(group)
    if not poses:
        raise ValueError("Expected at least one shot")
    return dict(scene="fighters", data=data.resolve().as_posix(), view=view, frames=len(poses),
                width=1280, camera=camera, poses=poses, hud="none", events=[], until_end=False,
                fog=False, simplified=False, seed=plan.get("seed", 223))


def verify_targets(poses, boxes):
    if len(boxes) != len(poses):
        raise ValueError("Incomplete fighter preview")
    for i, (group, targets) in enumerate(zip(poses, boxes)):
        # Only living fighters have click targets. Paper returns them in draw order.
        expected = [j for j, pose in enumerate(group) if pose["style"] != FALLEN]
        if sorted(t[0] for t in targets) != expected:
            raise ValueError(f"Unexpected fighter targets in shot {i}")


def capture(args, job, output):
    import yaml

    output.mkdir(parents=True)
    with tempfile.TemporaryDirectory(dir="tmp") as folder:
        scratch = Path(folder)
        (scratch / "save").mkdir()
        for key, source in (("save", args.save), ("opponent", args.opponent)):
            job[key] = key + ".json"
            (scratch / job[key]).write_bytes(source.read_bytes())
        (scratch / "job.json").write_text(json.dumps(job), encoding="utf-8")
        with subprocess.Popen([args.host.resolve(), "--pipe"], cwd=scratch, stdout=subprocess.PIPE) as host:
            try:
                subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "rawvideo", "-pix_fmt", "bgra",
                                "-s", "1280x720", "-i", "-", "-pix_fmt", "rgb24", "-start_number", "0",
                                str(output / "%03d.png")], stdin=host.stdout, check=True)
            finally:
                host.stdout.close()
        if host.returncode:
            raise ValueError(f"Studio exited with code {host.returncode}")
        report = yaml.safe_load((scratch / "report.yaml").read_text(encoding="utf-8"))
        verify_targets(job["poses"], report["boxes"])
        if len(list(output.glob("*.png"))) != job["frames"]:
            raise ValueError("Incomplete frame capture")
        (output / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        return report["boxes"]


def main(argv=None):
    parser = argparse.ArgumentParser(prog="kys-tools capture-fighters", description=__doc__)
    parser.add_argument("plans", type=Path, nargs="+")
    parser.add_argument("--save", type=Path, default=Path("output/studio/demo/local.json"))
    parser.add_argument("--opponent", type=Path, default=Path("output/studio/demo/opponent.json"))
    parser.add_argument("--data-root", type=Path, default=Path("work/game-dev"))
    parser.add_argument("--host", type=Path, default=Path("x64/Debug/kys_studio.exe"))
    parser.add_argument("--output", type=Path, required=True, help="New folder for the gallery and captures")
    args = parser.parse_args(argv)
    plans = [json.loads(path.read_text(encoding="utf-8")) for path in args.plans]
    jobs = [make_job(plan, args.data_root) for plan in plans]
    args.output.mkdir(parents=True)
    Path("tmp").mkdir(exist_ok=True)
    groups = []
    for i, (plan, job) in enumerate(zip(plans, jobs)):
        folder = args.output / str(i)
        boxes = [capture(args, dict(job, baseline=side == "before"), folder / side)
                 for side in ("before", "after")]
        (folder / "plan.json").write_text(json.dumps(plan, ensure_ascii=False), encoding="utf-8")
        groups.append(dict(plan=plan, boxes=boxes))
    (args.output / "host.sha256").write_text(sha256(args.host.read_bytes()).hexdigest(), encoding="ascii")
    template = Path(__file__).with_name("fighter_review.html").read_text(encoding="utf-8")
    page = template.replace("/*CAPTURES*/", json.dumps(groups).replace("<", r"\u003c"))
    (args.output / "index.html").write_text(page, encoding="utf-8")

"""Turn a list of studio takes into a captioned cut with synchronized game sounds."""

import json
from bisect import bisect_right
from contextlib import ExitStack
from dataclasses import dataclass
from pathlib import Path
from tempfile import TemporaryDirectory

from .capture import numeric, validate
from .delivery import PROFILES, encode
from .media import VideoReader, verify_file
from .subtitles import write_subtitles


@dataclass
class Shot:
    path: Path
    start: int
    first: int
    count: int
    lens: list
    caption: str
    events: list
    sounds: list
    shop: bool


def load_shots(rows, root):
    if not isinstance(rows, list) or not rows:
        raise ValueError("A cut needs a list of shots")
    shots = []
    start = 0
    checked = {}
    for row in rows:
        if (
            not isinstance(row, dict)
            or not isinstance(row.get("take"), str)
            or row.keys() - {"take", "first", "frames", "lens", "caption"}
        ):
            raise ValueError("Use take, first, frames, lens and caption in each shot")
        path = root / row["take"]
        if path.suffix.lower() != ".mkv":
            raise ValueError("Expected a recorded MKV take")
        if path not in checked:
            report = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
            if report.get("fps") != 60:
                raise ValueError("Use a 60 fps studio take")
            verify_file(path, report["sha256"])
            checked[path] = (report, validate(report["script"]))
        report, job = checked[path]
        first = row.get("first", 0)
        count = row.get("frames", report["frames"])
        if type(first) != int or type(count) != int or first < 0:
            raise ValueError("Use integer frame numbers")
        if "frames" not in row:
            count -= first
        if count < 1 or first + count > report["frames"]:
            raise ValueError(f"Shot out of range for {path}")
        lens = row.get("lens", [1, 640, 360])
        if (
            not isinstance(lens, list)
            or len(lens) != 3
            or not all(map(numeric, lens))
            or lens[0] < 1
            or not 640 / lens[0] <= lens[1] <= 1280 - 640 / lens[0]
            or not 360 / lens[0] <= lens[2] <= 720 - 360 / lens[0]
        ):
            raise ValueError("Keep the [zoom, x, y] crop inside the 1280×720 frame")
        caption = row.get("caption", "")
        if not isinstance(caption, str) or "\n" in caption or len(caption) > 30:
            raise ValueError("Use one caption line of at most 30 characters")
        events = [(at, action[0], x, y) for at, action, x, y in job["events"]]
        shots.append(
            Shot(path, start, first, count, lens, caption, events, report["sounds"], job["scene"] == "shop")
        )
        start += count
    return shots


def soundtrack(shots, frames, game, music, output):
    import numpy as np
    import soundfile as sf

    from .audio import R, fade, put, resolve_sample

    samples = frames * (R // 60)
    mix = np.zeros((samples, 2), np.float32)
    if music:
        bed, rate = sf.read(music, frames=samples, dtype="float32", always_2d=True)
        if rate != R or bed.shape[1] not in (1, 2) or len(bed) != samples:
            raise ValueError("Supply a full length 48 kHz mono or stereo music track")
        mix += bed * 0.8
    for shot in shots:
        for cue in shot.sounds:
            at = cue["frame"] - shot.first
            if not 0 <= at < shot.count:
                continue
            kind = {"attack": "atk", "effect": "e"}[cue["kind"]]
            wave = resolve_sample(game, kind, cue["id"])
            put(mix, (shot.start + at) / 60, wave, 0.12 * cue["volume"] / 15)
    mix *= 0.90 / max(0.90, float(abs(mix).max()))
    sf.write(output, fade(mix, 0.005, 0.08), R, subtype="PCM_24")


def cut(args):
    import yaml

    from .editing import inset_board, reframe
    from .graphics import paste, phase
    from .overlays import caption, pointer

    path = args.output
    if path.suffix.lower() != ".mp4":
        raise ValueError("Choose an .mp4 destination")
    shots = load_shots(yaml.safe_load(args.script.read_text(encoding="utf-8-sig")), args.takes)
    starts = [s.start for s in shots]
    frames = starts[-1] + shots[-1].count
    profile = PROFILES[args.profile]
    Path("tmp").mkdir(exist_ok=True)
    with TemporaryDirectory(dir="tmp") as directory, ExitStack() as streams:
        audio = None
        if args.music or not args.mute and any(s.sounds for s in shots):
            audio = Path(directory) / "mix.wav"
            soundtrack(shots, frames, args.data_root, args.music, audio)
        active = None
        reader = None

        def picture(n):
            nonlocal active, reader
            shot = shots[bisect_right(starts, n) - 1]
            if shot.path != active:
                streams.close()
                reader = streams.enter_context(VideoReader(shot.path))
                active = shot.path
            age = n - shot.start
            index = age + shot.first
            x = reframe(reader[index], *shot.lens, trial=args.profile == "preview")
            if shot.events:
                pointer(x, shot.events, index, *shot.lens)
            if shot.caption and not args.clean:
                if shot.shop:
                    x = inset_board(x)
                paste(
                    x, caption(shot.caption), 960, 1017 if shot.shop else 946, phase(age, 0, shot.count, 8, 8)
                )
            return x

        encode(path, picture, 0, frames, profile, audio=audio)
    cues = [(s.start, s.start + s.count, s.caption) for s in shots if s.caption]
    if cues:
        write_subtitles(path.with_suffix(".srt"), cues)

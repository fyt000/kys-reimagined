"""Synthetic recordings and timing fixtures. No installed game or personal saves."""

import importlib.util
import json
import shutil
import tempfile
import unittest
from pathlib import Path

import numpy as np
import yaml
from PIL import Image

from tools.studio import cli
from tools.studio.capture import validate
from tools.studio.cut import load_shots
from tools.studio.delivery import Profile, encode, verify_movie
from tools.studio.media import Footage, VideoReader, sha256
from tools.studio.projects.promo_0223 import project, timeline
from tools.studio.review import sheet

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / "tools/studio/examples"
VIDEO = all(importlib.util.find_spec(name) for name in ("av", "cv2", "scipy", "soundfile")) and all(
    shutil.which(name) for name in ("ffmpeg", "ffprobe")
)


class StudioTests(unittest.TestCase):
    def setUp(self):
        temp = ROOT / "tmp"
        temp.mkdir(exist_ok=True)
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=temp)))

    def test_examples_and_smooth_drag(self):
        scripts = {
            p.stem: validate(yaml.safe_load(p.read_text(encoding="utf-8")))
            for p in EXAMPLES.glob("*.yaml")
            if p.stem != "cut"
        }
        self.assertEqual({s["scene"] for s in scripts.values()}, {"hub", "shop", "battle", "offline"})
        self.assertTrue(scripts["duel"]["until_end"])
        events = scripts["shop"]["events"]
        self.assertEqual(events[1], [15, "down", 67, 242])
        self.assertEqual(events[33][2:], events[34][2:])
        self.assertEqual(events[34], [48, "up", 120, 414])
        self.assertEqual(events[-1], [109, "up", 310, 224])
        self.assertEqual(len(scripts["paper"]["camera"]), 90)
        job = validate({"scene": "battle", "frames": 4, "camera": [[0, 10, 25], [2, 12, 29]]})
        self.assertEqual(job["camera"], [[10, 25], [11, 27], [12, 29]])

    def test_invalid_takes_fail_before_opening_a_game(self):
        for settings in [
            {"frames": False},
            {"map": 1},
            {"view": "paper"},
            {"hud": "typo"},
            {"pose": "table"},
            {"scene": "offline"},
            {"scene": "offline", "seed": -1},
            {"until_end": True},
            {"width": 16},
            {"events": [[0, "move", 1, 2]]},
            {"events": [[1, "down", 1, 2]]},
            {"events": [[1, "up", 1, 2]]},
            {"events": [[1, "drag", 2, 3, 5, 1280, 4]]},
            {"events": [[1, "move", 1, 2], [1, "move", 2, 3]]},
            {"scene": "battle", "camera": [[1, 1, 2]]},
            {"scene": "battle", "camera": [[0, float("nan"), 2]]},
            {"scene": "battle", "camera": [[0, 1, 2], [0, 2, 2]]},
            {"unknown": True},
        ]:
            with self.subTest(settings=settings), self.assertRaises(ValueError):
                validate({"scene": "shop", "frames": 8, **settings})

    def test_protected_sources_and_integrity(self):
        root = self.root / project.ID
        (root / "media").mkdir(parents=True)
        clip = root / "media/demo.mkv"
        clip.write_bytes(b"source")
        manifest = self.root / "manifest.json"
        manifest.write_text(
            json.dumps({"clips": {"demo": {"first": 4, "frames": 5, "sha256": sha256(clip)}}, "files": {}})
        )
        footage = Footage(root, manifest)
        footage.verify()
        for n in (3, 9):
            with self.assertRaisesRegex(ValueError, "no source frame"):
                footage.frame("demo", n)
        clip.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "checksum"):
            footage.verify()
        with self.assertRaisesRegex(ValueError, "outside"):
            cli.main(["cover", project.ID, "--media-root", str(self.root), "--output", str(root / "media")])

    def test_cut_checks_source_bounds_and_hashes(self):
        clip = self.root / "unit.mkv"
        clip.write_bytes(b"sample")
        data = {
            "script": {"scene": "hub", "frames": 9},
            "frames": 9,
            "fps": 60,
            "sounds": [],
            "sha256": sha256(clip),
        }
        clip.with_suffix(".json").write_text(json.dumps(data))
        rows = [{"take": "unit.mkv", "first": 2}, {"take": "unit.mkv", "frames": 4}]
        shots = load_shots(rows, self.root)
        self.assertEqual([(s.start, s.first, s.count) for s in shots], [(0, 2, 7), (7, 0, 4)])
        for override in ({"first": 10}, {"first": 8, "frames": 2}, {"lens": [1, 0, 0]}, {"typo": True}):
            with self.assertRaises(ValueError):
                load_shots([dict(take="unit.mkv", **override)], self.root)
        clip.write_bytes(b"stale")
        with self.assertRaisesRegex(ValueError, "checksum"):
            load_shots(rows, self.root)

    def test_approved_cut_and_cues_are_self_contained(self):
        footage = Footage(self.root, project.MANIFEST)
        self.assertEqual(len(footage.clips), 40)
        self.assertEqual(timeline.shots[0].start, 0)
        self.assertEqual(timeline.shots[-1].end, 7200)
        cues = json.loads((timeline.TRACKS / "sounds.json").read_text(encoding="utf-8"))
        for s in timeline.shots:
            self.assertGreater(s.count, 0)
            if s.ui:
                self.assertTrue((timeline.TRACKS / f"{s.name}.events").is_file())
            if s.battle:
                for frame, kind, num in cues[s.name]:
                    self.assertTrue(s.src <= frame < s.src + s.count)
                    self.assertIn(f"v23/work/game-dev/sound/{kind}{num:02}.wav", footage.manifest["files"])
        self.assertEqual(cli.main(["subtitles", project.ID, "--output", str(self.root)]), 0)
        text = next(self.root.glob("*.srt")).read_text(encoding="utf-8-sig")
        self.assertIn("苏星河", text)
        self.assertIn(timeline.CREDIT, text)
        self.assertIn("00:01:59,733", text)

    @unittest.skipUnless(VIDEO, "Install the studio extra, FFmpeg and ffprobe")
    def test_transition_handles_and_ink(self):
        from tools.studio.editing import inkblend
        from tools.studio.projects.promo_0223.film import check

        footage = Footage(self.root, project.MANIFEST)
        check(footage)
        footage.clips["a_bamboo"]["frames"] = 1
        with self.assertRaisesRegex(ValueError, "transition frame"):
            check(footage)
        a = np.zeros((1080, 1920, 3), dtype=np.uint8)
        b = np.full_like(a, 160)
        np.testing.assert_array_equal(inkblend(a, b, 0), a)
        np.testing.assert_array_equal(inkblend(a, b, 1), b)

    @unittest.skipUnless(VIDEO, "Install the studio extra, FFmpeg and ffprobe")
    def test_encode_seek_compare_and_reject_partial_delivery(self):
        import soundfile as sf

        profile = Profile(160, 90, 30, 16, 1000)
        path = self.root / "棋局.mp4"
        audio = self.root / "mix.wav"
        sf.write(audio, np.zeros((24000, 2)), 48000)

        def picture(n):
            return np.full((90, 160, 3), n * 7, dtype=np.uint8)

        encode(path, picture, 0, 30, profile, audio=audio)
        self.assertEqual(verify_movie(path, 15, require_audio=True), 15)
        with self.assertRaisesRegex(ValueError, "Decoded"):
            verify_movie(path, 16)
        with VideoReader(path) as movie:
            self.assertEqual(movie.length, 15)
            self.assertGreater(movie[14].mean(), movie[2].mean())
            np.testing.assert_array_equal(movie[2], movie[2])
        sheet(path, self.root / "pair.png", 2, path)
        with Image.open(self.root / "pair.png") as pair:
            self.assertEqual(pair.size, (1280, 772))
        previous = sha256(path)
        with self.assertRaisesRegex(ValueError, "changed size"):
            encode(path, lambda n: picture(n) if not n else picture(n)[:50], 0, 30, profile)
        self.assertEqual(sha256(path), previous)

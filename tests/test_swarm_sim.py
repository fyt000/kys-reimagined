"""Optional smoke tests for the private SWARM simulator and staged data."""
import json
from pathlib import Path
import shutil
import tempfile
import unittest

from chess_cli import ROOT, _snapshot, run_cli


SIM = ROOT / "build/swarm/Release/kys_swarm_sim.exe"
GAME = ROOT / "build/swarm/game"


@unittest.skipUnless(SIM.is_file() and (GAME / "config/swarm_effects.yaml").is_file(),
                     "Build kys_swarm_sim and bootstrap the private SWARM stage first")
class SwarmSimTests(unittest.TestCase):
    def setUp(self):
        self.exe = _snapshot(SIM)
        scratch = tempfile.TemporaryDirectory(dir=ROOT / "tmp")
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        for folder in ("cc", "config"):
            shutil.copytree(GAME / folder, self.root / folder)

    def invoke(self, *args):
        return run_cli(["--data-root", ".", *args], cwd=self.root, executable=self.exe)

    def report(self, *args):
        result = self.invoke(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def test_repeated_batches_and_benchmark_have_identical_gameplay(self):
        args = ("--runs", "2", "--seed", "345", "--seconds", "15", "--policy", "kite",
                "--picks", "build", "--all-studies", "--hero", "7", "--stage", "6")
        plain = self.report(*args)
        self.assertEqual(self.report(*args), plain)
        self.assertEqual([run["seed"] for run in plain["runs"]], [345, 346])
        for outcome, total in (("victory", "victories"), ("defeat", "defeats"), ("timeout", "timeouts")):
            self.assertEqual(plain[total], sum(run["outcome"] == outcome for run in plain["runs"]))
        measured = self.report(*args, "--benchmark")
        self.assertTrue(measured["options"]["benchmark"])
        measured["options"]["benchmark"] = False
        for run in measured["runs"]:
            self.assertGreater(run["ticks"], 0)
            self.assertEqual(run.pop("timing")["samples"], run["ticks"])
            if run["outcome"] == "timeout":
                self.assertEqual(run["ticks"], measured["options"]["seconds"] * measured["tickRate"])
        self.assertEqual(measured, plain)

    def test_form_override_only_selects_the_requested_branch(self):
        for form in (1, 2, 3):
            with self.subTest(form=form):
                batch = self.report("--form", str(form), "--seed", "124", "--picks", "build",
                                    "--policy", "kite", "--all-studies", "--seconds", "75")
                self.assertEqual(batch["options"]["form"], form)
                selected = [art["form"] for art in batch["runs"][0]["arts"] if art["rank"] >= 3]
                self.assertTrue(selected)
                self.assertEqual(set(selected), {form})

    def test_explicit_profile_is_read_only_and_reset_between_seeds(self):
        stage = dict(bestKills=0, bestSeconds=0, victories=0, bestTier=-1, page=False, courts=0)
        legacy = dict(artifacts=0, secrets=0, deeds=0, ranks=[0] * 12, worn=[-1] * 3,
                      stories=[dict(step=0, progress=0)] * 6, tracked=0)
        profile = self.root / "private profile.json"
        profile.write_text(json.dumps(dict(version=3, insight=15, runs=1, victories=0, equipped=-1,
                                           stages=[stage] * 8, perks=[1, 0, 0, 0, 0, 0], feats=[0] * 12,
                                           legacy=legacy, pressureLimit=3, pressure=2)), encoding="utf-8")
        save = self.root / "save/swarm.json"
        save.parent.mkdir()
        save.write_bytes(b"must not read the default desktop save")

        def snapshot():
            return {path: (path.read_bytes(), path.stat().st_mtime_ns)
                    for path in self.root.rglob("*") if path.is_file()}

        before = snapshot()
        args = ("--profile", profile.name, "--seconds", "25", "--policy", "idle", "--tier", "3")
        batch = self.report(*args, "--seed", "21", "--runs", "2")
        self.assertEqual(batch["options"]["pressure"], 2)
        for row in batch["runs"]:
            self.assertEqual(self.report(*args, "--seed", str(row["seed"]))["runs"], [row])
        fresh = self.report("--seconds", "1")
        overridden = self.report("--seconds", "1", "--profile", profile.name, "--pressure", "0")
        self.assertEqual(fresh["options"]["pressure"], 0)
        self.assertEqual(overridden["options"]["pressure"], 0)
        self.assertGreater(overridden["runs"][0]["hp"], fresh["runs"][0]["hp"])
        self.assertEqual(snapshot(), before)

    def test_bad_arguments_and_profiles_fail_without_json(self):
        (self.root / "invalid.json").write_bytes(b"{}")
        for option, value in (("--form", "0"), ("--form", "4"), ("--runs", "0"), ("--seconds", "0"), ("--seed", "-1"),
                              ("--pressure", "6"), ("--stage", "-1"), ("--policy", "unknown"),
                              ("--picks", "unknown"), ("--profile", "missing.json"), ("--profile", "invalid.json")):
            with self.subTest(option=option, value=value):
                result = self.invoke(option, value)
                self.assertNotEqual(result.returncode, 0)
                self.assertTrue(result.stderr)
                self.assertEqual(result.stdout, "")
        self.assertFalse((self.root / "missing.json").exists())

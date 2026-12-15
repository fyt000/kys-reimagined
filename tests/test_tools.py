"""Exercise the public developer commands without project data or authoring inputs."""

import csv
import hashlib
import io
import json
import shutil
import subprocess
import tempfile
import unittest
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

from tools import cli

ROOT = Path(__file__).resolve().parents[1]


class ToolTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / "tmp"
        scratch.mkdir(exist_ok=True)
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory(dir=scratch)))

    def write(self, name, text):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def test_all_commands_have_help_before_accessing_sources_or_launching_gui(self):
        names = [name for entries in cli.GROUPS.values() for name in entries]
        self.assertEqual(len(names), len(set(names)))
        for name in names:
            with self.subTest(command=name), redirect_stdout(io.StringIO()) as output:
                with self.assertRaises(SystemExit) as stop:
                    cli.main([name, "--help"])
                self.assertEqual(stop.exception.code, 0)
                self.assertIn(f"kys-tools {name}", output.getvalue())

    def test_wrong_checkout_is_rejected_before_dispatch(self):
        with patch("tools.cli.Path.cwd", return_value=self.folder), patch("tools.cli.import_module") as dispatch:
            with self.assertRaises(SystemExit), redirect_stderr(io.StringIO()):
                cli.main(["pack-vfx"])
            dispatch.assert_not_called()

    def test_named_overrides_and_repurposed_items_do_not_require_matching_legacy_types(self):
        self.write("chess_items.yaml", "物品列表: [{物品ID: 4, 名稱: 玉璽, 物品類型: 0, 裝備類型: -1}]")
        entries = "裝備列表:\n  - {裝備ID: 4, 裝備類型: 0, 層級: 2}\n  - {裝備ID: 5, 名稱: 木劍, 裝備類型: 0, 層級: 1}\n"
        self.write("chess_equipment.yaml", entries)
        command = ["check-equipment", "--config-dir", str(self.folder)]
        with redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.main(command), 0)
            self.write("chess_equipment.yaml", entries + "  - {裝備ID: 7, 裝備類型: 0, 層級: 1}\n")
            self.assertEqual(cli.main(command), 1)
            self.assertIn("ID 7", output.getvalue())

    def test_pool_without_a_first_tier_cannot_silently_skip_ids(self):
        self.write("chess_pool.yaml", "角色:\n  - 2\n  # 費用: 2\n  - 4\n")
        with self.assertRaises(SystemExit), redirect_stderr(io.StringIO()) as error:
            cli.main(["check-pool", "--config-dir", str(self.folder)])
        self.assertIn("tier comment", error.getvalue())

    def test_pool_threshold_and_synergy_csv_use_the_supplied_directory(self):
        self.write("chess_roles.yaml", "角色列表: [{角色ID: 4, 名稱: 阿九}]")
        self.write("chess_combos.yaml", "羈絆: [{名稱: 盟友, 成員: [4, 5], 閾值: [{人數: 2}]}]")
        for name in ("chess_pool", "chess_pool_easy"):
            self.write(name + ".yaml", "角色:\n  # 費用: 2\n  - 4\n")
        options = ["--config-dir", str(self.folder)]
        with redirect_stdout(io.StringIO()):
            self.assertEqual(cli.main(["check-pool", *options]), 0)
            self.assertEqual(cli.main(["check-pool", *options, "--check-synergies"]), 1)
            self.assertEqual(cli.main(["export-synergies", *options, "--output", str(self.folder)]), 0)
        with (self.folder / "synergy_per_character_easy.csv").open(encoding="utf-8") as stream:
            self.assertEqual(list(csv.reader(stream))[1], ["4", "阿九", "1", "盟友"])

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 required")
    def test_bootstrap_retires_only_owned_assets_after_profile_change(self):
        script = self.folder / "bootstrap.ps1"
        shutil.copyfile(ROOT / "bootstrap.ps1", script)
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test", "packages": [],
        }))
        self.write("assets/cc/sample.txt", "cc")
        self.write("assets/resource/kit.zip", "art")
        self.write("config/chess_foo.yaml", "{}")
        self.write("config/other.yaml", "{}")

        def run(profile):
            subprocess.run(["pwsh", "-NoProfile", "-File", str(script), "-Offline",
                            "-NoSyncGameDev", "-Profile", profile], check=True, capture_output=True)

        run("full")
        stage = self.folder / "build/content/game"
        self.assertTrue((stage / "resource/kit.zip").is_file())
        self.assertFalse((stage / "config/other.yaml").exists())
        for name in ("save/setting.json", "save/1.json", "config/release.ini", "resource/local.txt"):
            self.write("build/content/game/" + name, "keep")
        run("headless")
        self.assertFalse((stage / "resource/kit.zip").exists())
        for name in ("save/setting.json", "save/1.json", "config/release.ini", "resource/local.txt"):
            self.assertEqual((stage / name).read_text(), "keep")
        self.assertTrue((stage / "cc/sample.txt").is_file())

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 required")
    def test_bootstrap_stages_one_walk_density_under_the_runtime_name(self):
        script = self.folder / "bootstrap.ps1"
        shutil.copyfile(ROOT / "bootstrap.ps1", script)
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test", "packages": [],
        }))
        self.write("assets/cc/sample.txt", "cc")
        self.write("assets/resource/chess-walk.zip", "2x")
        self.write("assets/resource/chess-walk@1x.zip", "1x")
        self.write("config/chess_submaps.yaml", "{}")
        for options, expected in [(["-WalkDensity", "1"], "1x"), ([], "2x")]:
            subprocess.run(["pwsh", "-NoProfile", "-File", str(script), "-Offline", "-Profile", "full", *options],
                           check=True, capture_output=True)
            for root in ("build/content/game", "work/game-dev"):
                resources = self.folder / root / "resource"
                self.assertEqual((resources / "chess-walk.zip").read_text(), expected)
                self.assertFalse((resources / "chess-walk@1x.zip").exists())

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 required")
    def test_desktop_build_refreshes_both_asset_copies_only_when_stale(self):
        script = self.folder / "bootstrap.ps1"
        shutil.copyfile(ROOT / "bootstrap.ps1", script)
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test", "packages": [],
        }))
        self.write("assets/cc/sample.txt", "cc")
        self.write("assets/resource/chess-walk.zip", "2x")
        self.write("assets/resource/chess-walk@1x.zip", "1x")
        kit = "resource/kit-shared-nature.zip"
        self.write("assets/" + kit, "old")
        self.write("config/chess_submaps.yaml", "{}")
        save = self.write("work/game-dev/save/4.json", "keep")
        stage = self.folder / "build/content/game"
        local = self.folder / "work/game-dev"
        stamp = stage / ".bootstrap-stamp.json"

        def run(*args):
            return subprocess.run(["pwsh", "-NoProfile", "-File", str(script), *args],
                                  check=True, capture_output=True).stdout

        run("-Offline", "-Profile", "full", "-WalkDensity", "1")
        current = stamp.read_bytes()
        self.write("assets/" + kit, "new kit")
        run("-RefreshDesktop")
        for root in (stage, local):
            self.assertEqual((root / kit).read_text(), "new kit")
            self.assertEqual((root / "resource/chess-walk.zip").read_text(), "1x")
            self.assertFalse((root / "resource/chess-walk@1x.zip").exists())

        (local / kit).unlink()
        run("-RefreshDesktop")
        self.assertEqual((local / kit).read_text(), "new kit")
        self.assertEqual(run("-RefreshDesktop"), b"")
        self.assertEqual(stamp.read_bytes(), current)

        (self.folder / "assets" / kit).unlink()
        run("-RefreshDesktop")
        self.assertNotIn(kit, json.loads(stamp.read_bytes())["files"])
        self.assertFalse((local / kit).exists())
        self.assertEqual((local / "resource/chess-walk.zip").read_text(), "1x")
        self.assertEqual(save.read_text(), "keep")

        run("-Offline", "-Profile", "headless")
        run("-RefreshDesktop")
        self.assertFalse((stage / "resource/chess-walk.zip").exists())

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 required")
    def test_bootstrap_retires_stamped_map_files_but_preserves_saves_and_local_edits(self):
        script = self.folder / "bootstrap.ps1"
        shutil.copyfile(ROOT / "bootstrap.ps1", script)
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test", "packages": [],
        }))
        self.write("assets/cc/sample.txt", "cc")
        self.write("assets/resource/chess-walk.zip", "walk")
        self.write("config/chess_submaps.yaml", "{}")
        retired = ["save/allsin.grp.zip", "save/alldef.grp.zip", "resource/smap.zip", "resource/earth.002"]
        keep = ["save/setting.json", "save/1.json", "save/unrelated.grp.zip", "config/release.ini"]
        stage = "build/content/game/"
        local = "work/game-dev/"
        for prefix in (stage, local):
            for name in retired + keep:
                self.write(prefix + name, "original")
        self.write(local + "resource/smap.zip", "edited")
        self.write(stage + ".bootstrap-stamp.json", json.dumps({
            "repository": "test/fixture", "profile": "full", "files": retired + keep,
        }))
        subprocess.run(["pwsh", "-NoProfile", "-File", str(script), "-Offline", "-Profile", "full"],
                       check=True, capture_output=True)
        for prefix in (stage, local):
            self.assertEqual((self.folder / prefix / "resource/chess-walk.zip").read_text(), "walk")
            for name in keep:
                self.assertEqual((self.folder / prefix / name).read_text(), "original")
            for name in retired:
                if prefix == local and name == "resource/smap.zip":
                    self.assertEqual((self.folder / prefix / name).read_text(), "edited")
                else:
                    self.assertFalse((self.folder / prefix / name).exists())

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 required")
    def test_bootstrap_selects_music_and_retires_unmodified_copies(self):
        script = self.folder / "bootstrap.ps1"
        shutil.copyfile(ROOT / "bootstrap.ps1", script)
        self.write("tools/ChessMusic.ps1", (ROOT / "tools/ChessMusic.ps1").read_text())
        self.write("assets/cc/sample.txt", "cc")
        self.write("assets/resource/kit.zip", "art")
        self.write("config/chess_sample.yaml", "{}")
        self.write("src/ChessMusic.inc", "16, 20, 24")
        self.write("src/BattleMusic.inc", "17, 55")
        archive = self.write("cache/test/audio.zip", "")
        with zipfile.ZipFile(archive, "w") as bundle:
            for track in (16, 17, 20, 24, 28, 55):
                bundle.writestr(f"music/{track}.mid", str(track))
            bundle.writestr("music/mid.sf2", "bank")
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test",
            "packages": [{"id": "audio", "profiles": ["full"], "file": archive.name,
                          "sha256": hashlib.sha256(archive.read_bytes()).hexdigest()}],
        }))
        command = ["pwsh", "-NoProfile", "-File", str(script), "-Offline",
                   "-CacheDir", str(self.folder / "cache")]
        subprocess.run(command, check=True, capture_output=True)
        self.write("work/game-dev/music/55.mid", "custom")
        self.write("src/ChessMusic.inc", "16, 20")
        self.write("src/BattleMusic.inc", "17")
        subprocess.run(command, check=True, capture_output=True)
        stage = self.folder / "build/content/game/music"
        self.assertEqual({p.name for p in stage.iterdir()}, {"16.mid", "17.mid", "20.mid", "mid.sf2"})
        self.assertFalse((self.folder / "work/game-dev/music/24.mid").exists())
        self.assertEqual((self.folder / "work/game-dev/music/55.mid").read_text(), "custom")
        self.write("src/BattleMusic.inc", "17, 99")
        result = subprocess.run(command, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"99.mid", result.stderr)

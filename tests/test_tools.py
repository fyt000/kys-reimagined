"""Exercise the public developer commands without project data or authoring inputs."""

import csv
import io
import json
import shutil
import subprocess
import tempfile
import unittest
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

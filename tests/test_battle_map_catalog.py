"""Tests for compact battle map catalog compilation, freshness, bootstrap, and WASM manifest rules."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

from tools.content.compile_roles import serialize_roles
from tools.maps.battle_maps import RIVERSIDE_ID, SIZE, load_battle_maps
from tools.maps.compile_battle_maps import (
    FORMAT_VERSION,
    HEADER_STRUCT,
    MAGIC,
    PAYLOAD_HEADER_STRUCT,
    compile_battle_maps,
    is_output_fresh,
    serialize_battle_maps,
)

ROOT = Path(__file__).resolve().parents[1]


class RoleCatalogTests(unittest.TestCase):
    def test_role_layout_and_rejected_inputs(self):
        role = {"角色ID": 7, "頭像ID": 4, "戰鬥圖ID": 62, "名稱": "甲", "費用": -1, "生命": 5,
                "內力": 9, "攻擊": 3, "輕功": 10, "防禦": 2, "武功": [[2, 180]] * 6}
        blob = serialize_roles([role])
        payload = zlib.decompress(blob[16:])
        self.assertEqual(struct.unpack("<4sIII", blob[:16]), (b"KROL", 2, len(payload), len(blob) - 16))
        self.assertEqual(struct.unpack_from("<I11i", payload), (1, 7, 4, 62, -1, 0, 5, 0, 9, 3, 10, 2))
        self.assertEqual(struct.unpack_from("<12i", payload, 108), (2, 180) * 6)
        self.assertEqual(payload[156:], struct.pack("<H3sH", 3, "甲".encode(), 0))
        with self.assertRaises(ValueError):
            serialize_roles([role, role])
        with self.assertRaisesRegex(KeyError, "戰鬥圖ID"):
            serialize_roles([{key: value for key, value in role.items() if key != "戰鬥圖ID"}])
        with self.assertRaisesRegex(ValueError, "integer"):
            serialize_roles([{**role, "戰鬥圖ID": "62"}])
        with self.assertRaises(ValueError):
            serialize_roles([{**role, "武功": [[2, 180]]}])


def _grid_text(default_tile: int, overrides: dict[tuple[int, int], int] | None = None) -> str:
    overrides = overrides or {}
    rows = []
    for y in range(SIZE):
        rows.append(" ".join(str(overrides.get((x, y), default_tile)) for x in range(SIZE)))
    return "\n".join(rows) + "\n"


def _write_synthetic_maps(config_dir: Path, *, reverse_order: bool = False) -> None:
    config_dir.mkdir(parents=True, exist_ok=True)
    fields = [
        {
            "id": 4,
            "ground": _grid_text(35, {(5, 8): 179}),
            "buildings": _grid_text(0, {(3, 7): 1430}),
        },
        {
            "id": 9,
            "ground": _grid_text(2),
            "buildings": _grid_text(0),
        },
    ]
    battles = [
        (
            "  - 戰場ID: 700\n"
            "    名稱: 測試陣形甲\n"
            "    地形ID: 4\n"
            "    音樂ID: 7\n"
            "    輪替: true\n"
            "    我方站位: [[32, 21], [30, 23]]\n"
            "    敵方站位: [[21, 30], [23, 30]]\n"
            "    我方分身: [[34, 21]]\n"
        ),
        (
            "  - 戰場ID: 701\n"
            "    名稱: 測試陣形乙\n"
            "    地形ID: 9\n"
            "    音樂ID: 19\n"
            "    輪替: false\n"
            "    我方站位: [[10, 10]]\n"
            "    敵方站位: [[20, 20]]\n"
            "    敵方分身: [[22, 20], [24, 20]]\n"
        ),
    ]
    if reverse_order:
        fields.reverse()
        battles.reverse()

    field_lines = ["地形列表:"]
    for field in fields:
        field_lines.append(f"  - 地形ID: {field['id']}")
        field_lines.append("    地面: |")
        for line in field["ground"].splitlines():
            field_lines.append("      " + line)
        field_lines.append("    建築: |")
        for line in field["buildings"].splitlines():
            field_lines.append("      " + line)
    (config_dir / "chess_battlefields.yaml").write_text("\n".join(field_lines) + "\n", encoding="utf-8")
    (config_dir / "chess_battle_maps.yaml").write_text("戰場列表:\n" + "".join(battles), encoding="utf-8")


class BattleMapCatalogTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / "tmp"
        scratch.mkdir(exist_ok=True)
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory(dir=scratch)))

    def test_compile_is_deterministic_and_independent_of_yaml_entry_order(self):
        dir_a = self.folder / "a"
        dir_b = self.folder / "b"
        _write_synthetic_maps(dir_a, reverse_order=False)
        _write_synthetic_maps(dir_b, reverse_order=True)
        out_a = self.folder / "a.bin"
        out_b = self.folder / "b.bin"

        self.assertTrue(compile_battle_maps(dir_a, out_a))
        self.assertTrue(compile_battle_maps(dir_b, out_b))
        blob = out_a.read_bytes()
        self.assertEqual(blob, out_b.read_bytes())

        magic, version, uncompressed_size, compressed_size = HEADER_STRUCT.unpack_from(blob, 0)
        self.assertEqual(magic, MAGIC)
        self.assertEqual(version, FORMAT_VERSION)
        self.assertEqual(compressed_size, len(blob) - HEADER_STRUCT.size)

        payload = zlib.decompress(blob[HEADER_STRUCT.size:])
        self.assertEqual(len(payload), uncompressed_size)
        grid_size, field_count, battle_count = PAYLOAD_HEADER_STRUCT.unpack_from(payload, 0)
        self.assertEqual((grid_size, field_count, battle_count), (SIZE, 2, 2))

        # Check first battlefield ID and doubled tile values.
        offset = PAYLOAD_HEADER_STRUCT.size
        (first_field_id,) = struct.unpack_from("<i", payload, offset)
        self.assertEqual(first_field_id, 4)
        offset += 4
        ground = struct.unpack_from(f"<{SIZE * SIZE}h", payload, offset)
        offset += SIZE * SIZE * 2
        buildings = struct.unpack_from(f"<{SIZE * SIZE}h", payload, offset)
        self.assertEqual(ground[8 * SIZE + 5], 179 * 2)
        self.assertEqual(ground[0], 35 * 2)
        self.assertEqual(buildings[7 * SIZE + 3], 1430 * 2)

    def test_compile_rejects_riverside_id(self):
        cfg = self.folder / "cfg"
        _write_synthetic_maps(cfg)
        battles, fields = load_battle_maps(cfg)
        bad_fields = {RIVERSIDE_ID: fields[4]}
        with self.assertRaises(ValueError):
            serialize_battle_maps(battles, bad_fields)

    def test_if_stale_tracks_yaml_edits(self):
        cfg = self.folder / "cfg"
        _write_synthetic_maps(cfg)
        output = self.folder / "chess_maps.bin"

        self.assertFalse(is_output_fresh(cfg, output))
        self.assertTrue(compile_battle_maps(cfg, output, only_if_stale=True))
        self.assertTrue(is_output_fresh(cfg, output))
        self.assertFalse(compile_battle_maps(cfg, output, only_if_stale=True))

        # Backdate the compiled output so the YAML source is newer.
        past = output.stat().st_mtime - 5.0
        os.utime(output, (past, past))
        self.assertFalse(is_output_fresh(cfg, output))
        self.assertTrue(compile_battle_maps(cfg, output, only_if_stale=True))
        self.assertTrue(is_output_fresh(cfg, output))

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 required")
    def test_bootstrap_compiles_chess_maps_bin_and_retires_raw_battle_yamls(self):
        repo = self.folder / "repo"
        (repo / "tools" / "maps").mkdir(parents=True)
        (repo / "tools" / "content").mkdir(parents=True)
        (repo / "assets" / "cc").mkdir(parents=True)
        (repo / "assets" / "resource").mkdir(parents=True)
        for rel in (
            "bootstrap.ps1",
            "tools/GameConfigCommon.ps1",
            "tools/__init__.py",
            "tools/content/__init__.py",
            "tools/content/chess_yaml_data.py",
            "tools/content/compile_roles.py",
            "tools/maps/__init__.py",
            "tools/maps/battle_maps.py",
            "tools/maps/compile_battle_maps.py",
        ):
            shutil.copyfile(ROOT / rel, repo / rel)

        (repo / "assets" / "external-runtime-assets.json").write_text(
            json.dumps({"repository": "test/fixture", "releaseTag": "test", "packages": []}),
            encoding="utf-8",
        )
        (repo / "assets" / "cc" / "sample.txt").write_text("cc", encoding="utf-8")
        (repo / "assets" / "resource" / "kit.zip").write_text("art", encoding="utf-8")
        (repo / "config").mkdir(parents=True)
        (repo / "config" / "chess_roles.yaml").write_text("角色列表: []\n", encoding="utf-8")
        _write_synthetic_maps(repo / "config")

        # Seed a legacy staged directory with previously stamped battle map YAMLs.
        stage = repo / "build" / "content" / "game"
        (stage / "config").mkdir(parents=True)
        (stage / "config" / "chess_battlefields.yaml").write_text("old", encoding="utf-8")
        (stage / "config" / "chess_battle_maps.yaml").write_text("old", encoding="utf-8")
        (stage / ".bootstrap-stamp.json").write_text(
            json.dumps({
                "repository": "test/fixture",
                "profile": "full",
                "files": ["config/chess_battlefields.yaml", "config/chess_battle_maps.yaml"],
            }),
            encoding="utf-8",
        )

        subprocess.run(
            ["pwsh", "-NoProfile", "-File", str(repo / "bootstrap.ps1"), "-Offline", "-NoSyncGameDev", "-Profile", "full"],
            check=True,
            capture_output=True,
        )

        self.assertTrue((stage / "config" / "chess_maps.bin").is_file())
        self.assertTrue((stage / "config" / "chess_roles.bin").is_file())
        self.assertFalse((stage / "config" / "chess_roles.yaml").exists())
        self.assertFalse((stage / "config" / "chess_battlefields.yaml").exists())
        self.assertFalse((stage / "config" / "chess_battle_maps.yaml").exists())
        stamp = json.loads((stage / ".bootstrap-stamp.json").read_text(encoding="utf-8"))
        self.assertIn("config/chess_maps.bin", stamp["files"])
        self.assertNotIn("config/chess_battlefields.yaml", stamp["files"])
        self.assertNotIn("config/chess_battle_maps.yaml", stamp["files"])

    def test_wasm_manifest_includes_chess_maps_bin_and_excludes_battle_yamls(self):
        game_dir = self.folder / "game"
        cfg_dir = game_dir / "config"
        cfg_dir.mkdir(parents=True)
        (cfg_dir / "chess_maps.bin").write_bytes(b"KMAP")
        (cfg_dir / "chess_battlefields.yaml").write_text("unused", encoding="utf-8")
        (cfg_dir / "chess_battle_maps.yaml").write_text("unused", encoding="utf-8")
        (cfg_dir / "chess_roles.bin").write_bytes(b"KROL")
        (cfg_dir / "chess_roles.yaml").write_text("unused", encoding="utf-8")
        manifest_path = self.folder / "kys_manifest.js"

        subprocess.run(
            [sys.executable, str(ROOT / "wasm" / "gen_manifest.py"), str(game_dir), str(manifest_path)],
            check=True,
            capture_output=True,
        )
        manifest = manifest_path.read_text(encoding="utf-8")
        self.assertIn("/game/config/chess_maps.bin", manifest)
        self.assertIn("/game/config/chess_roles.bin", manifest)
        self.assertNotIn("/game/config/chess_roles.yaml", manifest)
        self.assertNotIn("/game/config/chess_battlefields.yaml", manifest)
        self.assertNotIn("/game/config/chess_battle_maps.yaml", manifest)


if __name__ == "__main__":
    unittest.main()

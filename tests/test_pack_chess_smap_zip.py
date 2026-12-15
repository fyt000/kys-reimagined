from __future__ import annotations

import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

from PIL import Image

from tools.maps import pack_chess_smap_zip as module
from tools.maps.analyze_battle_maps import close_pairs, projected_distance_squared, suggest_positions
from tools.maps.battle_maps import load_battle_maps, load_submaps
from tools.maps.render_subscenes import SmapArchive, select_battle_targets


def write_battle_yaml(root: Path) -> None:
    ground = "      " + " ".join(["35"] * 64) + "\n"
    empty = "      " + " ".join(["0"] * 64) + "\n"
    wall = "      " + " ".join(["0", "0", "701"] + ["0"] * 61) + "\n"
    (root / "chess_battlefields.yaml").write_text(
        "地形列表:\n  - 地形ID: 80\n    地面: |\n" + ground * 64
        + "    建築: |\n" + empty * 6 + wall + empty * 57
        + "  - 地形ID: 3\n    地面: |\n" + ground.replace("35", "40") * 64
        + "    建築: |\n" + empty * 64, encoding="utf-8",
    )
    (root / "chess_battle_maps.yaml").write_text(
        """戰場列表:
  - 戰場ID: 19
    名稱: 雙線
    輪替: true
    地形ID: 80
    音樂ID: 5
    我方站位: [[10, 4], [9, 5]]
    敵方站位: [[4, 6]]
    我方分身: [[7, 4]]
  - 戰場ID: 8
    名稱: 側翼
    地形ID: 3
    音樂ID: 7
    我方站位: [[1, 3]]
    敵方站位: [[7, 4]]
""", encoding="utf-8",
    )


class PackChessSmapZipTests(unittest.TestCase):
    def test_round_trip_webp_tiles_with_sparse_text_offsets_and_binary_offsets(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            texture = root / "7_0.webp"
            Image.new("RGBA", (2, 2), "red").save(texture, lossless=True)
            for name, data in (
                ("index.txt", b"7: 1, 2\n"),
                ("index.ka", bytes(28) + struct.pack("<hh", 1, 2)),
            ):
                with self.subTest(index=name):
                    index = root / name
                    index.write_bytes(data)
                    packed = root / "smap.zip"
                    module.write_zip(packed, index, [texture])
                    sprites = SmapArchive(packed)
                    try:
                        canvas = Image.new("RGBA", (4, 4))
                        self.assertTrue(sprites.draw(canvas, 7, 2, 3, 0))
                        self.assertEqual(canvas.getbbox(), (1, 1, 3, 3))
                    finally:
                        sprites.close()

    def test_submap_preview_uses_yaml_tile_ids_without_binary_archives_or_walk_frames(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            def grid(value):
                return ("      " + " ".join([str(value)] * 64) + "\n") * 64

            (root / "chess_submaps.yaml").write_text(
                "場景列表:\n  - 場景ID: 53\n    名稱: 測試\n"
                "    地面: |\n" + grid(35) + "    建築: |\n" + grid(0)
                + "    建築高度: |\n" + grid(7)
                + "    裝飾:\n      - {座標: [18, 24], 圖塊: 2441, 高度: 13}\n"
                "    事件:\n      - {事件ID: 7, 座標: [17, 23], 圖塊: 1233}\n"
                "      - {事件ID: 0, 座標: [2, 4], 踏入: 600}\n", encoding="utf-8",
            )
            scene, = load_submaps(root)
            self.assertEqual(scene.submap_id, 53)
            self.assertEqual(scene.heights[0], 7)
            self.assertEqual(scene.decorations, {(18, 24): (2441, 13)})
            self.assertEqual(scene.event_tiles, {(17, 23): 1233})
            self.assertEqual(module.submap_tiles(root), {35, 2441, 1233})

    def test_rotation_uses_only_referenced_tiles_and_preserves_slot_order(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            write_battle_yaml(root)
            self.assertEqual(module.rotation_tiles(root), ({35, 701}, 1, 1))
            battles, fields = load_battle_maps(root)
            self.assertEqual(fields[80].building(2, 6), 701)
            self.assertEqual(fields[80].building(6, 2), 0)
            self.assertEqual(battles[0].allies, ((10, 4), (9, 5)))
            self.assertEqual(close_pairs(battles[0]), 0)
            self.assertLess(projected_distance_squared((1, 1), (2, 2)), projected_distance_squared((1, 1), (1, 2)))
            self.assertEqual(select_battle_targets(battles, {8}, {80}, set(fields)), ([battles[1]], [80]))
            with self.assertRaisesRegex(ValueError, "unknown battlefield IDs"):
                select_battle_targets(battles, set(), {1}, set(fields))
            suggestions = suggest_positions(fields[80], battles[0])
            self.assertEqual(len(set(suggestions)), 8)
            self.assertNotIn((7, 4), suggestions)

    def test_rejects_invalid_battle_catalogs(self):
        for file, before, after, error in (
            ("maps", "地形ID: 3", "地形ID: 7", "missing battlefield 7"),
            ("maps", "地形ID: 3", "地形ID: true", "invalid battlefield ID"),
            ("maps", "戰場ID: 8", "戰場ID: 19", "duplicate battle ID 19"),
            ("maps", "戰場ID: 8", "戰場ID: true", "Invalid or duplicate battle ID"),
            ("maps", "戰場ID: 8", "戰場ID: 140", "Invalid or duplicate battle ID"),
            ("maps", "名稱: 側翼", "名稱: 42", "名稱"),
            ("maps", "音樂ID: 7", "", "音樂ID"),
            ("maps", "音樂ID: 7", "音樂ID: false", "音樂ID"),
            ("fields", "地形ID: 3", "地形ID: false", "Invalid or duplicate battlefield ID"),
            ("fields", "地形ID: 3", "地形ID: 140", "Invalid or duplicate battlefield ID"),
            ("fields", "地形列表:", "地形列表: []\nunused:", "Empty battlefield catalog"),
            ("fields", "35 35", "35", "expected 64 tile IDs"),
        ):
            with self.subTest(error=error), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                write_battle_yaml(root)
                path = root / ("chess_battle_maps.yaml" if file == "maps" else "chess_battlefields.yaml")
                path.write_text(path.read_text(encoding="utf-8").replace(before, after, 1), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, error):
                    load_battle_maps(root)


if __name__ == "__main__":
    unittest.main()

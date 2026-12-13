from __future__ import annotations

import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

from PIL import Image

from tools.maps import pack_chess_smap_zip as module
from tools.maps.render_subscenes import SmapArchive


def battle_info_record(module, battle_id: int, battlefield_id: int) -> bytes:
    record = bytearray(module.BATTLE_INFO_RECORD_SIZE)
    struct.pack_into("<h", record, module.BATTLE_INFO_ID_OFFSET, battle_id)
    struct.pack_into(
        "<h",
        record,
        module.BATTLE_INFO_BATTLEFIELD_ID_OFFSET,
        battlefield_id,
    )
    return bytes(record)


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

    def test_resolves_curated_catalog_ids_from_packaged_war_sta(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            catalog_path = root / "ChessBattleMapCatalog.cpp"
            catalog_path.write_text(
                """
const std::vector<ChessBattleMapCatalogEntry>& ChessBattleMapCatalog::entries()
{
    static const std::vector<ChessBattleMapCatalogEntry> maps{
        {
            13,
            20,
            {{25, 27}},
            {{26, 25}},
            "十面埋伏",
        },
        {
            6,
            10,
            {{30, 39}},
            {{31, 39}},
            "迷洞巷戰",
        },
    };
    return maps;
}
""".strip(),
                encoding="utf-8",
            )

            war_sta_path = root / "war.sta"
            payload = b"".join(
                [
                    battle_info_record(module, 6, 16),
                    battle_info_record(module, 13, 4),
                    battle_info_record(module, 99, 7),
                    battle_info_record(module, 6, 99),
                ]
            )
            with zipfile.ZipFile(root / "war.sta.zip", "w") as archive:
                archive.writestr("war.sta", payload)

            resolved = module.resolve_curated_battlefields(catalog_path, war_sta_path)

        self.assertEqual(resolved, [(13, 4), (6, 16)])

    def test_reports_catalog_ids_missing_from_war_sta(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            catalog_path = root / "ChessBattleMapCatalog.cpp"
            catalog_path.write_text(
                """
static const std::vector<ChessBattleMapCatalogEntry> maps{
    {
        21,
        10,
        {{33, 27}},
        {{36, 26}},
        "庭院圍戰",
    },
};
return maps;
""".strip(),
                encoding="utf-8",
            )
            war_sta_path = root / "war.sta"
            war_sta_path.write_bytes(battle_info_record(module, 6, 16))

            with self.assertRaisesRegex(RuntimeError, r"missing from .*war\.sta: 21"):
                module.resolve_curated_battlefields(catalog_path, war_sta_path)


if __name__ == "__main__":
    unittest.main()

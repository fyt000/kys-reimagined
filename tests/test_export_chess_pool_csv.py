from __future__ import annotations

import csv
import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[1]
SCRIPT_PATH = REPO_ROOT / "tools" / "export_chess_pool_csv.py"


def load_export_module():
    tools_path = str(SCRIPT_PATH.parent)
    if tools_path not in sys.path:
        sys.path.insert(0, tools_path)
    spec = importlib.util.spec_from_file_location("export_chess_pool_csv", SCRIPT_PATH)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class ExportChessPoolCsvTests(unittest.TestCase):
    def test_parse_pool_rows_keeps_yaml_order_and_star_from_tier_comments(self) -> None:
        module = load_export_module()
        with tempfile.TemporaryDirectory() as tmp:
            pool_path = Path(tmp) / "chess_pool.yaml"
            pool_path.write_text(
                "\n".join(
                    [
                        "角色:",
                        "  # 費用: 1",
                        "  - 130  # 柯鎮惡",
                        "  - 131  # 朱聰",
                        "  # 費用: 2",
                        "  - 54  # 袁承志",
                    ]
                ),
                encoding="utf-8",
            )

            rows = module.parse_pool_rows(pool_path)

        self.assertEqual(
            rows,
            [
                module.PoolRow(130, "柯鎮惡", 1),
                module.PoolRow(131, "朱聰", 1),
                module.PoolRow(54, "袁承志", 2),
            ],
        )

    def test_write_csv_orders_magic_by_power_and_appends_synergy_columns(self) -> None:
        module = load_export_module()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            config_dir = tmp_path / "config"
            config_dir.mkdir()
            output_path = tmp_path / "pool.csv"

            (config_dir / "chess_roles.yaml").write_text(
                "\n".join(
                    [
                        "角色列表:",
                        "  - 角色ID: 130",
                        '    名稱: "柯鎮惡"',
                        "    武功: [[1, 300], [2, 800], [1, 300], [2, 800], [1, 300], [2, 800]]",
                        "  - 角色ID: 131",
                        '    名稱: "朱聰"',
                        "    武功: [[3, 450], [0, 0], [3, 450], [0, 0], [3, 450], [0, 0]]",
                    ]
                ),
                encoding="utf-8",
            )
            (config_dir / "chess_magics.yaml").write_text(
                "\n".join(
                    [
                        "武功列表:",
                        "  - 武功ID: 1",
                        '    名稱: "降龍掌"',
                        "  - 武功ID: 2",
                        '    名稱: "伏魔杖"',
                        "  - 武功ID: 3",
                        '    名稱: "空明拳"',
                    ]
                ),
                encoding="utf-8",
            )

            rows = [
                module.PoolRow(130, "舊名", 1),
                module.PoolRow(131, "朱聰", 1),
            ]
            role_data = module.load_role_export_data(config_dir)
            synergies = {
                130: ["江南七怪", "試作組"],
                131: ["江南七怪"],
            }

            module.write_csv(rows, output_path, role_data, synergies)

            with output_path.open("r", encoding="utf-8", newline="") as handle:
                csv_rows = list(csv.reader(handle))

        self.assertEqual(
            csv_rows,
            [
                ["id", "name", "star", "ult", "normal", "synergy_1", "synergy_2"],
                ["130", "柯鎮惡", "1", "伏魔杖", "降龍掌", "江南七怪", "試作組"],
                ["131", "朱聰", "1", "空明拳", "", "江南七怪", ""],
            ],
        )


if __name__ == "__main__":
    unittest.main()

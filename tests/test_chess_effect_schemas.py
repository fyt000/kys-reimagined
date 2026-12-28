from __future__ import annotations

import json
import unittest

import jsonschema

from chess_cli import ROOT, native_outputs


SCHEMA_DIR = ROOT / "schemas" / "chess_effects"


class NamedEffectSchemaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with native_outputs():
            cls.schemas = {
                name: json.loads((SCHEMA_DIR / f"chess_{name}.schema.json").read_text(encoding="utf-8"))
                for name in ("combos", "magic_effects")
            }

    def test_combo_icon_is_required_and_must_be_a_nonnegative_integer(self):
        validator = jsonschema.Draft202012Validator(self.schemas["combos"])
        combo = {"羈絆ID": 71, "名稱": "圖示測試", "成員": [20], "閾值": []}
        self.assertTrue(list(validator.iter_errors({"羈絆": [combo]})))
        for icon in (0, 17):
            validator.validate({"羈絆": [{**combo, "圖示": icon}]})
        for icon in (-1, 1.5, "蓮花", None, [], True):
            with self.subTest(icon=icon):
                self.assertTrue(list(validator.iter_errors({"羈絆": [{**combo, "圖示": icon}]})))

    def test_public_effects_reject_wiring_unknown_parameters_and_missing_values(self):
        schema = self.schemas["magic_effects"]
        validator = jsonschema.Draft202012Validator(schema)
        for effect in (
            {"類型": "不存在"},
            {"類型": "命中眩暈"},
            {"類型": "命中眩暈", "持續幀數": "abc"},
            {"類型": "命中眩暈", "持續幀數": 30, "時機": "開場"},
            {"類型": "機率命中眩暈", "持續幀數": 30, "機率百分比": 101},
            {"時機": "主擊命中", "套用狀態": {"狀態": "眩暈", "持續幀數": 30}},
        ):
            document = {"絕招": [{"武功": 1, "名稱": "測試", "效果": [effect]}]}
            with self.subTest(effect=effect):
                self.assertTrue(list(validator.iter_errors(document)))

    def test_composable_effect_choices_and_optional_amount_terms_match_the_parser(self):
        schema = self.schemas["magic_effects"]
        validator = jsonschema.Draft202012Validator(schema)
        for effect in (
            {"類型": "出招護盾", "每星護盾": 70},
            {"類型": "出招護盾", "固定護盾": 20, "每星護盾": 70, "生命護盾百分比": 5},
            {"類型": "出招治療自身", "每星治療": 30, "生命治療百分比": 6},
            {"類型": "出招臨時屬性加成", "屬性": "格擋率", "百分比": 25, "持續幀數": 60},
            {"類型": "出招全隊攻擊加成", "每星攻擊": 66, "持續幀數": 100},
            {"類型": "出招全隊防禦加成", "每星防禦": 66, "持續幀數": 100},
        ):
            validator.validate({"絕招": [{"武功": 108, "名稱": "測試", "效果": [effect]}]})
        for attribute in (3, "不存在"):
            effect = {"類型": "出招臨時屬性加成", "屬性": attribute, "百分比": 25, "持續幀數": 60}
            self.assertTrue(list(validator.iter_errors({"絕招": [{"武功": 108, "名稱": "測試", "效果": [effect]}]})))
        self.assertNotIn("出招格擋護盾", schema["$defs"])
        self.assertNotIn("破盾反擊與陣亡補盾", schema["$defs"])
        self.assertEqual(schema["$defs"]["出招護盾"]["required"], ["類型"])
        self.assertEqual(schema["$defs"]["出招護盾"]["properties"]["固定護盾"]["default"], 0)

    def test_star_siphon_requires_four_positive_values_per_parameter(self):
        validator = jsonschema.Draft202012Validator(self.schemas["magic_effects"]["$defs"]["命中吸星"])
        effect = {"類型": "命中吸星", "奪內": [4, 6, 9, 13], "回內上限": [7, 8, 12, 17],
                  "每點回血": [2, 3, 4, 5], "每點加攻": [1, 1, 3, 3], "攻擊上限": [9, 20, 40, 40]}
        validator.validate(effect)
        for value in (4, [1, 2, 3], [1, 2, 3, 4, 5], [1, 2, 3, 0], [1, 2, 3, "4"]):
            with self.subTest(value=value):
                self.assertTrue(list(validator.iter_errors({**effect, "奪內": value})))

    def test_opening_damage_blocks_require_a_valid_recovery_interval(self):
        validator = jsonschema.Draft202012Validator(self.schemas["magic_effects"])

        def document(effect):
            return {"絕招": [{"武功": 42, "名稱": "抵擋測試", "效果": [effect]}]}

        effect = {"類型": "開場傷害抵擋", "抵擋次數": 2}
        self.assertTrue(list(validator.iter_errors(document(effect))))
        for interval in (0, 4, 1000000):
            validator.validate(document({**effect, "恢復間隔幀數": interval}))
        for interval in (-1, 1000001, "90"):
            self.assertTrue(list(validator.iter_errors(document({**effect, "恢復間隔幀數": interval}))))


if __name__ == "__main__":
    unittest.main()

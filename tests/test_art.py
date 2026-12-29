"""Test game-to-art matching and local SVN isolation without using private artwork."""

import json
import os
import shutil
import sqlite3
import struct
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from contextlib import chdir, redirect_stdout
from hashlib import sha256
from io import BytesIO, StringIO
from pathlib import Path
from unittest.mock import Mock, patch
from zipfile import ZipFile

from PIL import Image

from tools.art import art, art_catalog, art_export, art_sources as sources
from tools.art.art_svn import Library, config
from tools.content import skill_art
from tools.content.role_art import legacy_files, parse_catalog


def picture(color, size=16, fmt="PNG", method=4):
    raw = BytesIO()
    Image.new("RGBA", (size, size), color).save(raw, fmt, quality=80, method=method)
    return raw.getvalue()


def pack(ids, *, mirrored=True, binary=False, webps=None, dead=None):
    data = BytesIO()
    with ZipFile(data, "w") as z:
        z.writestr("fightframe.txt", "1, 1\n3, 1\n")
        z.writestr("sprites@2x", "")
        if mirrored:
            z.writestr("mirror-x", "")
        if binary:
            z.writestr("index.ka", b"".join(struct.pack("<hh", -i, 12) for i in range(10)))
        else:
            z.writestr("index.txt", "".join(f"{i}: {-i}, 12\n" for i in ids))
        for i in ids:
            z.writestr(f"{i}.webp", webps[i] if webps else bytes([i]))
        if dead is not None:
            z.writestr("dead.webp", dead)
        z.writestr("ignored-copy.webp", b"extra")
    return data.getvalue()


class ArtTests(unittest.TestCase):
    def test_new_roles_and_local_art_use_reserved_ranges(self):
        with tempfile.TemporaryDirectory() as tmp:
            catalog = Path(tmp) / "art-catalog.csv"
            catalog.write_text(
                "id,portrait,portrait_source,dragon,fighter,fighter_source,dragon_fighter\n"
                "955,local,legacy/head/7,,local,legacy/fight/8,\n", encoding="utf8")
            role = {"角色ID": 955, "頭像ID": 955, "戰鬥圖ID": 955}
            self.assertEqual(legacy_files(catalog, [role]), {
                "resource/head/7.webp": "resource/head/955.webp",
                "resource/fight/fight008.zip": "resource/fight/fight955.zip",
            })
            with self.assertRaisesRegex(ValueError, "Reserve R601"):
                legacy_files(catalog, [{**role, "角色ID": 601}])
        older = b"id,portrait,portrait_source,dragon,fighter,fighter_source\n601,local,Portraits/601,,,\n"
        self.assertIn(601, parse_catalog(older, historical=True))
        with self.assertRaisesRegex(ValueError, "dragon_fighter"):
            parse_catalog(older)

    def test_library_search_preserves_variants_and_separate_role_assignments(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = Path(tmp)
            (game / "assets").mkdir()
            catalog = game / "assets/art-catalog.csv"
            catalog.write_text(
                "id,portrait,portrait_source,dragon,fighter,fighter_source,dragon_fighter\n"
                "014,hood,Dragon/hood.png@9#14,D014 D022,lance,Fighters/111,bank\n"
                "733,hat,Portraits/111,D014/hat,,,\n"
                "736,guard,Portraits/036,D014/guard,,,\n"
                "101,old,Portraits/111@6,D101,old,Fighters/111@6,stance\n", encoding="utf8")
            (game / "config").mkdir()
            (game / "config/chess_roles.yaml").write_text(
                "角色列表:\n"
                "  - {角色ID: 1, 名稱: wearer, 頭像ID: 733, 戰鬥圖ID: 14}\n"
                "  - {角色ID: 2, 名稱: sentry, 頭像ID: 736, 戰鬥圖ID: 14}\n", encoding="utf8")
            (game / "config/chess_items.yaml").write_text(
                '物品列表:\n  - {物品ID: 317, 圖示ID: 619, 名稱: "劍\\r\\n訣", 練出武功ID: 17}\n', encoding="utf8")
            (game / "config/chess_magics.yaml").write_text(
                "武功列表:\n"
                "  - {武功ID: 17, 名稱: 劍訣, 圖示ID: 317}\n"
                "  - {武功ID: 21, 名稱: 劍訣, 圖示ID: 317}\n"
                "  - {武功ID: 33, 名稱: '', 圖示ID: -1}\n", encoding="utf8")
            (game / "assets/resource/item").mkdir(parents=True)
            (game / "assets/resource/item/18.webp").write_bytes(picture("green", 80, "WEBP"))

            def find(key):
                with chdir(game), redirect_stdout(StringIO()) as output:
                    art.main(["find", key, "--json"])
                return json.loads(output.getvalue())

            self.assertEqual(find("H014"), find("D022"))
            self.assertEqual(find("H014"), find("H022"))
            self.assertEqual(find("R001"), find("wearer"))
            self.assertEqual({a["id"] for a in find("R1")}, {"H733", "F014"})
            self.assertEqual([a["id"] for a in find("d14")], ["H014", "H733", "H736"])
            self.assertEqual(find("D014/hat")[0]["owners"][0]["fighter"], 14)
            self.assertEqual([r["portrait"] for r in find("F14")[0]["owners"]], [733, 736])
            self.assertEqual(find("F014")[0]["dragon"], ["F014/bank"])
            self.assertEqual(find("F101")[0]["dragon"], ["F101/stance"])
            self.assertFalse(find("H101")[0]["owners"])
            manual, skill = find("劍訣")
            self.assertEqual(find("I317"), [manual])
            self.assertEqual(manual["path"], "assets/resource/item/619.webp")
            self.assertEqual(manual["source"], "Items/619")
            self.assertEqual(manual["icon"], 619)
            self.assertEqual(manual["teaches"], 17)
            self.assertEqual(find("i18")[0]["name"], "Library only")
            self.assertEqual(find("M017"), [skill])
            self.assertEqual(find("m21"), find("W317"))
            self.assertEqual(skill["magics"], [17, 21])
            self.assertEqual(skill["path"], "assets/resource/chess-magic-icons/317.webp")
            self.assertEqual(skill["source"], "Skills/317")
            for query in ("M033", "W017", "I019", " "):
                with self.assertRaisesRegex(ValueError, "No artwork"):
                    find(query)
            with self.assertRaisesRegex(ValueError, "Only D"):
                find("W317/variant")
            rows = art_catalog.read_catalog(game)
            for kind, i in (("fighter", 101), ("portrait", 14), ("portrait", 412)):
                with self.assertRaisesRegex(ValueError, "no editable"):
                    art_catalog.bindings(Mock(), kind, i, 9, rows)
            for duplicate in ("733,hat,Portraits/999,,,,", "734,hat,Portraits/111,,,,",
                              "735,hat,Portraits/035,D014/hat,,,", "735,hat,Portraits/035,D035,,,",
                              "022,hat,Portraits/999,,,,", "024,,,,sword,Fighters/222,",
                              "735,,,,sword,Fighters/222,bank", "035,hat,Portraits/035,D036,,,"):
                with self.subTest(duplicate=duplicate):
                    with catalog.open("a", encoding="utf8") as f:
                        f.write(duplicate + "\n")
                    with self.assertRaises(ValueError):
                        art_catalog.read_catalog(game)
                    catalog.write_text(catalog.read_text(encoding="utf8").removesuffix(duplicate + "\n"),
                                       encoding="utf8")

    def test_item_search_honors_equipment_names_and_independent_paintings(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = Path(tmp)
            cfg = game / "config"
            cfg.mkdir()
            (cfg / "chess_items.yaml").write_text(
                "物品列表:\n"
                "  - {物品ID: 7, 名稱: 甲, 圖示ID: 611, 練出武功ID: 42}\n"
                "  - {物品ID: 8, 名稱: 乙, 圖示ID: 612, 練出武功ID: -1}\n"
                "  - {物品ID: 9, 名稱: 丙, 圖示ID: 613, 練出武功ID: -1}\n", encoding="utf8")
            (cfg / "chess_equipment.yaml").write_text(
                "裝備列表:\n"
                "  - {裝備ID: 7, 名稱: 甲}\n"
                "  - {裝備ID: 8, 名稱: 乙劍, 圖示ID: 811}\n"
                "  - {裝備ID: 9, 圖示ID: 812}\n"
                "  - {裝備ID: 10, 名稱: 丁, 圖示ID: 0}\n", encoding="utf8")
            (cfg / "chess_magics.yaml").write_text("武功列表: []\n", encoding="utf8")

            def find(query):
                return art_catalog.icon_search(game, query, art_catalog.ART_KEY.fullmatch(query))[0]

            self.assertEqual(find("i7")["teaches"], -1)
            self.assertEqual(find("i7")["source"], "Items/611")
            self.assertEqual(find("乙劍"), find("i8"))
            self.assertEqual(find("乙劍")["path"], "assets/resource/item/811.webp")
            self.assertEqual(find("丙")["icon"], 812)
            self.assertEqual(find("丁")["source"], "Items/000")
            self.assertEqual(find("i10")["path"], "assets/resource/item/0.webp")

    def test_skill_ids_require_named_owners_and_unambiguous_variants(self):
        for definition in ({"名稱": "招式"}, {"名稱": "招式", "圖示ID": -1}, {"名稱": "", "圖示ID": 0},
                           {"名稱": "招式", "圖示ID": True}, {"名稱": "招式", "圖示ID": 1000}):
            with self.subTest(definition=definition), self.assertRaisesRegex(ValueError, "M001"):
                skill_art.skill_groups({1: definition})
        with self.assertRaisesRegex(ValueError, "W302"):
            skill_art.skill_groups({1: {"名稱": "甲", "圖示ID": 302}, 2: {"名稱": "乙", "圖示ID": 302}})

    def test_skill_paintings_require_complete_sets_and_correct_alpha(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cfg = root / "config"
            cfg.mkdir()
            (cfg / "chess_magics.yaml").write_text(
                "武功列表:\n"
                "  - {武功ID: 7, 名稱: 劍, 圖示ID: 304}\n"
                "  - {武功ID: 8, 名稱: 氣, 圖示ID: 321}\n", encoding="utf8")
            (cfg / "chess_neigong.yaml").write_text("層級分配: [{武功: [8]}]\n", encoding="utf8")
            folder = root / skill_art.SKILL_PATH
            folder.mkdir(parents=True)
            martial = folder / "304.webp"
            internal = folder / "321.webp"
            martial.write_bytes(picture("red", 320, "WEBP"))
            with self.assertRaisesRegex(ValueError, "missing .*321.webp"):
                skill_art.validate(root)
            internal.write_bytes(martial.read_bytes())
            with self.assertRaisesRegex(ValueError, "transparency for M008"):
                skill_art.validate(root)
            ink = Image.new("RGBA", (320, 320))
            ink.putpixel((140, 140), (90, 90, 90, 255))
            ink.save(internal, quality=80)
            self.assertEqual(skill_art.validate(root), 2)
            martial.write_bytes(internal.read_bytes())
            with self.assertRaisesRegex(ValueError, "transparency for M007"):
                skill_art.validate(root)
            martial.write_bytes(picture("blue", 96, "WEBP"))
            with self.assertRaisesRegex(ValueError, "320×320"):
                skill_art.validate(root)
            martial.rename(folder / "318.webp")
            with self.assertRaisesRegex(ValueError, "unused .*318.webp"):
                skill_art.validate(root)

    def test_snapshot_keeps_idle_selection(self):
        data = art_export.repack(pack([0, 1, 4, 5]), {"idle-style.txt": b"3\n"})
        with tempfile.TemporaryDirectory() as tmp:
            sources.snapshot(Path(tmp), {"assets/resource/fight/fight123.zip": data})
            self.assertEqual((Path(tmp) / "fight123/idle-style.txt").read_bytes(), b"3\n")

    def test_idle_style_is_a_populated_strip_in_both_formats(self):
        for raw in (pack(range(8), mirrored=False), pack([0, 1, 4, 5])):
            for valid in (b"", b"  \r\n", b"1", b"\t3\r\n"):
                self.assertEqual(len(sources.layout(art_export.repack(raw, {"idle-style.txt": valid}))["frames"]), 8)
            for invalid in (b"0", b"2", b"5", b"-1", b"01", b"1, 3", b"3\n1"):
                with self.subTest(value=invalid), self.assertRaisesRegex(ValueError, "idle-style"):
                    sources.layout(art_export.repack(raw, {"idle-style.txt": invalid}))

    def test_unmatched_layer_does_not_publish_an_empty_archive(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            asset = {"gameId": 123, "frames": {0: {"stored": 0, "part": "unmatched"}}}
            with self.assertRaisesRegex(ValueError, "Review frame 0"):
                art.layers(folder, "Fighters/123", asset)
            self.assertFalse((folder / "fight123-layers.zip").exists())

    def test_coverage_uses_the_selected_part_and_physical_plane_per_stored_frame(self):
        from tools.art.bake_sprites import fighter_masks
        from tools.art.fighter_masks import export

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            owner = "Fighters/123"
            path = root / "fight007.zip"
            composite = Image.new("RGBA", (16, 16), "blue")
            composite.putpixel((0, 0), (0, 0, 0, 0))
            frames = dict.fromkeys((0, 1, 4, 5), art_export.encode(composite, "WEBP", quality=80))
            path.write_bytes(pack(frames, webps=frames))
            for part, ids, offset in (("base", [0, 1], [2, -10]), ("moves", [4, 5], [5, -11])):
                folder = root / owner / part
                for layer in ("body", "fx", "physical"):
                    (folder / "layers" / layer).mkdir(parents=True)
                (folder / "layers/body/0.png").write_bytes(picture("red", 4))
                (folder / f"layers/fx/{ids[0]}.png").write_bytes(picture("blue"))
                (folder / "source.json").write_text(json.dumps(
                    {"webpSha256": {str(i): sha256(frames[i]).hexdigest() for i in ids}}))
                (folder / "playback.json").write_text("[0,0,0,0,0,0]")
                (folder / "report.json").write_text(json.dumps({"poses": [{"k": 0, "offset": offset}]}))
            plane = root / owner / "moves/layers/physical/5.png"
            mask = Image.new("L", (16, 16))
            mask.paste(255, (1, 3, 14, 13))
            mask.save(plane)
            files = {"assets/resource/fight/fight007.zip": path.read_bytes()}
            asset = sources.lookup(root, [owner], files, game_ids={owner: 7})[owner]
            self.assertEqual(asset["frames"][7]["physical"], plane.relative_to(root).as_posix())
            with ZipFile(BytesIO(), "w") as z:
                art.write_layers(root, owner, asset, z)
                self.assertEqual(export(path, root, z), (3, 2))
            with ZipFile(path) as z:
                masks = fighter_masks((root / "fight007.npz").read_bytes(), z)
                self.assertEqual(set(masks), {0, 4, 5})
                self.assertEqual(masks[0][1:], (4, 4))
                self.assertEqual(masks[4][1:], (2, 2))
                self.assertEqual(masks[5][1:], (1, 3))
                self.assertEqual(masks[5][0].shape, (10, 13))
            for mode, size in (("RGBA", 16), ("L", 8)):
                Image.new(mode, (size, size)).save(plane)
                with ZipFile(BytesIO(), "w") as z, self.assertRaisesRegex(ValueError, "grayscale"):
                    art.write_layers(root, owner, asset, z)
                    export(path, root, z)

    def test_rear_trail_is_per_frame_and_follows_the_stored_facing(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            owner = "Fighters/123"
            part = root / owner / "base"
            path = "assets/resource/fight/fight123.zip"
            (root / path).parent.mkdir(parents=True)
            (part / "layers/body").mkdir(parents=True)
            (part / "layers/fx").mkdir()
            (part / "layers/body/0.png").write_bytes(picture("red", 8))
            (part / "layers/fx/0.png").write_bytes(picture("blue"))
            (part / "playback.json").write_text("[0,0,0,0,0,0]")
            (part / "report.json").write_text('{"poses":[{"k":0,"offset":[2,-10]}]}')
            webps = {i: picture("blue", fmt="WEBP") for i in (0, 1, 4, 5)}
            source = {"webpSha256": {str(i): sha256(v).hexdigest() for i, v in webps.items()}}
            (part / "source.json").write_text(json.dumps(source))
            files = {path: pack(webps, webps=webps)}
            (root / path).write_bytes(files[path])
            old = sources.lookup(root, [owner], files)
            source["behind"] = [0]
            (part / "source.json").write_text(json.dumps(source))
            assets = sources.lookup(root, [owner], files)
            frames = assets[owner]["frames"]
            self.assertTrue(frames[0]["behind"])
            self.assertTrue(frames[2]["behind"])
            self.assertNotIn("behind", frames[1])
            changes = art_export.fighters(root, root, assets, {"assets": json.loads(json.dumps(old))},
                                           {owner + "/base/source.json"})
            with ZipFile(BytesIO(changes[root / path])) as z:
                with Image.open(BytesIO(z.read("0.webp"))) as image:
                    self.assertGreater(image.getpixel((8, 8))[0], 200)
                    self.assertGreater(image.getpixel((0, 0))[2], 200)
                self.assertEqual(z.read("1.webp"), webps[1])
            source["behind"] = [1]
            (part / "source.json").write_text(json.dumps(source))
            with self.assertRaisesRegex(ValueError, "Missing rear effect"):
                sources.lookup(root, [owner], files)

    def test_mirror_resets_each_strip(self):
        info = sources.layout(pack([0, 1, 4, 5]))
        self.assertEqual([f["stored"] for f in info["frames"].values()], [0, 1, 0, 1, 4, 5, 4, 5])
        self.assertEqual(info["frames"][6]["style"], 3)
        self.assertEqual(info["frames"][7]["facing"], "left-down")
        self.assertEqual(info["pivots"][5], [-5, 12])

    def test_binary_pivots_and_unassigned_tail(self):
        info = sources.layout(pack(range(9), mirrored=False, binary=True))
        self.assertEqual(info["pivots"][7], [-7, 12])
        self.assertEqual(info["frames"][7]["stored"], 7)
        self.assertTrue(info["frames"][8]["unassigned"])
        self.assertNotIn(9, info["pivots"])

    def test_malformed_mirror_refused(self):
        for ids in ([0, 1, 2, 4, 5], [0, 1, 4]):
            with self.assertRaises(ValueError):
                sources.layout(pack(ids))

    def test_held_pose_and_historical_mirror(self):
        folder = "Fighters/123"
        part = folder + "/costume"
        source = {
            "priority": 20,
            "mirrorSource": True,
            "webpSha256": {str(i): sha256(bytes([i])).hexdigest() for i in range(9)},
        }
        metadata = {
            part + "/source.json": json.dumps(source),
            part + "/playback.json": json.dumps([0] * 8),
            part + "/report.json": json.dumps({"poses": [{"k": 0, "native": "poses/0.png"}]}),
        }
        names = dict.fromkeys(
            [
                part + suffix
                for suffix in ("/layers/body/0.png", "/poses/0.png", "/layers/fx/0.png")
            ],
            "blob",
        )
        records = sources.source_records(folder, metadata)
        for raw in (pack(range(9), mirrored=False), pack([0, 1, 4, 5])):
            asset = sources.resolve_fighter(folder, sources.layout(raw), records, names)
            frames = asset["frames"]
            self.assertTrue(frames[2]["mirror"])
            self.assertEqual(frames[0]["fx"], frames[2]["fx"])
            self.assertEqual(frames[0]["native"], frames[4]["native"])
            self.assertEqual(frames[0]["native"], part + "/poses/0.png")
            if 8 in frames:
                self.assertEqual(frames[8]["part"], "unmatched")
        del names[part + "/poses/0.png"]
        with self.assertRaises(ValueError):
            sources.resolve_fighter(folder, sources.layout(pack([0, 1, 4, 5])), records, names)

    def test_revision_precedence_and_flattened_retouch(self):
        paths = {"Fighters/123/retouch/frames/1.png": "png"}
        record = {"webpSha256": {"2": "same"}}
        variants = [
            (20, "newer", {"webpSha256": {"2": "different"}}, None, {}),
            (10, "retouch", record, {"2.webp": {"png": "frames/1.png"}}, {}),
        ]
        frame = {"stored": 2, "id": 2, "sha256": "same"}
        self.assertEqual(
            sources.drawing("Fighters/123", frame, variants, paths)["body"], next(iter(paths))
        )
        self.assertEqual(
            sources.drawing("Fighters/123", dict(frame, sha256="unknown"), variants, paths),
            {"part": "unmatched"},
        )

    def test_historical_lookup_can_be_pinned(self):
        library = Mock()
        library.earlier.return_value = [5, 2]
        folder = "Portraits/123"
        files = {"assets/avatar-masters/123.png": b"old"}

        def export(path, scope, revision):
            (path / folder).mkdir(parents=True)
            (path / folder / "master.png").write_bytes(b"old" if revision == 5 else b"new")

        library.export.side_effect = export
        with tempfile.TemporaryDirectory() as tmp:
            rev, _, result = art.find_reference(library, [folder], files, 7, None, Path(tmp))
            self.assertEqual(rev, 5)
            self.assertTrue(sources.matched(result))
            rev, _, result = art.find_reference(library, [folder], files, 7, 2, Path(tmp))
            self.assertEqual(rev, 2)
            self.assertFalse(sources.matched(result))
        library.earlier.assert_called_once()

    def test_nested_sources_and_latest_edit_differ_from_historical_lookup(self):
        folder = "Fighters/123"
        older = folder + "/base"
        newer = folder + "/edits/custom"
        metadata = {
            older + "/source.json": '{"webpSha256":{"1":"old"}}',
            newer + "/source.json": '{"priority":12,"webpSha256":{"1":"new"}}',
            newer + "/playback.json": '{"1.webp":{"png":"frames/2.png"}}',
        }
        records = sources.source_records(folder, metadata)
        names = {older + "/frames/1.png", newer + "/frames/2.png"}
        frame = {"id": 1, "stored": 1, "sha256": "old"}
        self.assertEqual(sources.drawing(folder, frame, records, names)["part"], "base")
        self.assertEqual(sources.drawing(folder, frame, records, names, latest=True)["body"],
                         newer + "/frames/2.png")
        metadata[newer + "/source.json"] = '{"priority":true}'
        with self.assertRaisesRegex(ValueError, "integer priority"):
            sources.source_records(folder, metadata)

    def test_settle_skips_clones_without_private_art(self):
        with patch("tools.art.art_svn.git", return_value=""), redirect_stdout(StringIO()) as output:
            with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(Path.cwd())):
                art.main(["settle"])
        self.assertIn("No private artwork", output.getvalue())

    def test_svn_target_file_uses_client_encoding(self):
        library = Library("file:///example", Path("copies"))
        with patch.object(Library, "run", return_value=b"character encoding: CP1252"):
            self.assertEqual(library.target_bytes("été.png"), b"\xe9t\xe9.png")
            with self.assertRaisesRegex(ValueError, "CP1252"):
                library.target_bytes("老孫.png")

    def test_alias_check_normalizes_head_numbers(self):
        files = {"assets/fighter-calibration/catalog.json": b'{"aliases":{"016":609}}'}
        art.check_group(["Fighters/609", "Fighters/016"], files)
        with self.assertRaisesRegex(ValueError, "aliases differ"):
            art.check_group(["Fighters/016"], files)

    def test_shared_native_pose_follows_its_packed_body(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            owners = ("Fighters/456", "Fighters/123")
            assets = {}
            for owner in owners:
                frame = {"native": f"{owner}/base/poses/0.png", "body": f"{owner}/base/layers/body/0.png"}
                assets[owner] = {"frames": {0: frame}}
                for name in frame.values():
                    (root / name).parent.mkdir(parents=True)
                    (root / name).write_bytes(picture("red"))
            pose = assets[owners[0]]["frames"][0]
            (root / pose["native"]).write_bytes(picture("orange", 32))
            (root / pose["body"]).write_bytes(picture("blue"))
            updates = art_export.shared_layers(root, assets, set(pose.values()), {})
            for key, twin in assets[owners[1]]["frames"][0].items():
                self.assertEqual(updates[root / twin], (root / pose[key]).read_bytes())

    def test_repeat_after_requires_identical_art_and_offsets_even_for_previews(self):
        files = {"assets/fighter-calibration/fight055.json": b'{"repeatAfter":4}'}
        ids = (0, 1, 4, 5)
        data = pack(ids, webps={i: bytes([i % 4]) for i in ids})
        data = art_export.repack(data, {"index.txt": b"0: 0,12\n1: -1,12\n4: 0,12\n5: -1,12\n"})
        art_export.validate_fighter("055", data, files, preview=False)
        edited = art_export.repack(data, {"1.webp": b"one strip only"})
        for preview in (True, False):
            with self.assertRaisesRegex(ValueError, "Repeated fighter artwork changed at frame 5"):
                art_export.validate_fighter("055", edited, files, preview=preview)

    def test_export_rebuilds_held_layers_and_keeps_mirrors_virtual(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            scope = ["Fighters/123"]
            part = root / "Fighters/123/base"
            pack_path = root / "assets/resource/fight/fight123.zip"
            pack_path.parent.mkdir(parents=True)
            body = part / "layers/body/0.png"
            body.parent.mkdir(parents=True)
            body.write_bytes(picture("green", 4))
            fx = part / "layers/fx/1.png"
            fx.parent.mkdir()
            overlay = Image.new("RGBA", (16, 16))
            overlay.paste("blue", (0, 0, 2, 2))
            overlay.save(fx)
            (part / "playback.json").write_text("[0,0,0,0,0,0]")
            (part / "report.json").write_text('{"poses":[{"k":0,"offset":[5,-10]}]}')
            ids = (0, 1, 4, 5)
            webps = {i: picture("green", fmt="WEBP") for i in ids}
            source = {"webpSha256": {str(i): sha256(webps[i]).hexdigest() for i in ids}}
            (part / "source.json").write_text(json.dumps(source))
            pack_path.write_bytes(pack(ids, webps=webps))
            assets = sources.lookup(root, scope, {"assets/resource/fight/fight123.zip": pack_path.read_bytes()})
            record = {"assets": json.loads(json.dumps(assets))}
            body.write_bytes(picture("red", 4))
            changes = art_export.fighters(root, root, assets, record, {body.relative_to(root).as_posix()})
            hashes = json.loads(changes[part / "source.json"])["webpSha256"]
            with ZipFile(BytesIO(changes[pack_path])) as result:
                self.assertNotIn("2.webp", result.namelist())
                for i in ids:
                    blob = result.read(f"{i}.webp")
                    self.assertEqual(hashes[str(i)], sha256(blob).hexdigest())
                    self.assertNotEqual(blob, webps[i])
                with Image.open(BytesIO(result.read("1.webp"))) as frame:
                    self.assertEqual(frame.getpixel((0, 0))[-1], 255)
                    self.assertEqual(frame.getpixel((8, 4))[-1], 255)
                    self.assertEqual(frame.getpixel((7, 4))[-1], 0)
            fx.write_bytes(picture("blue", 2))
            with self.assertRaisesRegex(ValueError, "layers/fx/1.png"):
                art_export.fighters(root, root, assets, record, {fx.relative_to(root).as_posix()})
            body.write_bytes(picture("red", 20))
            with self.assertRaisesRegex(ValueError, "layers/body/0.png.*would clip"):
                art_export.fighters(root, root, assets, record, {body.relative_to(root).as_posix()})
            body.write_bytes(picture("red", 4))
            assets[scope[0]]["frames"][0]["offset"] = [-1, 0]
            with self.assertRaisesRegex(ValueError, "would clip"):
                art_export.fighters(root, root, assets, record, {body.relative_to(root).as_posix()})


class WorkingCopyTests(unittest.TestCase):
    """Two linked game worktrees, one SVN account and a throwaway file repository."""

    @classmethod
    def setUpClass(cls):
        if not (shutil.which("svn") and shutil.which("svnadmin")):
            # Discover just the portable executables. All repositories are fixtures.
            game = Path(__file__).resolve().parents[1]
            local = config(game, optional=True) if (game / ".git").exists() else None
            if local:
                path = str(Path(local.svn).parent) + os.pathsep + os.environ["PATH"]
                cls.enterClassContext(patch.dict(os.environ, PATH=path))
            if not (shutil.which("svn") and shutil.which("svnadmin")):
                raise unittest.SkipTest("optional SVN command-line tools")

    def setUp(self):
        scratch = Path(__file__).resolve().parents[1] / "tmp"
        scratch.mkdir(exist_ok=True)
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=scratch)))
        svn_repo = self.root / "art repository"
        seed = self.root / "seed"
        self.game = self.root / "game"
        self.other = self.root / "other"
        self.git("init", "-q", self.game)
        self.run_cli("svnadmin", "create", svn_repo)
        self.run_cli("svn", "checkout", "-q", svn_repo.as_uri(), seed)
        self.write(seed / "Metadata/shared-art.json", b'{"123":"456"}')
        icon = picture("green", 80, "WEBP", 0)
        for i in (37, 301):
            self.write(seed / f"Items/{i:03}/master.webp", icon)
            self.write(self.game / f"assets/resource/item/{i}.webp", icon)
        painting = picture("blue", 320, "WEBP", 6)
        self.write(seed / "Skills/301/master.webp", painting)
        self.write(seed / "Skills/301/registration.json", json.dumps({
            "skill": 301, "source": {"sheet": "^/Skills/paint/art.png"},
            "webpSha256": sha256(painting).hexdigest(),
        }).encode())
        self.write(self.game / "assets/resource/chess-magic-icons/301.webp", painting)
        self.write(seed / "Portraits/123/master.png", picture("red", 340))
        self.write(self.game / "assets/avatar-masters/123.png", picture("red", 340))
        self.write(self.game / "assets/resource/head/123.webp", picture("red", 256, "WEBP", 6))
        self.write(self.game / "assets/fighter-calibration/catalog.json", b'{"aliases":{"123":456}}')
        ids = (0, 1, 4, 5)
        webps = {i: picture((30, i, 80, 255), fmt="WEBP") for i in ids}
        source = {"webpSha256": {str(i): sha256(webps[i]).hexdigest() for i in ids}}
        for number in ("123", "456"):
            self.write(self.game / f"assets/resource/fight/fight{number}.zip", pack(ids, webps=webps))
            part = seed / f"Fighters/{number}/base"
            self.write(part / "source.json", json.dumps(source).encode())
            self.write(part / "runtime/sprites@2x", b"")
            for i in ids:
                self.write(part / f"frames/{i}.png", picture((30, i, 80, 255)))
        self.run_cli("svn", "add", "-q", seed / "Fighters", seed / "Portraits", seed / "Items", seed / "Skills",
                     seed / "Metadata")
        self.run_cli("svn", "propset", "svn:auto-props", "* = svn:needs-lock=*", seed / "Fighters")
        self.run_cli("svn", "propset", "svn:needs-lock", "yes", *seed.rglob("*.png"))
        self.run_cli("svn", "propset", "svn:needs-lock", "yes", seed / "Items/037/master.webp")
        self.run_cli("svn", "commit", "-q", "-m", "seed", seed)
        path = self.root / "config.json"
        path.write_text(json.dumps({"repository": svn_repo.as_uri(), "checkouts": "copies"}))
        self.git("-C", self.game, "add", "--", "assets")
        self.git("-C", self.game, "commit", "-q", "-m", "game seed")
        self.git("-C", self.game, "worktree", "add", "-q", "--detach", self.other)
        self.command(self.game, "setup", str(path))
        self.lib = config(self.game)

    @staticmethod
    def run_cli(*cmd):
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)

    def git(self, *args):
        self.run_cli("git", "-c", "user.name=Fixture", "-c", "user.email=test@example.invalid",
                     "-c", "commit.gpgsign=false", *args)

    @staticmethod
    def write(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def command(self, game, *args):
        with chdir(game), redirect_stdout(StringIO()) as output:
            art.main(args)
        return output.getvalue()

    def checkout(self, game, kind, head):
        copies = config(game).checkouts
        before = set(copies.glob("*"))
        self.command(game, "checkout", kind, head, "--owner", "test")
        folder, = set(copies.iterdir()) - before
        return folder

    def test_mapped_checkout_exports_only_game_ids_and_ignores_retired_svn_twins(self):
        catalog = self.game / art_catalog.CATALOG
        data = (b"id,portrait,portrait_source,dragon,fighter,fighter_source,dragon_fighter\n"
                b"002,b,Portraits/123,D002,c,Fighters/456,bank\n")
        self.write(catalog, data)
        self.write(self.game / "assets/fighter-calibration/catalog.json", b'{"aliases":{}}')
        originals = {}
        for source, target in (("avatar-masters/123.png", "avatar-masters/2.png"),
                               ("resource/head/123.webp", "resource/head/2.webp"),
                               ("resource/fight/fight456.zip", "resource/fight/fight002.zip")):
            path = self.game / "assets" / source
            originals[path] = path.read_bytes()
            self.write(self.game / "assets" / target, originals[path])
        self.git("-C", self.game, "add", "assets")
        self.git("-C", self.game, "commit", "-q", "-m", "align game IDs")
        historical = self.command(self.game, "inspect", "fighter", "123", "--game-ref", "HEAD~1")
        self.assertIn("Fighters/123", historical)
        self.assertIn("Fighters/456", historical)
        current = self.command(self.game, "inspect", "fighter", "002", "--frame", "0")
        self.assertIn("Fighters/456/base/frames/0.png", current)
        self.assertNotIn("Fighters/123", current)
        for kind, source, target, drawing in (
            ("fighter", "Fighters/456", "resource/fight/fight002.zip", "base/frames/0.png"),
            ("portrait", "Portraits/123", "resource/head/2.webp", "master.png"),
        ):
            folder = self.checkout(self.game, kind, "002")
            record = json.loads((folder / "Game/sources.json").read_bytes())
            self.assertEqual(list(record["assets"]), [source])
            self.assertEqual(record["assets"][source]["gameId"], 2)
            self.assertFalse((folder / "Art/Fighters/123").exists())
            output = self.game / "assets" / target
            before = output.read_bytes()
            self.assertEqual((folder / "Game/assets" / target).read_bytes(), before)
            (folder / "Art" / source / drawing).write_bytes(picture("blue", 340 if kind == "portrait" else 16))
            self.write(catalog, data.replace(b"002,", b"003,"))
            with self.assertRaisesRegex(ValueError, "no editable"):
                self.command(self.game, "export", folder.name)
            self.assertEqual(output.read_bytes(), before)
            self.write(catalog, data)
            self.command(self.game, "export", folder.name)
            self.command(self.game, "check", folder.name)
            self.assertNotEqual(output.read_bytes(), before)
            for original, raw in originals.items():
                self.assertEqual(original.read_bytes(), raw)
            self.command(self.game, "release", folder.name)
        self.assertFalse(self.lib.locks())

    def test_alias_competition_release_and_unrelated_commit(self):
        folder = self.checkout(self.game, "fighter", "123")
        self.assertFalse((folder / "Art/Portraits").exists())
        self.assertTrue((folder / "Art/Fighters/456/base/source.json").exists())
        self.assertIn(folder.name, self.command(self.other, "status"))
        with self.assertRaisesRegex(ValueError, "already locked"):
            self.checkout(self.other, "fighter", "456")
        with self.assertRaisesRegex(ValueError, "this game worktree"):
            self.command(self.other, "release", folder.name)
        self.assertIn("mirrored", self.command(self.other, "inspect", "fighter", "123"))
        portrait = self.checkout(self.other, "portrait", "123")
        master = portrait / "Art/Portraits/123/master.png"
        master.write_bytes(picture("blue", 340))
        with self.assertRaisesRegex(ValueError, "Stale exports"):
            self.command(self.other, "commit", portrait.name, "-m", "out of sync")
        self.command(self.other, "export", portrait.name)
        self.command(self.other, "commit", portrait.name, "-m", "another edit")
        self.assertEqual(self.lib.latest(), 2)
        self.assertIn("Art r1", self.command(self.game, "inspect", "portrait", "123"))
        behind = self.checkout(self.game, "portrait", "123")
        self.assertEqual((behind / "Art/Portraits/123/master.png").read_bytes(), picture("blue", 340))
        self.command(self.game, "export", behind.name)
        self.assertEqual((self.game / "assets/avatar-masters/123.png").read_bytes(), picture("blue", 340))
        self.command(self.game, "release", behind.name)
        self.assertIn("locks are current", self.command(self.game, "check", folder.name))
        draft = folder / "Art/Fighters/123/base/frames/0.png"
        draft.write_bytes(b"draft")
        self.command(self.game, "release", folder.name)
        self.assertEqual(draft.read_bytes(), b"draft")
        self.assertFalse(self.lib.locks())
        with self.assertRaisesRegex(ValueError, "lock"):
            self.command(self.game, "commit", folder.name, "-m", "stale")
        other = self.checkout(self.other, "fighter", "456")
        self.command(self.other, "release", other.name)

    def test_failed_partial_lock_rolls_back_only_new_tokens(self):
        first = self.root / "first"
        second = self.root / "second"
        scope = ["Fighters/123"]
        for root in (first, second):
            self.lib.checkout(root, scope, 1)
        target = "Fighters/123/base/source.json"
        self.lib.run("lock", target, "-m", "held", cwd=first)
        with self.assertRaisesRegex(ValueError, "lock"):
            self.lib.lock(second, scope, "concurrent checkout")
        self.assertEqual(sum(self.lib.locks().values()), 1)
        self.assertEqual(self.lib.release(second), 0)
        # A direct client using the very same account still lacks the first copy's token.
        (second / target).write_bytes(b"{}")
        with self.assertRaisesRegex(ValueError, "E195022|E160037"):
            self.lib.run("commit", "-m", "competing edit", target, cwd=second)
        self.assertEqual(self.lib.release(first), 1)

    def test_new_remote_path_in_locked_group_requires_a_fresh_review(self):
        folder = self.checkout(self.game, "fighter", "123")
        # SVN locks individual files. Another SVN client can still introduce a new path.
        other = self.root / "separate"
        self.lib.checkout(other, ["Fighters/123"], 1)
        self.write(other / "Fighters/123/extra.png", b"extra")
        self.lib.run("add", "Fighters/123/extra.png", cwd=other)
        self.lib.run("commit", "-m", "add elsewhere", cwd=other)
        with self.assertRaisesRegex(ValueError, "Newer SVN changes"):
            self.command(self.game, "check", folder.name)
        self.command(self.game, "release", folder.name)
        self.assertFalse(self.lib.locks())

    def test_settle_preserves_drafts_and_only_releases_the_settling_worktree(self):
        folder = self.checkout(self.other, "fighter", "123")
        second = self.checkout(self.game, "portrait", "123")
        self.command(self.other, "reference", "portrait", "123")
        draft = folder / "Art/Fighters/123/base/frames/0.png"
        draft.write_bytes(b"unfinished")
        added = draft.with_name("candidate.png")
        added.write_bytes(b"new drawing")
        note = folder / "recovery.txt"
        with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(self.other)):
            with self.assertRaisesRegex(ValueError, "settling worktree"):
                self.command(self.game, "settle")
            preview = self.command(self.other, "settle", "--dry-run")
            self.assertIn("Would release 12", preview)
            self.assertNotIn(second.name, preview)
            self.assertFalse(note.exists())
            self.assertEqual(sum(self.lib.locks().values()), 13)
            self.assertIn("Released 12", self.command(self.other, "settle"))
            saved = note.read_text(encoding="utf-8")
            self.assertIn("candidate.png", saved)
            self.assertIn("0.png", saved)
            self.assertIn("art checkout fighter 123", saved)
            self.assertIn("Released 0", self.command(self.other, "settle"))
            self.assertEqual(note.read_text(encoding="utf-8"), saved)
        self.assertEqual(self.lib.latest(), 1)
        self.assertEqual(draft.read_bytes(), b"unfinished")
        self.assertEqual(added.read_bytes(), b"new drawing")
        self.assertFalse((second / "recovery.txt").exists())
        self.assertIn("locks are current", self.command(self.game, "check", second.name))
        next_copy = self.checkout(self.game, "fighter", "456")
        self.assertEqual((next_copy / "Art/Fighters/123/base/frames/0.png").read_bytes(),
                         picture((30, 0, 80, 255)))
        with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(self.game)):
            self.assertIn("Released 13", self.command(self.game, "settle"))
        self.assertFalse(self.lib.locks())

    def test_settle_reports_broken_checkout_but_releases_other_owned_locks(self):
        folder = self.checkout(self.other, "portrait", "123")
        broken = folder.parent / "broken"
        (broken / "Art/.svn").mkdir(parents=True)
        self.write(broken / "Game/sources.json", b"not valid json")
        with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(self.other)):
            with self.assertRaisesRegex(ValueError, "broken"):
                self.command(self.other, "settle")
        self.assertTrue((folder / "recovery.txt").is_file())
        self.assertFalse((broken / "recovery.txt").exists())
        self.assertFalse(self.lib.locks())

    def test_settle_ignores_a_damaged_foreign_manifest_and_preserves_missing_files(self):
        folder = self.checkout(self.other, "fighter", "123")
        second = self.checkout(self.game, "portrait", "123")
        self.write(second / "Game/sources.json", b"{")
        path = folder / "Art/Fighters/123/base/frames/1.png"
        path.unlink()
        with patch.dict(os.environ, T3CODE_WORKTREE_PATH=str(self.other)):
            self.assertIn("Would release 12", self.command(self.other, "settle", "--dry-run"))
            self.assertIn("Released 12", self.command(self.other, "settle"))
        self.assertFalse(path.exists())
        self.assertIn("1.png", (folder / "recovery.txt").read_text(encoding="utf-8"))
        self.assertEqual(sum(self.lib.locks().values()), 1)
        self.assertEqual(self.lib.release(second / "Art"), 1)

    def test_settle_recovers_an_interrupted_working_copy(self):
        folder = self.checkout(self.game, "portrait", "123")
        root = folder / "Art"
        draft = root / "Portraits/123/master.png"
        draft.write_bytes(b"preserve draft")
        with sqlite3.connect(root / ".svn/wc.db") as db:
            db.execute("INSERT INTO WC_LOCK SELECT id, '', -1 FROM WCROOT")
        db.close()
        with patch.dict(os.environ, T3CODE_WORKTREE_PATH=str(self.game)):
            self.assertIn("Released 1", self.command(self.game, "settle"))
        self.assertEqual(draft.read_bytes(), b"preserve draft")
        self.assertTrue((folder / "recovery.txt").exists())
        self.assertFalse(self.lib.locks())

    def test_failed_checkout_leaves_no_folder_or_locks(self):
        with patch.object(type(self.lib), "changes", side_effect=ValueError("lost race")):
            with self.assertRaisesRegex(ValueError, "lost race"):
                self.checkout(self.other, "fighter", "123")
        self.assertFalse(list(config(self.other).checkouts.iterdir()))
        self.assertFalse(self.lib.locks())

    def test_concurrent_checkout_and_settlement_without_the_tools_on_the_branch(self):
        def attempt(game):
            env = dict(os.environ, PYTHONPATH=str(Path(__file__).resolve().parents[1]))
            return game, subprocess.run(
                [sys.executable, "-c", "from tools.art.art import main; main(['checkout', 'fighter', '123'])"],
                cwd=game, env=env, capture_output=True,
            )

        with ThreadPoolExecutor(max_workers=2) as pool:
            attempts = list(pool.map(attempt, [self.game, self.other]))
        winners = [game for game, p in attempts if p.returncode == 0]
        self.assertEqual(len(winners), 1, [(p.stderr, p.stdout) for _, p in attempts])
        winner, = winners
        loser = self.other if winner == self.game else self.game
        self.assertFalse(list(config(loser).checkouts.glob("*")))
        self.assertEqual(sum(self.lib.locks().values()), 12)
        self.checkout(loser, "portrait", "123")
        hook = sources.git(winner, "rev-parse", "--git-path", "kys-art-settle.pyz")
        self.assertFalse((winner / "tools").exists())
        result = subprocess.run([sys.executable, "-I", hook], cwd=winner, check=True,
                                env=dict(os.environ, T3CODE_WORKTREE_PATH=str(winner)), capture_output=True)
        self.assertIn(b"Released 12", result.stdout)
        self.assertEqual(sum(self.lib.locks().values()), 1)

    def test_full_size_portrait_is_the_source_for_both_exports(self):
        folder = self.checkout(self.game, "portrait", "123")
        root = folder / "Art"
        original = root / "Portraits/123/reference.png"
        image = Image.linear_gradient("L").convert("RGBA").resize((1024, 1024))
        image.save(original)
        self.lib.run("add", "Portraits/123/reference.png", cwd=root)
        self.command(self.game, "export", folder.name)
        master = self.game / "assets/avatar-masters/123.png"
        webp = self.game / "assets/resource/head/123.webp"
        with Image.open(master) as exported:
            self.assertEqual(exported.tobytes(), image.resize((340, 340), Image.Resampling.LANCZOS).tobytes())
        self.assertEqual(master.read_bytes(), (root / "Portraits/123/master.png").read_bytes())
        expected = BytesIO()
        image.resize((256, 256), Image.Resampling.LANCZOS).save(expected, "WEBP", quality=80, method=4)
        self.assertEqual(webp.read_bytes(), expected.getvalue())
        webp.write_bytes(b"unrelated local edit")
        with self.assertRaisesRegex(ValueError, "Stale exports"):
            self.command(self.game, "commit", folder.name, "-m", "outdated WebP")
        with self.assertRaisesRegex(ValueError, "Preserve local changes"):
            self.command(self.game, "export", folder.name)
        self.assertEqual(webp.read_bytes(), b"unrelated local edit")
        webp.write_bytes(expected.getvalue())
        self.command(self.game, "commit", folder.name, "-m", "full-size portrait")
        other = self.checkout(self.other, "portrait", "123")
        source = other / "Art/Portraits/123/reference.png"
        before = source.read_bytes()
        source.write_bytes(picture("purple", 1024))
        self.command(self.other, "export", other.name)
        source.write_bytes(before)
        self.command(self.other, "export", other.name)
        self.assertIn("0 changes.", self.command(self.other, "check", other.name))
        self.assertEqual((self.other / "assets/resource/head/123.webp").read_bytes(), expected.getvalue())
        (other / "Art/Portraits/123/master.png").write_bytes(picture("yellow", 340))
        with self.assertRaisesRegex(ValueError, "full-size painting"):
            self.command(self.other, "export", other.name)
        (self.other / "assets/avatar-masters/123.png").unlink()
        with self.assertRaisesRegex(ValueError, "Missing game portrait"):
            self.command(self.other, "check", other.name)

    def test_item_batch_locks_and_checks_the_exact_set_before_writing(self):
        with self.assertRaisesRegex(ValueError, "once"):
            self.command(self.game, "checkout", "item", "37", "--also", "037")
        with self.assertRaisesRegex(ValueError, "item and skill icons only"):
            self.command(self.game, "checkout", "portrait", "123", "--also", "037")
        self.command(self.game, "checkout", "item", "301", "--also", "037")
        folder, = self.lib.checkouts.iterdir()
        self.assertEqual(sum(self.lib.locks().values()), 2)
        first = folder / "Art/Items/301/master.webp"
        second = folder / "Art/Items/037/master.webp"
        export = self.game / "assets/resource/item/301.webp"
        before = export.read_bytes()
        first.write_bytes(picture("red", 320, "WEBP"))
        second.write_bytes(picture("blue"))
        with self.assertRaisesRegex(ValueError, "Invalid WebP"):
            self.command(self.game, "export", folder.name)
        self.assertEqual(export.read_bytes(), before)
        second.write_bytes(picture("blue", 320, "WEBP"))
        self.command(self.game, "export", folder.name)
        self.assertEqual(export.read_bytes(), first.read_bytes())
        self.assertEqual((export.parent / "37.webp").read_bytes(), second.read_bytes())
        self.command(self.game, "check", folder.name)
        self.command(self.game, "commit", folder.name, "-m", "update inventory")
        self.assertFalse(self.lib.locks())

    def test_skill_edit_keeps_item_with_same_number_independent_and_checks_registration(self):
        self.assertIn("^/Skills/paint/art.png", self.command(self.game, "inspect", "skill", "301"))
        folder = self.checkout(self.game, "skill", "301")
        owner = folder / "Art/Skills/301"
        record = json.loads((folder / "Game/sources.json").read_bytes())["assets"]["Skills/301"]
        self.assertEqual(record["registration"], "Skills/301/registration.json")
        self.assertEqual(record["sheet"], "^/Skills/paint/art.png")
        other = self.checkout(self.other, "item", "301")
        self.assertEqual(sum(self.lib.locks().values()), 3)
        self.command(self.other, "release", other.name)
        game_icon = self.game / "assets/resource/chess-magic-icons/301.webp"
        game_item = self.game / "assets/resource/item/301.webp"
        before = game_item.read_bytes()
        replacement = picture("red", 320, "WEBP", 6)
        (owner / "master.webp").write_bytes(replacement)
        with self.assertRaisesRegex(ValueError, "webpSha256"):
            self.command(self.game, "export", folder.name)
        self.assertNotEqual(game_icon.read_bytes(), replacement)
        registration = owner / "registration.json"
        data = json.loads(registration.read_bytes())
        data["webpSha256"] = sha256(replacement).hexdigest()
        registration.write_text(json.dumps(data), encoding="utf8")
        self.command(self.game, "export", folder.name)
        self.assertEqual(game_icon.read_bytes(), replacement)
        self.assertEqual(game_item.read_bytes(), before)
        self.command(self.game, "check", folder.name)
        self.command(self.game, "commit", folder.name, "-m", "repaint technique")
        self.assertFalse(self.lib.locks())
        self.assertEqual(self.lib.run("cat", self.lib.url + "/Skills/301/master.webp"), replacement)

    def test_item_export_preserves_webp_bytes_and_locks_only_that_icon(self):
        self.assertIn("Items/037/master.webp", self.command(self.game, "inspect", "item", "37"))
        folder = self.checkout(self.game, "item", "037")
        self.assertEqual(sum(self.lib.locks().values()), 1)
        with self.assertRaisesRegex(ValueError, "already locked"):
            self.checkout(self.other, "item", "37")
        icon = folder / "Art/Items/037/master.webp"
        path = self.game / "assets/resource/item/37.webp"
        before = path.read_bytes()
        icon.write_bytes(picture("red", 80))
        with self.assertRaisesRegex(ValueError, "Invalid WebP"):
            self.command(self.game, "export", folder.name)
        self.assertEqual(path.read_bytes(), before)
        replacement = picture("red", 80, "WEBP", 0)
        icon.write_bytes(replacement)
        with self.assertRaisesRegex(ValueError, "Stale exports"):
            self.command(self.game, "check", folder.name)
        self.command(self.game, "export", folder.name)
        self.assertEqual(path.read_bytes(), replacement)
        self.command(self.game, "commit", folder.name, "-m", "redraw item")
        self.assertFalse(self.lib.locks())
        self.assertEqual(self.lib.run("cat", self.lib.url + "/Items/037/master.webp"), replacement)
        self.assertIn("Art r1", self.command(self.other, "inspect", "item", "37"))
        draft = self.checkout(self.other, "item", "37")
        self.command(self.other, "export", draft.name)
        self.assertEqual((self.other / "assets/resource/item/37.webp").read_bytes(), replacement)
        self.assertIn("0 changes.", self.command(self.other, "check", draft.name))
        self.command(self.other, "release", draft.name)

    def test_portrait_uses_original_png_even_after_a_preview_on_an_older_branch(self):
        game_webp = self.game / "assets/resource/head/123.webp"
        expected = game_webp.read_bytes()
        old = picture("red", 256, "WEBP", 0)
        self.assertNotEqual(old, expected)
        game_webp.write_bytes(old)
        self.git("-C", self.game, "commit", "-qam", "older portrait encoding")
        self.assertIn("Game WebP differs", self.command(self.game, "inspect", "portrait", "123"))
        folder = self.checkout(self.game, "portrait", "123")
        with self.assertRaisesRegex(ValueError, "Stale exports"):
            self.command(self.game, "check", folder.name)
        self.command(self.game, "export", folder.name)
        self.assertEqual(game_webp.read_bytes(), expected)
        master = folder / "Art/Portraits/123/master.png"
        before = master.read_bytes()
        master.write_bytes(picture("green", 340))
        self.command(self.game, "export", folder.name)
        self.assertEqual(game_webp.read_bytes(), picture("green", 256, "WEBP", 6))
        master.write_bytes(before)
        self.command(self.game, "export", folder.name)
        self.assertEqual(game_webp.read_bytes(), expected)
        self.assertIn("0 changes.", self.command(self.game, "check", folder.name))

    def test_undo_aliased_export_restores_both_raw_sources_and_zips(self):
        folder = self.checkout(self.game, "fighter", "456")
        drawing = folder / "Art/Fighters/456/base/frames/0.png"
        original = drawing.read_bytes()
        drawing.write_bytes(picture("orange"))
        self.command(self.game, "export", folder.name)
        drawing.write_bytes(original)
        self.command(self.game, "export", folder.name)
        self.assertIn("0 changes.", self.command(self.game, "check", folder.name))
        self.assertEqual((folder / "Art/Fighters/123/base/frames/0.png").read_bytes(), original)
        for head in (123, 456):
            name = f"assets/resource/fight/fight{head}.zip"
            self.assertEqual((self.game / name).read_bytes(), (folder / "Game" / name).read_bytes())

    def test_revert_original_after_interrupted_first_alias_copy(self):
        folder = self.checkout(self.game, "fighter", "456")
        root = folder / "Art"
        name = "Fighters/456/base/frames/0.png"
        twin = root / "Fighters/123/base/frames/0.png"
        original = (root / name).read_bytes()
        (root / name).write_bytes(picture("orange"))
        real_write = art.write_file

        def interrupt_after_twin(path, data):
            real_write(path, data)
            if path == twin:
                raise OSError("after twin")

        with patch.object(art, "write_file", side_effect=interrupt_after_twin), self.assertRaisesRegex(
            OSError, "after twin"
        ):
            self.command(self.game, "export", folder.name)
        self.assertEqual(twin.read_bytes(), picture("orange"))
        self.lib.run("revert", name, cwd=root)
        self.command(self.game, "export", folder.name)
        self.assertEqual(twin.read_bytes(), original)
        self.assertEqual((root / name).read_bytes(), original)
        self.assertIn("0 changes.", self.command(self.game, "check", folder.name))
        self.assertEqual(sources.git(self.game, "status", "--porcelain"), "")

    def test_interrupted_export_accepts_its_own_files_only(self):
        folder = self.checkout(self.game, "fighter", "456")
        drawing = folder / "Art/Fighters/456/base/frames/0.png"
        drawing.write_bytes(picture("orange"))
        real_write = art.write_file

        def fail_before_drawing(path, data):
            if path.suffix == ".png":
                raise OSError("before first copy")
            real_write(path, data)

        def fail_after_pack(path, data):
            real_write(path, data)
            if path.suffix == ".zip":
                raise OSError("after first pack")

        for step in (fail_before_drawing, fail_after_pack):
            with patch.object(art, "write_file", side_effect=step), self.assertRaises(OSError):
                self.command(self.game, "export", folder.name)
        drawing.write_bytes(picture("blue"))
        self.command(self.game, "export", folder.name)
        self.command(self.game, "check", folder.name)
        self.assertNotIn("writing", json.loads((folder / "Game/sources.json").read_bytes()))
        archive = self.game / "assets/resource/fight/fight456.zip"
        with ZipFile(archive, "a") as z:
            z.writestr("unrelated", b"manual edit")
        drawing.write_bytes(picture("green"))
        with self.assertRaisesRegex(ValueError, "Preserve local changes"):
            self.command(self.game, "export", folder.name)
        with ZipFile(archive) as z:
            self.assertEqual(z.read("unrelated"), b"manual edit")

    def test_undo_single_edit_with_and_without_playback(self):
        seed = self.root / "seed"
        (seed / "Metadata/shared-art.json").write_bytes(b"{}")
        base = seed / "Fighters/123/base"
        hashes = json.loads((base / "source.json").read_bytes())["webpSha256"]
        playback = {f"{i}.webp": {"png": f"frames/{i}.png", "sha256": h} for i, h in hashes.items()}
        (base / "playback.json").write_text(json.dumps(playback))
        self.lib.run("add", "Fighters/123/base/playback.json", cwd=seed)
        self.lib.run("commit", "-m", "independent fighters", cwd=seed)
        (self.game / "assets/fighter-calibration/catalog.json").write_bytes(b"{}")
        self.git("-C", self.game, "commit", "-qam", "independent fighters")
        for head in ("123", "456"):
            folder = self.checkout(self.game, "fighter", head)
            root = folder / "Art"
            name = f"Fighters/{head}/base/frames/0.png"
            (root / name).write_bytes(picture("red"))
            self.command(self.game, "export", folder.name)
            self.lib.run("revert", name, cwd=root)
            self.command(self.game, "export", folder.name)
            self.assertIn("0 changes.", self.command(self.game, "check", folder.name))
            if head == "123":
                # Only the playback hash is left from the preview.
                mapping = root / "Fighters/123/base/playback.json"
                before = mapping.read_bytes()
                (root / name).write_bytes(picture("blue"))
                self.command(self.game, "export", folder.name)
                self.lib.run("revert", name, "Fighters/123/base/source.json", cwd=root)
                self.git("-C", self.game, "restore", "--", "assets/resource/fight/fight123.zip")
                self.assertNotEqual(mapping.read_bytes(), before)
                with self.assertRaisesRegex(ValueError, "Stale exports"):
                    self.command(self.game, "check", folder.name)
                self.command(self.game, "export", folder.name)
                self.assertEqual(mapping.read_bytes(), before)
                self.assertIn("0 changes.", self.command(self.game, "check", folder.name))
            self.command(self.game, "release", folder.name)

    def test_stale_coverage_allows_preview_but_blocks_publication(self):
        import numpy as np

        path = self.game / "assets/resource/fight/fight456.zip"
        mask = self.game / "assets/fighter-calibration/coverage/fight456.npz"
        mask.parent.mkdir()

        def calibrate():
            with ZipFile(path) as pack:
                crc = pack.getinfo("0.webp").CRC
            frames = np.array([[0, 0, 0, 0, crc]], dtype=np.uint32)
            np.savez(mask, frames=frames, **{"0": np.ones((16, 16), dtype=np.uint8)})

        calibrate()
        folder = self.checkout(self.game, "fighter", "456")
        (folder / "Art/Fighters/456/base/frames/0.png").write_bytes(picture("red"))
        self.assertIn("Review coverage", self.command(self.game, "export", folder.name))
        for op in (["check", folder.name], ["commit", folder.name, "-m", "stale"]):
            with self.assertRaisesRegex(ValueError, "Stale fighter silhouette at fight456.zip:0"):
                self.command(self.game, *op)
        self.assertEqual(self.lib.latest(), 1)
        calibrate()
        self.command(self.game, "check", folder.name)
        with patch.object(art, "discard", side_effect=PermissionError("viewer open")):
            output = self.command(self.game, "commit", folder.name, "-m", "reviewed")
        self.assertIn("SVN commit succeeded", output)
        self.assertEqual(self.lib.latest(), 2)
        self.assertFalse(self.lib.locks())

    def test_repeated_exports_and_alias_drift(self):
        folder = self.checkout(self.game, "fighter", "456")
        first = folder / "Art/Fighters/456/base/frames/0.png"
        twin = folder / "Art/Fighters/123/base/frames/0.png"
        first.write_bytes(picture("green"))
        twin.write_bytes(picture("red"))
        with self.assertRaisesRegex(ValueError, "Conflicting shared"):
            self.command(self.game, "export", folder.name)
        for color in ("red", "blue"):
            first.write_bytes(picture(color))
            self.command(self.game, "export", folder.name)
            self.assertEqual(twin.read_bytes(), first.read_bytes())
            self.command(self.game, "check", folder.name)
        catalog = self.game / "assets/fighter-calibration/catalog.json"
        catalog.write_bytes(b'{"aliases":{}}')
        with self.assertRaisesRegex(ValueError, "aliases differ"):
            self.command(self.game, "commit", folder.name, "-m", "wrong group")
        self.assertEqual(self.lib.latest(), 1)

    def test_unicode_comments_and_directory_changes(self):
        msg = "重繪老孫姿勢"
        self.command(self.game, "checkout", "fighter", "123", "--owner", msg)
        folder, = self.lib.checkouts.iterdir()
        self.assertIn(msg, self.command(self.game, "status"))
        art = folder / "Art"
        note = folder / "Game/notes.txt"
        note.write_text("keep this")
        self.lib.run("propset", "art:test", "yes", "Fighters/123", cwd=art)
        self.lib.run("rm", "Fighters/123/base/runtime", cwd=art)
        self.command(self.game, "commit", folder.name, "-m", msg)
        self.assertIn(msg, self.lib.run("log", "--xml", self.lib.url).decode())
        self.assertFalse(self.lib.locks())
        self.assertEqual(note.read_text(), "keep this")

    def test_settle_leaves_standalone_svn_checkouts_alone(self):
        native = self.lib.checkouts / "manual/Art"
        native.parent.mkdir(parents=True)
        self.lib.run("checkout", self.lib.url + "/Portraits/123", native)
        self.lib.run("lock", "master.png", "-m", "manual", cwd=native)
        with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(self.other)):
            self.assertIn("Released 0", self.command(self.other, "settle"))
        self.assertEqual(sum(self.lib.locks().values()), 1)
        self.lib.run("unlock", "master.png", cwd=native)

    def test_commit_releases_unchanged_files_and_locks_new_art_next_time(self):
        folder = self.checkout(self.game, "fighter", "456")
        root = folder / "Art"
        filename = "Fighters/456/base/frames/0.png"
        (root / filename).write_bytes(picture("red"))
        self.write(root / "Fighters/456/sheets/new.png", b"new")
        self.lib.run("add", "Fighters/456/sheets", cwd=root)
        self.assertEqual(self.lib.run("propget", "svn:needs-lock", "Fighters/456/sheets/new.png",
                                      cwd=root).strip(), b"*")
        with self.assertRaisesRegex(ValueError, "Stale exports"):
            self.command(self.game, "commit", folder.name, "-m", "forgot to export")
        self.command(self.game, "export", folder.name)
        self.command(self.game, "check", folder.name)
        self.command(self.game, "commit", folder.name, "-m", "change one pose")
        self.assertFalse(self.lib.locks())
        self.assertFalse(root.exists())
        self.assertEqual(self.lib.run("cat", f"{self.lib.url}/{filename}"), picture("red"))
        self.assertEqual(self.lib.run("cat", f"{self.lib.url}/{filename}@1"), picture((30, 0, 80, 255)))
        second = self.checkout(self.other, "fighter", "123")
        self.assertEqual(sum(self.lib.locks().values()), 13)
        self.assertIn("Art r1", self.command(self.other, "inspect", "fighter", "123"))
        self.command(self.other, "export", second.name)
        for head in (123, 456):
            name = f"assets/resource/fight/fight{head}.zip"
            with ZipFile(self.other / name) as latest, ZipFile(second / "Game" / name) as old:
                self.assertEqual(latest.read("0.webp"), picture("red", fmt="WEBP"))
                for member in set(old.namelist()) - {"0.webp"}:
                    self.assertEqual(latest.read(member), old.read(member))
        self.command(self.other, "release", second.name)

    def test_review_blocks_untracked_and_out_of_scope_changes(self):
        folder = self.checkout(self.game, "fighter", "456")
        root = folder / "Art"
        self.write(root / "Fighters/123/new.png", b"untracked")
        with self.assertRaisesRegex(ValueError, r"(?s)unversioned.*add --parents.*new.png"):
            self.command(self.game, "commit", folder.name, "-m", "missing add")
        self.lib.run("add", "Fighters/123/new.png", cwd=root)
        self.write(root / "stray", b"outside")
        self.lib.run("add", "stray", cwd=root)
        with self.assertRaisesRegex(ValueError, "outside"):
            self.command(self.game, "commit", folder.name, "-m", "out of scope")
        self.assertEqual(self.lib.latest(), 1)
        self.command(self.game, "release", folder.name)

    def test_dead_pose_export_alias_sync_and_revert(self):
        dead_png = picture((80, 120, 40, 255), size=24)
        dead_webp = picture((80, 120, 40, 255), size=24, fmt="WEBP", method=6)
        right_webp = picture("orange", size=24, fmt="WEBP", method=6)
        poses = {"dead.webp": dead_webp, "dead-right.webp": right_webp}
        dead_source = {"priority": 10, "webpSha256": {
            Path(name).stem: sha256(data).hexdigest() for name, data in poses.items()
        }}
        seed = self.root / "seed"
        for number in ("123", "456"):
            part = seed / f"Fighters/{number}/dead"
            self.write(part / "dead.png", dead_png)
            self.write(part / "native.png", picture((80, 120, 40, 255), size=48))
            self.write(part / "dead-right.png", picture("orange", size=24))
            self.write(part / "native-right.png", picture("orange", size=48))
            self.write(part / "source.json", json.dumps(dead_source).encode())
            self.lib.run("add", f"Fighters/{number}/dead", cwd=seed)
            zip_path = self.game / f"assets/resource/fight/fight{number}.zip"
            zip_path.write_bytes(art_export.repack(zip_path.read_bytes(), poses))
        self.lib.run("commit", "-m", "add dead poses", cwd=seed)
        self.git("-C", self.game, "commit", "-qam", "add dead poses")

        inspect_out = self.command(self.game, "inspect", "fighter", "456")
        self.assertIn("dead dead", inspect_out)
        self.assertIn("dead-right dead", inspect_out)
        self.assertNotIn("differs", inspect_out)

        folder = self.checkout(self.game, "fighter", "456")
        self.assertEqual((folder / "Game/fight456/dead-right.webp").read_bytes(), right_webp)
        root = folder / "Art"
        body = root / "Fighters/456/dead/dead.png"
        native = root / "Fighters/456/dead/native.png"
        twin = root / "Fighters/123/dead/dead.png"
        native.write_bytes(picture("purple", size=48))
        with self.assertRaisesRegex(ValueError, "Update the packed dead pose"):
            self.command(self.game, "export", folder.name)
        updated_png = picture("purple", size=24)
        body.write_bytes(updated_png)
        self.command(self.game, "export", folder.name)
        self.assertEqual(twin.read_bytes(), updated_png)
        self.assertEqual((root / "Fighters/123/dead/native.png").read_bytes(), native.read_bytes())
        expected_webp = picture("purple", size=24, fmt="WEBP", method=6)
        for head in ("123", "456"):
            with ZipFile(self.game / f"assets/resource/fight/fight{head}.zip") as z:
                self.assertEqual(z.read("dead.webp"), expected_webp)
                self.assertEqual(z.read("dead-right.webp"), right_webp)
        (body.parent / "native-right.png").write_bytes(picture("blue", size=48))
        with self.assertRaisesRegex(ValueError, "Update the packed dead-right pose"):
            self.command(self.game, "export", folder.name)
        (body.parent / "dead-right.png").write_bytes(picture("blue", size=24))
        self.command(self.game, "export", folder.name)
        for head in ("123", "456"):
            with ZipFile(self.game / f"assets/resource/fight/fight{head}.zip") as z:
                self.assertEqual(z.read("dead.webp"), expected_webp)
                self.assertEqual(z.read("dead-right.webp"), picture("blue", size=24, fmt="WEBP", method=6))
        self.command(self.game, "check", folder.name)
        self.command(self.game, "commit", folder.name, "-m", "recolor dead pose")
        self.assertFalse(self.lib.locks())
        self.git("-C", self.game, "commit", "-qam", "recolor dead pose")
        self.assertIn("Art r3", self.command(self.game, "inspect", "fighter", "123"))

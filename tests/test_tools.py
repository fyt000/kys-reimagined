"""Exercise the public developer commands without project data or authoring inputs."""

import csv
import hashlib
import io
import json
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
import zipfile
import zlib
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

from tools import cli

ROOT = Path(__file__).resolve().parents[1]


class FileFixture(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / "tmp"
        scratch.mkdir(exist_ok=True)
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory(dir=scratch)))

    def write(self, name, text):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    @staticmethod
    def fighter_pack(pivot=4, changed=None, contact=False, moves="0,1\n2,1\n", slots=(0, 1, 4, 5)):
        from PIL import Image

        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as archive:
            archive.writestr("sprites@2x", b"")
            archive.writestr("mirror-x", b"")
            archive.writestr("fightframe.txt", moves)
            archive.writestr("index.txt", "".join(f"{i}: {pivot if i == 4 else 4}, 13\n" for i in slots))
            if contact:
                archive.writestr("melee-contact.txt", "2,0\n")
            for i in slots:
                frame = Image.new("RGBA", (24, 32))
                x = 5 if changed == i else 4
                frame.paste((70, 90, 10, 255), (x, 6, x + 8, 26))
                frame.putpixel((21, 12), (255, 255, 255, 255))
                image = io.BytesIO()
                frame.save(image, "WEBP", lossless=True)
                archive.writestr(f"{i}.webp", image.getvalue())
        return data.getvalue()


class ToolTests(FileFixture):
    def test_swarm_crowd_uses_the_authored_idle_strip_and_its_own_contact(self):
        from tools.art.pack_swarm import pack_crowd

        path = self.folder / "fight702.zip"
        target = self.folder / "swarm.zip"
        # Strip 1 occupies 0..7, including a virtual mirrored half.
        frames = (0, 1, 2, 3, 8, 9, 10, 11, 12, 13)
        with zipfile.ZipFile(path, "w") as pack:
            pack.writestr("sprites@2x", b"")
            pack.writestr("mirror-x", b"")
            pack.writestr("fightframe.txt", "1,2\n4,3\n")
            pack.writestr("idle-style.txt", "4\n")
            pack.writestr("melee-contact.txt", "1,1\n4,2\n")
            pack.writestr("index.txt", "".join(f"{i}: {i}, 18\n" for i in frames))
            pack.writestr("fighter-pose.txt", "1\n" + "".join(f"pose{i}\n" for i in frames))
            for i in frames:
                pack.writestr(f"{i}.webp", bytes([i]))
        pack_crowd(self.folder, self.folder, target)
        with zipfile.ZipFile(target) as pack:
            self.assertEqual(pack.read("cast.txt"), b"702 0 2 1 -1 -1\n")
            self.assertEqual([pack.read(f"{i}.webp")[0] for i in range(4)], [8, 10, 11, 13])
            self.assertEqual(pack.read("index.txt"), b"0: 8, 18\n1: 10, 18\n2: 11, 18\n3: 13, 18\n")
            self.assertEqual(pack.read("fighter-pose.txt"), b"1\npose8\npose10\npose11\npose13\n")

    def test_swarm_effect_materials_are_ordered_transparent_and_complete(self):
        from PIL import Image
        from tools.art.pack_swarm_effects import pack

        fields, drops, target = (self.folder / name for name in ("zones.png", "loot.png", "effects.zip"))
        for path, side in ((fields, 2), (drops, 3)):
            sheet = Image.new("RGBA", (side * 48, side * 48))
            for i in range(side * side):
                x, y = (i % side) * 48 + 12, (i // side) * 48 + 12
                sheet.paste((72, 180, 235, 127 + 10*i), (x, y, x + 24, y + 24))
            sheet.save(path)
        pack(fields, drops, target)
        original = target.read_bytes()
        with zipfile.ZipFile(target) as archive:
            sizes = (256, 256, 192, 192, 40, 40, 40, 72, 72, 72, 88, 224, 256)
            self.assertEqual(archive.namelist(), [f"{i}.webp" for i in range(len(sizes))])
            for i, size in enumerate(sizes):
                with Image.open(io.BytesIO(archive.read(f"{i}.webp"))) as sprite:
                    self.assertEqual(sprite.size, (size, size))
                    low, high = sprite.getchannel("A").getextrema()
                    self.assertEqual(low, 0)
                    self.assertGreater(high, 100)
        pack(fields, drops, target)
        self.assertEqual(original, target.read_bytes())
        for bad, error in ((Image.new("RGB", (96, 96)), "transparent background"),
                           (Image.new("RGBA", (96, 96)), "empty cell"),
                           (Image.new("RGBA", (95, 96)), "square sprites")):
            bad.save(fields)
            with self.assertRaisesRegex(ValueError, error):
                pack(fields, drops, target)
            self.assertEqual(original, target.read_bytes())

    def test_swarm_subscene_connectivity_pivots_and_weather_coverage(self):
        from PIL import Image
        from tools.art.pack_swarm_world import PORTS, PROPS, pack

        scene = "scene-original-ids/smp"
        entries = [dict(id=i, scale=4, kind="hd", image="prop.png", x=-2, y=3, ports=ports)
                   for i, ports in [*((sid, None) for sid in PROPS), *PORTS]]
        self.write(f"{scene}/index.json", json.dumps({"sprites": entries}))
        Image.new("RGBA", (8, 8), "white").save(self.folder / scene / "prop.png")
        for n, grid in ((757, 4), (752, 4), (179, 4), (571, 8)):
            sheet = Image.new("RGBA", (grid * 4, grid * 4))
            for i in range(grid * grid):
                x, y = (i % grid) * 4, (i // grid) * 4
                sheet.paste((255, 255, 255, 32 + i), (x, y, x + 4, y + 4))
            sheet.save(self.write(f"village-dragon/smp/variants/{n}.png", ""))
        metadata = {"rims": list(range(47)), "lotusPivot": [9, 14]}
        self.write("biomes/biome.json", json.dumps(metadata))
        Image.new("RGBA", (32, 24), "red").save(self.folder / "biomes/rims.png")
        Image.new("RGBA", (28, 28), "white").save(self.folder / "biomes/lotus.png")
        for name in ("mist", "puddles", "glints"):
            Image.new("L", (4, 4), 97).save(self.folder / f"biomes/{name}.png")
        target = self.folder / "world.zip"
        pack(self.folder, target)
        with zipfile.ZipFile(target) as archive:
            pivots = archive.read("index.txt").decode().splitlines()
            self.assertEqual(len(pivots), 226)
            self.assertEqual(pivots[0], "0: -4, 22")
            self.assertEqual(pivots[28], "28: -4, 8")
            self.assertEqual(pivots[40], "40: 28, 146")
            self.assertEqual(pivots[47], "47: 28, 146")
            self.assertEqual(pivots[48], "48: 36, 34")
            self.assertEqual(pivots[110], "110: 18, 44")
            self.assertEqual(list(map(int, archive.read("rims.txt").split())), list(range(1, 47)))
            def alpha(i):
                with Image.open(io.BytesIO(archive.read(f"{i}.webp"))) as tile:
                    return tile.getpixel((0, 0))[3]

            self.assertEqual([alpha(i) for i in range(40, 48)], [32, 33, 34, 35, 32, 36, 40, 44])
            self.assertEqual([alpha(i) for i in range(223, 226)], [97] * 3)
        entries[-1]["ports"] ^= 1
        self.write(f"{scene}/index.json", json.dumps({"sprites": entries}))
        with self.assertRaisesRegex(ValueError, "Unexpected Dragon scene record"):
            pack(self.folder, target)

    def test_fighter_ownership_distinguishes_archived_heads_and_placeholder_roles(self):
        import sqlite3
        from tools.art.audit_chess_fight_frames import fighter_ownership

        roles = {1: {"頭像ID": 1, "戰鬥圖ID": 3, "名稱": "甲"}, 2: {"頭像ID": 1, "戰鬥圖ID": 4, "名稱": "無用"},
                 5: {"頭像ID": 1, "戰鬥圖ID": 3, "名稱": "無用"}}
        self.write("fight/fight003.zip", "")
        self.write("fight/fight004.zip", "")
        self.write("fight/fight006.zip", "")
        sprites = self.folder / "legacy.zip"
        with zipfile.ZipFile(sprites, "w") as archive:
            for head in (1, 3, 4, 5):
                archive.writestr(f"resource/fight/fight{head:03}.zip", b"")
            archive.writestr("resource/head/2.webp", b"")
        rpg = self.folder / "0.zip"
        chess = self.folder / "game.db"
        db = sqlite3.connect(":memory:")
        try:
            db.execute("CREATE TABLE role (编号, 头像, 生命成长, 无用, 名字)")
            db.execute("INSERT INTO role VALUES(77, 1, 20, 0, '乙')")
            with zipfile.ZipFile(rpg, "w") as archive:
                archive.writestr("1.db", db.serialize())
            db.execute("DROP TABLE role")
            db.execute("CREATE TABLE role (编号, 头像, 名字)")
            db.execute("INSERT INTO role VALUES(5, 3, '丙')")
            chess.write_bytes(db.serialize())
        finally:
            db.close()
        result = fighter_ownership(self.folder / "fight", roles, sprites, [rpg, chess])
        self.assertEqual(result["pack_count"], 3)
        self.assertEqual(result["placeholder_only"], {"4": [2]})
        self.assertEqual(result["unassigned"], [6])
        self.assertEqual(result["missing"], [])
        self.assertEqual(result["legacy"], {"head_ids": [1, 3, 4, 5], "same_number_as_current": [3, 4]})
        self.assertEqual(result["no_historical_owner"], [4, 5])
        self.assertEqual(result["history"][0]["former_owners"], [{"head_id": 1, "role_id": 77, "name": "乙"}])
        self.assertEqual(result["history"][1]["former_owners"], [{"head_id": 3, "role_id": 5, "name": "丙"}])
        self.assertEqual(fighter_ownership(self.folder / "fight", roles)["unassigned"], [6])

    def test_fighter_layers_cast_the_blade_and_only_shorten_selected_glare(self):
        import numpy as np
        from PIL import Image
        from tools.art.bake_sprites import CHUNK, bake_frame, bake_pack, fighter_masks, shadow_geometry
        from tools.art.fighter_masks import export

        # Two layers on a padded frame. The knife ends well outside the torso.
        body = np.zeros((32, 64), dtype=np.uint8)
        body[8:28, 8:16] = 255
        body[11:14, 16:35] = 255
        body[12, 34] = 186
        painted = body.copy()
        painted[12, 34:56] = 255
        painted[20, 18] = 120
        original = self.folder / "fight002.zip"

        def encode(plane, fmt):
            image = Image.new("RGBA", (plane.shape[1], plane.shape[0]), (123, 78, 34, 255))
            image.putalpha(Image.fromarray(plane))
            output = io.BytesIO()
            image.save(output, fmt, lossless=True)
            return output.getvalue()

        color = encode(painted, "WEBP")
        with zipfile.ZipFile(original, "w") as z:
            z.writestr("sprites@2x", b"")
            z.writestr("index.txt", "0: 12, 14\n1: 12, 14\n2: 12, 14\n")
            for i in range(3):
                z.writestr(f"{i}.webp", color)
        layers = io.BytesIO()
        with zipfile.ZipFile(layers, "w") as z:
            z.writestr("body/7.png", encode(body[8:28, 8:35], "PNG"))
            for i in range(3):
                z.writestr(f"fx/{i}.png", encode(painted - body, "PNG"))
        root = "hd-fighter-sources-v2/fight002/"
        with zipfile.ZipFile(io.BytesIO(), "w") as archive:
            archive.writestr(root + "layers.zip", layers.getvalue())
            archive.writestr(root + "report.json", json.dumps({"poses": [{"k": 7, "offset": [-8, -10]}]}))
            archive.writestr(root + "playback.json", "[7,7,7]")
            self.assertEqual(export(original, self.folder, archive), (3, 1))
        masks = (self.folder / "fight002.npz").read_bytes()
        with zipfile.ZipFile(original) as z:
            indexed = fighter_masks(masks, z)
            self.assertIs(indexed[0][0], indexed[1][0])
            self.assertEqual(indexed[0][1:], (8, 8))
        with self.assertRaisesRegex(ValueError, "single WebP"):
            bake_frame(encode(painted, "PNG"), True, indexed[0])
        baked = self.folder / "out.zip"
        bake_pack(original, baked, True, silhouettes=masks, trails=[[1, 1, 2, 5], [2, 2, -5, 0, 22, 4]])
        with zipfile.ZipFile(baked) as z:
            for i in range(3):
                data = z.read(f"{i}.webp")
                self.assertEqual(data[8:len(color)], color[8:])
                self.assertEqual(struct.unpack_from("<I", data, 4)[0], len(data) - 8)
                tag, size, x, y, w, h, *geometry = CHUNK.unpack(data[-CHUNK.size:])
                self.assertEqual(tag, b"KYS1")
                chunk = data[len(color):-CHUNK.size]
                tag, length, fade = struct.unpack_from("<4sII", chunk)
                self.assertEqual(tag, b"KYSA")
                self.assertEqual(len(chunk), 8 + length + length % 2)
                self.assertEqual(bool(fade), i != 0)
                visible = np.zeros_like(body)
                crop = np.s_[y:y+h, x:x+w]
                visible[crop] = painted[crop]
                if fade:
                    delta = zlib.decompress(chunk[12:12+fade])
                    visible[crop] -= np.frombuffer(delta, np.uint8).reshape(h, w)
                solid = visible.copy()
                delta = zlib.decompress(chunk[12+fade:8+length])
                solid[crop] -= np.frombuffer(delta, np.uint8).reshape(h, w)
                np.testing.assert_array_equal(solid, body)
                np.testing.assert_allclose(geometry[4:], shadow_geometry(Image.fromarray(solid[crop])))
                self.assertTrue(np.all((solid <= visible) & (visible <= painted)))
                self.assertEqual(visible[12, 36], 255)
                if i == 0:
                    np.testing.assert_array_equal(visible, painted)
                elif i == 1:
                    self.assertEqual(visible[20, 18], 120)
                    self.assertEqual(visible[12, 41], 128)
                    self.assertEqual(visible[12, 52], 0)
                else:
                    self.assertEqual(visible[20, 18], 0)
                    self.assertEqual(visible[12, 41], 255)
                    self.assertEqual(visible[12, 42], 0)
        for invalid in ([[0, 0, 3, 3]], [[0, 0, 0, 0, 0, 2]], [[0, 0, 1, 3], [0, 1, 2, 4]],
                        [[3, 3, 1, 2]], [[1, 0, 1, 2]], [[0, 0, 0, 1.5]]):
            with self.assertRaises(ValueError):
                bake_pack(original, baked, True, silhouettes=masks, trails=invalid)
        changed = self.folder / "changed.zip"
        with zipfile.ZipFile(changed, "w") as z:
            z.writestr("sprites@2x", b"")
            z.writestr("0.webp", encode(body, "WEBP"))
        with self.assertRaisesRegex(ValueError, "Stale"):
            bake_pack(changed, baked, True, silhouettes=masks)

    def test_flattened_fighter_masks_align_held_poses_and_reject_motion(self):
        import numpy as np
        from PIL import Image
        from tools.art.bake_sprites import fighter_masks
        from tools.art.fighter_masks import export

        pack = self.folder / "fight001.zip"
        with zipfile.ZipFile(pack, "w") as z:
            z.writestr("sprites@2x", b"")
            z.writestr("index.txt", "0: 0, 0\n1: 2, 0\n2: 2, 0\n")
            for i, x in enumerate((2, 6, 11)):
                image = Image.new("RGBA", (24, 20))
                image.paste((0, 0, 0, 255), (x, 6, x+9, 17))
                image.putpixel((x, i), (255, 255, 255, 255))
                data = io.BytesIO()
                image.save(data, "WEBP", lossless=True)
                z.writestr(f"{i}.webp", data.getvalue())
        self.assertEqual(export(pack, self.folder, held=[(0, 1)]), (2, 1))
        with zipfile.ZipFile(pack) as z:
            masks = fighter_masks((self.folder / "fight001.npz").read_bytes(), z)
        self.assertEqual(masks[0][1:], (2, 6))
        self.assertEqual(masks[1][1:], (6, 6))
        np.testing.assert_array_equal(masks[0][0], np.full((11, 9), 255, np.uint8))
        for bad in ([(1, 2)], [(0, 0)], [(0, 1), (1, 2)], [(2, 3)]):
            with self.assertRaises(ValueError):
                export(pack, self.folder, held=bad)

    def test_shared_fighter_moves_and_aliases_require_identical_art_and_pivots(self):
        import numpy as np
        from tools.art.bake_sprites import bake_pack, check_alias, fighter_mirrors
        from tools.art.fighter_masks import export, save_masks

        source = io.BytesIO(self.fighter_pack())
        check_alias(source, io.BytesIO(self.fighter_pack(contact=True)))
        metadata = {"scale": 1, "repeatAfter": 4, "poses": [
            {"frames": [0, 1], "root": [0, 2], "feet": [[-1, 4]]}
        ]}
        calibration = json.dumps(metadata).encode()
        pack = self.write("assets/resource/fight/fight001.zip", "")
        pack.write_bytes(source.getvalue())
        self.write("assets/fighter-calibration/fight001.json", calibration.decode())
        self.write("assets/fighter-calibration/catalog.json", '{"aliases":{"2":1}}')
        with self.assertRaisesRegex(ValueError, "fight001.zip"):
            export(pack.with_name("fight002.zip"), self.folder)
        with self.assertRaisesRegex(ValueError, "held pose"):
            export(pack, self.folder, held=[(4, 5)])
        baked = self.folder / "out.zip"
        mask = self.folder / "mask.npz"
        with zipfile.ZipFile(source) as z:
            save_masks(z, [(0, 4, 6, np.full((20, 8), 255, np.uint8))], mask)
        bake_pack(source, baked, True, calibration, mask.read_bytes(), [[0, 0, 0, 2]])
        with zipfile.ZipFile(baked) as z:
            rows = z.read("fighter-pose.txt").splitlines()
            self.assertEqual(rows[1:3], rows[3:5])
            self.assertIn(b"KYSA", z.read("0.webp"))
            self.assertEqual(z.read("0.webp"), z.read("4.webp"))
        for changed in (self.fighter_pack(changed=4), self.fighter_pack(pivot=5)):
            with self.assertRaisesRegex(ValueError, "Split"):
                check_alias(source, io.BytesIO(changed))
            with self.assertRaisesRegex(ValueError, "changed"):
                bake_pack(io.BytesIO(changed), baked, True, calibration)
        for period in (0, 3, 8):
            with self.assertRaises(ValueError):
                bake_pack(source, baked, True, json.dumps(dict(metadata, repeatAfter=period)).encode())
        inactive = self.fighter_pack(moves="0,0\n", slots=[0, 1, 2, 3, 8, 9])
        with zipfile.ZipFile(io.BytesIO(inactive)) as z, self.assertRaisesRegex(ValueError, "assignment"):
            fighter_mirrors(z.namelist(), z.read)

    def test_fighter_pose_bake_and_sheet_share_the_uncropped_pivot(self):
        from PIL import Image
        from tools.art.bake_sprites import bake_pack, bake_calibration

        original = self.folder / "fight001.zip"
        image = io.BytesIO()
        Image.new("RGBA", (64, 96), (100, 50, 30, 255)).save(image, "WEBP", lossless=True)
        with zipfile.ZipFile(original, "w") as archive:
            archive.writestr("sprites@2x", b"")
            archive.writestr("index.txt", "0: 12, 42\n1: 12, 42\n")
            for i in range(2):
                archive.writestr(f"{i}.webp", image.getvalue())
        metadata = {"scale": 1.25, "poses": [
            {"frames": [0, 1], "root": [2, -2], "feet": [[-2, 1], [4, -5]], "pick": [8, 0]}
        ]}
        calibration = self.write("calibration.json", json.dumps(metadata))
        baked = self.folder / "baked.zip"
        bake_pack(original, baked, True, calibration.read_bytes())
        with zipfile.ZipFile(baked) as archive:
            rows = archive.read("fighter-pose.txt").decode().splitlines()
            self.assertEqual(rows, ["1.25"] + ["2 -2 8 0 2 -2 1 4 -5 0 0 0 0"] * 2)
            self.assertEqual(archive.read("0.webp")[8:len(image.getvalue())], image.getvalue()[8:])
        with zipfile.ZipFile(original) as archive:
            self.assertNotIn("fighter-pose.txt", archive.namelist())
        output = self.folder / "sheet.html"
        self.assertEqual(cli.main(["fighter-sheet", str(original), "--calibration", str(calibration),
                                   "--output", str(output), "--frames", "0", "--contacts", "2"]), 0)
        html = output.read_text(encoding="utf-8")
        self.assertIn("data:image/webp;base64,", html)
        self.assertIn("scale(0.625)", html)
        self.assertEqual(html.count("<i style="), 2)
        with self.assertRaisesRegex(ValueError, "cover"):
            bake_calibration(calibration.read_bytes(), [0, 1, 2])
        for changes, expected in ((dict(feet=[[4, -5], [-2, 1]]), "lower"),
                                  (dict(feet=[[4, 1], [4, -5]]), "separate"),
                                  (dict(shadow=[-2, -5, 4, 10]), "excludes")):
            bad = dict(metadata, poses=[dict(metadata["poses"][0], **changes)])
            with self.assertRaisesRegex(ValueError, expected):
                bake_calibration(json.dumps(bad), [0, 1])
        metadata["poses"] *= 2
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            bake_calibration(json.dumps(metadata), [0, 1])

    def test_sparse_fighter_sources_keep_original_ids_without_baking_the_other_side(self):
        from PIL import Image
        from tools.art.bake_sprites import bake_pack, fighter_mirrors, fighter_poses
        from tools.art.fighter_sheet import sheet

        pack = self.folder / "fighter.zip"
        stored = [0, 1, 4, 5, 6, 7, 12, 13]
        image = io.BytesIO()
        Image.new("RGBA", (64, 96), (100, 50, 30, 255)).save(image, "WEBP", lossless=True)
        dead_img = Image.new("RGBA", (64, 40), (0, 0, 0, 0))
        dead_img.paste((100, 50, 30, 255), (12, 8, 52, 32))
        dead_bytes = io.BytesIO()
        dead_img.save(dead_bytes, "WEBP", quality=80)
        right_bytes = io.BytesIO()
        dead_img.paste((60, 40, 30, 255), (52, 16, 60, 24))
        dead_img.save(right_bytes, "WEBP", quality=80)
        with zipfile.ZipFile(pack, "w") as archive:
            archive.writestr("mirror-x", b"")
            archive.writestr("sprites@2x", b"")
            archive.writestr("fightframe.txt", "1, 1\n3, 2\n4, 1\n")
            archive.writestr("index.txt", "".join(f"{i}: 12, 42\n" for i in stored))
            for i in stored:
                archive.writestr(f"{i}.webp", image.getvalue())
            archive.writestr("dead.webp", dead_bytes.getvalue())
            archive.writestr("dead-right.webp", right_bytes.getvalue())
        metadata = {"scale": 1.25, "poses": [
            {"frames": [0, 1], "root": [2, -2], "feet": [[-2, 1]]},
            {"frames": [4, 7], "root": [5, -6], "feet": [[-1, 0], [3, -2]]},
            {"frames": [12, 13], "root": [0, 0], "feet": []},
        ]}
        baked = self.folder / "baked.zip"
        bake_pack(pack, baked, True, json.dumps(metadata).encode())
        with zipfile.ZipFile(baked) as archive:
            names = archive.namelist()
            self.assertEqual(fighter_mirrors(names, archive.read),
                             {2: 0, 3: 1, 8: 4, 9: 5, 10: 6, 11: 7, 14: 12, 15: 13})
            self.assertEqual(len(archive.read("fighter-pose.txt").splitlines()), 1 + len(stored))
            self.assertEqual([n for n in names if n.endswith(".webp") and n[:-5].isdecimal()],
                             [f"{i}.webp" for i in stored])
            self.assertIn("dead.webp", names)
            self.assertEqual(archive.read("dead.webp")[-48:-44], b"KYS1")
            self.assertEqual(archive.read("dead-right.webp")[-48:-44], b"KYS1")
            self.assertNotEqual(archive.read("dead-right.webp"), archive.read("dead.webp"))
            with self.assertRaisesRegex(ValueError, "Incomplete"):
                fighter_mirrors([n for n in names if n != "5.webp"], archive.read)
            with self.assertRaisesRegex(ValueError, "right-facing"):
                fighter_mirrors([n if n != "4.webp" else "2.webp" for n in names], archive.read)
        poses = fighter_poses(metadata)
        self.assertEqual(sheet(pack, None, 1, 4, poses).count("<article>"), 16)
        html = sheet(pack, [0, 2, 8], 1, 2, poses, contacts=1)
        self.assertEqual(html.count("<article>"), 2)
        self.assertIn('data-pose="1.25,-2,-2"', html)
        self.assertIn("scale(-0.625,0.625)", html)
        self.assertIn('<i style="left:95.0px;', html)
        metadata["poses"][0]["frames"][1] = 3
        with self.assertRaisesRegex(ValueError, "cover"):
            bake_pack(pack, baked, True, json.dumps(metadata).encode())

    def test_fighter_capture_validates_camera_and_banks_without_launching_studio(self):
        from tools.art.capture_fighters import make_job, verify_targets

        shot = {"camera": [10, 20, 320, 200, -20], "fighters": [[123, 3, 2, 5, -150, 0]]}
        plan = {"view": "paper", "shots": [shot]}
        job = make_job(plan, self.folder)
        self.assertEqual(job["frames"], 1)
        self.assertEqual(job["poses"][0][0]["fighter"], 123)
        self.assertEqual(job["poses"][0][0]["frame"], 5)
        impacts = make_job({"view": "paper", "shots": [dict(shot, impactFrom=180)]}, self.folder)
        self.assertEqual(impacts["poses"][0][0]["impactFrom"], 180)
        with self.assertRaisesRegex(ValueError, "impactFrom"):
            make_job({"view": "paper", "shots": [shot, dict(shot, impactFrom=0)]}, self.folder)
        self.assertFalse(job["fog"])
        with self.assertRaisesRegex(ValueError, "Invalid fighter"):
            make_job({"view": "paper", "shots": [dict(shot, fighters=[[1, 4, 0, 0, 0, 0]])]}, self.folder)
        with self.assertRaisesRegex(ValueError, "Classic"):
            make_job(dict(plan, view="classic"), self.folder)
        poses = [job["poses"][0] * 2]
        boxes = [[1, 120, 100, 80, 110], [0, 20, 100, 80, 110]]
        verify_targets(poses, [boxes])
        with self.assertRaisesRegex(ValueError, "target"):
            verify_targets(poses, [[boxes[0], boxes[0]]])
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            verify_targets(poses, [])

    def test_fallen_fighters_have_one_pose_and_no_click_target(self):
        from tools.art.capture_fighters import make_job, verify_targets

        fallen = [123, 0, -2, 0, 0, 0]
        standing = [123, 1, -1, 0, 100, 0]
        plan = {"view": "classic", "shots": [
            {"camera": [10, 20], "fighters": [fallen, standing]},
            {"camera": [10, 20], "fighters": [fallen]},
        ]}
        job = make_job(plan, self.folder)
        verify_targets(job["poses"], [[[1, 20, 50, 72, 120]], []])
        with self.assertRaisesRegex(ValueError, "target"):
            verify_targets(job["poses"], [[[0, 20, 50, 72, 120]], []])
        fallen[3] = 1
        with self.assertRaisesRegex(ValueError, "Invalid fighter"):
            make_job(plan, self.folder)

    def test_studio_inspects_the_project_without_media_or_native_build(self):
        with redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.main(["studio", "inspect", "promo-0.2.23"]), 0)
        self.assertIn("42 shots", output.getvalue())
        self.assertIn("120s at 60 fps", output.getvalue())

    def test_all_commands_have_help_before_accessing_sources_or_launching_gui(self):
        names = [name for entries in cli.GROUPS.values() for name in entries]
        self.assertEqual(len(names), len(set(names)))
        for name in names:
            with self.subTest(command=name), redirect_stdout(io.StringIO()) as output:
                with self.assertRaises(SystemExit) as stop:
                    cli.main([name, "--help"])
                self.assertEqual(stop.exception.code, 0)
                self.assertIn(f"kys-tools {name}", output.getvalue())

    def test_campaign_bot_isolates_seeds_and_allows_reward_only_search(self):
        self.write("chess_pool.yaml", "角色: [1, 2]\n")
        self.write("chess_balance_hard.yaml", "經濟: {}\n")
        output = self.folder / "results"
        args = ["campaign-bot", "--output", str(output), "--config-root", str(self.folder),
                "--seeds", "1", "0x1", "0x2", "--reward-search", "8", "--challenges", "rescue"]
        with patch("tools.dev.campaign_bot.CliSession") as sessions, redirect_stdout(io.StringIO()):
            def play(player, talent, seed, pool, through, limit, folder):
                self.assertEqual(pool, [1, 2])
                self.assertEqual(player.options.search, 0)
                self.assertEqual(player.options.reward_search, 8)
                self.assertEqual(player.options.challenges, "rescue")
                player.battles.append(dict(stage=1, attempt=1, won=1, challenge="", retry="", searched=0))
                return dict(cleared=1, goal=1, campaign_losses=0)
            with patch("tools.dev.campaign_bot.Player.play", play):
                self.assertEqual(cli.main(args), 0)
            self.assertEqual(sessions.call_count, 2)
            self.assertEqual(len({call.args[2] for call in sessions.call_args_list}), 2)
            for call in sessions.call_args_list:
                self.assertIn("--search", call.args[1])
                self.assertEqual(Path(call.args[2]).parent.resolve(), ROOT / "build")
            with (output / "summary.csv").open(encoding="utf-8-sig") as f:
                self.assertEqual([r["seed"] for r in csv.DictReader(f)], ["0x1", "0x2"])
            with (output / "stages.csv").open(encoding="utf-8-sig") as f:
                self.assertEqual(next(csv.DictReader(f))["first_wins"], "2")

    def test_wrong_checkout_is_rejected_before_dispatch(self):
        with patch("tools.cli.Path.cwd", return_value=self.folder), patch("tools.cli.import_module") as dispatch:
            with self.assertRaises(SystemExit), redirect_stderr(io.StringIO()):
                cli.main(["pack-vfx"])
            dispatch.assert_not_called()

    def test_named_overrides_and_repurposed_items_do_not_require_matching_legacy_types(self):
        self.write("chess_items.yaml", "物品列表: [{物品ID: 4, 圖示ID: 81, 名稱: 玉璽, 物品類型: 0, 裝備類型: -1}]")
        entries = "裝備列表:\n  - {裝備ID: 4, 裝備類型: 0, 層級: 2}\n  - {裝備ID: 5, 圖示ID: 82, 名稱: 木劍, 裝備類型: 0, 層級: 1}\n"
        self.write("chess_equipment.yaml", entries)
        command = ["check-equipment", "--config-dir", str(self.folder)]
        with redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.main(command), 0)
            self.write("chess_equipment.yaml", entries + "  - {裝備ID: 7, 裝備類型: 0, 層級: 1}\n")
            self.assertEqual(cli.main(command), 1)
            self.assertIn("ID 7", output.getvalue())
            self.write("chess_equipment.yaml", entries.replace("圖示ID: 82, ", ""))
            self.assertEqual(cli.main(command), 1)
            self.assertIn("ID 5", output.getvalue())
            self.write("chess_items.yaml", "物品列表: [{物品ID: 4, 名稱: 玉璽, 圖示ID: -1}]")
            self.write("chess_equipment.yaml", entries)
            self.assertEqual(cli.main(command), 1)
            self.assertIn("ID 4", output.getvalue())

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
class DesktopSyncTests(FileFixture):
    def setUp(self):
        super().setUp()
        self.write("bootstrap.ps1", "param([switch]$RefreshDesktop)")
        self.roots = [self.folder / name / "config" for name in ("build/content/game", "work/game-dev")]
        for root in self.roots:
            root.mkdir(parents=True)

    def sync(self, *options):
        subprocess.run(["pwsh", "-NoProfile", "-File", str(ROOT / "tools/Build-BattleMaps.ps1"),
                        "-ProjectDir", str(self.folder), "-SyncGameDirs", *options],
                       check=True, capture_output=True)

    def test_standalone_sync_checks_each_catalog_once_for_both_destinations(self):
        self.write("config/chess_sample.yaml", "sample")
        compiler = """import sys
from pathlib import Path
assert '--if-stale' in sys.argv
with Path(sys.argv[sys.argv.index('--output') + 1]).open('ab') as output:
    output.write(b'check')
"""
        self.write("tools/maps/compile_battle_maps.py", compiler)
        self.write("tools/content/compile_roles.py", compiler)
        self.sync()
        for root in self.roots:
            for name in ("chess_maps.bin", "chess_roles.bin"):
                self.assertEqual((root / name).read_bytes(), b"check")

    def test_desktop_sync_reuses_catalogs_and_only_updates_changed_files(self):
        source = self.write("config/chess_sample.yaml", "first")
        self.write("config/chess_roles.yaml", "source")
        self.write("config/chess_roles.bin", "compiled")
        self.write("config/chess_maps.bin", "maps")
        self.write("docs/更新日志.md", "notes")
        self.sync("-CatalogsReady")
        for root in self.roots:
            self.assertFalse((root / "chess_roles.yaml").exists())
            self.assertEqual((root / "chess_roles.bin").read_text(), "compiled")
            self.assertEqual((root / "changelog.md").read_text(), "notes")
        staged = self.roots[0] / source.name
        os.utime(staged, (1000000000, 1000000000))
        (self.roots[1] / "chess_maps.bin").unlink()
        self.sync("-CatalogsReady")
        self.assertEqual(staged.stat().st_mtime, 1000000000)
        self.assertEqual((self.roots[1] / "chess_maps.bin").read_text(), "maps")
        source.write_text("other", encoding="utf-8")
        os.utime(source, (900000000, 900000000))
        self.sync("-CatalogsReady")
        for root in self.roots:
            self.assertEqual((root / source.name).read_text(), "other")


class BootstrapTests(FileFixture):
    def setUp(self):
        super().setUp()
        self.script = self.folder / "bootstrap.ps1"
        shutil.copyfile(ROOT / "bootstrap.ps1", self.script)
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test", "packages": [],
        }))
        self.write("assets/cc/sample.txt", "cc")

    def test_desktop_refresh_checks_skill_images_even_when_filenames_are_unchanged(self):
        from PIL import Image

        for name in ("tools/GameConfigCommon.ps1", "tools/content/chess_yaml_data.py", "tools/content/skill_art.py"):
            shutil.copyfile(ROOT / name, self.write(name, ""))
        self.write("config/chess_magics.yaml", "武功列表: [{武功ID: 1, 名稱: 甲, 圖示ID: 7}]\n")
        self.write("config/chess_neigong.yaml", "層級分配: []\n")
        icon = self.write("assets/resource/chess-magic-icons/7.webp", "")
        Image.new("RGB", (320, 320), "red").save(icon, quality=80)
        original = icon.read_bytes()
        command = ["pwsh", "-NoProfile", "-File", str(self.script), "-Offline"]
        subprocess.run(command, check=True, capture_output=True)
        Image.new("RGB", (96, 96), "blue").save(icon, quality=80)
        failed = subprocess.run(command + ["-RefreshDesktop"], capture_output=True)
        self.assertNotEqual(failed.returncode, 0)
        self.assertIn(b"320", failed.stderr)
        for root in ("build/content/game", "work/game-dev"):
            self.assertEqual((self.folder / root / "resource/chess-magic-icons/7.webp").read_bytes(), original)
        subprocess.run(command + ["-Profile", "headless", "-ContentDir", str(self.folder / "headless")],
                       check=True, capture_output=True)

    def test_legacy_fighters_and_portraits_stage_independently_including_desktop_refresh(self):
        for name in ("tools/GameConfigCommon.ps1", "tools/content/chess_yaml_data.py",
                     "tools/content/role_art.py", "tools/content/compile_roles.py"):
            shutil.copyfile(ROOT / name, self.write(name, ""))
        self.write("assets/resource/kit.zip", "art")
        self.write("assets/art-catalog.csv",
                   "id,portrait,portrait_source,dragon,fighter,fighter_source,dragon_fighter\n"
                   "000,,,,A,legacy/fight/0,bank\n003,,,,B,legacy/fight/3,bank\n005,,,,C,legacy/fight/5,bank\n"
                   "042,label,legacy/head/5,D042,,,\n")
        self.write("assets/resource/item/37.webp", "current icon")
        self.write("assets/resource/item/index.ka", "current index")
        archive = self.write("cache/test/sprites.zip", "")
        with zipfile.ZipFile(archive, "w") as bundle:
            for head in (0, 3, 5):
                bundle.writestr(f"resource/fight/fight{head:03}.zip", f"pack {head}")
            bundle.writestr("resource/head/5.webp", "portrait")
            bundle.writestr("resource/head/3.webp", "retired")
            bundle.writestr("resource/head/6.webp", "other portrait")
            bundle.writestr("resource/item/37.webp", "old icon")
            bundle.writestr("resource/item/38.webp", "retired icon")
            bundle.writestr("resource/item/index.ka", "old index")
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        self.write("assets/external-runtime-assets.json", json.dumps({
            "repository": "test/fixture", "releaseTag": "test",
            "packages": [{"id": "legacy-sprites", "profiles": ["full", "release"], "file": archive.name,
                          "sha256": digest}],
        }))
        command = ["pwsh", "-NoProfile", "-File", str(self.script), "-Offline", "-CacheDir", str(self.folder / "cache")]
        role = {"名稱": "甲", "費用": 1, "生命": 1, "內力": 1, "攻擊": 1, "輕功": 1, "防禦": 1}
        for head, options in ((3, ["-Profile", "release"]), (3, []), (5, ["-RefreshDesktop"])):
            records = [dict(role, 角色ID=i, 頭像ID=42, 戰鬥圖ID=h) for i, h in [(3, 0), (5, head), (7, head)]]
            self.write("config/chess_roles.yaml", json.dumps({"角色列表": records}))
            subprocess.run(command + options, check=True, capture_output=True)
            for root in (["build/content/game"] if "release" in options else ["build/content/game", "work/game-dev"]):
                resources = self.folder / root / "resource"
                self.assertEqual({p.name for p in (resources / "fight").iterdir()}, {"fight000.zip", f"fight{head:03}.zip"})
                self.assertEqual((resources / "head/42.webp").read_text(), "portrait")
                self.assertEqual({p.name for p in (resources / "head").iterdir()}, {"42.webp"})
                self.assertEqual((resources / "item/37.webp").read_text(), "current icon")
                self.assertEqual((resources / "item/index.ka").read_text(), "current index")
                self.assertFalse((resources / "item/38.webp").exists())
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), digest)
        catalog = self.folder / "assets/art-catalog.csv"
        catalog.write_text(catalog.read_text().replace("legacy/head/5", "legacy/head/6"))
        subprocess.run(command + ["-RefreshDesktop"], check=True, capture_output=True)
        staged = self.folder / "work/game-dev/resource/head/42.webp"
        self.assertEqual(staged.read_text(), "other portrait")
        catalog.write_text(catalog.read_text().replace("legacy/head/6", "legacy/head/87"))
        missing = subprocess.run(command + ["-RefreshDesktop"], capture_output=True)
        self.assertNotEqual(missing.returncode, 0)
        self.assertIn(b"Missing legacy artwork", missing.stderr)

    def test_private_swarm_stage_reuses_baked_poses_without_changing_chess(self):
        for name in ("tools/GameConfigCommon.ps1", "tools/art/bake_sprites.py", "tools/art/pack_swarm.py"):
            shutil.copyfile(ROOT / name, self.write(name, ""))
        self.write("config/chess_submaps.yaml", "{}")
        self.write("swarm/swarm_effects.yaml", "skills")
        self.write("swarm/changelog.md", "# 更新日誌\n## 2026-12-29 0.2.0\n- 測試\n")
        self.write("assets/resource/swarm/0.webp", "cover")
        self.write("assets/resource/swarm/kit-world.zip", "scenery")
        self.write("assets/resource/swarm/effects.zip", "sprites")
        cache = self.folder / "cache"
        # Aliases share every pose. A third, independent fighter has a separate right-facing fall.
        for head in (1, 2, 3):
            path = self.write(f"assets/resource/fight/fight{head:03}.zip", "")
            path.write_bytes(self.fighter_pack(contact=head == 2))
            with zipfile.ZipFile(path, "a") as archive:
                archive.writestr("dead.webp", archive.read("0.webp"))
                if head == 3:
                    with zipfile.ZipFile(io.BytesIO(self.fighter_pack(changed=1))) as other:
                        archive.writestr("dead-right.webp", other.read("1.webp"))
        self.write("assets/fighter-calibration/catalog.json", '{"aliases":{"2":1}}')
        metadata = {"repeatAfter": 4, "poses": [{"frames": [0, 1], "root": [0, 0], "feet": []}]}
        self.write("assets/fighter-calibration/fight003.json", json.dumps(dict(metadata, scale=1)))
        command = ["pwsh", "-NoProfile", "-File", str(self.script), "-CacheDir", str(cache), "-Offline"]
        private = self.folder / "build/swarm/game"
        dedicated = {"config/swarm_effects.yaml", "config/swarm_changelog.md", "resource/swarm/0.webp",
                     "resource/swarm/kit-world.zip", "resource/swarm/effects.zip", "resource/fight/swarm.zip"}
        for scale, args in [(1, []), (1.125, ["-RefreshDesktop"])]:
            self.write("assets/fighter-calibration/fight001.json", json.dumps(dict(metadata, scale=scale)))
            subprocess.run(command + args, check=True, capture_output=True)
            subprocess.run(command + ["-Profile", "swarm"], check=True, capture_output=True)
            stamp = json.loads((private / ".bootstrap-stamp.json").read_text())
            self.assertEqual(stamp["profile"], "swarm")
            self.assertTrue(dedicated.issubset(stamp["files"]))
            with zipfile.ZipFile(private / "resource/fight/swarm.zip") as pack:
                self.assertEqual(pack.read("cast.txt").decode(),
                                 f"1 0 2 {scale} 4 -1\n2 5 2 {scale} 9 -1\n3 10 2 1 14 15\n")
                self.assertEqual(len([n for n in pack.namelist() if n.endswith(".webp")]), 16)
                self.assertEqual(len(pack.read("fighter-pose.txt").splitlines()), 17)
                self.assertEqual(pack.read("fighter-pose.txt").splitlines()[5], b"0 0 0 0 0 0 0 0 0")
                self.assertEqual(pack.read("0.webp"), pack.read("5.webp"))
                self.assertEqual(pack.read("4.webp"), pack.read("9.webp"))
                self.assertNotEqual(pack.read("14.webp"), pack.read("15.webp"))
            for root in ("build/content/game", "work/game-dev"):
                self.assertFalse(any((self.folder / root / name).exists() for name in dedicated))
                for head in (1, 2):
                    with zipfile.ZipFile(self.folder / root / f"resource/fight/fight{head:03}.zip") as pack:
                        self.assertEqual("melee-contact.txt" in pack.namelist(), head == 2)
                        self.assertIn("mirror-x", pack.namelist())
                        self.assertNotIn("2.webp", pack.namelist())
                        self.assertEqual(pack.read("fighter-pose.txt").splitlines()[0], str(scale).encode())
                        self.assertEqual(pack.read("0.webp").count(b"KYS1"), 1)

        self.write("build/swarm/game/save/swarm.json", "keep")
        subprocess.run(command + ["-Profile", "release", "-ContentDir", str(private)],
                       check=True, capture_output=True)
        self.assertFalse(any((private / name).exists() for name in dedicated))
        self.assertEqual((private / "save/swarm.json").read_text(), "keep")

    def test_swarm_cannot_overwrite_the_default_chess_stages(self):
        command = ["pwsh", "-NoProfile", "-File", str(self.script), "-Offline", "-Profile", "swarm"]
        for args in (["-SyncGameDev"], ["-ContentDir", str(self.folder / "work/game-dev")],
                     ["-ContentDir", str(self.folder / "build/content/game")]):
            failed = subprocess.run(command + args, capture_output=True)
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn(b"separate content directory", failed.stderr)

    def test_chess_packaging_rejects_private_and_pre_split_stages_before_copying(self):
        script = self.write("check.ps1", """
param($Tools)
. (Join-Path $Tools 'ReleasePackagingCommon.ps1')
Copy-ReleaseGameAssets -SourceGameDir (Join-Path $PSScriptRoot 'stage') -DestinationGameDir (Join-Path $PSScriptRoot 'out')
""")
        command = ["pwsh", "-NoProfile", "-File", str(script), str(ROOT / "tools")]
        for profile, asset in (("swarm", "resource/swarm/kit-world.zip"),
                               ("full", "resource/swarm/0.webp"),
                               ("release", "resource/fight/swarm.zip"),
                               ("release", "config/swarm_effects.yaml"),
                               ("release", "config/swarm_changelog.md"),
                               ("full", "resource/swarm-effects.zip")):
            with self.subTest(profile=profile, asset=asset):
                path = self.write(f"stage/{asset}", "private")
                self.write("stage/.bootstrap-stamp.json", json.dumps({"profile": profile, "files": [asset]}))
                failed = subprocess.run(command, capture_output=True)
                self.assertNotEqual(failed.returncode, 0)
                self.assertIn(b"Profile release" if profile == "swarm" else b"SWARM content", failed.stderr)
                self.assertFalse((self.folder / "out").exists())
                path.unlink()

    def test_bootstrap_retires_only_owned_assets_after_profile_change(self):
        self.write("assets/resource/kit.zip", "art")
        self.write("config/chess_foo.yaml", "{}")
        self.write("config/other.yaml", "{}")

        def run(profile):
            subprocess.run(["pwsh", "-NoProfile", "-File", str(self.script), "-Offline",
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

    def test_bootstrap_stages_one_walk_density_under_the_runtime_name(self):
        self.write("assets/resource/chess-walk.zip", "2x")
        self.write("assets/resource/chess-walk@1x.zip", "1x")
        self.write("config/chess_submaps.yaml", "{}")
        for options, expected in [(["-WalkDensity", "1"], "1x"), ([], "2x")]:
            subprocess.run(["pwsh", "-NoProfile", "-File", str(self.script), "-Offline", "-Profile", "full", *options],
                           check=True, capture_output=True)
            for root in ("build/content/game", "work/game-dev"):
                resources = self.folder / root / "resource"
                self.assertEqual((resources / "chess-walk.zip").read_text(), expected)
                self.assertFalse((resources / "chess-walk@1x.zip").exists())

    def test_desktop_build_refreshes_both_asset_copies_only_when_stale(self):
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
            return subprocess.run(["pwsh", "-NoProfile", "-File", str(self.script), *args],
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

    def test_bootstrap_retires_stamped_map_files_but_preserves_saves_and_local_edits(self):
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
        subprocess.run(["pwsh", "-NoProfile", "-File", str(self.script), "-Offline", "-Profile", "full"],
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

    def test_bootstrap_selects_music_and_retires_unmodified_copies(self):
        self.write("tools/ChessMusic.ps1", (ROOT / "tools/ChessMusic.ps1").read_text())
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
        command = ["pwsh", "-NoProfile", "-File", str(self.script), "-Offline",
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

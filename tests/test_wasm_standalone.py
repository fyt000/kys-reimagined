import base64
from pathlib import Path
import tempfile
import unittest
import zipfile

from wasm.standalone import bundle


class StandaloneTests(unittest.TestCase):
    def test_embeds_scripts_workers_game_and_notices(self):
        root = Path(__file__).resolve().parents[1]
        (root / "tmp").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=root / "tmp") as directory:
            build = Path(directory)
            game = build / "kys/game"
            game.mkdir(parents=True)
            for name in ("wasm-loader.js", "sprite-loader.js", "music-loader.js", "offline.js", "saves.js",
                         "kys_manifest.js", "kyschess.js"):
                (build / name).write_text(f'/* {name} */ const tag = "</script>";')
            (build / "LICENSES.txt").write_text("Notice <text>")
            (build / "kyschess.html").write_text("globalThis.kysStandalone")
            (game / "config").mkdir()
            (game / "config/release.ini").write_bytes(b"[release]\nversion = 9.8.7\n")
            files = ("kyschess.wasm.gz", "music-worker.js", "sprite-worker.js",
                     "kys/game/icon & art.zip")
            for name in files:
                (build / name).write_bytes(b"\x00\xff" + name.encode())
            (game / "font.ttf.gz").write_bytes(b"duplicate")
            archive = build / "dist.zip"
            with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as package:
                for path in build.rglob("*"):
                    if path.is_file() and path != archive:
                        package.write(path, path.relative_to(build))
            output = build / "offline.html"
            bundle(build, output)
            released = build / "金群自走棋+9.8.7.html"
            bundle(archive, released)
            self.assertEqual(released.read_bytes(), output.read_bytes())
            page = output.read_text(encoding="utf-8")
            self.assertNotIn("<script src=", page)
            self.assertNotIn("site.webmanifest", page)
            self.assertNotIn("{{{ SCRIPT }}}", page)
            self.assertIn("Notice &lt;text&gt;", page)
            self.assertIn(r'<\/script>', page)
            self.assertLess(page.index("globalThis.kysStandalone ="), page.index("/* kyschess.js */"))
            self.assertNotIn("font.ttf.gz", page)
            for name in (*files, "kys/game/config/release.ini"):
                encoded = base64.b64encode((build / name).read_bytes()).decode()
                self.assertIn(f'id="asset:{name.replace("&", "&amp;")}">{encoded}</script>', page)

import json
from pathlib import Path
import plistlib
from tempfile import TemporaryDirectory
import unittest
from zipfile import ZipFile

from ios.package import package


ROOT = Path(__file__).resolve().parents[1]


class IosPackageTests(unittest.TestCase):
    def setUp(self):
        (ROOT / "tmp").mkdir(exist_ok=True)
        directory = TemporaryDirectory(dir=ROOT / "tmp")
        self.addCleanup(directory.cleanup)
        self.build = Path(directory.name)
        self.app = self.build / "KYSChess.app"
        self.app.mkdir()
        self.game = self.build / "content"
        self.files = [
            "config/changelog.md",
            "config/chess_maps.bin", "config/chess_roles.bin", "config/chess_submaps.yaml",
            "font/chinese.ttf", "font/english.ttf", "music/mid.sf2", "resource/chess-walk.zip",
            "resource/fight/example.zip", "cc/dictionary.txt", "sound/e01.wav",
        ]
        for name in self.files + ["save/1.json", "save/setting.json", "config/untracked.yaml"]:
            path = self.game / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(b"fixture")
        self.stamp = self.game / ".bootstrap-stamp.json"
        self.write_stamp()
        template = (ROOT / "ios/Info.plist.in").read_text(encoding="utf-8")
        info = plistlib.loads(template.replace("${KYS_IOS_VERSION}", "1.2.3").replace("${KYS_IOS_BUILD}", "4")
                              .replace("$(EXECUTABLE_NAME)", "KYSChess").encode())
        info.update(CFBundleSupportedPlatforms=["iPhoneOS"], UIDeviceFamily=[1, 2])
        (self.app / "Info.plist").write_bytes(plistlib.dumps(info, fmt=plistlib.FMT_BINARY))
        (self.app / "KYSChess").write_bytes(b"executable fixture")
        (self.app / "Assets.car").write_bytes(b"icon fixture")
        (self.build / "LICENSES.txt").write_text("notices")
        (self.build / "default-setting.json").write_text("{}")
        (self.build / "release.ini").write_text("[release]\nversion = 1.2.3")

    def write_stamp(self, profile="release"):
        self.stamp.write_text(json.dumps({"profile": profile, "files": self.files}))

    def test_payload_contains_only_app_notices_defaults_and_managed_assets(self):
        output = package(self.app, self.game, self.build)
        self.assertEqual(output.name, "KYSChess-1.2.3-unsigned.ipa")
        prefix = "Payload/KYSChess.app/"
        expected = ["KYSChess", "Assets.car", "Info.plist", "LICENSES.txt",
                    "game/config/default-setting.json", "game/config/release.ini"]
        expected.extend("game/" + name for name in self.files)
        with ZipFile(output) as ipa:
            self.assertCountEqual(ipa.namelist(), [prefix + name for name in expected])
            self.assertEqual(ipa.getinfo(prefix + "KYSChess").external_attr >> 16, 0o100755)
            self.assertEqual(ipa.read(prefix + "game/config/default-setting.json"), b"{}")

    def test_rejects_signed_or_simulator_bundle(self):
        profile = self.app / "embedded.mobileprovision"
        profile.touch()
        with self.assertRaisesRegex(ValueError, "embedded.mobileprovision"):
            package(self.app, self.game, self.build)
        profile.unlink()
        plist = self.app / "Info.plist"
        info = plistlib.loads(plist.read_bytes())
        info["CFBundleSupportedPlatforms"] = ["iPhoneSimulator"]
        plist.write_bytes(plistlib.dumps(info))
        with self.assertRaisesRegex(ValueError, "device bundle"):
            package(self.app, self.game, self.build)

    def test_rejects_unmanaged_and_missing_assets(self):
        for profile in ("headless", "swarm"):
            self.write_stamp(profile)
            with self.assertRaisesRegex(ValueError, "release bootstrap"):
                package(self.app, self.game, self.build)
        for name in ["save/1.json", "resource/../../secret", "/config/extra", "config/..\\secret",
                     "config/swarm_effects.yaml", "resource/swarm/0.webp", "resource/swarm-world.zip",
                     "resource/fight/swarm.zip"]:
            with self.subTest(name=name):
                self.files.append(name)
                self.write_stamp()
                with self.assertRaisesRegex(ValueError, "Invalid runtime path"):
                    package(self.app, self.game, self.build)
                self.files.pop()
        self.write_stamp()
        (self.game / self.files[-1]).unlink()
        with self.assertRaises(FileNotFoundError):
            package(self.app, self.game, self.build)

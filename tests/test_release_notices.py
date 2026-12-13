import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ReleaseNoticeTests(unittest.TestCase):
    def test_target_notices_and_missing_dependency(self):
        (ROOT / "tmp").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / "tmp") as directory:
            stage = Path(directory)
            manifest = {"dependencies": ["first", {"name": "second", "features": ["png"]}]}
            (stage / "vcpkg.json").write_text(json.dumps(manifest), encoding="utf-8")
            for name in ("first", "second", "transitive"):
                notice = stage / "share" / name / "copyright"
                notice.parent.mkdir(parents=True)
                notice.write_text(f"{name} 著作權", encoding="utf-8")

            command = [
                "pwsh", "-NoProfile", "-Command",
                ". ./tools/ReleasePackagingCommon.ps1; "
                "Write-ReleaseNotices -DestinationDir $env:STAGE -ManifestDir $env:STAGE -TripletDir $env:STAGE",
            ]
            env = dict(os.environ, STAGE=str(stage))
            subprocess.run(command, cwd=ROOT, env=env, check=True)
            text = (stage / "LICENSES.txt").read_text(encoding="utf-8")
            for source in [ROOT / "LICENSE", *(ROOT / "licenses").glob("*.txt"), *stage.glob("share/*/copyright")]:
                self.assertIn(source.read_text(encoding="utf-8-sig").rstrip(), text)

            (stage / "share/second/copyright").unlink()
            result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(b"Missing second copyright", result.stderr)

            (stage / "share/second/copyright").write_text("restored", encoding="utf-8")
            (stage / "share/transitive/vcpkg.spdx.json").write_text("{}", encoding="utf-8")
            (stage / "share/transitive/copyright").unlink()
            result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(b"Missing transitive copyright", result.stderr)

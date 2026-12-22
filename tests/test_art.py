"""Test game-to-art matching and local SVN isolation without using private artwork."""

import json
import shutil
import struct
import subprocess
import tempfile
import unittest
from contextlib import chdir, redirect_stdout
from hashlib import sha256
from io import BytesIO, StringIO
from pathlib import Path
from unittest.mock import Mock, patch
from zipfile import ZipFile

from tools.art import art, art_sources as sources
from tools.art.art_svn import config


def pack(ids, *, mirrored=True, binary=False):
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
            z.writestr(f"{i}.webp", bytes([i]))
        z.writestr("ignored-copy.webp", b"extra")
    return data.getvalue()


class ArtTests(unittest.TestCase):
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

    def test_settle_skips_clones_without_private_art(self):
        with patch("tools.art.art_svn.git", return_value=""), redirect_stdout(StringIO()) as output:
            with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(Path.cwd())):
                art.main(["settle"])
        self.assertIn("No private artwork", output.getvalue())


@unittest.skipUnless(shutil.which("svn") and shutil.which("svnadmin"), "optional SVN command-line tools")
class WorkingCopyTests(unittest.TestCase):
    """Two linked game worktrees, one SVN account and a throwaway file repository."""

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
        self.write(seed / "Portraits/123/master.png", b"portrait")
        self.write(self.game / "assets/avatar-masters/123.png", b"portrait")
        ids = (0, 1, 4, 5)
        source = {"webpSha256": {str(i): sha256(bytes([i])).hexdigest() for i in ids}}
        for number in ("123", "456"):
            self.write(self.game / f"assets/resource/fight/fight{number}.zip", pack(ids))
            part = seed / f"Fighters/{number}/base"
            self.write(part / "source.json", json.dumps(source).encode())
            self.write(part / "runtime/sprites@2x", b"")
            for i in ids:
                self.write(part / f"frames/{i}.png", bytes([i]))
        self.run_cli("svn", "add", "-q", seed / "Fighters", seed / "Portraits", seed / "Metadata")
        self.run_cli("svn", "propset", "svn:auto-props", "* = svn:needs-lock=*", seed / "Fighters")
        self.run_cli("svn", "propset", "svn:needs-lock", "yes", *seed.rglob("*.png"))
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
        before = set(self.lib.checkouts.glob("*"))
        self.command(game, "checkout", kind, head, "--owner", "test")
        folder, = set(self.lib.checkouts.iterdir()) - before
        return folder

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
        master.write_bytes(b"new")
        self.write(self.other / "assets/avatar-masters/123.png", b"new")
        self.command(self.other, "commit", portrait.name, "-m", "another edit")
        self.assertEqual(self.lib.latest(), 2)
        self.assertIn("Art r1", self.command(self.game, "inspect", "portrait", "123"))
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
        self.assertEqual((next_copy / "Art/Fighters/123/base/frames/0.png").read_bytes(), bytes([0]))
        with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(self.game)):
            self.assertIn("Released 13", self.command(self.game, "settle"))
        self.assertFalse(self.lib.locks())

    def test_settle_reports_broken_checkout_but_releases_other_owned_locks(self):
        folder = self.checkout(self.other, "portrait", "123")
        broken = self.lib.checkouts / "broken"
        (broken / "Art/.svn").mkdir(parents=True)
        self.write(broken / "Game/sources.json", b"not valid json")
        with patch.dict("os.environ", T3CODE_WORKTREE_PATH=str(self.other)):
            with self.assertRaisesRegex(ValueError, "broken"):
                self.command(self.other, "settle")
        self.assertTrue((folder / "recovery.txt").is_file())
        self.assertFalse((broken / "recovery.txt").exists())
        self.assertFalse(self.lib.locks())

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
        (root / filename).write_bytes(b"changed")
        self.write(root / "Fighters/456/sheets/new.png", b"new")
        self.lib.run("add", "Fighters/456/sheets", cwd=root)
        self.assertEqual(self.lib.run("propget", "svn:needs-lock", "Fighters/456/sheets/new.png",
                                      cwd=root).strip(), b"*")
        self.command(self.game, "commit", folder.name, "-m", "change one pose")
        self.assertFalse(self.lib.locks())
        self.assertEqual(self.lib.run("cat", f"{self.lib.url}/{filename}"), b"changed")
        self.assertEqual(self.lib.run("cat", f"{self.lib.url}/{filename}@1"), bytes([0]))
        second = self.checkout(self.other, "fighter", "123")
        self.assertEqual(sum(self.lib.locks().values()), 13)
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

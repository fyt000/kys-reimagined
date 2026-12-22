"""Subversion operations for private, sparse art working copies."""

from __future__ import annotations

import json
import locale
import os
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from collections import Counter
from dataclasses import dataclass
from functools import cached_property
from hashlib import sha256
from pathlib import Path


def git(root, *args, binary=False):
    result = subprocess.run(["git", "--no-optional-locks", "-C", str(root), *args], capture_output=True)
    if result.returncode:
        raise ValueError((result.stderr or result.stdout).decode("utf8", "replace").strip())
    return result.stdout if binary else result.stdout.decode("utf8").strip()


def config(game, path=None, *, optional=False):
    if path is None:
        setting = git(game, "config", "--local", "--default", "", "--get", "kys.artConfig")
        if not setting:
            if optional:
                return None
            raise ValueError("Run 'python -m tools art setup <private-config.json>' once for this clone.")
        path = Path(setting).expanduser()
    path = path.resolve()
    settings = json.loads(path.read_bytes())
    url = settings["repository"].rstrip("/")
    checkouts = (path.parent / settings["checkouts"]).resolve()
    if path.is_relative_to(game.resolve()) or checkouts.is_relative_to(game.resolve()):
        raise ValueError("Keep private art settings and working copies outside the game checkout.")
    svn = str(path.parent / settings["svn"]) if "svn" in settings else "svn"
    # Isolate settlement even if a different worktree's checkout is incomplete.
    key = sha256(os.path.normcase(str(game.resolve())).encode()).hexdigest()[:16]
    return Library(url, checkouts / key, svn, settings.get("portraitBaseline"))


def write_file(path, data):
    """Publish a complete file on the destination volume."""
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        draft = Path(tmp) / path.name
        draft.write_bytes(data)
        draft.replace(path)


def owns_lock(wc, remote):
    token = wc.findtext("lock/token")
    return bool(token and remote is not None and remote.findtext("lock/token") == token)


@dataclass(frozen=True)
class Library:
    url: str
    checkouts: Path
    svn: str = "svn"
    portrait_baseline: str | None = None

    def run(self, *args, cwd=None, message=None):
        command = [self.svn, "--non-interactive", *map(str, args)]
        if message is not None:
            # The Windows CLI interprets -m in its local code page.
            command[2:2] = ["-F", "-", "--encoding", "UTF-8"]
        result = subprocess.run(command, cwd=cwd, capture_output=True,
                                input=message.encode() if message is not None else None)
        if result.returncode:
            lines = (result.stderr or result.stdout).decode("utf-8", "replace").strip().splitlines()
            raise ValueError("\n".join(lines[:3] + (lines[-1:] if len(lines) > 3 else [])))
        return result.stdout

    def latest(self):
        return int(self.run("info", "--show-item", "revision", self.url))

    def aliases(self, revision):
        aliases = json.loads(self.run("cat", f"{self.url}/Metadata/shared-art.json@{revision}"))
        if not isinstance(aliases, dict) or any(
            not isinstance(i, str) or len(i) != 3 or not i.isascii() or not i.isdecimal()
            for i in (*aliases.keys(), *aliases.values())
        ):
            raise ValueError("Expected three-digit head IDs in Metadata/shared-art.json.")
        if aliases.keys() & set(aliases.values()):
            raise ValueError("Shared art aliases must point directly to a canonical head.")
        return aliases

    def group(self, kind, number, revision):
        head = f"{number:03}"
        if kind == "item":
            return [f"Items/{head}"]
        if kind == "portrait":
            return [f"Portraits/{head}"]
        aliases = self.aliases(revision)
        owner = aliases.get(head, head)
        group = [owner] + sorted(a for a, c in aliases.items() if c == owner)
        return [f"Fighters/{i}" for i in group]

    def earlier(self, scope, revision):
        history = ET.fromstring(self.run("log", "--xml", "-q", f"{self.url}@{revision}", *scope))
        # The newest change to these paths already supplied the current files.
        return [int(entry.attrib["revision"]) for entry in history.findall("logentry")[1:]]

    def export(self, root, scope, revision):
        for folder in scope:
            path = root / folder
            path.parent.mkdir(parents=True, exist_ok=True)
            self.run("export", "-q", "--ignore-externals", f"{self.url}/{folder}@{revision}", path)

    def checkout(self, root, scope, revision):
        self.run("checkout", "-q", "--depth", "empty", f"{self.url}@{revision}", root)
        self.run("update", "-q", "--parents", "--set-depth", "infinity", "--ignore-externals",
                 "-r", revision, *scope, cwd=root)

    def working_copy(self, folder, game):
        """Return the record only for a private SVN copy belonging to this game worktree."""
        art = folder / "Art"
        if folder.parent != self.checkouts or folder != folder.resolve() or art != art.resolve():
            raise ValueError("Expected a checkout inside the private working copy directory.")
        if not (art / ".svn").is_dir():
            return None
        record = json.loads((folder / "Game/sources.json").read_bytes())
        if Path(record["game"]) != game:
            return None
        if self.run("info", "--show-item", "url", cwd=art).decode().strip() != self.url:
            raise ValueError("The working copy belongs to another art repository.")
        return record

    def locks(self, scope=()):
        targets = [f"{self.url}/{folder}" for folder in scope] or [self.url]
        tree = ET.fromstring(self.run("list", "-R", "--xml", *targets))
        return Counter((lock.findtext("owner"), lock.findtext("comment") or "(no comment)")
                       for lock in tree.iter("lock"))

    def entries(self, root, *, remote=False):
        flags = ("--show-updates", "--verbose") if remote else ()
        data = self.run("status", "--xml", "--ignore-externals", *flags, cwd=root)
        for entry in ET.fromstring(data).iter("entry"):
            yield Path(entry.attrib["path"]).as_posix(), entry.find("wc-status"), entry.find("repos-status")

    @cached_property
    def path_encoding(self):
        # --encoding controls the message only. SVN reads --targets in its own
        # native encoding, which can differ from Python's Windows code page.
        info = self.run("--version", "--verbose")
        match = re.search(rb"character encoding:\s*([\w.-]+)", info)
        return match[1].decode() if match else locale.getencoding()

    def target_bytes(self, path):
        if path.isascii():
            return path.encode()
        try:
            return path.encode(self.path_encoding)
        except (UnicodeEncodeError, LookupError) as exc:
            raise ValueError(f"SVN ({self.path_encoding}) cannot address {path}. "
                             "Use a numeric filename or a UTF-8 SVN client.") from exc

    def targets(self, root, action, paths, *options, message=None):
        # --targets avoids the Windows command length limit. A literal @ needs an empty peg.
        with tempfile.TemporaryDirectory(dir=root.parent) as tmp:
            file = Path(tmp) / "paths.txt"
            file.write_bytes(b"".join(self.target_bytes(p) + (b"@\n" if "@" in p else b"\n")
                                      for p in paths))
            self.run(action, "--targets", file, *options, cwd=root, message=message)

    def lock(self, root, scope, description):
        paths = sorted(p.relative_to(root).as_posix() for folder in scope
                       for p in (root / folder).rglob("*") if p.is_file())
        if not paths:
            raise ValueError("No art files to lock.")
        # SVN can grant a subset on error. Release only tokens in this fresh working copy.
        try:
            self.targets(root, "lock", paths, message=description)
            self.changes(root, scope)
        except (ValueError, OSError, KeyboardInterrupt):
            self.release(root)
            raise

    def release(self, root, *, dry_run=False):
        owned = {p: wc.get("item") for p, wc, remote in self.entries(root, remote=True)
                 if owns_lock(wc, remote)}
        if not owned or dry_run:
            return len(owned)
        # Unlocking a missing needs-lock file can wedge SVN's work queue when it
        # tries to mark it read-only. Preserve the deletion in the retained draft.
        missing = [p for p, item in owned.items() if item == "missing"]

        def unlock():
            if missing:
                self.targets(root, "delete", missing, "--keep-local")
            self.targets(root, "unlock", owned)

        try:
            unlock()
        except ValueError as exc:
            if "E155004" not in str(exc):
                raise
            # Recover the interrupted working copy. Never break a repository lock.
            self.run("cleanup", cwd=root)
            unlock()
        if any(owns_lock(wc, remote) for _, wc, remote in self.entries(root, remote=True)):
            raise ValueError(f"SVN locks remain in {root}. Keep this draft for recovery.")
        return len(owned)

    def changes(self, root, scope):
        """Require current files and this working copy's lock tokens for an edit."""
        changed = []
        locked = 0
        for path, wc, remote in self.entries(root, remote=True):
            item = wc.get("item")
            if remote is not None and (remote.get("item") != "none" or remote.get("props") != "none"):
                raise ValueError(f"Newer SVN changes at {path}. Keep this draft and compare before retrying.")
            if wc.get("props") == "conflicted" or wc.get("tree-conflicted"):
                raise ValueError(f"Resolve SVN conflicts at {path} first.")
            if item in ("unversioned", "added"):
                self.target_bytes(path)
            if item == "unversioned":
                # Quote literal paths for the project's PowerShell workflow.
                target = str(root / path) + ("@" if "@" in path else "")
                exe, arg = (s.replace("'", "''") for s in (self.svn, target))
                raise ValueError(f"Review unversioned {path}. To include it, run\n"
                                 f"& '{exe}' add --parents -- '{arg}'")
            if item not in ("normal", "modified", "added", "deleted"):
                raise ValueError(f"Review {item} path {path} with svn status before committing.")
            if wc.get("switched"):
                raise ValueError(f"Unexpected switched path {path}")
            if item != "normal" or wc.get("props") == "modified":
                if not any(path == s or path.startswith(s + "/") for s in scope):
                    raise ValueError(f"Change outside selected artwork at {path}")
                changed.append((item, path))
            if item == "added" or (root / path).is_dir():
                continue
            if not owns_lock(wc, remote):
                if item == "deleted" and self.run(
                    "info", "--show-item", "kind", "--", path + "@", cwd=root
                ).strip() == b"dir":
                    continue
                raise ValueError(f"This working copy does not hold the SVN lock on {path}.")
            locked += 1
        if not locked:
            raise ValueError("This working copy has no active art locks.")
        return changed

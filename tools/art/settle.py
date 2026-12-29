"""Release a settling worktree's SVN locks without committing or discarding any art."""

import os
from datetime import datetime, timezone
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from .art_svn import config, git, write_file


def install_settle(game):
    """Keep the worktree's unlock command available across Git branch switches."""
    hook = game / git(game, "rev-parse", "--git-path", "kys-art-settle.pyz")
    data = BytesIO()
    with ZipFile(data, "w") as archive:
        archive.writestr("art/__init__.py", "")
        for name in ("art_svn.py", "settle.py"):
            archive.write(Path(__file__).with_name(name), f"art/{name}")
        archive.writestr("__main__.py", (
            "import sys\n"
            "from pathlib import Path\n"
            "from art.settle import settle\n"
            "for stream in (sys.stdout, sys.stderr):\n"
            "    stream.reconfigure(encoding='utf-8', errors='replace')\n"
            "settle(Path.cwd().resolve())\n"
        ))
    write_file(hook, data.getvalue())


def settle(game, *, dry_run=False):
    worktree = os.environ.get("T3CODE_WORKTREE_PATH")
    if worktree and Path(worktree).resolve() != game:
        raise ValueError("The current directory differs from T3's settling worktree.")
    library = config(game, optional=True)
    if library is None:
        print("No private artwork configured for this clone.")
        return

    total = 0
    errors = []
    for manifest in sorted(library.checkouts.glob("*/Game/sources.json")):
        folder = manifest.parent.parent
        art = folder / "Art"
        try:
            record = library.working_copy(folder, game)
            if record is None:
                continue
            try:
                count = library.release(art, dry_run=dry_run)
            except (OSError, ValueError) as error:
                if not dry_run:
                    write_file(folder / "recovery.txt",
                               f"Unlock incomplete for {game}. Check locks in {art}.\n{error}\n".encode())
                raise
            if not count:
                continue
            total += count
            print(f"  {art} | locks {count}")
            if dry_run:
                continue
            changes = "".join(f"{wc.get('item')} {path}\n" for path, wc, _ in library.entries(art))
            also = " --also " + " ".join(f"{i:03}" for i in record["also"]) if record.get("also") else ""
            note = (
                f"Settled {datetime.now(timezone.utc).isoformat()}\n"
                f"Game {game} at checkout {record['game_commit']}\n"
                f"Art r{record['art_revision']} | locks released {count}\n"
                f"Retained draft {art}\n\n"
                "To resume, compare this draft with a fresh checkout. Reapply only the intended edits.\n"
                f"python -m tools art checkout {record['kind']} {record['head']:03}{also}\n\n"
                f"{changes or 'No local SVN changes.'}\n"
            )
            write_file(folder / "recovery.txt", note.encode())
        except (OSError, ValueError, KeyError, TypeError) as error:
            # One damaged draft must not prevent the other working copies from settling.
            errors.append(f"{folder.name} | {error}")
    noun = "lock" if total == 1 else "locks"
    print(f"{'Would release' if dry_run else 'Released'} {total} SVN {noun}. Drafts retained.")
    if errors:
        raise ValueError("Review these art checkouts:\n" + "\n".join(errors))

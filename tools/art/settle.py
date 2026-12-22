"""Release a settling worktree's SVN locks without committing or discarding any art."""

import os
from datetime import datetime, timezone
from pathlib import Path

from .art_svn import config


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
            count = library.release(art, dry_run=dry_run)
            if not count:
                continue
            total += count
            print(f"  {art} | locks {count}")
            if dry_run:
                continue
            changes = library.run("status", "--ignore-externals", cwd=art).decode("utf-8", "replace")
            note = (
                f"Settled {datetime.now(timezone.utc).isoformat()}\n"
                f"Game {game} at checkout {record['game_commit']}\n"
                f"Art r{record['art_revision']} | locks released {count}\n"
                f"Retained draft {art}\n\n"
                "To resume, compare this draft with a fresh checkout. Reapply only the intended edits.\n"
                f"python -m tools art checkout {record['kind']} {record['head']:03}\n\n"
                f"{changes or 'No local SVN changes.'}\n"
            )
            (folder / "recovery.txt").write_text(note, encoding="utf-8")
        except (OSError, ValueError, KeyError, TypeError) as error:
            # One damaged draft must not prevent the other working copies from settling.
            errors.append(f"{folder.name} | {error}")
    noun = "lock" if total == 1 else "locks"
    print(f"{'Would release' if dry_run else 'Released'} {total} SVN {noun}. Drafts retained.")
    if errors:
        raise ValueError("Review these art checkouts:\n" + "\n".join(errors))

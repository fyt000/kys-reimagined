"""Find, check out and commit private fighter and portrait sources in SVN."""

from __future__ import annotations

import argparse
import json
import tempfile
from io import BytesIO
from pathlib import Path
from zipfile import BadZipFile, ZipFile

from . import art_sources as sources
from .art_svn import config


def number(text):
    if not text.isascii() or not text.isdecimal() or len(text) > 3:
        raise argparse.ArgumentTypeError("Use a head ID such as 058.")
    return int(text)


def status(library, game):
    print(f"Art r{library.latest()} | Game {sources.commit(game, 'HEAD')[:10]}")
    print("Working copies", library.checkouts)
    locks = library.locks()
    for (owner, message), count in locks.items():
        print(f"  {count} | {owner} | {message}")
    print("Locked files", sum(locks.values()))


def find_reference(library, scope, files, latest, pinned, temp):
    """Use one complete revision. Never splice an old pose into a new master."""
    def load(revision):
        root = temp / str(revision)
        library.export(root, scope, revision)
        return revision, root, sources.lookup(root, scope, files)

    first = load(pinned if pinned is not None else latest)
    if pinned is None and not sources.matched(first[2]):
        for revision in library.earlier(scope, latest):
            older = load(revision)
            if sources.matched(older[2]):
                return older
    return first


def layers(folder, owner, asset):
    """Package the pinned export in the format consumed by fighter_masks."""
    if len(asset["matches"]) != 1 or "unmatched" in asset["matches"]:
        raise ValueError("Mixed or unmatched sources. Use Game/sources.json per frame.")
    for i, frame in asset["frames"].items():
        if "/layers/body/" not in frame["body"] or (frame["stored"] == i and frame["mirror"]):
            raise ValueError("This pack needs per-frame review. Use Game/sources.json.")
    head = Path(owner).name
    root = folder / "Art" / owner / next(iter(asset["matches"]))
    data = BytesIO()
    with ZipFile(data, "w") as archive:
        for path in sorted((root / "layers").rglob("*.png")):
            archive.write(path, path.relative_to(root / "layers").as_posix())
    dest = folder / f"fight{head}-layers.zip"
    prefix = f"hd-fighter-sources-v2/fight{head}/"
    with ZipFile(dest, "x") as archive:
        for name in ("report.json", "playback.json"):
            archive.write(root / name, prefix + name)
        archive.writestr(prefix + "layers.zip", data.getvalue())
    print("Original layers for --layers", dest)
    print("Canonical pack", folder / "Game/assets/resource/fight" / f"fight{head}.zip")


def prepare(library, game, args):
    if args.kind == "portrait" and (args.frame is not None or args.layers):
        raise ValueError("--frame and --layers apply to fighters only.")
    latest = library.latest()
    scope = library.group(args.kind, args.number, latest)
    commit = sources.commit(game, args.game_ref)
    files = sources.game_files(game, commit, args.kind, args.number, scope)
    editing = args.command == "checkout"
    key = f"{args.kind}-{Path(scope[0]).name}"
    if editing:
        for owner, message in library.locks(scope):
            raise ValueError(f"{key} already locked by {owner} | {message}. For review, run\n"
                             f"python -m tools art reference {args.kind} {args.number:03}")
    library.checkouts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=library.checkouts) as tmp:
        if editing:
            revision = latest
            root = Path(tmp) / "Art"
            library.checkout(root, scope, revision)
            assets = sources.lookup(root, scope, files)
        else:
            revision, root, assets = find_reference(
                library, scope, files, latest, args.art_rev, Path(tmp)
            )
        print(f"Art r{revision} | Game {commit[:10]} | committed files only")
        sources.show_sources(assets)
        if args.command == "inspect":
            if args.frame is not None:
                sources.show_frame(assets[f"Fighters/{args.number:03}"], args.frame)
            return
        if editing and not sources.matched(assets):
            raise ValueError("Latest SVN sources differ. Use 'art reference' to inspect older art.")
        folder = Path(tempfile.mkdtemp(prefix=key + "-" if editing else "reference-" + key + "-",
                                       dir=library.checkouts))
        art = folder / "Art"
        root.rename(art)
    sources.snapshot(folder / "Game", files)
    metadata = dict(game=str(game), game_commit=commit, art_revision=revision,
                    kind=args.kind, head=args.number, assets=assets)
    (folder / "Game/sources.json").write_text(
        json.dumps(metadata, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print("Game reference and sources.json", folder / "Game")
    if sources.git(game, "status", "--porcelain", "--", *sources.game_paths(args.kind, args.number, scope)):
        print("Uncommitted game changes are excluded from the reference.")
    if editing:
        library.lock(art, scope, f"{folder.name} | {game.name} | {args.owner}")
        print("Locked for editing", art)
        print(f"  python -m tools art check {folder.name}  # Review")
        print(f"  python -m tools art release {folder.name}  # Pause and keep draft")
    else:
        print("Reference only, no locks", art)
        if args.layers:
            layers(folder, scope[0], assets[scope[0]])


def finish(library, game, args):
    folder = (library.checkouts / args.folder).resolve()
    if folder.parent != library.checkouts:
        raise ValueError("Use the checkout folder printed by 'art checkout'.")
    record = json.loads((folder / "Game/sources.json").read_bytes())
    art = folder / "Art"
    if Path(record["game"]) != game or not (art / ".svn").is_dir():
        raise ValueError("Expected an SVN art working copy from this game worktree.")
    url = library.run("info", "--show-item", "url", cwd=art).decode().strip()
    if url != library.url:
        raise ValueError("The working copy belongs to another art repository.")
    if args.command == "release":
        print(f"Released {library.release(art)} locks. Draft retained at {art}")
        return
    scope = library.group(record["kind"], record["head"], library.latest())
    if scope != list(record["assets"]):
        raise ValueError("Shared artwork changed. Compare this draft against a fresh checkout.")
    changed = library.changes(art, scope)
    print(f"Art r{record['art_revision']} | Game {record['game_commit'][:10]} | {art}")
    for item, path in changed:
        print(f"  {item} {path}")
    if changed:
        paths = sources.game_paths(record["kind"], record["head"], scope)
        files = {name: (game / name).read_bytes() for name in paths if (game / name).is_file()}
        print("Comparing draft source records with this game worktree, including uncommitted exports.")
        sources.show_sources(sources.lookup(art, scope, files))
    if args.command == "check":
        print(len(changed), "changes. SVN locks are current.")
        if changed:
            print(f'  python -m tools art commit {folder.name} -m "Describe the reviewed edits"')
        print(f"  python -m tools art release {folder.name}  # Keep the draft without committing")
        return
    if not changed or not args.message.strip():
        raise ValueError("Provide changes and a commit message.")
    print(library.run("commit", "-m", args.message, "--", *scope, cwd=art).decode().strip())
    print("Validate and commit the game exports in Git, then check the source match.")
    print(f"  python -m tools art inspect {record['kind']} {record['head']:03}")


def main(argv=None):
    parser = argparse.ArgumentParser(prog="kys-tools art", description=__doc__)
    parser.set_defaults(frame=None, layers=False)
    commands = parser.add_subparsers(dest="command", required=True)
    setup = commands.add_parser("setup", help="Connect this clone and its worktrees to a private library")
    setup.add_argument("config", type=Path, help="Path to the private art configuration JSON")
    commands.add_parser("status", help="Show active SVN locks across all worktrees")
    view = commands.add_parser("inspect", help="Match committed game art without taking locks")
    view.add_argument("--frame", type=int, help="Show the drawing and held poses for one frame")
    ref = commands.add_parser("reference", help="Export matching sources without a working copy")
    ref.add_argument("--layers", action="store_true", help="Also package compatible fighter layers")
    edit = commands.add_parser("checkout", help="Check out and lock the entire shared art group")
    edit.add_argument("--owner", default="agent", help="Short description for the lock comment")
    for command in (view, ref, edit):
        command.add_argument("kind", choices=("fighter", "portrait"))
        command.add_argument("number", type=number, help="Head ID, e.g. 058")
        command.add_argument("--game-ref", default="HEAD", help="Game Git revision (default HEAD)")
    for command in (view, ref):
        command.add_argument("--art-rev", type=int, help="Pin SVN revision instead of searching history")
    check = commands.add_parser("check", help="Review local changes, scope and active SVN locks")
    commit = commands.add_parser("commit", help="Commit the reviewed SVN changes and release locks")
    commit.add_argument("-m", "--message", required=True)
    release = commands.add_parser("release", help="Release this working copy's locks and keep the draft")
    for command in (check, commit, release):
        command.add_argument("folder", help="Working copy folder name printed by checkout")
    args = parser.parse_args(argv)
    game = Path.cwd().resolve()
    try:
        if args.command == "setup":
            library = config(game, args.config)
            revision = library.latest()
            library.aliases(revision)
            sources.git(game, "config", "--local", "kys.artConfig", args.config.resolve().as_posix())
            print(f"Connected all worktrees of this clone to art r{revision}.")
            print("  python -m tools art status")
            return
        library = config(game)
        if args.command == "status":
            status(library, game)
        elif args.command in ("inspect", "reference", "checkout"):
            prepare(library, game, args)
        else:
            finish(library, game, args)
    except (BadZipFile, KeyError) as exc:
        raise ValueError(f"Invalid art data or configuration: {exc}") from exc

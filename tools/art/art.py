"""Find, check out and commit private fighters, portraits, inventory and skill art in SVN."""

from __future__ import annotations

import argparse
import json
import tempfile
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from zipfile import BadZipFile, ZipFile

from . import art_catalog, art_export, art_sources as sources
from .art_svn import ICON_FOLDERS, config, write_file
from .settle import install_settle, settle


def number(text):
    if not text.isascii() or not text.isdecimal() or len(text) > 3:
        raise argparse.ArgumentTypeError("Use a portrait, fighter, item or skill art ID such as 058.")
    return int(text)


def status(library, game):
    print(f"Art r{library.latest()} | Game {sources.commit(game, 'HEAD')[:10]}")
    print("Working copies", library.checkouts)
    locks = library.locks()
    for (owner, message), count in locks.items():
        print(f"  {count} | {owner} | {message}")
    print("Locked files", sum(locks.values()))


def discard(folder):
    # TemporaryDirectory handles SVN's read-only pristine files on Windows.
    with tempfile.TemporaryDirectory(dir=folder.parent) as tmp:
        folder.rename(Path(tmp) / "discarded")


def snapshot_digest(folder):
    digest = sha256()
    for path in sorted(folder.rglob("*")):
        if path.is_file() and path != folder / "sources.json":
            digest.update(path.relative_to(folder).as_posix().encode())
            digest.update(sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def check_group(scope, files):
    if not scope[0].startswith("Fighters/"):
        return
    catalog = json.loads(files.get("assets/fighter-calibration/catalog.json", b"{}"))
    aliases = {int(k): v for k, v in catalog.get("aliases", {}).items()}
    head = int(Path(scope[0]).name)
    group = [head] + sorted(int(a) for a, owner in aliases.items() if owner == head)
    if head in aliases or [f"Fighters/{i:03}" for i in group] != scope:
        raise ValueError("Game aliases differ from SVN shared-art.json for " + scope[0])


def find_reference(library, scope, files, latest, pinned, temp, *, game_ids=None):
    """Use one complete revision. Never splice an old pose into a new master."""
    def load(revision):
        root = temp / str(revision)
        library.export(root, scope, revision)
        return revision, root, sources.lookup(root, scope, files, game_ids=game_ids)

    first = load(pinned if pinned is not None else latest)
    if pinned is None and not sources.matched(first[2]):
        for revision in library.earlier(scope, latest):
            older = load(revision)
            if sources.matched(older[2]):
                return older
    return first


def write_layers(root, owner, asset, archive):
    """Join the pinned sources by stored frame. Pose numbers are local to each part."""
    frames = asset["frames"]
    playback = [None] * (max(frames) + 1)
    poses, keys, exclusions, effect_only = [], {}, {}, []
    data = BytesIO()
    with ZipFile(data, "w") as layers:
        for i, frame in frames.items():
            if i != frame["stored"]:
                continue
            if ("/layers/body/" not in frame.get("body", "") or frame["mirror"]
                    or "offset" not in frame):
                raise ValueError(f"Review frame {i} in Game/sources.json before exporting coverage.")
            part = frame["part"]
            if part not in exclusions:
                report = json.loads((root / owner / part / "report.json").read_bytes())
                exclusions[part] = report.get("effectOnly", ())
            if i in exclusions[part]:
                effect_only.append(i)
            body = frame["body"]
            if body not in keys:
                keys[body] = i
                poses.append({"k": i, "offset": frame["offset"]})
                layers.write(root / body, f"body/{i}.png")
            playback[i] = keys[body]
            for field in ("fx", "physical"):
                if field in frame:
                    layers.write(root / frame[field], f"{field}/{i}.png")
    prefix = f"hd-fighter-sources-v2/fight{asset['gameId']:03}/"
    archive.writestr(prefix + "report.json", json.dumps({"poses": poses, "effectOnly": effect_only}))
    archive.writestr(prefix + "playback.json", json.dumps(playback))
    archive.writestr(prefix + "layers.zip", data.getvalue())


def layers(folder, owner, asset):
    """Package the pinned export in the format consumed by fighter_masks."""
    head = f"{asset['gameId']:03}"
    dest = folder / f"fight{head}-layers.zip"
    data = BytesIO()
    with ZipFile(data, "w") as archive:
        write_layers(folder / "Art", owner, asset, archive)
    write_file(dest, data.getvalue())
    print("Original layers for --layers", dest)
    print("Canonical pack", folder / "Game/assets/resource/fight" / f"fight{head}.zip")


def prepare(library, game, args):
    if args.kind != "fighter" and (args.frame is not None or args.layers):
        raise ValueError("--frame and --layers apply to fighters only.")
    latest = library.latest()
    commit = sources.commit(game, args.game_ref)
    catalog = art_catalog.read_catalog(game, commit)
    editing = args.command == "checkout"
    game_ids = art_catalog.bindings(library, args.kind, args.number,
                                    latest if editing or args.art_rev is None else args.art_rev, catalog, also=args.also)
    scope = list(game_ids)
    game_scope = art_catalog.game_scope(game_ids)
    files = sources.game_files(game, commit, args.kind, args.number, game_scope)
    key = f"{args.kind}-{Path(game_scope[0]).name}"
    if editing:
        check_group(game_scope, files)
        if game_ids != art_catalog.bindings(library, args.kind, args.number, latest, art_catalog.read_catalog(game),
                                            also=args.also):
            raise ValueError("The working tree has a different artwork binding. Review the catalog before editing.")
        for owner, message in library.locks(scope):
            raise ValueError(f"{key} already locked by {owner} | {message}. For review, run\n"
                             f"python -m tools art reference {args.kind} {args.number:03}")
    library.checkouts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=library.checkouts) as tmp:
        staging = Path(tmp) / "draft"
        if editing:
            install_settle(game)
            revision = latest
            root = staging / "Art"
            staging.mkdir()
            library.checkout(root, scope, revision)
            assets = sources.lookup(root, scope, files, latest=True, game_ids=game_ids)
        else:
            revision, root, assets = find_reference(
                library, scope, files, latest, args.art_rev, Path(tmp), game_ids=game_ids
            )
        if args.kind == "portrait":
            asset = assets[scope[0]]
            outputs = art_export.portrait(root, game, args.number, asset, set())
            runtime = f"assets/resource/head/{args.number}.webp"
            asset["runtimeSame"] = files.get(runtime) == outputs[game / runtime]
        print(f"Art r{revision} | Game {commit[:10]} | committed files only")
        for original, target in zip(scope, game_scope):
            if original != target:
                print(f"  Game {target} uses SVN {original}")
        sources.show_sources(assets)
        if args.command == "inspect":
            if args.frame is not None:
                owner = next(p for p, i in game_ids.items() if i == args.number)
                sources.show_frame(assets[owner], args.frame)
            return
        if editing and not sources.matched(assets):
            print("Latest SVN artwork differs from this branch. Review before exporting. "
                  "Use 'art reference' for the historical drawings.")
        if not editing:
            staging.mkdir()
            root.rename(staging / "Art")
        else:
            # Preserve the exact bytes (including PNG and JSON formatting) for
            # generated sidecars when an artist restores the original drawing.
            for owner in scope:
                for path in (root / owner).rglob("*"):
                    if path.name in ("master.png", "source.json", "playback.json"):
                        files["Original/" + path.relative_to(root).as_posix()] = path.read_bytes()
        sources.snapshot(staging / "Game", files)
        metadata = dict(game=str(game), game_commit=commit, art_revision=revision,
                        kind=args.kind, head=args.number, assets=assets,
                        snapshot=snapshot_digest(staging / "Game"))
        if args.also:
            metadata["also"] = args.also
        (staging / "Game/sources.json").write_text(
            json.dumps(metadata, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
        )
        # Publish the complete manifest before the first lock can be taken.
        destination = library.checkouts if editing else library.checkouts / "references"
        destination.mkdir(exist_ok=True)
        folder = destination / f"{key}-{Path(tmp).name}"
        staging.rename(folder)
    art = folder / "Art"
    print("Game reference and sources.json", folder / "Game")
    if sources.git(game, "status", "--porcelain", "--", *sources.game_paths(args.kind, args.number, game_scope)):
        print("Uncommitted game changes are excluded from the reference.")
    if editing:
        try:
            library.lock(art, scope, f"{folder.name} | {game.name} | {args.owner}")
        except (ValueError, OSError, KeyboardInterrupt):
            # The checkout is fresh. Keep it for recovery if rollback was incomplete.
            if not library.release(art, dry_run=True):
                discard(folder)
            raise
        print("Locked for editing", art)
        print(f"  python -m tools art export {folder.name}  # Generate game files after editing")
        print(f"  python -m tools art check {folder.name}  # Review")
        print(f"  python -m tools art release {folder.name}  # Pause and keep draft")
    else:
        print("Reference only, no locks", art)
        if args.layers:
            layers(folder, scope[0], assets[scope[0]])


def review(folder, game, record, changed, *, export):
    art = folder / "Art"
    generated = record.setdefault("exports", {})
    # A previous export may have stopped between two atomic file replacements.
    # Adopt only the planned writes that actually reached disk.
    for name, digest in record.pop("writing", {}).items():
        path = (game if name.startswith("assets/") else art) / name
        if path.is_file() and sha256(path.read_bytes()).hexdigest() == digest:
            generated[name] = digest
    scope = list(record["assets"])
    game_ids = {p: asset["gameId"] for p, asset in record["assets"].items()}
    game_scope = art_catalog.game_scope(game_ids)
    paths = sources.game_paths(record["kind"], record["head"], game_scope)
    files = {name: (game / name).read_bytes() for name in paths if (game / name).is_file()}
    check_group(game_scope, files)
    assets = sources.lookup(art, scope, files, latest=True, game_ids=game_ids)
    if any(a.get("absent") or "unmatched" in a.get("matches", {})
           or any(dead["part"] == "unmatched" for _, dead in sources.dead_poses(a)) for a in assets.values()):
        raise ValueError("Missing pack or source mapping. Review the game and SVN frame IDs.")
    if record["kind"] in ICON_FOLDERS:
        updates = {game / path: art_export.registered_icon(art, record["kind"], assets[owner], record["assets"][owner])
                   for path, owner in zip(paths, scope, strict=True)}
    elif record["kind"] == "portrait":
        asset = assets[scope[0]]
        previous = record["assets"][scope[0]]
        if previous["original"] != previous["master"] and asset["original"] == asset["master"]:
            raise ValueError("Keep the full-size portrait original.")
        updates = art_export.portrait(art, game, record["head"], asset, changed, exported=generated)
        asset["runtimeSame"] = files.get(paths[1]) == updates[game / paths[1]]
    else:
        updates = art_export.fighters(art, game, assets, record, changed)
        candidate = updates.get(game / paths[0], files[paths[0]])
        art_export.validate_fighter(Path(game_scope[0]).name, candidate, files, preview=export)
    sources.show_sources(assets)
    pending = {p: data for p, data in updates.items() if not p.is_file() or p.read_bytes() != data}
    if not export:
        if pending or not sources.matched(assets):
            raise ValueError(f"Stale exports. Run python -m tools art export {folder.name}")
        return
    # Keep the original snapshot immutable. Only replace game files from that
    # snapshot or a previous export of this draft, never unrelated local edits.
    planned = {}
    writing = {}
    for path, data in updates.items():
        if path.is_relative_to(art):
            name = path.relative_to(art).as_posix()
        elif path in pending:
            name = path.relative_to(game).as_posix()
            snapshot = folder / "Game" / name
            if (snapshot.is_file() and name not in files) or (
                name in files and (not snapshot.exists() or files[name] != snapshot.read_bytes())
                and sha256(files[name]).hexdigest() != generated.get(name)
            ):
                raise ValueError(f"Preserve local changes to {name} before exporting.")
        else:
            continue
        planned[name] = sha256(data).hexdigest()
        if path in pending:
            writing[name] = planned[name]

    def save():
        manifest = json.dumps(record, ensure_ascii=False, indent=2) + "\n"
        write_file(folder / "Game/sources.json", manifest.encode())

    if writing:
        record["writing"] = writing
        save()
    for path, data in pending.items():
        write_file(path, data)
        print("  Exported", path)
    generated.update(planned)
    record.pop("writing", None)
    save()


def finish(library, game, args):
    folder = library.checkouts / args.folder
    record = library.working_copy(folder, game)
    art = folder / "Art"
    if record is None:
        raise ValueError("Expected an SVN art working copy from this game worktree.")
    if args.command == "release":
        print(f"Released {library.release(art)} locks. Draft retained at {art}")
        return
    game_ids = art_catalog.bindings(library, record["kind"], record["head"], library.latest(),
                                    art_catalog.read_catalog(game), also=record.get("also", ()))
    scope = list(game_ids)
    if scope != list(record["assets"]) or any(record["assets"][p].get("gameId") != i for p, i in game_ids.items()):
        raise ValueError("Shared artwork or ID binding changed. Compare this draft against a fresh checkout.")
    changed = library.changes(art, scope)
    print(f"Art r{record['art_revision']} | Game {record['game_commit'][:10]} | {art}")
    for item, path in changed:
        print(f"  {item} {path}")
    review(folder, game, record, {path for _, path in changed}, export=args.command == "export")
    if args.command == "export":
        print(f"Review the game changes and run python -m tools art check {folder.name}")
        return
    if args.command == "check":
        print(len(changed), "changes. SVN locks are current.")
        if changed:
            print(f'  python -m tools art commit {folder.name} -m "Describe the reviewed edits"')
        print(f"  python -m tools art release {folder.name}  # Keep the draft without committing")
        return
    if not changed or not args.message.strip():
        raise ValueError("Provide changes and a commit message.")
    print(library.run("commit", "--", *scope, cwd=art, message=args.message)
          .decode("utf-8", "replace").strip())
    try:
        if (not library.run("status", "--no-ignore", "--ignore-externals", cwd=art).strip()
                and set(folder.iterdir()) == {art, folder / "Game"}
                and snapshot_digest(folder / "Game") == record["snapshot"]):
            discard(folder)
    except (OSError, ValueError) as exc:
        print(f"SVN commit succeeded. Could not finish cleaning {folder}: {exc}")
    print("Validate and commit the game exports in Git, then check the source match.")
    print(f"  python -m tools art inspect {record['kind']} {record['head']:03}")


def main(argv=None):
    parser = argparse.ArgumentParser(prog="kys-tools art", description=__doc__)
    parser.set_defaults(frame=None, layers=False, also=())
    commands = parser.add_subparsers(dest="command", required=True)
    setup = commands.add_parser("setup", help="Connect this clone and its worktrees to a private library")
    setup.add_argument("config", type=Path, help="Path to the private art configuration JSON")
    commands.add_parser("status", help="Show active SVN locks across all worktrees")
    find = commands.add_parser("find", help="Find owners and art sources without SVN")
    find.add_argument("query", help="Name, R111, H711, F140, D140, D140/you-ju, I300, M109 or W409")
    find.add_argument("--json", action="store_true", help="Print machine-readable results")
    cleanup = commands.add_parser("settle", help="Release this worktree's art locks and retain its drafts")
    cleanup.add_argument("--dry-run", action="store_true", help="List affected drafts without unlocking")
    view = commands.add_parser("inspect", help="Match committed game art without taking locks")
    view.add_argument("--frame", type=int, help="Show the drawing and held poses for one frame")
    ref = commands.add_parser("reference", help="Export matching sources without a working copy")
    ref.add_argument("--layers", action="store_true", help="Also package compatible fighter layers")
    edit = commands.add_parser("checkout", help="Check out and lock the entire shared art group")
    edit.add_argument("--also", nargs="+", type=number, metavar="ID", help="Additional item or skill icons of the same kind")
    edit.add_argument("--owner", default="agent", help="Short description for the lock comment")
    for command in (view, ref, edit):
        command.add_argument("kind", choices=("fighter", "portrait", *ICON_FOLDERS))
        command.add_argument("number", type=number, help="Game asset ID without its prefix, e.g. 058")
        command.add_argument("--game-ref", default="HEAD", help="Game Git revision (default HEAD)")
    for command in (view, ref):
        command.add_argument("--art-rev", type=int, help="Pin SVN revision instead of searching history")
    check = commands.add_parser("check", help="Review local changes, scope and active SVN locks")
    export = commands.add_parser("export", help="Update game files and hashes from the locked artwork")
    commit = commands.add_parser("commit", help="Commit the reviewed SVN changes and release locks")
    commit.add_argument("-m", "--message", required=True)
    release = commands.add_parser("release", help="Release this working copy's locks and keep the draft")
    for command in (check, commit, release, export):
        command.add_argument("folder", help="Working copy folder name printed by checkout")
    args = parser.parse_args(argv)
    game = Path.cwd().resolve()
    try:
        if args.command == "find":
            return art_catalog.find(game, args.query, args.json)
        if args.command == "settle":
            return settle(game, dry_run=args.dry_run)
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

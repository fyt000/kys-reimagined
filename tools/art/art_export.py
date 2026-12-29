"""Build only the game files affected by an SVN art edit. Check and commit use the same result."""

import json
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from .art_sources import dead_poses
from .bake_sprites import check_alias, check_repeat, fighter_masks, trail_limits


def encode(image, format, **options):
    data = BytesIO()
    image.save(data, format, **options)
    return data.getvalue()


def item(path):
    """Verify the single-frame icon and preserve its compressed bytes."""
    from PIL import Image

    data = path.read_bytes()
    try:
        with Image.open(BytesIO(data), formats=["WEBP"]) as icon:
            if icon.n_frames != 1:
                raise ValueError(f"Expected a single-frame WebP icon in {path}.")
            icon.load()
    except OSError as exc:
        raise ValueError(f"Invalid WebP icon in {path}.") from exc
    return data


def registered_icon(art, kind, asset, previous):
    """A sheet can be shared across checkouts. Verify only files in this locked folder."""
    data = item(art / asset["master"])
    if "registration" in asset or "registration" in previous:
        if "registration" not in asset:
            raise ValueError(f"Keep the registration for {asset['master']}.")
        path = art / asset["registration"]
        registration = json.loads(path.read_bytes())
        if (registration.get(kind) != asset["gameId"]
                or registration.get("webpSha256") != sha256(data).hexdigest()):
            raise ValueError(f"Update the {kind} ID and webpSha256 in {path}.")
        if "cleanSha256" in registration:
            clean = item(path.with_name("clean.webp"))
            if sha256(clean).hexdigest() != registration["cleanSha256"]:
                raise ValueError(f"Update cleanSha256 in {path}.")
    return data


def portrait(art, game, head, asset, changed, *, exported=None):
    from PIL import Image

    original = art / asset["original"]
    master = art / asset["master"]
    png_name = f"assets/avatar-masters/{head}.png"
    webp_name = f"assets/resource/head/{head}.webp"
    png = master.read_bytes()
    with Image.open(original) as image:
        if image.mode != "RGBA":
            raise ValueError(f"Expected an RGBA painting in {original}.")
        if original != master:
            # Both sizes come directly from the full-size painting.
            small = image.resize((340, 340), Image.Resampling.LANCZOS)
            def matches(data):
                with Image.open(BytesIO(data)) as old:
                    return old.mode == small.mode and old.size == small.size and old.tobytes() == small.tobytes()

            if not matches(png):
                generated = (exported or {}).get(asset["master"]) == sha256(png).hexdigest()
                if not generated and (asset["master"] in changed or asset["original"] not in changed):
                    raise ValueError(f"Edit the full-size painting {original} and export both sizes.")
                initial = art.parent / "Game/Original" / asset["master"]
                png = (initial.read_bytes() if initial.exists() and matches(initial.read_bytes())
                       else encode(small, "PNG"))
        else:
            if image.size != (340, 340):
                raise ValueError(f"Expected a 340x340 portrait master in {master}.")
        runtime = image.resize((256, 256), Image.Resampling.LANCZOS)
        webp = encode(runtime, "WEBP", quality=80, method=4 if original != master else 6)
        return {
            master: png,
            game / png_name: png,
            game / webp_name: webp,
        }


def render(art, frame, before, updates):
    from PIL import Image

    def layer(name):
        path = art / name
        with Image.open(BytesIO(updates[path]) if path in updates else path) as image:
            return image.convert("RGBA")

    with Image.open(BytesIO(before)) as runtime:
        size = runtime.size
    body = layer(frame["body"])
    if "/layers/body/" in frame["body"]:
        canvas = Image.new("RGBA", size)
        pivot = frame["storedPivot"]
        offset = frame["offset"]
        position = tuple(2 * (x + y) for x, y in zip(pivot, offset))
        if any(start < 0 or start + length > limit
               for start, length, limit in zip(position, body.size, size)):
            raise ValueError(f"{frame['body']} at {position} with size {body.size} "
                             f"would clip on the {size} canvas of frame {frame['stored']}.")
        if "native" in frame:
            canvas.alpha_composite(body, position)
        else:
            canvas.paste(body, position)
        if "fx" in frame:
            fx = layer(frame["fx"])
            if fx.size != size:
                raise ValueError(f"Expected {size} for {frame['fx']}, found {fx.size}.")
            if frame.get("behind"):
                canvas = Image.alpha_composite(fx, canvas)
            else:
                canvas.alpha_composite(fx)
        body = canvas
    if body.size != size:
        raise ValueError(f"Keep the {size} canvas for {frame['body']}.")
    # Historical Q80 exports used two encoder presets. Preserve a known
    # matching export when reconciling an older Git branch.
    method = 6 if "native" in frame or frame["part"] == "moves" else 4
    data = encode(body, "WEBP", quality=80, method=method)
    if sha256(data).hexdigest() != frame["sourceSha256"]:
        alternate = encode(body, "WEBP", quality=80, method=4 if method == 6 else 6)
        if sha256(alternate).hexdigest() == frame["sourceSha256"]:
            return alternate
    return data


def render_dead(art, dead, updates):
    from PIL import Image

    path = art / dead["body"]
    with Image.open(BytesIO(updates[path]) if path in updates else path) as image:
        body = image.convert("RGBA")
    if body.width % 2 != 0 or body.height % 2 != 0:
        raise ValueError(f"Expected even 2x dimensions for {dead['body']}, found {body.size}.")
    return encode(body, "WEBP", quality=80, method=6)


def repack(data, replacements):
    output = BytesIO()
    written = set()
    with ZipFile(BytesIO(data)) as source, ZipFile(output, "w") as target:
        target.comment = source.comment
        for entry in source.infolist():
            payload = replacements.get(entry.filename)
            written.add(entry.filename)
            target.writestr(entry, source.read(entry) if payload is None else payload)
        for name, payload in replacements.items():
            if name not in written:
                target.writestr(name, payload)
    return output.getvalue()


def validate_fighter(head, data, files, *, preview):
    """Validate the candidate against the same repeat and coverage rules as the baker."""
    name = f"fight{head}"
    root = "assets/fighter-calibration"
    period = json.loads(files.get(f"{root}/{name}.json", b"{}")).get("repeatAfter")
    planes = files.get(f"{root}/coverage/{name}.npz")
    trails = json.loads(files.get(f"{root}/trails.json", b"{}")).get(name, ())
    with ZipFile(BytesIO(data)) as pack:
        pack.filename = name + ".zip"
        masks = {}
        try:
            masks = fighter_masks(planes, pack)
            trail_limits(pack.filename, masks, trails)
        except ValueError as exc:
            # Artists need the new WebPs to recalibrate coverage. Only the
            # preview may proceed while the previous masks are stale.
            if not preview:
                raise
            print(f"Review coverage before committing {name}: {exc}")
        if period:
            frames = [int(n[:-5]) for n in pack.namelist() if n.endswith(".webp") and n[:-5].isdecimal()]
            check_repeat(pack, period, frames, masks)


def shared_layers(art, assets, changed, exported):
    """Apply an edit once across an alias group, including subsequent revisions."""
    layers = {frame[name] for asset in assets.values() for frame in asset["frames"].values()
              for name in ("native", "body", "fx", "physical") if name in frame}
    layers.update(dead[name] for asset in assets.values() for _, dead in dead_poses(asset)
                  for name in ("native", "body") if name in dead)
    updates = {}
    # After an interrupted first export, only the written twin may be recorded.
    # A restored original disappears from SVN status, so visit the whole group.
    shared = {path.split("/", 2)[2] for path in layers & exported.keys()}
    for path in sorted(layers):
        relative = path.split("/", 2)[2]
        if path not in changed and relative not in shared:
            continue
        data = (art / path).read_bytes()
        if exported.get(path) == sha256(data).hexdigest():
            continue
        for owner in assets:
            twin = art / owner / relative
            if not twin.is_file():
                raise ValueError(f"Missing shared drawing {twin}.")
            if twin in updates and updates[twin] != data:
                raise ValueError(f"Conflicting shared drawings {path} and {twin}.")
            updates[twin] = data
    return updates


def fighters(art, game, assets, record, changed):
    metadata, updates = {}, {}
    exported = record.get("exports", {})
    if len(assets) > 1:
        updates = shared_layers(art, assets, changed, exported)
        changed.update(p.relative_to(art).as_posix() for p in updates)

    def read(path):
        if path not in metadata:
            metadata[path] = json.loads(path.read_bytes())
        return metadata[path]

    packs = []
    for folder, asset in assets.items():
        path = game / f"assets/resource/fight/fight{asset['gameId']:03}.zip"
        data = path.read_bytes()
        replaced = {}
        with ZipFile(BytesIO(data)) as pack:
            for i, frame in asset["frames"].items():
                if frame["stored"] != i:
                    continue
                previous = record["assets"][folder]["frames"].get(str(i), {})
                if frame.get("native") in changed and frame["body"] not in changed:
                    raise ValueError(f"Update the packed body for {frame['native']}: {frame['body']}")
                edited = frame["body"] in changed or frame.get("fx") in changed or any(
                    frame.get(k) != previous.get(k) for k in ("body", "fx", "behind", "offset", "part", "storedPivot")
                )
                name = f"{i}.webp"
                base = art / folder / frame["part"]
                playback = base / "playback.json"
                mapping = read(playback) if playback.is_file() else None
                row = mapping.get(name) if isinstance(mapping, dict) else None
                # A partial svn revert can restore source.json independently of playback.json.
                if row is not None and "sha256" in row:
                    row["sha256"] = frame["sourceSha256"]
                if (not edited and i not in asset["different"]
                        and frame["sourceSha256"] == previous.get("sourceSha256")):
                    continue
                if frame["mirror"]:
                    raise ValueError("Export edits against a mirror-x game pack.")
                # Prefer the original encoder preset when undoing a preview.
                target = previous.get("sourceSha256", frame["sourceSha256"])
                blob = render(art, dict(frame, sourceSha256=target), pack.read(name), updates)
                digest = sha256(blob).hexdigest()
                if digest != frame["sourceSha256"]:
                    source = base / "source.json"
                    generated = exported.get(source.relative_to(art).as_posix())
                    if not edited and not (digest == target and generated == sha256(source.read_bytes()).hexdigest()):
                        raise ValueError(f"Cannot reproduce {folder}/{name}. Review the matching Git export.")
                    read(source)["webpSha256"][str(i)] = digest
                    if row is not None and "sha256" in row:
                        row["sha256"] = digest
                if digest != frame["sha256"]:
                    replaced[name] = blob
            for key, dead in dead_poses(asset):
                name = f"{key}.webp"
                previous_dead = record["assets"][folder].get(key, {})
                if dead.get("native") in changed and dead["body"] not in changed:
                    raise ValueError(f"Update the packed {key} pose for {dead['native']}: {dead['body']}")
                edited = dead["body"] in changed or any(
                    dead.get(k) != previous_dead.get(k) for k in ("body", "part")
                )
                base = art / folder / dead["part"]
                playback = base / "playback.json"
                mapping = read(playback) if playback.is_file() else None
                row = mapping.get(name) if isinstance(mapping, dict) else None
                if row is not None and "sha256" in row:
                    row["sha256"] = dead["sourceSha256"]
                if (edited or dead["sha256"] != dead["sourceSha256"]
                        or dead["sourceSha256"] != previous_dead.get("sourceSha256")):
                    target = previous_dead.get("sourceSha256", dead["sourceSha256"])
                    blob = render_dead(art, dead, updates)
                    digest = sha256(blob).hexdigest()
                    if digest != dead["sourceSha256"]:
                        source = base / "source.json"
                        generated = exported.get(source.relative_to(art).as_posix())
                        if not edited and not (digest == target and generated == sha256(source.read_bytes()).hexdigest()):
                            raise ValueError(f"Cannot reproduce {folder}/{name}. Review the matching Git export.")
                        read(source)["webpSha256"][key] = digest
                        if row is not None and "sha256" in row:
                            row["sha256"] = digest
                    if digest != dead["sha256"]:
                        replaced[name] = blob
        if replaced:
            updates[path] = repack(data, replaced)
        packs.append(BytesIO(updates.get(path, data)))
    for alias in packs[1:]:
        check_alias(alias, packs[0])
    for path, value in metadata.items():
        if value != json.loads(path.read_bytes()):
            initial = art.parent / "Game/Original" / path.relative_to(art)
            if initial.exists() and json.loads(initial.read_bytes()) == value:
                updates[path] = initial.read_bytes()
            else:
                updates[path] = (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode()
    return updates

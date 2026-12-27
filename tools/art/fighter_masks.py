"""Export pose coverage from the optional lossless fighter layers or aligned held frames."""

import argparse
from io import BytesIO
import json
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from PIL import Image

from .sprite_archive import parse_index_txt


def alpha(archive, name):
    with Image.open(BytesIO(archive.read(name))) as image:
        return np.asarray(image.getchannel("A"))


def layered_masks(source, archive, offsets, sprites):
    root = f"hd-fighter-sources-v2/{source.stem}/"
    report = json.loads(archive.read(root + "report.json"))
    playback = json.loads(archive.read(root + "playback.json"))
    poses = {row["k"]: row["offset"] for row in report["poses"]}
    with ZipFile(BytesIO(archive.read(root + "layers.zip"))) as layers:
        names = set(layers.namelist())
        for i, (dx, dy) in offsets.items():
            # A weapon can be painted with the effect, or an aura with the body.
            # In those cases the artist supplies coverage in full canvas coordinates.
            plane = f"physical/{i}.png"
            if plane in names:
                with Image.open(BytesIO(layers.read(plane))) as mask, \
                        Image.open(BytesIO(sprites.read(f"{i}.webp"))) as frame:
                    if mask.mode != "L" or mask.size != frame.size:
                        raise ValueError(f"Expected a grayscale {frame.size} mask in {plane}")
                    yield i, 0, 0, np.asarray(mask)
                continue
            if f"fx/{i}.png" not in names or i in report.get("effectOnly", []):
                continue
            key = playback[i]
            x, y = poses[key]
            yield i, 2 * (x + dx), 2 * (y + dy), alpha(layers, f"body/{key}.png")


def held_masks(sprites, ranges, offsets):
    # For a flattened revision with a verified identical pose, the common
    # alpha in pivot space excludes the moving effects. No RGB is inferred.
    seen = set()
    for first, last in ranges:
        ids = range(first, last + 1)
        if first >= last or seen.intersection(ids) or not offsets.keys() >= set(ids):
            raise ValueError(f"Invalid held pose {first}–{last}")
        seen.update(ids)
        parts = [(-2 * offsets[i][0], -2 * offsets[i][1], alpha(sprites, f"{i}.webp")) for i in ids]
        x, y = max(a for a, _, _ in parts), max(b for _, b, _ in parts)
        r = min(a + plane.shape[1] for a, _, plane in parts)
        d = min(b + plane.shape[0] for _, b, plane in parts)
        if x >= r or y >= d:
            raise ValueError(f"No overlap in frames {first}–{last}")
        common = np.minimum.reduce([plane[y-b:d-b, x-a:r-a] for a, b, plane in parts])
        if common.sum() < min(plane.sum() for _, _, plane in parts) * .95:
            raise ValueError(f"Check that frames {first}–{last} share a pose")
        for i, (a, b, _) in zip(ids, parts):
            yield i, x - a, y - b, common


def save_masks(sprites, masks, path):
    """Store shared physical poses. A changed source frame invalidates its mask."""
    planes, keys, frames = {}, {}, []
    for i, x, y, body in masks:
        name = f"{i}.webp"
        painted = alpha(sprites, name)
        yy, xx = np.nonzero(body)
        if not xx.size:
            raise ValueError(f"Empty mask at {path.stem}:{i}")
        left, top = int(xx.min()), int(yy.min())
        body = body[top:yy.max()+1, left:xx.max()+1]
        x, y = x + left, y + top
        h, w = body.shape
        if (x < 0 or y < 0 or x+w > painted.shape[1] or y+h > painted.shape[0]
                or np.any(body > painted[y:y+h, x:x+w])):
            raise ValueError(f"Artwork changed at {path.stem}:{i}")
        if body.sum() == painted.sum():
            continue
        key = keys.setdefault((body.shape, body.tobytes()), str(i))
        planes[key] = body
        frames.append((i, int(key), x, y, sprites.getinfo(name).CRC))
    if frames:
        path.parent.mkdir(parents=True, exist_ok=True)
        np.savez_compressed(path, frames=np.asarray(frames, dtype=np.uint32), **planes)
    elif path.exists():
        raise ValueError(f"No coverage differences. Review existing masks in {path}")
    return len(frames), len(planes)


def export(source, destination, archive=None, held=()):
    folder = source.parent.parent.parent / "fighter-calibration"
    catalog = folder / "catalog.json"
    if catalog.is_file():
        canonical = json.loads(catalog.read_bytes())["aliases"].get(str(int(source.stem.removeprefix("fight"))))
        if canonical is not None:
            raise ValueError(f"Export shared coverage from fight{canonical:03}.zip instead of {source.name}")
    sidecar = folder / (source.stem + ".json")
    period = json.loads(sidecar.read_bytes()).get("repeatAfter") if sidecar.is_file() else None
    with ZipFile(source) as sprites:
        if "sprites@2x" not in sprites.namelist():
            raise ValueError(f"Fighter coverage requires a 2x pack at {source}")
        offsets = {i: (x, y) for i, x, y in parse_index_txt(sprites.read("index.txt"))
                   if period is None or i < period}
        masks = layered_masks(source, archive, offsets, sprites) if archive else held_masks(sprites, held, offsets)
        return save_masks(sprites, masks, destination / (source.stem + ".npz"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("packs", type=Path, nargs="+")
    parser.add_argument("--output", type=Path, required=True, help="Directory for the candidate pose masks")
    method = parser.add_mutually_exclusive_group(required=True)
    method.add_argument("--layers", type=Path, help="Path to kys-hd-fighter-sources-v2.zip")
    method.add_argument("--held", type=int, nargs=2, action="append", metavar=("FIRST", "LAST"),
                        help="Verified identical body poses in a flattened revision, inclusive")
    args = parser.parse_args()
    if args.layers:
        with ZipFile(args.layers) as layers:
            for source in args.packs:
                export(source, args.output, layers)
    else:
        for source in args.packs:
            export(source, args.output, held=args.held)


if __name__ == "__main__":
    main()

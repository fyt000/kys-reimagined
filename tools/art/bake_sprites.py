"""Bake fighter and effect geometry without re-encoding the approved WebPs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
from shutil import copy2
import struct
import tempfile
from zipfile import ZipFile


# RIFF extension, little endian. Coordinates are pixels relative to the cropped
# image, except for the crop rectangle itself (in the original canvas).
CHUNK = struct.Struct("<4sI14H3f")


def shadow_geometry(alpha):
    """Match computeSpriteShadowFootprint, including the lowest foot band."""
    import numpy as np

    solid = np.asarray(alpha) >= 96
    xs = np.flatnonzero(solid.any(axis=0))
    if not xs.size:
        return (0,) * 9
    ys = np.flatnonzero(solid.any(axis=1))
    top, bottom = int(ys[0]), int(ys[-1])
    height = bottom - top + 1
    left, width = int(xs[0]), int(xs[-1] - xs[0] + 1)
    bottoms = alpha.height - 1 - solid[::-1, xs].argmax(axis=0)
    feet = xs[bottoms >= bottom - max(4, height * 0.04)]
    foot_left, foot_right = int(feet[0]), int(feet[-1])
    hull = []
    for x, y in zip(xs.tolist(), bottoms.tolist()):
        if y < bottom - height * 0.30:
            continue
        while len(hull) >= 2:
            (ax, ay), (bx, by) = hull[-2:]
            if (bx - ax) * (y - ay) < (by - ay) * (x - ax):
                break
            hull.pop()
        hull.append((x, y))
    best = 0
    ref = (0, 0, 0)
    for (ax, ay), (bx, by) in zip(hull, hull[1:]):
        span = bx - ax
        slope = (by - ay) / span
        if abs(slope) <= 0.62 and span > best:
            best = span
            ref = ((ax + bx) / 2, (ay + by) / 2 + 1, slope)
    if best < np.float32(width) * np.float32(0.22) or abs(ref[2]) < 0.12:
        ref = ((foot_left + foot_right) / 2, bottom + 1, 0)
    return left, top, width, height, foot_left, foot_right + 1, *ref


def bake_frame(data: bytes, fighter: bool) -> bytes:
    from PIL import Image

    with Image.open(BytesIO(data)) as image:
        if image.format != "WEBP" or image.is_animated or "A" not in image.getbands():
            return data
        alpha = image.getchannel("A")
    bounds = alpha.getbbox()
    if not bounds and fighter:
        return data
    # Keep an empty timing frame drawable with the smallest even surface.
    x, y, right, bottom = bounds or (0, 0, 0, 0)
    # Match trimFightPadding's unit alignment and one-unit filtering gutter.
    left = max(0, (x // 2 - 1) * 2)
    top = max(0, (y // 2 - 1) * 2)
    end_x = min(alpha.width, ((right + 1) // 2 + 1) * 2)
    end_y = min(alpha.height, ((bottom + 1) // 2 + 1) * 2)
    if not fighter and (left, top, end_x, end_y) == (0, 0, alpha.width, alpha.height):
        return data
    shadow = shadow_geometry(alpha.crop((left, top, end_x, end_y))) if fighter else (0,) * 9
    chunk = CHUNK.pack(b"KYS1" if fighter else b"KYSV", CHUNK.size - 8, left, top, end_x - left, end_y - top,
                       x - left, y - top, right - x, bottom - y, *shadow)
    return data[:4] + struct.pack("<I", len(data) + len(chunk) - 8) + data[8:] + chunk


def effect_sprites(metadata: dict) -> set[int]:
    # Ground planes, waves and conduction ribbons sample the entire canvas.
    # Conduction falls back to flight when the package has no dedicated link.
    clips = metadata.get("phases", metadata.get("clips", {}))
    sprites, stretched = set(), set()
    for name, clip in clips.items():
        mesh = (name.startswith("area_") or name in {"wave", "default_wave", "link"}
                or (name == "flight" and "link" not in clips))
        (stretched if mesh else sprites).update(range(clip["start"], clip["start"] + clip["count"]))
    return sprites - stretched


def bake_pack(source: Path, output: Path, fighter: bool) -> None:
    # Publish complete archives only. Different worktrees may populate the same cache.
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as tmp:
        path = Path(tmp.name)
    try:
        with ZipFile(source) as original, ZipFile(path, "w") as baked:
            effects = set() if fighter else effect_sprites(json.loads(original.read("vfx.json")))
            hd = fighter and "sprites@2x" in original.namelist()
            for entry in original.infolist():
                data = original.read(entry)
                if entry.filename.endswith(".webp") and entry.filename[:-5].isdecimal():
                    if hd or int(entry.filename[:-5]) in effects:
                        data = bake_frame(data, fighter)
                baked.writestr(entry, data)
        os.replace(path, output)
    finally:
        path.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("cache", type=Path)
    parser.add_argument("stage", type=Path)
    args = parser.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    version = sha256(Path(__file__).read_bytes()).digest()

    def prepare(source):
        folder = source.parent.name
        key = sha256(version + folder.encode() + source.read_bytes()).hexdigest()
        cached = args.cache / (key + ".zip")
        if not cached.exists():
            bake_pack(source, cached, folder == "fight")
        target = args.stage / folder / source.name
        if (not target.exists() or target.stat().st_mtime_ns != cached.stat().st_mtime_ns
                or target.stat().st_size != cached.stat().st_size):
            copy2(cached, target)

    with ThreadPoolExecutor(max_workers=min(6, os.cpu_count() or 1)) as pool:
        for folder, pattern in (("fight", "fight*.zip"), ("battle_vfx", "*.zip")):
            (args.stage / folder).mkdir(parents=True, exist_ok=True)
            list(pool.map(prepare, (args.source / folder).glob(pattern)))


if __name__ == "__main__":
    main()

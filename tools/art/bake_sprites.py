"""Bake fighter and effect geometry without re-encoding the approved WebPs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from io import BytesIO
import json
import math
import os
from pathlib import Path
import re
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


def fighter_poses(metadata):
    """Expand inclusive frame ranges. A pick offset is applied after scaling."""
    scale = metadata["scale"]
    if not math.isfinite(scale) or scale <= 0:
        raise ValueError("Expected a positive fighter scale")
    poses = {}
    for pose in metadata["poses"]:
        first, last = pose["frames"]
        feet = pose["feet"]
        if first < 0 or last < first or len(feet) > 2:
            raise ValueError(f"Invalid fighter pose {pose}")
        pairs = [pose["root"], pose.get("pick", [0, 0]), *feet]
        if any(len(pair) != 2 or not all(map(math.isfinite, pair)) for pair in pairs):
            raise ValueError(f"Invalid fighter coordinates {pose}")
        if len(feet) == 2 and (feet[0][1] < feet[1][1] or feet[0][0] == feet[1][0]):
            raise ValueError(f"Mark separate soles with the lower one first in {pose}")
        if "shadow" in pose:
            x, y, w, h = pose["shadow"]
            if w <= 0 or h <= 0 or not all(isinstance(v, int) for v in (x, y, w, h)):
                raise ValueError(f"Invalid shadow crop {pose}")
            if any(not (x <= fx <= x + w and y <= fy <= y + h) for fx, fy in feet):
                raise ValueError(f"Shadow crop excludes a planted sole in {pose}")
        for index in range(first, last + 1):
            if index in poses:
                raise ValueError(f"Duplicate fighter pose {index}")
            poses[index] = dict(pose, scale=scale)
    return poses


def fighter_mirrors(names, read):
    """Map virtual left frames to stored right frames, retaining the game's IDs."""
    if "mirror-x" not in names:
        return {}
    if not {"fightframe.txt", "index.txt"}.issubset(names):
        raise ValueError("Mirrored fighters require fightframe.txt and index.txt")
    styles = {}
    for line in read("fightframe.txt").decode("utf-8-sig").splitlines():
        if not line.strip():
            continue
        style, count = map(int, line.split(","))
        if style in styles or style not in range(5) or count < 0:
            raise ValueError(f"Invalid fighter strip {line}")
        styles[style] = count
    stored = [int(n[:-5]) for n in names if n.endswith(".webp") and n[:-5].isdecimal()]
    counts = [styles[k] for k in sorted(styles)]
    # Some packs keep one unused four-direction strip after the active actions.
    extra = len(stored) - 2 * sum(counts)
    if not sum(counts) or extra < 0 or extra % 2:
        raise ValueError("Incomplete mirrored fighter strips")
    mirrors = {}
    start = 0
    for n in [*counts, extra // 2]:
        for i in range(start, start + 2 * n):
            mirrors[i + 2 * n] = i
        start += 4 * n
    offsets = [int(m[1]) for m in re.finditer(rb"(?m)^\s*(\d+)\s*:", read("index.txt"))]
    if sorted(stored) != list(mirrors.values()) or sorted(offsets) != sorted(stored):
        raise ValueError("Expected exactly one WebP and offset per right-facing fighter frame")
    return mirrors


def bake_calibration(data, frames, mirrors=None):
    poses = fighter_poses(json.loads(data))
    virtual = set(mirrors or {})
    if (not poses or poses.keys() != set(frames) or len(frames) != len(poses)
            or poses.keys() | virtual != set(range(len(poses) + len(virtual)))):
        raise ValueError("Calibration must cover each sprite exactly once")
    rows = []
    for i in sorted(poses):
        pose = poses[i]
        row = [*pose["root"], *pose.get("pick", [0, 0]), len(pose["feet"])]
        for foot in pose["feet"]:
            row.extend(foot)
        row.extend(pose.get("shadow", [0, 0, 0, 0]))
        rows.append(" ".join(map(str, row)))
    return (str(poses[0]["scale"]) + "\n" + "\n".join(rows) + "\n").encode("ascii")


def bake_pack(source: Path, output: Path, fighter: bool, calibration: bytes = b"") -> None:
    # Publish complete archives only. Different worktrees may populate the same cache.
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as tmp:
        path = Path(tmp.name)
    try:
        with ZipFile(source) as original, ZipFile(path, "w") as baked:
            effects = set() if fighter else effect_sprites(json.loads(original.read("vfx.json")))
            names = original.namelist()
            hd = fighter and "sprites@2x" in names
            mirrors = fighter_mirrors(names, original.read) if fighter else {}
            if calibration:
                frames = [int(n[:-5]) for n in names if n.endswith(".webp") and n[:-5].isdecimal()]
                baked.writestr("fighter-pose.txt", bake_calibration(calibration, frames, mirrors))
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
        sidecar = args.source.parent / "fighter-calibration" / (source.stem + ".json")
        calibration = sidecar.read_bytes() if folder == "fight" and sidecar.is_file() else b""
        key = sha256(version + folder.encode() + source.read_bytes() + calibration).hexdigest()
        cached = args.cache / (key + ".zip")
        if not cached.exists():
            bake_pack(source, cached, folder == "fight", calibration)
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

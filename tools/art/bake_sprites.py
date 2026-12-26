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
import zlib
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


def fighter_masks(data, original):
    """One 2x coverage plane per physical pose, shared by all its effect frames."""
    if not data:
        return {}
    import numpy as np

    with np.load(BytesIO(data), allow_pickle=False) as pack:
        planes = {k: pack[k] for k in pack.files if k != "frames"}
        result = {}
        frames = pack["frames"]
        if frames.dtype != np.uint32 or frames.ndim != 2 or frames.shape[1] != 5:
            raise ValueError(f"Invalid fighter coverage index at {original.filename}")
        names = set(original.namelist())
        for i, key, x, y, crc in frames.tolist():
            if f"{i}.webp" not in names or str(key) not in planes:
                raise ValueError(f"Missing fighter or silhouette at {original.filename}:{i}")
            if original.getinfo(f"{i}.webp").CRC != crc:
                raise ValueError(f"Stale fighter silhouette at {original.filename}:{i}")
            plane = planes[str(key)]
            if i in result or plane.dtype != np.uint8 or plane.ndim != 2 or not plane.any():
                raise ValueError(f"Invalid fighter silhouette at frame {i}")
            result[i] = (plane, x, y)
        return result


def trail_limits(source, masks, trails):
    """Expand the inclusive fade or keep-window ranges, once per source frame."""
    limits = {}
    for first, last, *trail in trails:
        if not all(type(v) is int for v in (first, last, *trail)) or first > last:
            raise ValueError(f"Invalid trail range in {source}")
        fade = len(trail) == 2 and 0 <= trail[0] < trail[1]
        window = len(trail) == 4 and min(trail[2:]) > 0
        if not (fade or window):
            raise ValueError(f"Invalid trail fade or window in {source}")
        for i in range(first, last + 1):
            if i in limits or i not in masks:
                raise ValueError(f"Expected a single masked trail at {source}:{i}")
            limits[i] = trail
    return limits


def trail_distance(body, radius):
    """Euclidean distance in 2x pixels, capped at the end of the fade."""
    import numpy as np

    # Find the nearest covered pixel in each row, then compare neighboring
    # rows within the fade radius. Keep the regular build free of studio deps.
    x = np.arange(body.shape[1], dtype=np.int32)
    solid = body >= 64
    left = np.maximum.accumulate(np.where(solid, x, -radius), axis=1)
    right = np.minimum.accumulate(np.where(solid, x, x.size + radius)[:, ::-1], axis=1)[:, ::-1]
    dx2 = np.minimum(np.minimum(x - left, right - x), radius) ** 2
    d2 = dx2.copy()
    for dy in range(1, min(radius, body.shape[0])):
        np.minimum(d2[dy:], dx2[:-dy] + dy * dy, out=d2[dy:])
        np.minimum(d2[:-dy], dx2[dy:] + dy * dy, out=d2[:-dy])
    return np.sqrt(d2)


def fighter_coverage(alpha, mask, trail):
    """Keep solid artwork at full coverage, even outside a shortened swing."""
    import numpy as np
    from PIL import Image

    plane, x, y = mask
    h, w = plane.shape
    if x < 0 or y < 0 or x + w > alpha.width or y + h > alpha.height:
        raise ValueError("Fighter silhouette outside its canvas")
    painted = np.asarray(alpha)
    body = np.zeros_like(painted)
    body[y:y+h, x:x+w] = plane
    if (body > painted).any():
        raise ValueError("Fighter silhouette no longer matches the art")
    if not trail:
        return Image.fromarray(body), alpha
    if len(trail) == 4:
        # Detached spell fields can come closer to the boots than a small
        # hand glint. Keep the glint whole in a window relative to the pose.
        left, top, width, height = trail
        left, top = x + left * 2, y + top * 2
        box = np.s_[max(0, top):max(0, top + height * 2), max(0, left):max(0, left + width * 2)]
        visible = body.copy()
        visible[box] = painted[box]
        return Image.fromarray(body), Image.fromarray(visible)
    # Measure from the held artwork, not the effect canvas or combat body.
    # A smooth fade keeps the end of a long streak from looking cut off.
    keep, end = trail
    distance = trail_distance(body, end * 2)
    t = np.clip((end * 2 - distance) / ((end - keep) * 2), 0, 1)
    visible = body + np.rint((painted - body) * t * t * (3 - 2 * t)).astype(np.uint8)
    return Image.fromarray(body), Image.fromarray(visible)


def mask_chunk(original, visible, body):
    # Only the sparse differences need storage. The decoder subtracts them
    # in order, reusing the white flash buffer for both. RIFF uses even padding.
    import numpy as np

    painted, shown, solid = map(np.asarray, (original, visible, body))
    display = b"" if np.array_equal(painted, shown) else zlib.compress((painted - shown).tobytes())
    raw = struct.pack("<I", len(display)) + display + zlib.compress((shown - solid).tobytes())
    return struct.pack("<4sI", b"KYSA", len(raw)) + raw + bytes(len(raw) % 2)


def bake_frame(data: bytes, fighter: bool, mask=None, trail=None) -> bytes:
    from PIL import Image

    with Image.open(BytesIO(data)) as image:
        if image.format != "WEBP" or image.is_animated or "A" not in image.getbands():
            if mask is not None:
                raise ValueError("Fighter coverage requires a single WebP frame with alpha")
            return data
        alpha = image.getchannel("A")
    body = original = alpha
    if mask is not None:
        body, alpha = fighter_coverage(alpha, mask, trail)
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
    crop = (left, top, end_x, end_y)
    shadow = shadow_geometry(body.crop(crop)) if fighter else (0,) * 9
    chunk = CHUNK.pack(b"KYS1" if fighter else b"KYSV", CHUNK.size - 8, left, top, end_x - left, end_y - top,
                       x - left, y - top, right - x, bottom - y, *shadow)
    if mask is not None:
        chunk = mask_chunk(original.crop(crop), alpha.crop(crop), body.crop(crop)) + chunk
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
    if "repeatAfter" in metadata:
        period = metadata["repeatAfter"]
        if type(period) is not int or period <= 0 or period % 4 or max(poses, default=0) >= period:
            raise ValueError("Invalid repeated fighter strip")
        poses.update({i + period: pose for i, pose in poses.items()})
    return poses


def fighter_counts(read):
    styles = {}
    for line in read("fightframe.txt").decode("utf-8-sig").splitlines():
        if not line.strip():
            continue
        style, count = map(int, line.split(","))
        if style in styles or style not in range(5) or count < 0:
            raise ValueError(f"Invalid fighter strip {line}")
        styles[style] = count
    return [styles[k] for k in sorted(styles) if styles[k]]


def mirror_slots(counts):
    mirrors = {}
    start = 0
    for n in counts:
        for i in range(start, start + 2 * n):
            mirrors[i + 2 * n] = i
        start += 4 * n
    return mirrors


def fighter_mirrors(names, read):
    """Map virtual left frames to stored right frames, retaining the game's IDs."""
    if "mirror-x" not in names:
        return {}
    if not {"fightframe.txt", "index.txt"}.issubset(names):
        raise ValueError("Mirrored fighters require fightframe.txt and index.txt")
    stored = [int(n[:-5]) for n in names if n.endswith(".webp") and n[:-5].isdecimal()]
    counts = fighter_counts(read)
    if not counts or len(stored) != 2 * sum(counts):
        raise ValueError("Incomplete mirrored fighter strips or missing move assignment")
    mirrors = mirror_slots(counts)
    offsets = [int(m[1]) for m in re.finditer(rb"(?m)^\s*(\d+)\s*:", read("index.txt"))]
    if sorted(stored) != list(mirrors.values()) or sorted(offsets) != sorted(stored):
        raise ValueError("Expected exactly one WebP and offset per right-facing fighter frame")
    return mirrors


def check_repeat(original, period, frames, masks):
    # Each move retains its own style and timing. Only the artwork, contact
    # marks and effects are shared. Require identical original frame pivots.
    offsets = {int(i): (int(x), int(y)) for i, x, y in re.findall(
        rb"(?m)^\s*(\d+)\s*:\s*(-?\d+)\s*,\s*(-?\d+)", original.read("index.txt"))}
    if (fighter_counts(original.read) != [period // 4] * 2
            or set(frames) != offsets.keys() or any(i >= period for i in masks)):
        raise ValueError("Expected two identical fighter strips with one set of masks")
    for i in frames:
        if i < period and (offsets[i] != offsets[i + period]
                           or original.read(f"{i}.webp") != original.read(f"{i + period}.webp")):
            raise ValueError(f"Repeated fighter artwork changed at frame {i + period}")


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


def bake_walk(original, baked, names, calibration):
    """The two right-facing walk cycles have their own pivots and share the fighter's scale."""
    stored = [n for n in names if n.startswith("walk/") and n.endswith(".webp")]
    if not stored and "walk/poses.json" not in names:
        return
    if (not calibration or "sprites@2x" not in names or "mirror-x" not in names
            or "walk/poses.json" not in names or sorted(stored) != [f"walk/{i}.webp" for i in range(8)]):
        raise ValueError("Expected a calibrated 2x fighter with four walk frames per right facing")
    data = {"scale": json.loads(calibration)["scale"], "poses": json.loads(original.read("walk/poses.json"))}
    baked.writestr("walk-pose.txt", bake_calibration(json.dumps(data), range(8)))


def bake_pack(source: Path, output: Path, fighter: bool, calibration: bytes = b"",
              silhouettes: bytes = b"", trails=()) -> None:
    # Publish complete archives only. Different worktrees may populate the same cache.
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as tmp:
        path = Path(tmp.name)
    try:
        with ZipFile(source) as original, ZipFile(path, "w") as baked:
            effects = set() if fighter else effect_sprites(json.loads(original.read("vfx.json")))
            names = original.namelist()
            hd = fighter and "sprites@2x" in names
            mirrors = fighter_mirrors(names, original.read) if fighter else {}
            if fighter:
                bake_walk(original, baked, names, calibration)
            masks = fighter_masks(silhouettes, original)
            if masks and not hd:
                raise ValueError(f"Fighter silhouettes require a 2x pack at {source}")
            limits = trail_limits(source, masks, trails)
            period = None
            if calibration:
                frames = [int(n[:-5]) for n in names if n.endswith(".webp") and n[:-5].isdecimal()]
                baked.writestr("fighter-pose.txt", bake_calibration(calibration, frames, mirrors))
                period = json.loads(calibration).get("repeatAfter")
                if period:
                    check_repeat(original, period, frames, masks)
            for entry in original.infolist():
                if fighter and entry.filename == "walk/poses.json":
                    continue
                data = original.read(entry)
                if entry.filename.endswith(".webp"):
                    if entry.filename[:-5].isdecimal():
                        index = int(entry.filename[:-5])
                        if hd or index in effects:
                            slot = index % period if period else index
                            data = bake_frame(data, fighter, masks.get(slot), limits.get(slot))
                    elif hd and (entry.filename == "dead.webp" or entry.filename.startswith("walk/")):
                        data = bake_frame(data, True)
                baked.writestr(entry, data)
        os.replace(path, output)
    finally:
        path.unlink(missing_ok=True)


def check_alias(alias, canonical):
    # Share calibration only. Auxiliary data such as melee-contact.txt belongs
    # to the original head and must stay independent.
    with ZipFile(alias) as a, ZipFile(canonical) as b:
        def artwork(pack):
            return {n: pack.read(n) for n in pack.namelist()
                    if n in ("sprites@2x", "mirror-x", "index.txt", "fightframe.txt", "dead.webp")
                    or n.startswith("walk/") or re.fullmatch(r"\d+\.webp", n)}
        if artwork(a) != artwork(b):
            raise ValueError(f"Fighter alias {alias} differs from {canonical}. Split its calibration.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("cache", type=Path)
    parser.add_argument("stage", type=Path)
    args = parser.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    version = sha256(Path(__file__).read_bytes()).digest()
    calibration_dir = args.source.parent / "fighter-calibration"
    trail_file = calibration_dir / "trails.json"
    limits = json.loads(trail_file.read_bytes()) if trail_file.is_file() else {}

    catalog_path = calibration_dir / "catalog.json"
    catalog = json.loads(catalog_path.read_bytes()) if catalog_path.is_file() else {}
    aliases = {f"fight{int(k):03}": f"fight{v:03}" for k, v in catalog.get("aliases", {}).items()}
    folder = args.source / "fight"
    for alias, canonical in aliases.items():
        if (canonical in aliases or alias in limits or (calibration_dir / (alias + ".json")).exists()
                or (calibration_dir / "coverage" / (alias + ".npz")).exists()
                or not (calibration_dir / (canonical + ".json")).is_file()):
            raise ValueError(f"Expected one calibration for {alias} at {canonical}")
        check_alias(folder / (alias + ".zip"), folder / (canonical + ".zip"))

    def prepare(source):
        folder = source.parent.name
        stem = aliases.get(source.stem, source.stem)
        sidecar = calibration_dir / (stem + ".json")
        calibration = sidecar.read_bytes() if folder == "fight" and sidecar.is_file() else b""
        planes = calibration_dir / "coverage" / (stem + ".npz")
        masks = planes.read_bytes() if folder == "fight" and planes.is_file() else b""
        trails = limits.get(stem, ()) if folder == "fight" else ()
        key = sha256(version + folder.encode() + source.read_bytes() + calibration
                     + masks + json.dumps(trails).encode()).hexdigest()
        cached = args.cache / (key + ".zip")
        if not cached.exists():
            bake_pack(source, cached, folder == "fight", calibration, masks, trails)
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

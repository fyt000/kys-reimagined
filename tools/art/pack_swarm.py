"""Bundle crowd poses and authored falls without transcoding baked fighter art."""

from __future__ import annotations

import argparse
from io import BytesIO
from pathlib import Path
import re
from zipfile import ZipFile, ZipInfo


def _markers(data: bytes) -> dict[int, int]:
    return {int(a): int(b) for a, b in re.findall(rb"(\d+)\s*,\s*(\d+)", data)}


def pack_crowd(sources: Path, baked: Path, target: Path) -> None:
    """The caller stages the output alongside fightNNN.zip. Legacy packs load separately."""
    buffer = BytesIO()
    cast, pivots, poses = [], [], [b"1"]
    with ZipFile(buffer, "w") as crowd:
        crowd.writestr(ZipInfo("sprites@2x"), b"")
        # Use source names so stale packs in the bake cache cannot leak into the cast.
        for path in sorted(sources.glob("fight*.zip")):
            with ZipFile(baked / path.name) as pack:
                names = set(pack.namelist())
                if not {"sprites@2x", "fighter-pose.txt"}.issubset(names):
                    continue
                counts = _markers(pack.read("fightframe.txt"))
                style = min(i for i, count in counts.items() if count)
                count = counts[style]
                contacts = _markers(pack.read("melee-contact.txt")) if "melee-contact.txt" in names else {}
                contact = contacts.get(style, min(count - 1, max(1, count * 2 // 5)))
                if not 0 <= contact < count:
                    raise ValueError(f"{path.name} has invalid contact frame {contact}")
                directions = 2 if "mirror-x" in names else 4
                offsets = {int(i): (int(x), int(y)) for i, x, y in re.findall(
                    rb"(?m)^\s*(\d+)\s*:\s*(-?\d+)\s*,\s*(-?\d+)", pack.read("index.txt"))}
                scale, *marks = pack.read("fighter-pose.txt").splitlines()
                head = int(path.stem.removeprefix("fight"))
                first = len(pivots)
                # This is the first nonempty strip. It has no virtual frame IDs before it.
                for direction in range(directions):
                    for frame in (0, contact):
                        i = direction * count + frame
                        dest = len(pivots)
                        x, y = offsets[i]
                        pivots.append(f"{dest}: {x}, {y}\n")
                        poses.append(marks[i])
                        crowd.writestr(ZipInfo(f"{dest}.webp"), pack.read(f"{i}.webp"))
                # A single left pose is mirrored on the GPU. Preserve asymmetric fighters'
                # independent right pose. Fallen sprites are centered, with no planted feet.
                falls = []
                for name in ("dead.webp", "dead-right.webp"):
                    if name not in names:
                        falls.append(-1)
                        continue
                    dest = len(pivots)
                    falls.append(dest)
                    pivots.append(f"{dest}: 0, 0\n")
                    poses.append(b"0 0 0 0 0 0 0 0 0")
                    crowd.writestr(ZipInfo(f"{dest}.webp"), pack.read(name))
                cast.append(f"{head} {first} {directions} {scale.decode('ascii')} {falls[0]} {falls[1]}\n")
        crowd.writestr(ZipInfo("index.txt"), "".join(pivots))
        crowd.writestr(ZipInfo("cast.txt"), "".join(cast))
        crowd.writestr(ZipInfo("fighter-pose.txt"), b"\n".join(poses) + b"\n")

    data = buffer.getvalue()
    if not target.exists() or target.read_bytes() != data:
        target.write_bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", type=Path)
    parser.add_argument("baked", type=Path)
    args = parser.parse_args()
    pack_crowd(args.sources, args.baked, args.baked / "swarm.zip")

"""Inspect unmodified fighter frames at the common game pivot, with an optional calibration overlay."""

import argparse
from base64 import b64encode
from contextlib import closing
from html import escape
from io import BytesIO
import json
from math import ceil
from pathlib import Path

from PIL import Image

from .bake_sprites import fighter_mirrors, fighter_poses
from .sprite_archive import ArchiveAccessor, load_offsets


def sheet(pack, frames, zoom, columns, calibration, contacts=None):
    with closing(ArchiveAccessor(pack)) as archive:
        pivots = load_offsets(archive)
        mirrors = fighter_mirrors(archive.root_names(), archive.read_bytes)
        density = 2 if "sprites@2x" in archive.root_names() else 1
        rows = []
        half_width, above, below = 90, 150, 40
        for index in frames or range(2 * len(mirrors) if mirrors else len(pivots)):
            source = mirrors.get(index, index)
            pose = calibration.get(source, {})
            if contacts is not None and len(pose["feet"]) != contacts:
                continue
            data = archive.read_bytes(f"{source}.webp")
            if not data:
                raise ValueError(f"Missing frame {index}")
            x, y = pivots[source]
            scale = pose.get("scale", 1)
            rx, ry = pose.get("root", (0, 0))
            left, top = -(x + rx) * scale, -(y + ry) * scale
            with Image.open(BytesIO(data)) as image:
                x0, y0, x1, y1 = image.getbbox() or (0, 0, 0, 0)
            half_width = max(half_width, -left - x0 * scale / density + 5, left + x1 * scale / density + 5)
            above = max(above, -top - y0 * scale / density + 14)
            below = max(below, top + y1 * scale / density + 5)
            sign = -1 if source != index else 1
            feet = [(sign * fx, fy) for fx, fy in pose.get("feet", ())]
            rows.append((index, data, sign * left, top, scale, sign * rx, ry, feet, sign))
    if not rows:
        raise ValueError("No poses with that contact count")
    ox, oy, bottom = (10 * ceil(x / 10) for x in (half_width, above, below))
    width, height = 2 * ox, oy + bottom
    cards = []
    for index, data, left, top, scale, rx, ry, feet, sign in rows:
        factor = scale / density
        transform = f"scale({factor})" if sign > 0 else f"scale({-factor},{factor})"
        dots = "".join(f'<i style="left:{ox+(fx-rx)*scale}px;top:{oy+(fy-ry)*scale}px"></i>' for fx, fy in feet)
        cards.append(f'<article><div data-pose="{scale},{rx},{ry}" style="transform:scale({zoom})">'
                     f'<img src="data:image/webp;base64,{b64encode(data).decode()}" '
                     f'style="left:{ox+left}px;top:{oy+top}px;transform:{transform}">'
                     f'<aside></aside>{dots}<b>{index}</b><output></output></div></article>')
    return f"""<!doctype html><meta charset="utf-8"><title>{escape(pack.stem)}</title>
<style>
body{{margin:0;display:grid;grid-template-columns:repeat({columns},{width*zoom}px);background:#aaa397}}
article{{width:{width*zoom}px;height:{height*zoom}px;overflow:hidden;outline:1px solid #292e37}}
div{{position:relative;width:{width}px;height:{height}px;transform-origin:0 0;cursor:crosshair}}
img,aside,i,b,output{{position:absolute;pointer-events:none;transform-origin:0 0}}
aside{{inset:0;background:linear-gradient(90deg,transparent {ox-.5}px,#2bf7ff {ox}px,transparent {ox+.5}px),
linear-gradient(transparent {oy-.5}px,#2bf7ff {oy}px,transparent {oy+.5}px),
repeating-linear-gradient(90deg,#27364f32 0 0.5px,transparent .5px 10px),
repeating-linear-gradient(0deg,#27364f32 0 .5px,transparent .5px 10px)}}
b,output{{font:11px monospace;background:#142334;color:white;padding:2px}}output{{right:0;bottom:0}}
i{{width:5px;height:5px;transform:translate(-50%,-50%);background:#ff4;border:1px solid #711;border-radius:50%}}
</style>{''.join(cards)}
<script>for (const d of document.querySelectorAll("div")) d.onpointermove=e=>{{
const r=d.getBoundingClientRect(),[s,x,y]=d.dataset.pose.split(",").map(Number);
d.querySelector("output").textContent=[((e.clientX-r.x)/{zoom}-{ox})/s+x,((e.clientY-r.y)/{zoom}-{oy})/s+y]
.map(n=>Math.round(n*2)/2).join(", ")}}</script>"""


def main(argv=None):
    parser = argparse.ArgumentParser(prog="kys-tools fighter-sheet", description=__doc__)
    parser.add_argument("pack", type=Path)
    parser.add_argument("--frames", type=int, nargs="+")
    parser.add_argument("--zoom", type=float, default=1)
    parser.add_argument("--columns", type=int, default=6)
    parser.add_argument("--calibration", type=Path)
    parser.add_argument("--contacts", type=int, choices=(0, 1, 2), help="Show only poses with this many planted feet")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    poses = {}
    if args.calibration:
        poses = fighter_poses(json.loads(args.calibration.read_text(encoding="utf-8")))
    if args.contacts is not None and not poses:
        parser.error("--contacts needs --calibration")
    try:
        html = sheet(args.pack, args.frames, args.zoom, args.columns, poses, args.contacts)
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(html, encoding="utf-8")

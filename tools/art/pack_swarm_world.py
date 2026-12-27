"""Pack the standalone SWARM scenery archive from Dragon's HD subscene exports."""

from __future__ import annotations

import argparse
from io import BytesIO
import json
from pathlib import Path
from zipfile import ZipFile, ZipInfo

from PIL import Image


# In WorldArt order. Only single-piece replacement pictures from the scene bank.
PROPS = (
    1305, 1306, 1385, 1302, 1325, 2367, 2368, 2488, 1472, 1321, 1308, 1309,
    1363, 1392, 1393, 1473, 1474, 1484, 1485, 2405, 2406, 1179, 1180, 1181,
    2365, 2366, 1480, 1481,
)
PORTS = ((787, 1), (772, 2), (750, 3), (767, 4), (757, 5), (748, 6),
         (751, 9), (752, 10), (749, 12), (754, 10), (759, 5), (765, 10))
# The wall bank's reference point sits 14 logical pixels below the floor joint.
# Register both the connected pieces and their straight variants at that joint.
WALL_BASE_OFFSET = 14 * 2


def pack(dragon: Path, output: Path) -> None:
    scene = dragon / "scene-original-ids/smp"
    village = dragon / "village-dragon/smp"
    kit = dragon / "biomes"
    entries = {e["id"]: e for e in json.loads((scene / "index.json").read_bytes())["sprites"]}
    metadata = json.loads((kit / "biome.json").read_bytes())
    index = []
    data = BytesIO()
    with ZipFile(data, "w") as archive:
        def put(frame, x, y):
            encoded = BytesIO()
            frame.save(encoded, "WEBP", quality=80, method=4)
            n = len(index)
            archive.writestr(ZipInfo(f"{n}.webp"), encoded.getvalue())
            # Same 2x images and classic tile center convention as the biome kits.
            index.append(f"{n}: {round(x/2)}, {round(y/2)+16}\n")

        for sid, ports in [*((sid, None) for sid in PROPS), *PORTS]:
            e = entries[sid]
            if e["kind"] != "hd" or e["scale"] != 4 or e.get("ports") != ports:
                raise ValueError(f"Unexpected Dragon scene record {sid}")
            with Image.open(scene / e["image"]) as frame:
                put(frame, e["x"]*4, e["y"]*4 - (WALL_BASE_OFFSET if ports is not None else 0))

        def frames(path, cols, rows):
            with Image.open(path) as sheet:
                if sheet.width % cols or sheet.height % rows:
                    raise ValueError(f"{path.name} does not contain a complete {cols} by {rows} grid")
                w, h = sheet.width // cols, sheet.height // rows
                for y in range(rows):
                    for x in range(cols):
                        yield sheet.crop((x*w, y*h, (x+1)*w, (y+1)*h))

        # SWARM projects (x,y) to (x-y,x+y), so Dragon's i is y and j is x.
        for sid in (757, 752):
            for n, frame in enumerate(frames(village / f"variants/{sid}.png", 4, 4)):
                if (n//4 if sid == 757 else n%4) == 0:
                    put(frame, 56, 288 - WALL_BASE_OFFSET)
        for frame in frames(village / "variants/179.png", 4, 4):
            put(frame, 72, 36)
        codes = metadata["rims"]
        if len(codes) != 47 or len(set(codes)) != 47 or codes[0] != 0 or any(not 0 <= c < 256 for c in codes):
            raise ValueError("Unexpected Dragon pond edge layout")
        for frame in list(frames(kit / "rims.png", 8, 6))[1:47]:
            put(frame, 72, 36)
        archive.writestr(ZipInfo("rims.txt"), " ".join(map(str, codes[1:])))
        for frame in frames(kit / "lotus.png", 7, 7):
            put(frame, *(v*4 for v in metadata["lotusPivot"]))
        for frame in frames(village / "variants/571.png", 8, 8):
            put(frame, 68, 80)
        for field in ("mist", "puddles", "glints"):
            with Image.open(kit / f"{field}.png") as mask:
                # Dragon fields store intensity, used here as coverage for vertex-tinted SDL quads.
                layer = Image.new("RGBA", mask.size, "white")
                layer.putalpha(mask)
                put(layer, 0, 0)
        assert len(index) == 226
        archive.writestr(ZipInfo("index.txt"), "".join(index))
    output.write_bytes(data.getvalue())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dragon", type=Path, help="Dragon's local output directory")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.dragon, args.output)

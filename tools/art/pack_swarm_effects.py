"""Pack SWARM's transparent field and pickup sheets with the battle art pipeline."""

import argparse
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile, ZipInfo

from PIL import Image

from tools.art.pack_battle_vfx import cell, encode, load_paint


def pack(fields: Path, pickups: Path, output: Path) -> None:
    # In Swarm::EffectArt order. Keep the frequently batched drops on one small atlas.
    sheets = ((fields, 2, (256, 256, 192, 192)),
              (pickups, 3, (40, 40, 40, 72, 72, 72, 88, 224, 256)))
    data = BytesIO()
    with ZipFile(data, "w") as archive:
        for path, side, sizes in sheets:
            sheet = load_paint(path)
            if sheet.width != sheet.height or sheet.width % side:
                raise ValueError(f"{path.name}: expected {side} by {side} square sprites")
            for i, size in enumerate(sizes):
                frame = cell(sheet, i % side, i // side, side, side)
                if frame.getchannel("A").getextrema()[1] == 0:
                    raise ValueError(f"{path.name}: empty cell {i}")
                blob = encode(frame.resize((size, size), Image.Resampling.LANCZOS))
                archive.writestr(ZipInfo(f"{len(archive.filelist)}.webp"), blob)
    output.write_bytes(data.getvalue())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fields", type=Path)
    parser.add_argument("pickups", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.fields, args.pickups, args.output)

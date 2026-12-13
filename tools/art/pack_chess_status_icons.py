"""將戰鬥狀態圖集打包為可著色的透明圖示。"""

import argparse
import zipfile
from io import BytesIO
from pathlib import Path

from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[2]
ATLAS = ROOT / "tmp/asset-sources/status-icons/atlas.png"
ARCHIVE = ROOT / "assets/resource/chess-status.zip"
PREVIEW = ROOT / "output/status-icons/preview.png"
# 順序與 BattleEffectIcon 相同；不要依名稱排序。
NAMES = (
    "poison", "bleed", "stun", "mp-blocked", "cold-poison", "withered-bone",
    "seven-star-mark", "neutralize-force", "blinded", "next-attack-miss", "damage-block", "single-hit-cap",
    "battle-spirit", "true-qi", "poison-explosion", "shadowless", "sword-guard", "critical",
    "berserk", "shield", "health", "attack", "defence", "speed",
)


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(prog="kys-tools pack-status", description=__doc__)
    parser.add_argument("--atlas", type=Path, default=ATLAS, help="Source PNG containing 6 × 4 status icons.")
    parser.add_argument("--output", type=Path, default=ARCHIVE, help="Defaults to assets/resource/chess-status.zip.")
    args = parser.parse_args(argv)
    atlas = Image.open(args.atlas).convert("RGB")
    preview = Image.new("RGBA", (6 * 112, 4 * 112), (25, 23, 22, 255))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    packed = BytesIO()
    with zipfile.ZipFile(packed, "w", compression=zipfile.ZIP_STORED) as archive:
        for index, name in enumerate(NAMES):
            column, row = index % 6, index // 6
            bounds = (
                round(column * atlas.width / 6) + 4,
                round(row * atlas.height / 4) + 4,
                round((column + 1) * atlas.width / 6) - 4,
                round((row + 1) * atlas.height / 4) - 4,
            )
            mask = ImageOps.grayscale(atlas.crop(bounds))
            mask = mask.point(lambda value: 255 if value >= 128 else 0)
            bounds = mask.getbbox()
            assert bounds, name
            mask = mask.crop(bounds)
            mask.thumbnail((80, 80), Image.Resampling.LANCZOS)
            alpha = Image.new("L", (96, 96))
            alpha.paste(mask, ((96 - mask.width) // 2, (96 - mask.height) // 2))
            glyph = Image.new("RGBA", alpha.size, (255, 255, 255, 0))
            glyph.putalpha(alpha)
            output = BytesIO()
            glyph.save(output, format="WEBP", lossless=True, method=6)
            archive.writestr(f"{index}.webp", output.getvalue())
            tinted = Image.new("RGBA", glyph.size, (221, 200, 141, 255))
            tinted.putalpha(alpha)
            preview.alpha_composite(tinted, (column * 112 + 8, row * 112 + 8))
    args.output.write_bytes(packed.getvalue())
    PREVIEW.parent.mkdir(parents=True, exist_ok=True)
    preview.save(PREVIEW)
    print(f"Packed {len(NAMES)} icons into {args.output}")


if __name__ == "__main__":
    main()

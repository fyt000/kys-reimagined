"""把操作剪影、封禁與導覽圖示併入整備圖示包。"""

import argparse
import zipfile
from io import BytesIO
from pathlib import Path

from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[2]
ARCHIVE = ROOT / "assets/resource/chess-preparation.zip"
PREVIEW = ROOT / "output/preparation-icons/utility-preview.png"
NAMES = ("character", "formation", "load", "save", "search", "transfer")
SOURCE_ICONS = {39: "ban", 40: "catalog", 41: "expedition", 42: "duel"}
CHARACTER_NAMES = ("luck", "victory", "light-strike", "heavy-strike", "ranged-strike")
ATTACK_FORM_NAMES = ("melee", "ranged", "fan", "ring", "chain")
# Map (icon_id, grid_col, grid_row): reuse existing Icon::Book (Neigong) and Icon::Ban (ForcedBan).
PROGRESSION_TAG_CELLS = (
    (57, 0, 0, "tag-equipment"),
    (58, 1, 0, "tag-talent-equipment"),
    (59, 1, 1, "tag-divine-shop"),
    (60, 2, 1, "tag-enemy-armed"),
)
BATTLE_NAMES = ("play", "pause", "speed", "camera-follow", "camera-free",
                "view-2d", "view-3d", "flag", "list", "map")


def encode_icon(glyph: Image.Image) -> bytes:
    output = BytesIO()
    glyph.save(output, format="WEBP", lossless=True, method=6)
    return output.getvalue()


def encode_tintable_icon(mask: Image.Image) -> bytes:
    mask = mask.point(lambda value: 255 if value >= 128 else 0)
    bounds = mask.getbbox()
    assert bounds
    mask = mask.crop(bounds)
    mask.thumbnail((80, 80), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (96, 96), (255, 255, 255, 0))
    alpha = Image.new("L", canvas.size)
    alpha.paste(mask, ((96 - mask.width) // 2, (96 - mask.height) // 2))
    canvas.putalpha(alpha)
    output = BytesIO()
    canvas.save(output, format="WEBP", lossless=False, quality=80, method=6, exact=True)
    return output.getvalue()


def mask_atlas_icons(atlas: Image.Image, names: tuple[str, ...], columns: int,
                     rows: int, first_id: int, size: int = 96) -> dict[str, bytes]:
    icons = {}
    for index, name in enumerate(names):
        column, row = index % columns, index // columns
        bounds = (round(column * atlas.width / columns) + 9,
                  round(row * atlas.height / rows) + 9,
                  round((column + 1) * atlas.width / columns) - 9,
                  round((row + 1) * atlas.height / rows) - 9)
        mask = ImageOps.grayscale(atlas.crop(bounds)).point(lambda value: 255 if value >= 128 else 0)
        bounds = mask.getbbox()
        assert bounds, name
        mask = mask.crop(bounds)
        mask.thumbnail((size * 5 // 6, size * 5 // 6), Image.Resampling.LANCZOS)
        glyph = Image.new("RGBA", (size, size), (255, 255, 255, 0))
        alpha = Image.new("L", glyph.size)
        alpha.paste(mask, ((size - mask.width) // 2, (size - mask.height) // 2))
        glyph.putalpha(alpha)
        icons[f"{first_id + index}.webp"] = encode_icon(glyph)
    return icons


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(prog="kys-tools pack-utility", description=__doc__)
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--utility-only", action="store_true", help="從原始三列圖集重打包人物、佈陣、讀檔、存檔、搜尋與調度圖示")
    selection.add_argument("--ban-only", action="store_true", help="只更新封禁圖示，保留現有操作圖示")
    selection.add_argument("--navigation-only", action="store_true", help="只更新圖簽、遠征與離線對戰圖示")
    selection.add_argument("--character-only", action="store_true", help="只更新賭運、勝場與武學類型圖示")
    selection.add_argument("--battle-only", action="store_true", help="只更新戰鬥控制圖示（29–38）")
    selection.add_argument("--help-only", action="store_true", help="只更新操作教學圖示")
    selection.add_argument("--attack-forms-only", action="store_true", help="只更新武學形態圖示（50–54）")
    selection.add_argument("--ultimate-only", action="store_true", help="只更新絕招圖示（21）")
    selection.add_argument("--bookmarks-only", action="store_true", help="只更新收藏圖示（55–56）")
    selection.add_argument("--progression-tags-only", action="store_true", help="只更新賽程標籤圖示（57–60）")
    parser.add_argument("--source", type=Path, default=ROOT / "tmp/asset-sources",
                        help="Root of the preparation, combat and character icon source folders.")
    parser.add_argument("--output", type=Path, default=ARCHIVE,
                        help="Write an updated copy of the tracked ZIP here.")
    args = parser.parse_args(argv)
    source_only = (args.utility_only or args.ban_only or args.navigation_only or args.character_only
                   or args.battle_only or args.help_only or args.attack_forms_only or args.ultimate_only
                   or args.bookmarks_only or args.progression_tags_only)
    new_icons = {}
    if args.utility_only or not source_only:
        atlas = Image.open(args.source / "chess-preparation/chess-utility-atlas.png").convert("RGB")
        # 原稿為 3×3；採用前兩列的六個圖示，第三列是生成時的額外變體。
        new_icons.update(mask_atlas_icons(atlas, NAMES, 3, 3, 22, size=192))
    if args.battle_only or not source_only:
        battle_atlas = Image.open(args.source / "battle-controls" / "atlas.png").convert("RGB")
        new_icons.update(mask_atlas_icons(battle_atlas, BATTLE_NAMES, 5, 2, 29))

    # 與既有圖示共用 96 像素畫布；保留生成來源的透明度及留白。
    if args.ban_only or args.navigation_only or not source_only:
        for icon_id, name in SOURCE_ICONS.items():
            if args.ban_only and name != "ban" or args.navigation_only and name == "ban":
                continue
            glyph = Image.open(args.source / "preparation-icons" / f"chess-{name}.webp").convert("RGBA")
            glyph = ImageOps.contain(glyph, (96, 96), Image.Resampling.LANCZOS)
            canvas = Image.new("RGBA", (96, 96))
            canvas.alpha_composite(glyph, ((96 - glyph.width) // 2, (96 - glyph.height) // 2))
            new_icons[f"{icon_id}.webp"] = encode_icon(canvas)

    if args.character_only or not source_only:
        atlas = Image.open(args.source / "chess-character-icons" / "atlas.png").convert("RGBA")
        for index, name in enumerate(CHARACTER_NAMES):
            glyph = Image.open(args.source / "chess-character-icons" / "luck.png").convert("RGBA") if name == "luck" else atlas.crop(
                (round(index * atlas.width / 5), 0, round((index + 1) * atlas.width / 5), atlas.height))
            bounds = glyph.getchannel("A").point(lambda alpha: 255 if alpha >= 128 else 0).getbbox()
            assert bounds, name
            glyph = glyph.crop(bounds)
            glyph.thumbnail((80, 80), Image.Resampling.LANCZOS)
            canvas = Image.new("RGBA", (96, 96))
            canvas.alpha_composite(glyph, ((96 - glyph.width) // 2, (96 - glyph.height) // 2))
            new_icons[f"{44 + index}.webp"] = encode_icon(canvas)

    if args.help_only or not source_only:
        glyph = Image.open(args.source / "chess-help/chess-help.png").convert("RGBA")
        alpha = glyph.getchannel("A")
        bounds = alpha.point(lambda value: 255 if value >= 16 else 0).getbbox()
        assert bounds, "help"
        alpha = alpha.crop(bounds)
        alpha.thumbnail((96, 96), Image.Resampling.LANCZOS)
        # 只保留生成圖示的透明度，色彩由共用 UI 樣式決定。
        canvas = Image.new("RGBA", (96, 96), (255, 255, 255, 0))
        mask = Image.new("L", canvas.size)
        mask.paste(alpha, ((96 - alpha.width) // 2, (96 - alpha.height) // 2))
        canvas.putalpha(mask)
        new_icons["49.webp"] = encode_icon(canvas)

    if args.attack_forms_only or not source_only:
        with Image.open(args.source / "chess-preparation/chess-attack-forms-atlas.png") as atlas:
            new_icons.update(mask_atlas_icons(atlas, ATTACK_FORM_NAMES, 3, 2, 50))

    if args.ultimate_only:
        with Image.open(args.source / "chess-preparation/chess-ultimate.png") as source:
            new_icons["21.webp"] = encode_tintable_icon(source.convert("RGBA").getchannel("A"))

    if args.bookmarks_only:
        with Image.open(args.source / "chess-preparation/chess-bookmarks.png") as source:
            alpha = source.convert("RGBA").getchannel("A")
        midpoint = alpha.width // 2
        new_icons["55.webp"] = encode_tintable_icon(alpha.crop((0, 0, midpoint, alpha.height)))
        new_icons["56.webp"] = encode_tintable_icon(alpha.crop((midpoint, 0, alpha.width, alpha.height)))

    if args.progression_tags_only:
        with Image.open(args.source / "chess-ui/progression-tags/progression_tag_icons_3x2.png") as atlas:
            gray = ImageOps.grayscale(atlas.convert("RGB"))
        cols, rows = 3, 2
        pad_x = max(8, gray.width // (cols * 20))
        pad_y = max(8, gray.height // (rows * 20))
        for icon_id, col, row, name in PROGRESSION_TAG_CELLS:
            cell = gray.crop((
                round(col * gray.width / cols) + pad_x,
                round(row * gray.height / rows) + pad_y,
                round((col + 1) * gray.width / cols) - pad_x,
                round((row + 1) * gray.height / rows) - pad_y,
            ))
            new_icons[f"{icon_id}.webp"] = encode_tintable_icon(cell)

    with zipfile.ZipFile(ARCHIVE) as source:
        existing = {entry.filename: source.read(entry) for entry in source.infolist()
                    if entry.filename not in new_icons}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.output, "w", compression=zipfile.ZIP_STORED) as destination:
        for name, content in (*existing.items(), *new_icons.items()):
            destination.writestr(name, content)
    packed = existing | new_icons
    preview_ids = [icon_id for icon_id in (*range(21, 28), *range(29, 39), *SOURCE_ICONS, *range(44, 57)) if f"{icon_id}.webp" in packed]
    preview = Image.new("RGBA", (len(preview_ids) * 112, 112), (25, 23, 22, 255))
    for index, icon_id in enumerate(preview_ids):
        glyph = Image.open(BytesIO(packed[f"{icon_id}.webp"])).convert("RGBA")
        glyph.thumbnail((96, 96), Image.Resampling.LANCZOS)
        tinted = Image.new("RGBA", glyph.size, (221, 200, 141, 255))
        tinted.putalpha(glyph.getchannel("A"))
        preview.alpha_composite(tinted, (index * 112 + 8, 8))
    PREVIEW.parent.mkdir(parents=True, exist_ok=True)
    preview.save(PREVIEW)
    print(f"Packed {len(new_icons)} icons into {args.output}")


if __name__ == "__main__":
    main()

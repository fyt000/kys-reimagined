"""Frame accurate contact sheets for one movie or matched times across two cuts."""

from contextlib import ExitStack
from math import ceil

from .media import VideoReader


def sheet(video, output, samples=8, other=None):
    from PIL import Image, ImageDraw, ImageFont, ImageOps

    if not 1 <= samples <= 120:
        raise ValueError("Use 1 to 120 samples")
    if output.suffix.lower() != ".png":
        raise ValueError("Choose a .png for the contact sheet")
    sources = [video, other] if other else [video]
    with ExitStack() as stack:
        readers = [stack.enter_context(VideoReader(source)) for source in sources]
        end = min((reader.length - 1) / reader.rate for reader in readers)
        times = [end * i / max(1, samples - 1) for i in range(samples)]
        width, height = (480, 270) if not other else (640, 360)
        columns = 2 if other else min(3, samples)
        rows = samples if other else ceil(samples / columns)
        paper = Image.new("RGB", (columns * width, rows * (height + 26)), "#161719")
        draw = ImageDraw.Draw(paper)
        font = ImageFont.load_default(size=15)
        for i, time in enumerate(times):
            for j, reader in enumerate(readers):
                x = (j if other else i % columns) * width
                y = (i if other else i // columns) * (height + 26)
                n = round(time * reader.rate)
                rgb = Image.fromarray(reader[n][:, :, 2::-1].copy())
                tile = ImageOps.contain(rgb, (width, height), Image.Resampling.LANCZOS)
                paper.paste(tile, (x + (width - tile.width) // 2, y + (height - tile.height) // 2))
                label = (
                    f"{'AB'[j]}    {float(n / reader.rate):07.3f}s    frame {n}    {float(reader.rate):g} fps"
                )
                draw.text((x + 10, y + height + 4), label, font=font, fill="#efece6")
        output.parent.mkdir(parents=True, exist_ok=True)
        paper.save(output)
    print(output)

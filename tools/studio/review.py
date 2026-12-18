"""Frame accurate contact sheets for one movie or matched times across two cuts."""

from contextlib import ExitStack
from math import ceil

from .capture import load_take
from .media import VideoReader


def check_takes(before, after):
    """Check every frame, including transitions between sheet samples."""
    import cv2

    a, b = (load_take(path)[0] for path in (before, after))
    ignore = {"checkout", "version", "host_sha256", "sha256"}
    changed = sorted(k for k in (a.keys() | b.keys()) - ignore if a.get(k) != b.get(k))
    if changed:
        raise ValueError(f"Take metadata differs in {', '.join(changed)}")
    with VideoReader(before) as left, VideoReader(after) as right:
        if left.length != a["frames"] or right.length != b["frames"] or left.rate != 60 or right.rate != 60:
            raise ValueError("Take duration or frame rate disagrees with the recording")
        for i in range(left.length):
            x, y = left[i], right[i]
            if x.shape != y.shape or cv2.norm(x, y, cv2.NORM_INF) > 2:
                raise ValueError(f"First visual difference at frame {i}")
    print(f"Matched game state and {a['frames']} frames")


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

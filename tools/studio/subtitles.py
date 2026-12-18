"""SubRip cues on a common frame clock."""


def stamp(frame, fps):
    ms = round(frame * 1000 / fps)
    return f"{ms // 3600000:02d}:{ms // 60000 % 60:02d}:{ms // 1000 % 60:02d},{ms % 1000:03d}"


def write_subtitles(path, cues, fps=60):
    blocks = []
    for i, (start, end, text) in enumerate(sorted(cues), 1):
        blocks.append(f"{i}\n{stamp(start, fps)} --> {stamp(end, fps)}\n{text}")
    path.write_text("\n\n".join(blocks) + "\n", encoding="utf-8-sig")

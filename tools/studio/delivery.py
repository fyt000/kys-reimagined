"""Stream a sequence of BGR frames to FFmpeg without raw intermediates."""

from __future__ import annotations

import json
import subprocess
from dataclasses import dataclass
from pathlib import Path
from tempfile import TemporaryDirectory


@dataclass(frozen=True)
class Profile:
    width: int
    height: int
    fps: int
    quality: int
    maxrate: int


PROFILES = {
    "master": Profile(1920, 1080, 60, 16, 38000),
    "share": Profile(1280, 720, 60, 22, 11000),
    "preview": Profile(1152, 648, 30, 20, 9000),
    "vertical": Profile(1080, 1920, 60, 17, 28000),
}


def filters(width, height, profile):
    size = f"{profile.width}:{profile.height}"
    if profile.height > profile.width and width > height:
        # Preserve the whole board and subtitles in the foreground.
        geometry = (
            f"split=2[bg][fg];[bg]scale={size}:force_original_aspect_ratio=increase,"
            f"crop={size},gblur=sigma=34,eq=brightness=-0.24[bg];"
            f"[fg]scale={profile.width}:-2[fg];[bg][fg]overlay=(W-w)/2:(H-h)/2:format=rgb,"
        )
    else:
        geometry = (
            f"scale={size}:flags=lanczos," if (width, height) != (profile.width, profile.height) else ""
        )
    return geometry + (
        "scale=iw:ih:in_range=full:out_range=tv:out_color_matrix=bt709:"
        "flags=bicubic+accurate_rnd+full_chroma_int,format=yuv420p"
    )


def encode(path, render, start, stop, profile, *, audio=None, title="", comment="", fps=60):
    if not 0 <= start < stop or fps % profile.fps:
        raise ValueError("Invalid frame range or sampling rate")
    first = render(start)
    h, w, channels = first.shape
    if channels != 3 or first.dtype.name != "uint8":
        raise ValueError("Expected 8-bit BGR frames")
    step = fps // profile.fps
    args = [
        "ffmpeg",
        "-v",
        "error",
        "-y",
        "-f",
        "rawvideo",
        "-pixel_format",
        "bgr24",
        "-video_size",
        f"{w}x{h}",
        "-framerate",
        str(profile.fps),
        "-i",
        "pipe:0",
    ]
    if audio:
        args += [
            "-ss",
            str(start / fps),
            "-t",
            str((stop - start) / fps),
            "-i",
            str(audio),
            "-map",
            "0:v",
            "-map",
            "1:a",
            "-c:a",
            "aac",
            "-ar",
            "48000",
            "-ac",
            "2",
            "-b:a",
            "320k",
            "-metadata:s:a:0",
            "language=zxx",
        ]
    args += [
        "-vf",
        filters(w, h, profile),
        "-c:v",
        "libx264",
        "-preset",
        "veryfast" if profile == PROFILES["preview"] else "slow",
        "-crf",
        str(profile.quality),
        "-threads",
        "11",
        "-profile:v",
        "high",
        "-maxrate",
        f"{profile.maxrate}k",
        "-bufsize",
        f"{min(72000, profile.maxrate * 2)}k",
        "-g",
        str(profile.fps * 3),
        "-x264-params",
        "colorprim=bt709:transfer=bt709:colormatrix=bt709",
        "-colorspace",
        "bt709",
        "-color_primaries",
        "bt709",
        "-color_trc",
        "bt709",
        "-color_range",
        "tv",
        "-video_track_timescale",
        "60000",
        "-movflags",
        "+faststart",
        "-metadata",
        "title=" + title,
        "-metadata",
        "comment=" + comment,
        "-metadata:s:v:0",
        "language=zho",
    ]
    path.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=path.parent) as stage:
        temp = Path(stage) / path.name
        with subprocess.Popen([*args, str(temp)], stdin=subprocess.PIPE, bufsize=10**7) as proc:
            for n in range(start, stop, step):
                image = first if n == start else render(n)
                if image.shape != first.shape or image.dtype != first.dtype:
                    raise ValueError(f"Frame {n} changed size or format")
                proc.stdin.write(memoryview(image))
                if (n - start) % (fps * 10) == 0:
                    print(f"{path.name}  {(n - start) / fps:g}/{(stop - start) / fps:g}s", flush=True)
            proc.stdin.close()
            if proc.wait():
                raise ValueError(f"FFmpeg failed to encode {path}")
        verify_movie(temp, len(range(start, stop, step)), require_audio=audio is not None)
        temp.replace(path)


def verify_movie(path: Path, expected_frames=None, *, require_audio=False):
    """Check frame timing, decode error handling and separate stream durations."""
    info = json.loads(
        subprocess.check_output(
            ["ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", str(path)]
        )
    )
    video = next((s for s in info["streams"] if s["codec_type"] == "video"), None)
    if video is None:
        raise ValueError("No video stream")
    audio = next((s for s in info["streams"] if s["codec_type"] == "audio"), None)
    if require_audio and not audio:
        raise ValueError("Missing audio")
    import av

    with av.open(str(path)) as container:
        stream = container.streams.video[0]
        stream.cctx.thread_type = "AUTO"
        stream.cctx.thread_count = 8
        rate = stream.average_rate
        frames = 0
        for frame in container.decode(stream):
            if frame.pts is None or abs(float(frame.pts * frame.time_base - frames / rate)) > 0.00051:
                raise ValueError(f"Nonuniform timestamp at frame {frames}")
            if frame.is_corrupt:
                raise ValueError(f"Corrupt video frame {frames}")
            frames += 1
    total = expected_frames if expected_frames is not None else int(video.get("nb_frames", frames))
    if not frames or frames != total:
        raise ValueError(f"Decoded {frames} frames, expected {total}")
    seconds = float(frames / rate)
    if abs(float(info["format"]["duration"]) - seconds) > 0.04:
        raise ValueError("Container duration mismatch")
    if audio:
        if abs(float(audio.get("duration", seconds)) - seconds) > 0.04:
            raise ValueError("Audio duration mismatch")
        subprocess.run(
            ["ffmpeg", "-v", "error", "-xerror", "-i", str(path), "-map", "0:a", "-f", "null", "-"],
            check=True,
        )
    print(f"{path.name}  {video['width']}x{video['height']}  {rate} fps  {frames} frames  {seconds:.3f}s")
    return frames

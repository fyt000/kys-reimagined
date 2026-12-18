"""Lossless capture sources, frame addressing and integrity checks."""

from __future__ import annotations

import hashlib
import json
from collections import OrderedDict
from pathlib import Path


def sha256(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_file(path: Path, expected: str) -> None:
    if sha256(path) != expected:
        raise ValueError(f"Source checksum mismatch for {path}")


class Footage:
    """One project per directory. Source media never doubles as a render destination."""

    def __init__(self, directory: Path, manifest: Path):
        self.directory = directory
        self.manifest = json.loads(manifest.read_text(encoding="utf-8"))
        self.clips = self.manifest["clips"]
        self.readers = OrderedDict()

    def verify(self) -> None:
        for name, record in self.clips.items():
            verify_file(self.directory / "media" / f"{name}.mkv", record["sha256"])
        for path, digest in self.manifest["files"].items():
            verify_file(self.directory / path, digest)

    def reader(self, name):
        if name not in self.readers:
            if len(self.readers) == 4:
                self.readers.popitem(last=False)[1].close()
            self.readers[name] = VideoReader(self.directory / "media" / f"{name}.mkv")
        self.readers.move_to_end(name)
        return self.readers[name]

    def close(self):
        while self.readers:
            self.readers.popitem()[1].close()

    def frame(self, name, number):
        record = self.clips[name]
        index = number - record["first"]
        if not 0 <= index < record["frames"]:
            raise ValueError(f"{name} has no source frame {number}")
        return self.reader(name)[index]

    def image(self, name, number):
        from PIL import Image

        return Image.fromarray(self.frame(name, number)[:, :, 2::-1].copy())


class VideoReader:
    """Seek on jumps, decode sequential frames in order including transition handles."""

    def __init__(self, path: Path):
        import av

        self.video = av.open(str(path))
        if not self.video.streams.video:
            self.video.close()
            raise ValueError(f"No video in {path}")
        self.track = self.video.streams.video[0]
        self.track.cctx.thread_count = 3
        self.frames = self.video.decode(self.track)
        self.rate = self.track.average_rate
        self.index = -1
        self.frame = None

    @property
    def length(self):
        if self.track.frames:
            return self.track.frames
        if self.video.duration:
            return round(self.video.duration * self.rate / 1_000_000)
        raise ValueError(f"Unknown duration for {self.video.name}")

    def close(self):
        self.frames.close()
        self.video.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def __getitem__(self, index):
        if index == self.index and self.frame is not None:
            return self.frame
        if index < self.index or index - self.index > 240:
            pts = int(index / (self.rate * self.track.time_base))
            self.video.seek(pts, stream=self.track, backward=True, any_frame=False)
            self.frames = self.video.decode(self.track)
        for frame in self.frames:
            current = round(frame.pts * frame.time_base * self.rate)
            if current == index:
                self.frame = frame.to_ndarray(format="bgra")
                self.index = index
                return self.frame
            if current > index:
                break
        raise ValueError(f"Missing frame {index} in {self.video.name}")

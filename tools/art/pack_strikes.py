"""Bake the directional melee layers. Run python -m tools.art.pack_strikes
with Node.js and @napi-rs/canvas 0.1.80 available to paint_strikes.cjs.
"""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from PIL import Image

from tools.art.pack_battle_vfx import (
    ROOT, HiDpiFrames, encode, read_packaged_clips, write_vfx_zip,
)

LAYER_SCALE = {'pose': 4 / 3, 'strike': 1.5, 'emblem': .64}
# Size both layers around their shared pivot without losing source detail.
DISPLAY_SCALE = .85


def encode_layer(directory, eft, phase, count, pivot):
    """Downsample premultiplied color, trimming on logical pixel boundaries."""
    frames = HiDpiFrames()
    anchors = []
    for index in range(count):
        with Image.open(directory / f'{eft}-{phase}-{index}.png') as raw:
            # Author at 4x. Spend more texels on anatomy than on the translucent
            # moving brush. Compensate for the sampling rate in the clip scale.
            scale = LAYER_SCALE[phase]
            size = (round(raw.width / (2 * scale)), round(raw.height / (2 * scale)))
            image = raw.convert('RGBa').resize(size, Image.Resampling.LANCZOS).convert('RGBA')
        left, top, right, bottom = image.getchannel('A').getbbox()
        left, top = left // 2 * 2, top // 2 * 2
        frames.append(encode(image.crop((left, top, right + right % 2, bottom + bottom % 2))))
        anchors.append((round(pivot[0] / scale) - left // 2, round(pivot[1] / scale) - top // 2))
    return frames, anchors


def pack(directory, destination, eft, subject):
    target = destination / f'{eft}.zip'
    meta, clips = read_packaged_clips(target)
    if subject in ('pose', 'animation'):
        # Directional subjects select one azimuth. Animated ones advance
        # once per frame of the 14-frame melee strike.
        phase, other, count = ('pose', 'emblem', 32) if subject == 'pose' else ('emblem', 'pose', 14)
        clips.pop(other, None)
        meta['phases'].pop(other, None)
        clips[phase] = encode_layer(directory, eft, phase, count, (40, 40))
    elif subject != 'emblem' or 'pose' in clips:
        raise ValueError(f'{eft}: expected an original animal painting for an emblem')
    elif 'emblem' not in clips:
        # Preserve the original moving wing and serpent paintings and center their pivots.
        frames, anchors = clips['strike']
        clips['emblem'] = frames, [(38, 38)] * len(anchors)
    clips['strike'] = encode_layer(directory, eft, 'strike', 10, (78, 42))
    cursor = 0
    for phase, (frames, _) in clips.items():
        info = meta['phases'].setdefault(phase, {})
        if phase in LAYER_SCALE:
            scale = DISPLAY_SCALE * LAYER_SCALE[phase]
            info.update(scale=[scale, scale], alpha=.80 if phase == 'strike' else 1.)
        info.update(start=cursor, count=len(frames))
        cursor += len(frames)
    write_vfx_zip(target, clips.items(), meta)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--destination', type=Path, default=ROOT / 'assets/resource/battle_vfx')
    args = parser.parse_args()
    (ROOT / 'tmp').mkdir(exist_ok=True)
    with TemporaryDirectory(dir=ROOT / 'tmp') as scratch:
        directory = Path(scratch)
        manifest = subprocess.check_output(['node', Path(__file__).with_name('paint_strikes.cjs'), directory])
        with ThreadPoolExecutor(max_workers=4) as pool:
            tasks = [pool.submit(pack, directory, args.destination, int(eft), subject)
                     for eft, subject in json.loads(manifest).items()]
            for task in tasks:
                task.result()


if __name__ == '__main__':
    main()

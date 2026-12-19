"""Paint projectile or melee contact frames in existing VFX packages at 2×."""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from PIL import Image

from tools.art.pack_battle_vfx import (
    CONTACT_ROWS, MELEE, ROOT, HiDpiFrames, cell, configured_independent_vfx_ids, encode, load_paint,
    painted_key, read_packaged_clips, write_vfx_zip,
)
from tools.content.chess_yaml_data import load_magics

# The original painted key supplies texture for these procedural contacts.
MELEE_BRUSHES = {241: 'ivory', 281: 'venom', 509: 'fire', 521: 'spray', 525: 'petals'}
MELEE_SCALES = {224: 1.24}  # Clear the ring already painted on the palm.


def melee_ids(magics):
    return {m['特效ID'] for m in magics if m['攻擊形態'] == MELEE and m['特效ID'] > 0}


def projectile_ids(magics, independent):
    # The combination attack 七星歸一 has no martial-art row of its own.
    return {m['特效ID'] for m in magics if m['攻擊形態'] == 0 and m['特效ID'] > 0} | independent


def contact_brush(source, motif):
    page, row = CONTACT_ROWS[motif]
    sprite = cell(load_paint(source / f'contact-forms-{page}.png'), 1, row, 4, 6)
    return painted_key(sprite, sprite.size)


def layout(clip):
    frames, anchors = clip
    if len(set(anchors)) != 1:
        raise ValueError('The contact pivot must be fixed throughout the clip')
    with Image.open(BytesIO(frames[0])) as frame:
        density = 2 if isinstance(frames, HiDpiFrames) else 1
        return [frame.width // density, frame.height // density, *anchors[0], len(frames)]


def pack(directory, target, meta, clips, slot='impact', scale=None):
    template = clips.get(slot, clips['impact'])
    original, anchors = template
    width, height, x, y, count = layout(template)
    frames = HiDpiFrames()
    for i in range(count):
        with Image.open(directory / f'{target.stem}-{i}.png') as image:
            if image.size != (2 * width, 2 * height):
                raise ValueError(f'{target.stem}-{i}: unexpected contact canvas')
            alpha = image.getchannel('A')
            bounds = alpha.getbbox()
            if not bounds or min(bounds[:2]) == 0 or bounds[2] == image.width or bounds[3] == image.height:
                raise ValueError(f'{target.stem}-{i}: empty or clipped impact')
            # At double playback speed either sample can be the first displayed hit.
            if i < 2 and not alpha.getpixel((2 * x, 2 * y)):
                raise ValueError(f'{target.stem}-{i}: missing contact at the pivot')
            frames.append(encode(image))
    phases = meta['phases']
    if slot not in clips:
        start = sum(len(images) for images, _ in clips.values())
        phases[slot] = dict(phases['impact'], start=start)
    elif isinstance(original, HiDpiFrames) and original == frames and (
            scale is None or phases[slot]['scale'] == [scale, scale]):
        return
    if scale is not None:
        phases[slot]['scale'] = [scale, scale]
    clips[slot] = frames, anchors
    write_vfx_zip(target, clips.items(), meta)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--destination', type=Path, default=ROOT / 'assets/resource/battle_vfx')
    parser.add_argument('--source', type=Path, default=ROOT / 'tmp/asset-sources/battle-vfx-inventory',
                        help='Original contact sheets for textured melee impacts')
    parser.add_argument('--melee', action='store_true', help='Paint all configured melee contacts')
    parser.add_argument('--eft', type=int, nargs='+')
    args = parser.parse_args()
    magics = load_magics().values()
    available = melee_ids(magics) if args.melee else projectile_ids(
        magics, configured_independent_vfx_ids(ROOT / 'config'))
    # Equipment can deliver even a melee-only skill as a ranged attack.
    slot = 'meleeImpact' if args.melee else 'impact'
    ids = set(args.eft or available)
    if ids - available:
        parser.error(f'No matching contact art for {sorted(ids - available)}')
    packages = {}
    manifest = {}
    for eft in sorted(ids):
        path = args.destination / f'{eft}.zip'
        meta, clips = read_packaged_clips(path)
        scale = MELEE_SCALES.get(eft) if args.melee else None
        packages[path] = meta, clips, slot, scale
        manifest[eft] = layout(clips.get(slot, clips['impact']))
    (ROOT / 'tmp').mkdir(exist_ok=True)
    with TemporaryDirectory(dir=ROOT / 'tmp') as scratch:
        if args.melee:
            for eft in ids & MELEE_BRUSHES.keys():
                motif = MELEE_BRUSHES[eft]
                texture = f'{motif}.png'
                contact_brush(args.source, motif).save(Path(scratch) / texture)
                manifest[eft].append(texture)
        subprocess.run(['node', Path(__file__).with_name('paint_impacts.cjs'), scratch,
                        json.dumps(manifest), 'melee' if args.melee else 'ranged'], check=True)
        with ThreadPoolExecutor(max_workers=4) as pool:
            jobs = [pool.submit(pack, Path(scratch), path, *package) for path, package in packages.items()]
            for job in jobs:
                job.result()


if __name__ == '__main__':
    main()

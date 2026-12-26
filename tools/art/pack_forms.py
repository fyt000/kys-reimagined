"""Repaint chain and ring layers in existing battle VFX packages."""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from PIL import Image

from tools.art.pack_battle_vfx import (
    CHAIN, PHASES, PROCEDURAL_CASTS, RING, ROOT, HiDpiFrames, encode, read_packaged_clips, set_spark_orientation, write_vfx_zip,
)
from tools.content.chess_yaml_data import load_magics

# EFT: (light colour, contact duration in presentation frames).
# A missing colour keeps the package's original light.
CHAINS = {
    245: (None, 9),               # 彈指神通
    374: ([94, 152, 255], 10),   # 幻陰指
    338: ([165, 108, 255], 9),   # 雷震劍法
    305: ([97, 222, 237], 11),   # 兩儀劍法
    689: ([255, 224, 153], 11),  # 神門十三劍
    370: ([248, 185, 77], 12),   # 七星劍法
    485: ([82, 232, 163], 12),   # 持瑤琴
    557: ([238, 78, 105], 10),   # 陰陽倒亂刃
    489: (None, 11),              # 銀索金鈴
    285: (None, 12),              # Shared star art and collapse for the siphon ring.
    241: (None, 10),              # 逆運真經
    493: ([180, 113, 255], 11),  # 九陰神功
    378: ([44, 222, 149], 11),   # 玉簫劍法
    481: ([53, 162, 217], 9),    # 玄冥神掌
    394: ([230, 164, 69], 12),   # 棋盤招式
}
# The regular impact is also used by other attack forms or a bell pull.
SHARED_CONTACTS = {241, 245, 285, 489}
# EFT: (light colour, world width, turns per cast, animation cycles)
RINGS = {
    390: ([255, 126, 34], 58, .19, 1),
    362: ([124, 192, 217], 87 * .75, .41, 2),
    269: ([217, 175, 107], 45, 0, 2),
    529: ([177, 152, 255], 58, -.12, 2),  # 小無相功
    533: ([72, 207, 166], 58, .26, 2),
    673: ([112, 237, 182], 42, .10, 1),  # 越女劍法
    537: ([196, 138, 240], 55, -.16, 2),
    350: ([95, 193, 255], 57, .08, 2),
    613: ([255, 154, 154], 56, -.11, 2),
    593: ([164, 198, 54], 55, .045, 2),
    617: ([233, 113, 46], 52, -.09, 2),
    657: ([196, 148, 193], 64, .32, 1),
    505: ([103, 129, 255], 61, -.14, 2),
    366: ([245, 167, 53], 58, .135, 2),
    297: ([237, 211, 141], 50, -.05, 2),
    346: ([255, 178, 88], 60, .16, 2),   # 天山六陽掌
    677: ([185, 105, 255], 68, .14, 1),  # 吸星大法
    681: ([86, 214, 245], 66, -.15, 1),  # 北冥神功
}
TRANSFER_RINGS = {346, 677, 681}


def layers(eft):
    if eft in TRANSFER_RINGS:
        return {'wave': 16, 'link': 12, 'spark': 12}
    clips = {'wave': 16} if eft in RINGS else {'link': 12, 'impact': 16, **({'spark': 12} if eft != 481 else {})}
    if eft in PROCEDURAL_CASTS:
        clips['cast'] = PROCEDURAL_CASTS[eft][0]
    return clips


def pack(scratch, destination, eft):
    target = destination / f'{eft}.zip'
    if eft == 677 and not target.exists():
        # Retain the old star cast and collapse without carrying over the chain delivery.
        meta, clips = read_packaged_clips(destination / '285.zip')
        clips = {phase: clips['chainImpact' if phase == 'impact' else phase] for phase in PHASES}
        meta['phases'] = {phase: meta['phases'][phase] for phase in PHASES}
        meta.pop('sparkTurns', None)
        meta.pop('chainImpactFrames', None)
    elif eft == 681 and not target.exists():
        # Seed 北冥神功's cast and contact layers from the cerulean water package.
        meta, clips = read_packaged_clips(destination / '350.zip')
        clips = {phase: clips[phase] for phase in PHASES}
        meta['phases'] = {phase: meta['phases'][phase] for phase in PHASES}
        meta.pop('ring', None)
    else:
        meta, clips = read_packaged_clips(target)
    if eft in RINGS:
        meta['light'], width, turns, cycles = RINGS[eft]
        meta['ring'] = dict(width=width, turns=turns, cycles=cycles)
    else:
        light, meta['chainImpactFrames'] = CHAINS[eft]
        if light:
            meta['light'] = light
    for phase, count in layers(eft).items():
        slot = 'chainImpact' if phase == 'impact' and eft in SHARED_CONTACTS else phase
        info = meta['phases'].setdefault(slot, dict(scale=[1., 1.], alpha=1.))
        anchor = {'link': (255, 24), 'wave': (32, 512), 'spark': (32, 24)}.get(phase, (80, 80))
        frames = HiDpiFrames()
        for i in range(count):
            with Image.open(scratch / f'{eft}-{phase}-{i}.png') as frame:
                frames.append(encode(frame))
        clips[slot] = frames, [anchor] * count
        if phase == 'link' and eft in CHAINS:
            info['scale'][1] = 1.65
        elif phase == 'impact':
            info['scale'] = [1.15, 1.15]
        elif phase == 'cast':
            _, scale, alpha = PROCEDURAL_CASTS[eft]
            info.update(scale=[scale, scale], alpha=alpha)
        elif phase == 'wave' and eft == 269:
            info['alpha'] = .81
    cursor = 0
    for phase, (frames, _) in clips.items():
        meta['phases'][phase].update(start=cursor, count=len(frames))
        cursor += len(frames)
    set_spark_orientation(meta, eft)
    write_vfx_zip(target, clips.items(), meta)


def check_coverage(magics):
    for form, catalogue in [(CHAIN, CHAINS), (RING, RINGS)]:
        missing = [m['名稱'] for m in magics if m['攻擊形態'] == form and m['特效ID'] not in catalogue]
        if missing:
            raise ValueError(f'Missing procedural VFX for {", ".join(missing)}')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--destination', type=Path, default=ROOT / 'assets/resource/battle_vfx')
    parser.add_argument('--eft', type=int, nargs='+', choices=[*CHAINS, *RINGS])
    args = parser.parse_args()
    if not args.eft:
        check_coverage(load_magics().values())
    ids = args.eft or [*CHAINS, *RINGS]
    manifest = {eft: layers(eft) for eft in ids}
    (ROOT / 'tmp').mkdir(exist_ok=True)
    with TemporaryDirectory(dir=ROOT / 'tmp') as scratch:
        subprocess.run(['node', Path(__file__).with_name('paint_forms.cjs'), scratch,
                        json.dumps(manifest)], check=True)
        with ThreadPoolExecutor(max_workers=4) as pool:
            jobs = [pool.submit(pack, Path(scratch), args.destination, eft) for eft in manifest]
            for job in jobs:
                job.result()


if __name__ == '__main__':
    main()

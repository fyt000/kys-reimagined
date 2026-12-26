import json
import unittest
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
from zipfile import ZipFile

from PIL import Image

from tools.art.bake_sprites import CHUNK, bake_pack, effect_sprites
from tools.art.vfx_viewer import discover_groups, load_animations, resolve_vfx_root
from tools.art.pack_forms import check_coverage, pack as pack_form
from tools.art.pack_impacts import contact_brush, layout, melee_ids, pack as pack_impact, projectile_ids
from tools.art.pack_strikes import pack as pack_strike
from tools.art.pack_battle_vfx import (
    CHAIN,
    COMMON_CLIPS,
    FAN,
    HiDpiFrames,
    MELEE,
    PHASES,
    RING,
    build_common_package,
    build_wugong_package,
    configured_independent_vfx_ids,
    encode,
    encode_clip,
    martial,
    painted_clips,
    read_clip_source,
    read_packaged_clips,
    sprite_light,
    update_common_from_sources,
)


def contact_sheet():
    sheet = Image.new('RGBA', (288, 576))
    for y in range(0, 576, 96):
        sheet.paste((20, 60, 240, 255), (12, y + 25, 55, y + 82))
    return sheet


class WugongPackingTests(unittest.TestCase):
    def test_projectile_selection_includes_shared_and_independent_art_once(self):
        forms = [{'特效ID': eft, '攻擊形態': form} for eft, form in
                 [(1, 0), (1, CHAIN), (2, RING), (3, 4), (-1, 0), (4, 0), (4, 0)]]
        self.assertEqual(projectile_ids(forms, {5}), {1, 4, 5})

    def test_melee_selection_includes_shared_art_but_skips_other_delivery_forms(self):
        forms = [{'特效ID': eft, '攻擊形態': form} for eft, form in
                 [(1, 0), (1, MELEE), (2, FAN), (3, MELEE), (3, MELEE), (4, CHAIN), (-1, MELEE)]]
        self.assertEqual(melee_ids(forms), {1, 3})

    def test_contact_brush_uses_the_bright_key_from_its_own_row(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            sheet = Image.new('RGBA', (256, 384))
            sheet.paste('red', (8, 134, 52, 189))
            sheet.paste('blue', (72, 134, 116, 189))
            sheet.paste('green', (74, 202, 123, 242))
            sheet.save(source / 'contact-forms-b.png')
            with patch('tools.art.pack_impacts.CONTACT_ROWS', {'fixture': ('b', 2)}):
                brush = contact_brush(source, 'fixture')
            self.assertEqual(brush.getpixel((32, 32)), (0, 0, 255, 255))
            self.assertEqual(brush.getpixel((0, 0))[3], 0)

    def test_projectile_repaint_keeps_the_hand_painted_flight_and_separate_hits(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            target = directory / '42.zip'
            source = Image.new('RGBA', (32, 24), 'blue')
            original = {phase: encode_clip([source], (5, 6), 2)
                        for phase in (*PHASES, 'link', 'spark', 'chainImpact', 'meleeImpact')}
            original['impact'] = encode_clip([source] * 3, (5, 6), 2)
            build_wugong_package(target, 42, original, chain_impact_frames=9, signature=True,
                                 light=[2, 17, 83], styles={'impact': ((.82, .82), .78)})
            meta, clips = read_packaged_clips(target)
            self.assertEqual(layout(clips['impact']), [16, 12, 5, 6, 3])
            for i in range(3):
                frame = Image.new('RGBA', source.size)
                frame.paste('gold', (7 + i, 10, 14 + i, 17))
                frame.save(directory / f'42-{i}.png')
            pack_impact(directory, target, meta, clips)
            after, repainted = read_packaged_clips(target)
            self.assertEqual(after, meta)
            impact, pivots = repainted.pop('impact')
            self.assertEqual(pivots, original.pop('impact')[1])
            self.assertIsInstance(impact, HiDpiFrames)
            self.assertEqual(len(set(impact)), 3)
            self.assertEqual(repainted, original)

    def test_melee_contact_inherits_the_original_pivot_and_survives_base_repacking(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            target = directory / '42.zip'
            source = Image.new('RGBA', (40, 32), 'blue')
            original = {phase: encode_clip([source], (5, 6), 2)
                        for phase in (*PHASES, 'strike', 'link', 'spark', 'chainImpact')}
            original['impact'] = encode_clip([source] * 3, (5, 6), 2)
            build_wugong_package(target, 42, original, chain_impact_frames=9,
                                 styles={'impact': ((.65, .72), .85)})
            meta, clips = read_packaged_clips(target)
            for i in range(3):
                frame = Image.new('RGBA', source.size)
                frame.paste('white', (6 + i, 8, 18, 16))
                frame.save(directory / f'42-{i}.png')
            pack_impact(directory, target, meta, clips, 'meleeImpact')
            updated, layers = read_packaged_clips(target)
            info = updated['phases']['meleeImpact']
            self.assertEqual(info, dict(updated['phases']['impact'], start=10))
            self.assertIn(info['start'], effect_sprites(updated))
            melee = layers.pop('meleeImpact')
            self.assertEqual(layers, original)
            self.assertIsInstance(melee[0], HiDpiFrames)
            self.assertEqual(melee[1], original['impact'][1])
            self.assertNotEqual(melee[0], original['impact'][0])
            pack_impact(directory, target, *read_packaged_clips(target), 'meleeImpact')
            self.assertEqual(read_packaged_clips(target), (updated, dict(original, meleeImpact=melee)))
            replacement = encode_clip([source], (7, 9), 2)
            with patch('tools.art.pack_battle_vfx.painted_clips', return_value={'impact': replacement}):
                martial(directory, directory, 42, {0, 4, CHAIN}, impact_only=True)
            repacked, layers = read_packaged_clips(target)
            self.assertEqual(layers['impact'], replacement)
            self.assertEqual(layers['meleeImpact'], melee)
            self.assertEqual(repacked['phases']['meleeImpact'], dict(info, start=8))

    def test_projectile_painter_checks_both_first_display_samples_before_writing(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            target = directory / '42.zip'
            source = Image.new('RGBA', (16, 16), 'blue')
            build_wugong_package(target, 42, {phase: encode_clip([source] * 2, (8, 8)) for phase in PHASES})
            before = target.read_bytes()
            for i in range(2):
                frame = Image.new('RGBA', (32, 32))
                frame.paste('red', (13 + i * 8, 12, 19 + i * 8, 21))
                frame.save(directory / f'42-{i}.png')
            with self.assertRaisesRegex(ValueError, 'missing contact at the pivot'):
                pack_impact(directory, target, *read_packaged_clips(target))
            self.assertEqual(target.read_bytes(), before)

    def test_full_form_pack_reports_missing_art_by_attack_form(self):
        fixture = [{'名稱': '甲', '特效ID': 245, '攻擊形態': CHAIN},
                   {'名稱': '乙', '特效ID': 269, '攻擊形態': RING},
                   {'名稱': '丙', '特效ID': 999, '攻擊形態': FAN}]
        check_coverage(fixture)
        fixture[0]['攻擊形態'] = RING
        with self.assertRaisesRegex(ValueError, '甲'):
            check_coverage(fixture)
        fixture[0]['特效ID'] = 999
        fixture[0]['攻擊形態'] = CHAIN
        with self.assertRaisesRegex(ValueError, '甲'):
            check_coverage(fixture)

    def test_chain_contact_is_independent_of_shared_impact(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (16, 16), 'gold')
            original = {name: encode_clip([sprite], (4, 4)) for name in (*PHASES, 'link', 'spark')}
            target = directory / '245.zip'
            build_wugong_package(target, 245, original, light=[12, 34, 56])
            for phase, count in [('impact', 16), ('spark', 12), ('link', 12)]:
                for i in range(count):
                    sprite.save(directory / f'245-{phase}-{i}.png')
            pack_form(directory, directory, 245)
            meta, clips = read_packaged_clips(target)
            self.assertEqual(meta['light'], [12, 34, 56])
            self.assertEqual(clips['impact'], original['impact'])
            self.assertEqual(len(clips['chainImpact'][0]), 16)
            self.assertIsInstance(clips['chainImpact'][0], HiDpiFrames)
            self.assertIn(meta['phases']['chainImpact']['start'], effect_sprites(meta))
            replacement = encode_clip([sprite], (7, 7))
            with patch('tools.art.pack_battle_vfx.painted_clips', return_value={'impact': replacement}):
                martial(directory, directory, 245, {0, CHAIN}, impact_only=True)
            updated, repacked = read_packaged_clips(target)
            self.assertEqual(repacked['impact'], replacement)
            self.assertEqual(repacked['chainImpact'], clips['chainImpact'])
            self.assertEqual(updated['chainImpactFrames'], meta['chainImpactFrames'])

    def test_siphon_ring_reuses_star_collapse_without_modifying_shared_art(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (16, 16), 'purple')
            source = directory / '285.zip'
            clips = {name: encode_clip([sprite], (4, 4)) for name in (*PHASES, 'link', 'spark')}
            clips['chainImpact'] = encode_clip([sprite], (7, 7))
            build_wugong_package(source, 285, clips, chain_impact_frames=12)
            original = source.read_bytes()
            layers = {
                'wave': (16, (128, 2048), (32, 512)),
                'link': (12, (512, 96), (255, 24)),
                'spark': (12, (128, 96), (32, 24)),
            }
            for phase, (count, size, _) in layers.items():
                art = Image.new('RGBA', size, 'orchid' if phase == 'wave' else 'gold')
                for i in range(count):
                    art.save(directory / f'677-{phase}-{i}.png')
            for _ in range(2):
                pack_form(directory, directory, 677)
                meta, ring = read_packaged_clips(directory / '677.zip')
                self.assertEqual(set(ring), {*PHASES, *layers})
                self.assertEqual(ring['impact'], clips['chainImpact'])
                self.assertNotIn('chainImpactFrames', meta)
                self.assertNotIn('sparkTurns', meta)
                for phase, (count, size, anchor) in layers.items():
                    frames, anchors = ring[phase]
                    self.assertEqual(len(frames), count)
                    self.assertIsInstance(frames, HiDpiFrames)
                    self.assertEqual(anchors, [anchor] * count)
                    with Image.open(BytesIO(frames[0])) as frame:
                        self.assertEqual(frame.size, size)
                self.assertEqual(meta['phases']['link']['scale'], [1, 1])
                self.assertGreater(meta['ring']['width'], 0)
                self.assertEqual(source.read_bytes(), original)

    def test_beiming_ring_seeds_from_water_art_without_modifying_shared_package(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (16, 16), 'deepskyblue')
            source = directory / '350.zip'
            clips = {name: encode_clip([sprite], (4, 4)) for name in (*PHASES, 'wave')}
            build_wugong_package(source, 350, clips, light=[95, 193, 255])
            original = source.read_bytes()
            layers = {
                'wave': (16, (128, 2048), (32, 512)),
                'link': (12, (512, 96), (255, 24)),
                'spark': (12, (128, 96), (32, 24)),
            }
            for phase, (count, size, _) in layers.items():
                art = Image.new('RGBA', size, 'cyan')
                for i in range(count):
                    art.save(directory / f'681-{phase}-{i}.png')
            for _ in range(2):
                pack_form(directory, directory, 681)
                meta, ring = read_packaged_clips(directory / '681.zip')
                self.assertEqual(set(ring), {*PHASES, *layers})
                for phase in PHASES:
                    self.assertEqual(ring[phase], clips[phase])
                for phase, (count, size, anchor) in layers.items():
                    frames, anchors = ring[phase]
                    self.assertEqual(len(frames), count)
                    self.assertIsInstance(frames, HiDpiFrames)
                    self.assertEqual(anchors, [anchor] * count)
                    with Image.open(BytesIO(frames[0])) as frame:
                        self.assertEqual(frame.size, size)
                self.assertEqual(meta['phases']['link']['scale'], [1, 1])
                self.assertGreater(meta['ring']['width'], 0)
                self.assertEqual(source.read_bytes(), original)

    def test_procedural_forms_survive_base_sheet_updates(self):
        sprite = Image.new('RGBA', (16, 16), 'gold')
        for eft, form, phases in [(269, RING, {'cast': 16, 'wave': 16}),
                                  (346, RING, {'wave': 16, 'link': 12, 'spark': 12}),
                                  (529, RING, {'wave': 16}),
                                  (677, RING, {'wave': 16, 'link': 12, 'spark': 12}),
                                  (681, RING, {'wave': 16, 'link': 12, 'spark': 12}),
                                  (689, CHAIN, {'cast': 10, 'link': 12, 'spark': 12, 'impact': 16}),
                                  (394, CHAIN, {'link': 12, 'spark': 12, 'impact': 16})]:
            with self.subTest(eft=eft), TemporaryDirectory() as temp:
                directory = Path(temp)
                original = {name: encode_clip([sprite], (4, 4)) for name in (*PHASES, *phases)}
                target = directory / f'{eft}.zip'
                build_wugong_package(target, eft, original)
                for phase, count in phases.items():
                    for i in range(count):
                        sprite.save(directory / f'{eft}-{phase}-{i}.png')
                pack_form(directory, directory, eft)
                meta, clips = read_packaged_clips(target)
                self.assertEqual(clips['flight'], original['flight'])
                for phase, count in phases.items():
                    self.assertEqual(len(clips[phase][0]), count)
                    self.assertIsInstance(clips[phase][0], HiDpiFrames)
                if form == RING:
                    self.assertEqual(set(meta['ring']), {'width', 'turns', 'cycles'})
                    self.assertGreater(meta['ring']['width'], 0)
                    self.assertEqual(clips['wave'][1][0], (32, 512))
                    baked = directory / 'baked.zip'
                    bake_pack(target, baked, fighter=False)
                    with ZipFile(baked) as archive:
                        start = meta['phases']['wave']['start']
                        hd = set(map(int, archive.read('sprites@2x').split()))
                        self.assertTrue(set(range(start, start + 16)) <= hd)
                        for i, frame in enumerate(clips['wave'][0], start):
                            self.assertEqual(archive.read(f'{i}.webp'), frame)
                        self.assertEqual(sum(n.endswith('.webp') for n in archive.namelist()),
                                         sum(len(frames) for frames, _ in clips.values()))
                else:
                    self.assertGreater(meta['chainImpactFrames'], 0)
                    self.assertEqual(clips['link'][1][0], (255, 24))
                with patch('tools.art.pack_battle_vfx.painted_clips', return_value=dict(original)):
                    martial(directory, directory, eft, {form}, brushes_only=True)
                self.assertEqual(read_packaged_clips(target), (meta, clips))

    def test_directional_pack_keeps_time_and_view_indices_separate(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            brush = Image.new('RGBA', (480, 336), 'white')
            hand = Image.new('RGBA', (320, 320), 'gold')
            for index in range(10):
                brush.save(directory / f'42-strike-{index}.png')
            for index in range(32):
                hand.save(directory / f'42-pose-{index}.png')
            sprite = Image.new('RGBA', (16, 16), 'white')
            original = {phase: encode_clip([sprite], (4, 4), 2) for phase in (*PHASES, 'strike', 'wave', 'emblem')}
            target = directory / '42.zip'
            build_wugong_package(target, 42, original)
            pack_strike(directory, directory, 42, 'pose')
            meta, clips = read_packaged_clips(target)
            self.assertNotIn('emblem', meta['phases'])
            self.assertEqual(clips['wave'], original['wave'])
            self.assertEqual(meta['phases']['wave']['start'], 14)
            self.assertEqual(meta['phases']['pose']['start'], 15)
            self.assertEqual(len(clips['pose'][0]), 32)
            # Both the time strip and every directional view are ordinary
            # sprites. The intervening wave still needs its whole UV canvas.
            sprites = effect_sprites(meta)
            self.assertTrue(set(range(15, 47)) <= sprites)
            self.assertIn(meta['phases']['strike']['start'], sprites)
            self.assertNotIn(14, sprites)
            baked = directory / 'baked.zip'
            bake_pack(target, baked, fighter=False)
            with ZipFile(target) as raw, ZipFile(baked) as staged:
                for entry in ('vfx.json', 'index.txt', 'sprites@2x', '14.webp'):
                    self.assertEqual(staged.read(entry), raw.read(entry))
            self.assertEqual(clips['pose'][1][0], (30, 30))
            self.assertEqual(clips['strike'][1][0], (52, 28))
            # Both trimmed layers retain the same apparent pixel scale after packing.
            for phase, density in [('pose', 4 / 3), ('strike', 1.5)]:
                for scale in meta['phases'][phase]['scale']:
                    self.assertAlmostEqual(scale / density, .85)
            pack_strike(directory, directory, 42, 'pose')
            self.assertEqual(read_packaged_clips(target), (meta, clips))
            (directory / '42-pose-0.png').unlink()
            with self.assertRaises(FileNotFoundError):
                pack_strike(directory, directory, 42, 'pose')
            self.assertEqual(read_packaged_clips(target), (meta, clips))

    def test_animated_strike_replaces_static_views_and_keeps_each_spin_frame(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            target = directory / '42.zip'
            sprite = Image.new('RGBA', (16, 16), 'blue')
            original = {phase: encode_clip([sprite], (4, 4), 2) for phase in (*PHASES, 'pose', 'meleeImpact')}
            build_wugong_package(target, 42, original)
            for i in range(10):
                sprite.save(directory / f'42-strike-{i}.png')
            for i in range(14):
                frame = Image.new('RGBA', (320, 320))
                frame.paste('white', (96, 96, 224, 224))
                frame.paste('red', (100 + 7 * i, 112, 115 + 7 * i, 200))
                frame.save(directory / f'42-emblem-{i}.png')
            pack_strike(directory, directory, 42, 'animation')
            meta, clips = read_packaged_clips(target)
            self.assertNotIn('pose', meta['phases'])
            self.assertEqual(clips['meleeImpact'], original['meleeImpact'])
            frames, pivots = clips['emblem']
            self.assertIsInstance(frames, HiDpiFrames)
            self.assertEqual(len(set(frames)), 14)
            self.assertEqual(len(set(pivots)), 1)
            self.assertEqual(meta['phases']['emblem']['count'], 14)
            pack_strike(directory, directory, 42, 'animation')
            self.assertEqual(read_packaged_clips(target), (meta, clips))

    def test_emblem_migration_keeps_the_original_painting_across_rebakes(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            brush = Image.new('RGBA', (480, 336), 'white')
            for index in range(10):
                brush.save(directory / f'42-strike-{index}.png')
            frames = [Image.new('RGBA', (152, 152), color) for color in ('gold', 'red')]
            original = {phase: encode_clip(frames, (48, 36), 2) for phase in (*PHASES, 'strike')}
            target = directory / '42.zip'
            build_wugong_package(target, 42, original)
            pack_strike(directory, directory, 42, 'emblem')
            meta, clips = read_packaged_clips(target)
            self.assertNotIn('pose', meta['phases'])
            self.assertEqual(clips['emblem'], (original['strike'][0], [(38, 38), (38, 38)]))
            self.assertIsInstance(clips['emblem'][0], HiDpiFrames)
            self.assertEqual(len(clips['strike'][0]), 10)
            pack_strike(directory, directory, 42, 'emblem')
            self.assertEqual(read_packaged_clips(target), (meta, clips))

    def test_repacking_preserves_the_wake_under_a_directional_subject(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            art = Image.new('RGBA', (16, 12), 'gold')
            sheet = contact_sheet()
            sheet.save(source / 'contact-forms-b.png')
            sheet.save(source / 'strike-contacts.png')
            for eft, subject in ((501, 'pose'), (521, 'emblem'), (513, 'pose')):
                with self.subTest(eft=eft, subject=subject):
                    original = {name: encode_clip([art], (4, 3), 2) for name in (*PHASES, 'strike', subject)}
                    path = source / f'{eft}.zip'
                    build_wugong_package(path, eft, original)
                    martial(source, source, eft, {4}, brushes_only=True)
                    _, rebuilt = read_packaged_clips(path)
                    self.assertNotEqual(rebuilt['impact'], original['impact'])
                    self.assertEqual(rebuilt['strike'], original['strike'])
                    self.assertEqual(rebuilt[subject], original[subject])
                    self.assertIsInstance(rebuilt[subject][0], HiDpiFrames)

    def test_baked_effects_keep_mesh_canvases_and_empty_timing_slots(self):
        phases = {name: dict(start=i, count=1)
                  for i, name in enumerate(("cast", "flight", "wave", "impact", "link"))}
        self.assertEqual(effect_sprites({"phases": phases}), {0, 1, 3})
        del phases["link"]
        self.assertEqual(effect_sprites({"phases": phases}), {0, 3})
        self.assertEqual(effect_sprites({"clips": {"area_fire": phases["cast"],
                                                  "default_wave": phases["wave"]}}), set())
        with TemporaryDirectory() as temp:
            source, output = Path(temp) / "source.zip", Path(temp) / "baked.zip"
            image = Image.new("RGBA", (32, 32))
            blank = encode(image)
            image.paste("red", (9, 10, 20, 21))
            painted = encode(image)
            with ZipFile(source, "w") as archive:
                archive.writestr("vfx.json", json.dumps({"phases": phases}))
                archive.writestr("index.txt", "0: 8, 9")
                archive.writestr("sprites@2x", "0")
                for i in range(4):
                    archive.writestr(f"{i}.webp", blank if i == 3 else painted)
            bake_pack(source, output, fighter=False)
            with ZipFile(output) as baked, ZipFile(source) as original:
                self.assertEqual(baked.namelist(), original.namelist())
                for name in ("vfx.json", "index.txt", "sprites@2x", "1.webp", "2.webp"):
                    self.assertEqual(baked.read(name), original.read(name))
                frame = baked.read("0.webp")
                self.assertEqual(frame[8:-CHUNK.size], painted[8:])
                self.assertEqual(CHUNK.unpack(frame[-CHUNK.size:])[:6], (b"KYSV", 40, 6, 8, 16, 16))
                self.assertEqual(CHUNK.unpack(baked.read("3.webp")[-CHUNK.size:])[2:6], (0, 0, 2, 2))

    def test_repack_rejects_inconsistent_density_within_a_clip(self):
        with TemporaryDirectory() as temp:
            path = Path(temp) / '241.zip'
            image = Image.new('RGBA', (12, 10), 'red')
            clips = {phase: encode_clip([image], (6, 5)) for phase in PHASES}
            clips['flight'] = encode_clip([image, image], (6, 5))
            for marker in ('1', '2'):
                with self.subTest(marker=marker):
                    build_wugong_package(path, 241, clips)
                    with ZipFile(path, 'a') as archive:
                        archive.writestr('sprites@2x', marker)
                    with self.assertRaisesRegex(ValueError, 'flight.*mixed'):
                        read_packaged_clips(path)

    def test_mixed_density_survives_partial_repacking_with_logical_anchors(self):
        with TemporaryDirectory() as temp:
            path = Path(temp) / '241.zip'
            small = Image.new('RGBA', (12, 10), 'red')
            large = Image.new('RGBA', (24, 20), 'blue')
            clips = {phase: encode_clip([small], (6, 5)) for phase in PHASES}
            clips['flight'] = encode_clip([large, large], (11, 5), density=2)
            build_wugong_package(path, 241, clips)
            meta, loaded = read_packaged_clips(path)
            self.assertEqual(meta['bodyLength'], 11)
            self.assertIsInstance(loaded['flight'][0], HiDpiFrames)
            self.assertNotIsInstance(loaded['impact'][0], HiDpiFrames)
            loaded['cast'] = encode_clip([small, small], (6, 5))
            build_wugong_package(path, 241, loaded)
            with ZipFile(path) as archive:
                self.assertEqual(archive.read('sprites@2x').split(), [b'2', b'3'])
            self.assertEqual(read_packaged_clips(path)[1]['flight'], clips['flight'])


class WugongSheetTests(unittest.TestCase):
    def setUp(self):
        # Keep Q80 and real WebP round trips. Skip the exhaustive compression
        # search for multi-frame sheets. The small archive tests use production settings.
        self.enterContext(patch('tools.art.pack_battle_vfx.WEBP_METHOD', 4))

    def test_painted_clips_keep_unrelated_frames_and_anchors(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (32, 32), (25, 100, 140, 255))
            clips = {phase: encode_clip([sprite], (11, 9)) for phase in (*PHASES, 'wave')}
            sheet = Image.new('RGBA', (256, 256))
            for row in range(4):
                for col in range(4):
                    x, y = col * 64, row * 64
                    sheet.paste((30, 180, 80, 255), (x + 12, y + 18, x + 52, y + 44))
            sheet.save(directory / 'strike-brushes-bold.png')
            chain = Image.new('RGBA', (256, 256))
            chain.paste((241, 160, 15, 255), (8, 16, 194, 22))
            chain.paste((255, 240, 80, 255), (215, 12, 233, 26))
            chain.save(directory / 'chain-forms-a.png')
            sheet.crop((0, 0, 256, 192)).save(directory / 'strike-contacts.png')
            for eft, phase, count, anchor in ((394, 'link', 1, (255, 24)),
                                                (513, 'strike', 10, (47, 32)),
                                                (382, 'flight', 16, (141, 60))):
                with self.subTest(eft=eft):
                    path = directory / f'{eft}.zip'
                    build_wugong_package(path, eft, clips, body_length=21)
                    martial(directory, directory, eft, {CHAIN} if phase == 'link' else set(), brushes_only=True)
                    meta, packed = read_packaged_clips(path)
                    changed = {phase, 'spark' if phase == 'link' else 'impact'}
                    for name in clips.keys() - changed:
                        self.assertEqual(packed[name], clips[name])
                    frames, anchors = packed[phase]
                    self.assertEqual(anchors, [anchor] * count)
                    self.assertEqual(meta['bodyLength'], anchor[0] if phase == 'flight' else 21)
                    self.assertEqual(meta['phases'][phase]['count'], count)
                    self.assertIn(b'VP8 ', frames[0])
                    if phase == 'link':
                        strip = Image.open(BytesIO(frames[0])).convert('RGBA')
                        self.assertGreater(strip.getpixel(anchor)[3], 200)
                        self.assertEqual(strip.getpixel((240, 0))[3], 0)
                        self.assertGreater(meta['light'][0], meta['light'][2])
                        sparks, centers = packed['spark']
                        self.assertEqual(centers, [(23, 18)])
                        self.assertEqual(meta['sparkTurns'], .5)
                        spark = Image.open(BytesIO(sparks[0])).convert('RGBA')
                        self.assertGreater(spark.getpixel(centers[0])[3], 200)
                        self.assertEqual(spark.getpixel((0, 0))[3], 0)
                    else:
                        self.assertEqual(len(packed['impact'][0]), 16)
                    self.assertEqual(len(load_animations(eft, path)), len(packed))

    def test_claw_attack_and_contact_share_a_palette_on_full_and_partial_repack(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sheet = Image.new('RGBA', (256, 128))
            for x in range(0, 256, 64):
                sheet.paste((24, 92, 212, 255), (x + 12, 20, x + 48, 46))
                sheet.paste((64, 158, 250, 255), (x + 15, 88, x + 45, 112))
            sheet.save(directory / 'white-bone-claw.png')
            Image.new('RGBA', (256, 256)).save(directory / 'eft585.png')
            path = directory / '585.zip'
            martial(directory, directory, 585, set())
            meta, clips = read_packaged_clips(path)
            self.assertGreater(meta['light'][2], meta['light'][0] * 2)
            for phase, anchor, count in [('strike', (51, 36), 10), ('impact', (46, 72), 16)]:
                frames, anchors = clips[phase]
                self.assertEqual(anchors, [anchor] * count)
                r, g, b, a = Image.open(BytesIO(frames[0])).convert('RGBA').getpixel(anchor)
                self.assertTrue(b > g > r)
                self.assertGreater(a, 200)
            (directory / 'eft585.png').unlink()
            for mode in [{'impact_only': True}, {'brushes_only': True}]:
                martial(directory, directory, 585, set(), **mode)
                self.assertEqual(read_packaged_clips(path), (meta, clips))

    def test_full_flight_packs_into_single_self_contained_zip(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sheet = Image.new('RGBA', (256, 256))
            for i in range(16):
                x, y = i % 4 * 64, i // 4 * 64
                sheet.paste((240, 240, 240, 255), (x + 34, y + 30, x + 48, y + 34))
                sheet.paste((220, 20, 35, 255), (x + 20, y + 19 + i, x + 25, y + 23 + i))
            sheet.save(directory / 'eft461-flight.png')
            Image.new('RGBA', sheet.size).save(directory / 'eft461.png')
            martial(directory, directory, 461, set())
            with ZipFile(directory / '461.zip') as pkg:
                meta = json.loads(pkg.read('vfx.json').decode('utf-8'))
                self.assertEqual(meta['version'], 1)
                self.assertFalse(meta['signature'])
                self.assertEqual(set(meta['phases'].keys()), set(PHASES))
                flight = meta['phases']['flight']
                self.assertEqual(flight['count'], 16)
                for i in range(16):
                    frame = Image.open(BytesIO(pkg.read(f'{flight["start"] + i}.webp'))).convert('RGBA')
                    with self.subTest(i=i):
                        self.assertGreater(frame.getpixel((130, 52))[3], 190)
                        visible_tail = frame.crop((55, 0, 90, 104)).getchannel('A').point(
                            lambda a: 255 if a > 160 else 0).getbbox()
                        self.assertIsNotNone(visible_tail)
                        self.assertAlmostEqual((visible_tail[1] + visible_tail[3]) / 2, (21 + i) * 104 / 64, delta=1)

    def test_visible_ink_determines_light(self):
        sprite = Image.new('RGBA', (32, 32), (255, 0, 0, 0))
        sprite.paste((32, 120, 240, 255), (8, 8, 24, 24))
        self.assertEqual(sprite_light([sprite]), [32, 120, 240])

    def test_shared_art_rebuilds_all_forms_and_preserves_the_fan(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            sheet = Image.new('RGBA', (288, 576))
            for y in range(0, 576, 96):
                for x in range(0, 288, 96):
                    sheet.paste((205, 160, 80, 255), (x + 8, y + 24, x + 90, y + 72))
            for name in ('melee-forms', 'flight-forms-a', 'contact-forms-a'):
                sheet.save(source / f'{name}.png')
            chain = Image.new('RGBA', (256, 256))
            chain.paste((200, 120, 88, 255), (8, 229, 249, 237))
            chain.save(source / 'chain-forms-b.png')
            original = {p: encode_clip([sheet], (73, 16)) for p in (*PHASES, 'wave')}
            path = source / '241.zip'
            build_wugong_package(path, 241, original)
            martial(source, source, 241, {0, 4, CHAIN}, brushes_only=True)
            meta, clips = read_packaged_clips(path)
            self.assertEqual(meta['sparkTurns'], -.5)
            self.assertEqual(set(clips), set(original) | {'link', 'spark', 'strike'})
            for phase in ('wave', 'cast', 'dissipate'):
                self.assertEqual(clips[phase], original[phase])
            for phase in ('strike', 'flight', 'impact'):
                frames, anchors = clips[phase]
                self.assertGreater(len(set(frames)), 1)
                self.assertEqual(len(set(anchors)), 1)
            self.assertEqual(meta['bodyLength'], clips['flight'][1][0][0])
            martial(source, source, 241, {0, 4, CHAIN}, impact_only=True)
            self.assertEqual(read_packaged_clips(path), (meta, clips))

    def test_signature_refresh_preserves_directional_layers_and_scale(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            art = Image.new('RGBA', (16, 16), 'gold')
            base = {p: encode_clip([art], (4, 4)) for p in (*PHASES, 'strike')}
            build_wugong_package(source / 'signature/224.zip', 224, base, signature=True)
            target = source / '224.zip'
            contact_sheet().save(source / 'contact-forms-a.png')
            for subject in ('pose', 'emblem'):
                with self.subTest(subject=subject):
                    layered = dict(base, strike=encode_clip([art], (6, 5), 2))
                    layered[subject] = encode_clip([art], (4, 4), 2)
                    layered['meleeImpact'] = encode_clip([art] * 3, (4, 3), 2)
                    styles = {subject: ((1.3, 1.3), 1.), 'meleeImpact': ((1.2, 1.2), .8)}
                    build_wugong_package(target, 224, layered, signature=True, styles=styles)
                    martial(source, source, 224, {MELEE})
                    meta, clips = read_packaged_clips(target)
                    self.assertTrue(meta['signature'])
                    self.assertEqual(meta['phases'][subject]['scale'], [1.3, 1.3])
                    self.assertEqual(clips[subject], layered[subject])
                    self.assertEqual(clips['strike'], layered['strike'])
                    self.assertEqual(clips['meleeImpact'], layered['meleeImpact'])
                    self.assertIsInstance(clips['meleeImpact'][0], HiDpiFrames)
                    self.assertEqual(meta['phases']['meleeImpact']['scale'], [1.2, 1.2])
                    self.assertEqual(meta['phases']['meleeImpact']['alpha'], .8)

    def test_signature_packs_from_source_without_a_seeded_output(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            dest = source / 'output'
            sheet = Image.new('RGBA', (288, 576))
            sheet.paste((224, 165, 60, 255), (6, 25, 92, 82))
            sheet.save(source / 'flight-forms-a.png')
            sheet.save(source / 'contact-forms-a.png')
            clips = {p: encode_clip([sheet], (13, 15)) for p in (*PHASES, 'strike')}
            build_wugong_package(source / 'signature/221.zip', 221, clips, signature=True)
            martial(source, dest, 221, {0})
            meta, rebuilt = read_packaged_clips(dest / '221.zip')
            self.assertTrue(meta['signature'])
            self.assertEqual(meta['bodyLength'], 150)
            self.assertEqual(meta['phases']['flight']['scale'], [.65, .46])
            self.assertEqual(rebuilt['strike'], clips['strike'])
            self.assertNotEqual(rebuilt['flight'], clips['flight'])

    def test_ring_crest_repeats_and_stays_on_the_collision_radius(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            strip = Image.new('RGBA', (400, 656))
            strip.paste((32, 182, 248, 255), (3, 56, 197, 70))
            strip.save(source / 'wave-forms.png')
            frames, anchors = painted_clips(source, 269)['wave']
            self.assertEqual(anchors, [(32, 256)])
            mask = Image.open(BytesIO(frames[0])).getchannel('A')
            self.assertGreater(mask.crop((32, 0, 33, 512)).getextrema()[0], 240)
            self.assertEqual(mask.crop((0, 0, 10, 512)).getextrema()[1], 0)

    def test_meridian_registers_one_stroke_and_an_immediate_compact_contact(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            sheet = Image.new('RGBA', (1254, 1254))
            for y in (198, 508, 816, 1100):
                sheet.paste((12, 228, 105, 255), (50, y - 12, 1210, y + 12))
            sheet.save(source / 'meridian.png')
            contacts = Image.new('RGBA', (256, 384))
            contacts.paste((32, 210, 145, 255), (80, 144, 112, 176))
            contacts.save(source / 'contact-forms-a.png')
            clips = painted_clips(source, 226, required=True)
            frames, anchors = clips['flight']
            self.assertEqual(anchors, [(180, 44)] * 8)
            self.assertIsInstance(frames, HiDpiFrames)
            for frame in frames:
                mask = Image.open(BytesIO(frame)).getchannel('A')
                self.assertEqual(mask.size, (378, 176))
                self.assertGreater(mask.getpixel((190, 88)), 200)
                self.assertLess(mask.getbbox()[3] - mask.getbbox()[1], 40)
            bursts, centers = clips['impact']
            self.assertEqual(centers[0], (29, 29))
            for frame in bursts[:2]:
                self.assertGreater(Image.open(BytesIO(frame)).convert('RGBA').getpixel(centers[0])[3], 240)

    def test_impact_only_preserves_existing_phases_wave_and_metadata(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (128, 128))
            sprite.paste((50, 200, 80, 255), (8, 8, 120, 120))
            with self.assertRaisesRegex(FileNotFoundError, r'Missing signature source .*221\.zip'):
                martial(directory, directory, 221, set())
            initial_clips = {
                phase: encode_clip([sprite], (64, 64))
                for phase in (*PHASES, 'strike', 'wave')
            }
            build_wugong_package(
                directory / '221.zip',
                221,
                initial_clips,
                signature=True,
                body_length=150,
                styles={'flight': ((0.65, 1.50), 1.00)},
                light=[204, 169, 108],
            )
            meta_before, clips_before = read_packaged_clips(directory / '221.zip')

            impact_sheet = Image.new('RGBA', (256, 128))
            impact_sheet.paste((240, 180, 60, 255), (16, 16, 240, 112))
            impact_sheet.save(directory / 'eft221-impact.png')
            martial(directory, directory, 221, {FAN}, impact_only=True)

            meta_after, clips_after = read_packaged_clips(directory / '221.zip')
            self.assertTrue(meta_after['signature'])
            self.assertEqual(meta_after['light'], [204, 169, 108])
            self.assertEqual(meta_after['bodyLength'], 150)
            self.assertEqual(meta_after['phases']['flight']['scale'], [0.65, 1.50])
            self.assertIn('strike', meta_after['phases'])
            self.assertIn('wave', meta_after['phases'])
            self.assertEqual(clips_before['cast'], clips_after['cast'])
            self.assertEqual(clips_before['flight'], clips_after['flight'])
            self.assertEqual(clips_before['dissipate'], clips_after['dissipate'])
            self.assertEqual(clips_before['strike'], clips_after['strike'])
            self.assertEqual(clips_before['wave'], clips_after['wave'])
            self.assertNotEqual(clips_before['impact'], clips_after['impact'])

    def test_partial_phase_style_is_preserved(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)

            # A vfx.json with only custom alpha on flight must preserve that alpha on --impact-only.
            sheet = Image.new('RGBA', (128, 128))
            sheet.paste((50, 200, 80, 255), (8, 8, 120, 120))
            sheet.save(directory / 'eft461.png')
            martial(directory, directory, 461, set())
            pkg_path = directory / '461.zip'
            with ZipFile(pkg_path, 'r') as zf:
                meta = json.loads(zf.read('vfx.json').decode('utf-8'))
                raw_entries = {name: zf.read(name) for name in zf.namelist()}
            del meta['phases']['flight']['scale']
            meta['phases']['flight']['alpha'] = 0.42
            raw_entries['vfx.json'] = json.dumps(meta).encode('utf-8')
            with ZipFile(pkg_path, 'w') as zf:
                for name, data in raw_entries.items():
                    zf.writestr(name, data)

            martial(directory, directory, 461, set(), impact_only=True)
            meta_after, _ = read_packaged_clips(pkg_path)
            self.assertAlmostEqual(meta_after['phases']['flight']['alpha'], 0.42)


class CommonClipTests(unittest.TestCase):
    def test_common_package_bundles_all_named_non_wugong_clips(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (32, 32), (100, 150, 200, 255))
            clips = {name: encode_clip([sprite, sprite], (16, 16)) for name in COMMON_CLIPS}
            vfx_dir = directory / 'resource' / 'battle_vfx'
            build_common_package(vfx_dir / 'common.zip', clips)
            meta, loaded = read_packaged_clips(vfx_dir / 'common.zip')
            self.assertEqual(len(meta['clips']), len(COMMON_CLIPS))
            self.assertEqual(set(loaded.keys()), set(COMMON_CLIPS))
            self.assertEqual(resolve_vfx_root(directory), vfx_dir.resolve())
            self.assertEqual(discover_groups(vfx_dir), [(-1, vfx_dir / 'common.zip')])
            animations = load_animations(-1, vfx_dir / 'common.zip')
            self.assertEqual(len(animations), len(COMMON_CLIPS))
            self.assertEqual(animations[0].clip_name, COMMON_CLIPS[0])
            self.assertEqual(animations[0].slot_count, 2)

    def test_area_fire_only_reencodes_the_source_without_changing_other_clips(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp)
            sprite = Image.new('RGBA', (32, 32))
            sprite.paste((240, 70, 20, 170), (4, 4, 28, 28))
            original = BytesIO()
            sprite.save(original, format='WEBP', lossless=True)
            with ZipFile(directory / 'area-fire-original.zip', 'w') as archive:
                archive.writestr('0.webp', original.getvalue())
                archive.writestr('index.txt', '0: 3, -7\n')

            clips = {name: encode_clip([sprite], (0, 0)) for name in COMMON_CLIPS}
            clips['area_fire'] = ([original.getvalue()], [(3, -7)])
            target = directory / 'common.zip'
            build_common_package(target, clips)
            original_metadata, _ = read_packaged_clips(target)

            update_common_from_sources(directory, directory, area_fire_only=True)
            metadata, updated_clips = read_packaged_clips(target)
            self.assertEqual(metadata, original_metadata)
            self.assertEqual(updated_clips, clips | {'area_fire': ([encode(sprite)], [(3, -7)])})
            self.assertIn(b'VP8 ', updated_clips['area_fire'][0][0])

            master = sprite.resize((24, 24), Image.Resampling.LANCZOS)
            lossless = BytesIO()
            master.save(lossless, format='WEBP', lossless=True, exact=True)
            with ZipFile(directory / 'area-fire-lossless.zip', 'w') as archive:
                archive.writestr('0.webp', lossless.getvalue())
                archive.writestr('index.txt', '0: 3, -7\n')
            update_common_from_sources(directory, directory, area_fire_only=True)
            metadata, updated_clips = read_packaged_clips(target)
            self.assertEqual(metadata, original_metadata)
            self.assertEqual(updated_clips, clips | {'area_fire': ([encode(master)], [(3, -7)])})

    def test_legacy_common_source_does_not_replace_hd_fire_cue(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            (source / 'common').mkdir()
            old = encode_clip([Image.new('RGBA', (38, 38), 'red')], (19, 19))
            target = source / 'common.zip'
            build_common_package(target, dict.fromkeys(COMMON_CLIPS, old))
            with ZipFile(source / 'common/cue_fire.zip', 'w') as archive:
                archive.writestr('0.webp', old[0][0])
                archive.writestr('index.txt', '0: 19, 19\n')
            sheet = source / 'cue-fire.png'
            atlas = Image.new('RGBA', (304, 228))
            for row in range(3):
                for col in range(4):
                    atlas.putpixel((col * 76 + 38, row * 76 + 38), (255, 128, 0, 255))
            atlas.save(sheet)
            update_common_from_sources(source, source)
            frames, anchors = read_packaged_clips(target)[1]['cue_fire']
            self.assertIsInstance(frames, HiDpiFrames)
            self.assertEqual(anchors, [(19, 19)] * 12)
            self.assertEqual(Image.open(BytesIO(frames[0])).size, (76, 76))
            sheet.unlink()
            update_common_from_sources(source, source)
            repacked = read_packaged_clips(target)[1]['cue_fire']
            self.assertIsInstance(repacked[0], HiDpiFrames)
            self.assertEqual(repacked, (frames, anchors))

    def test_common_builds_from_named_sources_and_preserves_death_blast(self):
        with TemporaryDirectory() as temp:
            source = Path(temp)
            destination = source / 'output'
            (source / 'common').mkdir()
            blob = encode(Image.new('RGBA', (24, 32), (48, 112, 210, 191)))
            for name in COMMON_CLIPS:
                with ZipFile(source / 'common' / f'{name}.zip', 'w') as archive:
                    archive.writestr('0.webp', blob)
                    archive.writestr('index.txt', '0: -8, 36\n1: 4, 33\n')
                    if name == 'death_blast':
                        archive.writestr('1.webp', blob)
            update_common_from_sources(source, destination)
            _, clips = read_packaged_clips(destination / 'common.zip')
            self.assertEqual(clips['death_blast'], ([blob, blob], [(-8, 36), (4, 33)]))
            self.assertEqual(clips['death_blast'], read_clip_source(source / 'common/death_blast.zip'))

    def test_independent_ids_ignore_commented_references(self):
        with TemporaryDirectory() as temp:
            cfg = Path(temp)
            (cfg / 'chess_combos.yaml').write_text('"特效編號": "317" # comment\n# 特效編號: 999\n', encoding='utf-8')
            (cfg / 'chess_magic_effects.yaml').write_text('絕招: []\n', encoding='utf-8')
            self.assertEqual(configured_independent_vfx_ids(cfg), {317})

import io
from pathlib import Path
import struct
import tempfile
import unittest

import mido
import numpy as np

from tools.art.pack_runtime import extend_ranges, layers, optimize, package, playlist_audio, reachable, usage, zones
from wasm.prepare_soundfont import SAMPLE_HEADER, chunk, chunks, convert_sf2, soundfont_codec


def fixture():
    def table(fmt, *rows):
        return b''.join(struct.pack('<' + fmt, *row) for row in rows)

    pcm = np.arange(5000, dtype='<i2').tobytes()
    pdta = {
        b'phdr': table('20sHHHIII', (b'drop', 1, 0, 0, 0, 0, 0),
                       (b'keep', 0, 0, 1, 0, 0, 0), (b'EOP', 0, 0, 2, 0, 0, 0)),
        b'pbag': table('HH', (0, 0), (1, 0), (2, 0)),
        b'pmod': bytes(10),
        b'pgen': table('HH', (41, 0), (41, 1), (0, 0)),
        b'inst': table('20sH', (b'drop', 0), (b'keep', 1), (b'EOI', 4)),
        b'ibag': table('HH', (0, 0), (1, 0), (2, 1), (4, 1), (6, 1)),
        b'imod': bytes(range(10)) + bytes(10),
        b'igen': table('HH', (53, 0), (34, 42), (43, 59 << 8), (53, 0),
                       (43, (127 << 8) | 60), (53, 1), (0, 0)),
        b'shdr': b''.join(SAMPLE_HEADER.pack(b'S', start, start + 1024, start + 64,
                                           start + 960, 22050, 60, -1, link, kind)
                          for start, link, kind in [(0, 0, 1), (1200, 2, 4), (2400, 1, 2)])
                 + bytes(SAMPLE_HEADER.size)
    }
    return chunk(b'RIFF', b'sfbk' + chunk(b'LIST', b'INFO' + chunk(b'ifil', struct.pack('<HH', 2, 1)))
                 + chunk(b'LIST', b'sdta' + chunk(b'smpl', pcm))
                 + chunk(b'LIST', b'pdta' + b''.join(chunk(k, v) for k, v in pdta.items())))


class RuntimeAssetTests(unittest.TestCase):
    def test_playlist_limits_both_midi_files_and_soundfont_samples(self):
        def midi(note):
            song = mido.MidiFile()
            song.add_track().append(mido.Message('note_on', note=note))
            stream = io.BytesIO()
            song.save(file=stream)
            return stream.getvalue()

        files = {'music/2.mid': midi(60), 'music/7.mid': midi(75), 'music/9.mid': midi(30),
                 'music/mid.sf2': b'old bank', 'sound/hit.wav': b'effect'}
        Path('tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir='tmp') as folder:
            src = Path(folder)
            (src / 'ChessMusic.inc').write_text('2\n')
            (src / 'BattleMusic.inc').write_text('2, 7')
            audio = playlist_audio(files, fixture(), src)
            bank = audio.pop('music/mid.sf2')
            self.assertEqual(audio, {k: files[k] for k in ('music/2.mid', 'music/7.mid', 'sound/hit.wav')})
            # Only track 9 needs the low sample. Preserve the high stereo pair.
            self.assertEqual(bank, optimize(fixture(), {(0, 0): {(60, 64), (75, 64)}}))

            (src / 'BattleMusic.inc').write_text('9, 11')
            with self.assertRaisesRegex(ValueError, 'music/11.mid'):
                playlist_audio(files, fixture(), src)

    def test_range_repairs_preserve_stereo_and_pitch(self):
        for name, lo, hi, key in [(b'Violin', 95, 96, 94), (b'Violin', 97, 101, 102),
                                  (b'Palm Muted Guitar', 66, 84, 96), (b'Orchestral Harp', 102, 108, 112),
                                  (b'Harp LP', 94, 108, 112), (b'Misc. Percussion', 28, 28, 26),
                                  (b'Power0', 28, 28, 26)]:
            root = 40 if name == b'Power0' else lo
            group = [(i, [(43, lo | hi << 8), (58, root), (53, i)], b'') for i in (1, 2)]
            repaired = extend_ranges(name, group)
            for note in (key, lo):
                hits = list(layers(repaired, {(note, 100)}))
                self.assertEqual([t for t, *_ in hits], [1, 2])
                for _, ops, _, _ in hits:
                    self.assertEqual(dict(ops)[58], root - 2 if note == 26 else root)
        self.assertFalse(list(layers(repaired, {(27, 100)})))

    def test_banks_channels_and_velocity_zero(self):
        song = mido.MidiFile()
        song.add_track().extend([
            mido.Message('control_change', control=0, value=3),
            mido.Message('control_change', control=32, value=2),
            mido.Message('program_change', program=40),
            mido.Message('control_change', control=0, value=7),
            mido.Message('pitchwheel', pitch=4096),
            mido.Message('note_on', note=60, velocity=84),
            mido.Message('note_on', note=61, velocity=0),
            mido.Message('program_change', channel=9, program=19),
            mido.Message('note_on', channel=9, note=39, velocity=60)])
        stream = io.BytesIO()
        song.save(file=stream)
        notes = usage({'track.mid': stream.getvalue()})
        self.assertEqual(notes, {(0, 40): {(60, 84)}, (3, 40): {(60, 84)}, (2, 40): {(60, 84)},
                                 (386, 40): {(60, 84)}, (128, 19): {(39, 60)}})

    def test_global_velocity_and_layering(self):
        groups = [[(None, [(44, 64 << 8)], b''), (1, [(53, 1)], b''),
                   (2, [(44, (127 << 8) | 64), (53, 2)], b'')]]
        _, used = reachable(groups, {0: {(60, 64), (60, 65)}})
        self.assertEqual(used, {1: {(60, 64)}, 2: {(60, 64), (60, 65)}})

    def test_reindex_and_compression(self):
        data = optimize(fixture(), {(3, 0): {(60, 80)}})
        tables = {k: v for _, body in chunks(data[12:]) for k, v in chunks(body[4:])}
        inst = list(struct.iter_unpack('<20sH', tables[b'inst']))
        self.assertEqual(len(inst), 2)
        group, = zones(tables, b'i', inst, 1, 53)
        self.assertEqual(group[0], (None, [(34, 42)], bytes(range(10))))
        self.assertEqual(group[1][0], 0)
        left, right, _ = SAMPLE_HEADER.iter_unpack(tables[b'shdr'])
        self.assertEqual(left[1:], (0, 1024, 64, 960, 22050, 60, -1, 1, 4))
        self.assertEqual(right[8], 0)
        self.assertEqual(len(tables[b'smpl']), 2 * (1024 + 46) * 2)
        sf3 = convert_sf2(data)
        self.assertEqual(sf3, convert_sf2(data))
        start = sf3.index(b'smpl') + 8
        headers = sf3.index(b'shdr') + 8
        for i in range(2):
            header = SAMPLE_HEADER.unpack_from(sf3, headers + i * SAMPLE_HEADER.size)
            decoded, rate = soundfont_codec().decode(sf3[start + header[1]:start + header[2]])
            self.assertEqual(rate, 22050)
            self.assertEqual(len(decoded), 1024)

    def test_archive_order_is_stable_and_overwrite_rejected(self):
        Path('tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=Path('tmp')) as folder:
            a, b = Path(folder) / 'a.zip', Path(folder) / 'b.zip'
            package(a, {'b': b'1', 'a': b'2'})
            package(b, {'a': b'2', 'b': b'1'})
            self.assertEqual(a.read_bytes(), b.read_bytes())
            with self.assertRaises(FileExistsError):
                package(a, {})

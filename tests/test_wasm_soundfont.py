"""Verify generated SF3 audio, metadata, packaging sidecars and asset selection."""
import gzip
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from wasm.prepare_soundfont import (SAMPLE_HEADER, chunk, convert_sf2, encode_samples,
                                    prepare_soundfont, soundfont_codec)
from wasm.music_banks import pack, template, verify


def fixture():
    wave = (np.sin(np.arange(4096) * 2 * np.pi * 440 / 22050) * 12000).astype('<i2')
    pcm = wave.tobytes() + bytes(92)
    headers = []
    for i in range(2):
        start = i * (4096 + 46)
        headers.append(SAMPLE_HEADER.pack(f'sample{i}'.encode(), start, start + 4096,
                                          start + 128, start + 3968, 22050, 60, -2, 1 - i, 2 << i))
    headers.append(SAMPLE_HEADER.pack(b'EOS', 0, 0, 0, 0, 0, 0, 0, 0, 0))
    metadata = b'fixture metadata\0'
    data = b'sfbk' + chunk(b'LIST', b'INFO' + chunk(b'ifil', struct.pack('<HH', 2, 1))
                          + chunk(b'INAM', metadata))
    data += chunk(b'LIST', b'sdta' + chunk(b'smpl', pcm * 2))
    data += chunk(b'LIST', b'pdta' + chunk(b'phdr', metadata)
                  + chunk(b'shdr', b''.join(headers)))
    return chunk(b'RIFF', data), wave


class WasmSoundFontTests(unittest.TestCase):
    def test_vorbis_preserves_partial_final_block(self):
        codec = soundfont_codec()
        pcm = (np.sin(np.arange(44117) * 2 * np.pi * 440 / 44100) * 12000).astype('<i2')
        stream = codec.encode(pcm, 44100, 1, 0.4)
        decoded, rate = codec.decode(stream)
        self.assertEqual((rate, len(decoded)), (44100, len(pcm)))
        self.assertGreater(np.corrcoef(pcm, decoded)[0, 1], 0.99)

    def test_shared_bank_roundtrip_and_corruption(self):
        source, _ = fixture()
        streams = encode_samples(source)
        bank = convert_sf2(source, streams)
        tracks = {'16': [0, 1], '3': [0, 1]}
        chunks, ranges = pack(streams, tracks, 65536)
        self.assertEqual((chunks, ranges), pack(streams, dict(reversed(tracks.items())), 65536))
        self.assertEqual(len(chunks), 1)
        (ROOT / 'tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            music = Path(directory)
            for song, ids in tracks.items():
                (music / f'{song}.mid').touch()
                (music / f'{song}.bin').write_bytes(template(bank, ids, ranges))
            for digest, data in chunks.items():
                path = music / f'{digest}.bin'
                path.write_bytes(data)
            verify(music, music)
            path.write_bytes(b'bad')
            with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
                verify(music, music)

    def test_title_uses_one_chunk_even_over_target_and_excludes_unrelated_samples(self):
        _, ranges = pack([b'a', b'b', b'c'], {'16': [0, 1], '3': [1, 2]}, 1)
        self.assertEqual(ranges[0][0], ranges[1][0])
        self.assertNotEqual(ranges[1][0], ranges[2][0])

    def test_samples_decode_and_preserve_loops_links_and_metadata(self):
        original, wave = fixture()
        result = convert_sf2(original)
        self.assertEqual(struct.unpack_from('<I', result, 4)[0] + 8, len(result))
        self.assertEqual(struct.unpack_from('<HH', result, result.index(b'ifil') + 8), (3, 0))
        self.assertIn(chunk(b'INAM', b'fixture metadata\0'), result)
        self.assertIn(chunk(b'phdr', b'fixture metadata\0'), result)
        header_at = result.index(b'shdr')
        sample_at = result.index(b'smpl') + 8
        for i in range(2):
            header = SAMPLE_HEADER.unpack_from(result, header_at + 8 + i * SAMPLE_HEADER.size)
            stream = result[sample_at + header[1]:sample_at + header[2]]
            self.assertEqual(struct.unpack_from('<I', stream, 14)[0], i * (len(wave) + 46) + 1)
            decoded, rate = soundfont_codec().decode(stream)
            self.assertEqual(rate, 22050)
            self.assertEqual(len(decoded), len(wave))
            self.assertGreater(np.corrcoef(wave, decoded)[0, 1], 0.99)
            self.assertEqual(header[3:5], (128, 3968))
            self.assertEqual(header[6:10], (60, -2, 1 - i, (2 << i) | 0x10))

    def test_preparation_reuses_current_output_and_refreshes_stale_sidecar(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'mid.sf2'
            output = Path(directory) / 'mid.sf3'
            source.write_bytes(fixture()[0])
            prepare_soundfont(source, output)
            generated_at = output.stat().st_mtime_ns
            prepare_soundfont(source, output)
            self.assertEqual(output.stat().st_mtime_ns, generated_at)
            compressed = output.with_suffix('.sf3.gz')
            compressed.write_bytes(b'stale')
            os.utime(compressed, ns=(0, 0))
            prepare_soundfont(source, output)
            self.assertEqual(gzip.decompress(compressed.read_bytes()), output.read_bytes())

    def test_manifest_excludes_monolithic_banks_and_http_sidecars(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            music = root / 'game/music'
            music.mkdir(parents=True)
            for name in ('mid.sf2', 'mid.sf3', 'mid.sf3.gz', 'mid.sf3.br', '16.mid'):
                (music / name).write_bytes(b'fixture')
            manifest = root / 'manifest.js'
            subprocess.run([sys.executable, str(ROOT / 'wasm/gen_manifest.py'),
                            str(music.parent), str(manifest)], check=True, capture_output=True)
            manifest_text = manifest.read_text(encoding='utf-8')
            files, _ = json.JSONDecoder().raw_decode(manifest_text.split('\n  files: ', 1)[1])
            self.assertEqual(files, ['/game/music/16.mid'])


if __name__ == '__main__':
    unittest.main()

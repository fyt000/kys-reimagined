import json
from pathlib import Path
import tempfile
import unittest
from urllib.parse import quote
from zipfile import ZipFile, ZIP_DEFLATED, ZIP_STORED

from wasm.offline import digest, SHELL, write_launcher, write_pack


class OfflinePackTests(unittest.TestCase):
    def setUp(self):
        tmp = Path(__file__).resolve().parents[1] / 'tmp'
        tmp.mkdir(exist_ok=True)
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=tmp)))
        self.build = self.root / 'site'
        self.deployment = self.root / 'dist.zip'
        self.pack = self.root / 'assets.zip'
        (self.build / 'kys/game').mkdir(parents=True)
        self.files = {'/game/音樂.bin': b'\x00\xffhello', '/game/empty': b'', '/game/art.zip': b'world'}
        (self.build / 'kys/game/excluded.bin').write_bytes(b'ignored')
        (self.build / 'LICENSES.txt').write_text('Notices')
        for name in SHELL:
            (self.build / name).write_text('fixture ' + name)
        self.write_game()

    def write_game(self):
        for name, data in self.files.items():
            path = self.build / ('kys' + name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.hashes = [digest(v) for v in self.files.values()]
        manifest = {'files': list(self.files), 'sizes': list(map(len, self.files.values())), 'hashes': self.hashes}
        rows = ',\n'.join(f'  {k}: {json.dumps(v)}' for k, v in manifest.items())
        (self.build / 'kys_manifest.js').write_text('var KYS_MANIFEST = {\n' + rows + '\n};\n')

    def archive_site(self):
        with ZipFile(self.deployment, 'w', ZIP_DEFLATED) as site:
            for path in self.build.rglob('*'):
                if path.is_file():
                    site.write(path, path.relative_to(self.build))

    def test_zip_byte_ranges_match_manifest_including_unicode_paths(self):
        self.archive_site()
        write_pack(self.deployment, self.pack)
        with ZipFile(self.pack) as archive:
            self.assertIsNone(archive.testzip())
            self.assertEqual(archive.namelist(), ['kys' + name for name in self.files] + ['LICENSES.txt'])
            self.assertEqual(archive.read('LICENSES.txt'), b'Notices')
            self.assertTrue(all(info.compress_type == ZIP_STORED for info in archive.infolist()))
            comment = archive.comment
        raw = self.pack.read_bytes()
        self.assertTrue(raw.endswith(comment))
        self.assertEqual(comment[-4:], b'KYS1')
        self.assertEqual(int(comment[-12:-4]), len(comment) - 56)
        self.assertEqual(comment[-56:-12].decode(), digest(''.join(self.hashes).encode()))
        for start, value in zip(json.loads(comment[:-56]), self.files.values(), strict=True):
            self.assertEqual(raw[start:start + len(value)], value)
        write_pack(self.deployment, self.pack)
        self.assertEqual(raw, self.pack.read_bytes())

    def test_refuses_site_output_or_mismatched_data(self):
        with self.assertRaisesRegex(ValueError, 'must differ'):
            write_pack(self.deployment, self.deployment)
        (self.build / 'kys/game/art.zip').write_bytes(b'other')
        self.archive_site()
        with self.assertRaisesRegex(ValueError, 'Stale'):
            write_pack(self.deployment, self.pack)

    def test_combined_zip_shares_assets_and_keeps_windows_files_out_of_the_web_index(self):
        self.files.update({
            '/game/font/wasm/chinese.ttf': b'cn subset', '/game/font/wasm/english.ttf': b'en subset',
            '/game/resource/item.zip': b'item', '/game/resource/cloud.zip': b'cloud',
            '/game/music/banks/16.bin': b'web bank',
        })
        self.write_game()
        self.archive_site()
        windows = self.root / 'windows'
        native = {'金群自走棋.exe': b'launcher', 'bin/kys.exe': b'program', 'LICENSES.txt': b'native',
                  'game/音樂.bin': self.files['/game/音樂.bin'], 'game/music/mid.sf2': b'samples',
                  'game/empty': b'', 'game/art.zip': b'world',
                  'game/font/chinese.ttf': b'cn subset', 'game/font/english.ttf': b'en subset',
                  'game/resource/item.zip': b'item', 'game/resource/cloud.zip': b'cloud'}
        for path, data in native.items():
            (windows / path).parent.mkdir(parents=True, exist_ok=True)
            (windows / path).write_bytes(data)
        write_pack(self.deployment, self.pack, windows)
        with ZipFile(self.pack) as combined:
            self.assertIsNone(combined.testzip())
            self.assertCountEqual(combined.namelist(), [*native, 'web/game/music/banks/16.bin', 'web/LICENSES.txt'])
            self.assertEqual(combined.read('web/LICENSES.txt'), b'Notices')
            for path, data in native.items():
                self.assertEqual(combined.read(path), data)
            offsets = json.loads(combined.comment[:-56])
            raw = self.pack.read_bytes()
            for start, data in zip(offsets, self.files.values(), strict=True):
                self.assertEqual(raw[start:start + len(data)], data)
            end = offsets[-1] + len(self.files['/game/music/banks/16.bin'])
            for path in ('金群自走棋.exe', 'bin/kys.exe', 'game/music/mid.sf2'):
                self.assertGreaterEqual(combined.getinfo(path).header_offset, end)
                self.assertEqual(combined.getinfo(path).compress_type, ZIP_DEFLATED)
        (windows / 'game/font/chinese.ttf').write_bytes(b'full font')
        with self.assertRaisesRegex(ValueError, 'assets differ'):
            write_pack(self.deployment, self.pack, windows)
        (windows / 'game/font/chinese.ttf').write_bytes(b'cn subset')
        (windows / 'game/resource/item.zip').unlink()
        with self.assertRaisesRegex(ValueError, 'item.zip'):
            write_pack(self.deployment, self.pack, windows)

    def test_launcher_only_caches_the_shell_and_tracks_changes(self):
        def worker():
            write_launcher(self.build)
            return (self.build / 'kys-sw.js').read_text(encoding='utf-8').splitlines()[:2]

        version, source = worker()
        hashes = json.loads(source.removeprefix('const shell = ').removesuffix(';'))
        self.assertEqual(hashes, {name: 'sha256-' + digest((self.build / name).read_bytes()) for name in SHELL})
        self.assertFalse(any(name.startswith('kys/') or name.endswith('.zip') for name in hashes))
        self.assertIn('kyschess.wasm.gz', hashes)
        (self.build / 'saves.js').write_text('a new build')
        self.assertNotEqual(version, worker()[0])

    def test_hosted_launcher_stamps_minified_scripts_and_pins_final_html(self):
        page = self.build / 'kyschess.html'
        manifest = self.build / 'site.webmanifest'
        icons = ['icon-192.png', 'icon-512.png']
        scripts = [name for name in SHELL if name.endswith('.js') and not name.endswith('-worker.js')]
        links = ['site.webmanifest', 'apple-touch-icon.png', 'favicon.png']
        source = ''.join(f'<link href={name} rel=icon>' for name in links)
        source += ''.join(f'<script src={name} async></script>' if name == 'kyschess.js'
                          else f'<script src="{name}"></script>' for name in scripts)

        def package():
            page.write_text(source)
            manifest.write_text(json.dumps({'icons': [{'src': name} for name in icons]}))
            write_launcher(self.build, hosted=True)
            version = json.loads((self.build / 'kys-version.json').read_text())
            html = page.read_text(encoding='utf-8')
            self.assertLess(html.index(f'createLauncher("{version}",'), html.index('<script src='))
            self.assertIn(' async></script>', html)
            worker = (self.build / 'kys-sw.js').read_text(encoding='utf-8')
            self.assertIn(f"const revision = '{version}'", worker)
            shell = json.loads(worker.splitlines()[1].removeprefix('const shell = ').removesuffix(';'))
            hashes = {name: digest((self.build / name).read_bytes()) for name in SHELL}
            urls = {name: name + '?v=' + quote(value, safe='') for name, value in hashes.items() if name != page.name}
            self.assertEqual(shell, {urls.get(name, name): 'sha256-' + value for name, value in hashes.items()})
            for name in scripts:
                self.assertIn(f'src="{urls[name]}" integrity="sha256-{hashes[name]}"', html)
            for name in links:
                self.assertIn(f'href="{urls[name]}"', html)
            for name in ['kyschess.wasm.gz', 'sprite-worker.js', 'music-worker.js']:
                self.assertIn(f'"{name}": "{urls[name]}"', html)
            self.assertEqual([icon['src'] for icon in json.loads(manifest.read_bytes())['icons']],
                             [urls[name] for name in icons])
            return version, urls

        version, urls = package()
        self.assertEqual((version, urls), package())
        for name in ['kys_manifest.js', 'kyschess.wasm.gz', 'saves.js', 'sprite-worker.js', 'icon-192.png']:
            (self.build / name).write_bytes(b'new content')
            updated, new_urls = package()
            self.assertNotEqual(updated, version)
            changed = {key for key in urls if urls[key] != new_urls[key]}
            self.assertEqual(changed, {name, 'site.webmanifest'} if name in icons else {name})
            version, urls = updated, new_urls

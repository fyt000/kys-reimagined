import gzip
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from wasm.swarm_assets import MUSIC, PROJECT, REQUIRED, build_shell, stage_assets, stage_windows


class SwarmWasmTests(unittest.TestCase):
    def setUp(self):
        (PROJECT / 'tmp').mkdir(exist_ok=True)
        directory = tempfile.TemporaryDirectory(dir=PROJECT / 'tmp')
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.source = self.root / 'desktop/kys/game'
        self.output = self.root / 'web'
        self.game = self.output / 'kys/game'

    def test_build_switches_between_private_and_regular_executables(self):
        script = self.root / 'configure.ps1'
        script.write_text(r'''
param([string]$Repository, [string]$Stage, [string]$Python)
. (Join-Path $Repository 'wasm/WasmCommon.ps1')
function Invoke-NativeCommand($FilePath, $ArgumentList) {
    if ($FilePath -eq 'emcmake') {
        $swarm = $ArgumentList -contains '-DKYS_SWARM_APP=True'
        Set-Content build.ninja $(if ($swarm) { 'swarm' } else { 'kyschess' })
    } elseif ($FilePath -eq 'emmake') {
        $app = Get-Content build.ninja
        Set-Content "$app.wasm" $app -NoNewline
    }
}
function Invoke-ProjectPython($ProjectDir, $ArgumentList) { & $Python @ArgumentList }
$build = @{ WasmDir = "$Repository/wasm"; BuildDir = $Stage; DepsDir = $Stage }
Invoke-WasmConfigureBuild @build -Development -Swarm
Invoke-WasmConfigureBuild @build -Development
''', encoding='utf-8')
        subprocess.run(['pwsh', '-NoProfile', '-File', script, PROJECT, self.root, sys.executable], check=True)
        for app in ('swarm', 'kyschess'):
            self.assertEqual(gzip.decompress((self.root / f'{app}.wasm.gz').read_bytes()), app.encode())

    def test_private_shell_has_its_own_storage_and_no_zip_picker(self):
        original = (PROJECT / 'wasm/shell.html').read_bytes()
        build_shell(self.output)
        target = self.output / 'swarm-shell.html'
        html = target.read_text(encoding='utf-8')
        for marker in ('<title>群俠劫 SWARM</title>', 'aria-label="群俠劫"', "'swarm.wasm.gz'",
                       '#fs-btn { bottom: 19%;', '#context-menu-btn { bottom: 19%;',
                       "FS.mount(IDBFS, {}, '/swarm-persist')", "FS.symlink('/swarm-persist', '/persist')",
                       'src="kys_manifest.js"', 'src="saves.js"', '{{{ SCRIPT }}}'):
            self.assertIn(marker, html)
        for marker in ('id="game-source"', 'chooseGameSource', 'site.webmanifest', 'offline.js',
                       'kyschess.wasm.gz', "FS.mount(IDBFS, {}, '/persist')"):
            self.assertNotIn(marker, html)
        timestamp = target.stat().st_mtime_ns
        build_shell(self.output)
        self.assertEqual(target.stat().st_mtime_ns, timestamp)
        self.assertEqual((PROJECT / 'wasm/shell.html').read_bytes(), original)

    def write_inventory(self, *, profile='swarm', extra=()):
        files = [*REQUIRED, 'resource/cloud/0.webp', 'resource/item/3.webp', 'resource/fight/fight001.zip',
                 'music/2.mid', 'save/swarm.json', 'setting.json']
        for name in [*files, 'config/unlisted.yaml']:
            path = self.source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        (self.source / '.bootstrap-stamp.json').write_text(
            json.dumps(dict(profile=profile, files=files + list(extra))), encoding='utf-8-sig')

    def generate_bank(self, source, output):
        self.assertEqual({path.name for path in source.iterdir()}, {'mid.sf2', *(Path(name).name for name in MUSIC)})
        output.mkdir(parents=True)
        for path in source.glob('*.mid'):
            (output / f'{path.stem}.bin').write_bytes(b'bank')

    def test_windows_package_uses_native_assets_without_desktop_state(self):
        self.write_inventory(extra=['config/changelog.md'])
        package = self.root / 'windows'
        package.mkdir()
        stage_windows(self.source, package)
        game = package / 'game'
        files = {path.relative_to(game).as_posix() for path in game.rglob('*') if path.is_file()}
        self.assertEqual(files, {*REQUIRED, 'resource/cloud/0.webp', 'resource/item/3.webp',
                                 'resource/fight/fight001.zip'})
        self.assertEqual((self.source / 'save/swarm.json').read_bytes(), b'save/swarm.json')
        with self.assertRaises(FileExistsError):
            stage_windows(self.source, package)

    def test_hosted_package_has_only_runtime_files_and_rejects_reuse(self):
        self.game.mkdir(parents=True)
        (self.game / 'asset').write_bytes(b'game')
        runtime = {'swarm.js', 'swarm.wasm.gz', 'kys_manifest.js', 'music-worker.js', 'sprite-worker.js',
                   'music-loader.js', 'sprite-loader.js', 'wasm-loader.js', 'saves.js', 'favicon.png',
                   'apple-touch-icon.png'}
        for name in runtime | {'swarm.html', 'swarm.wasm', 'CMakeCache.txt', 'offline.js', 'kyschess.js'}:
            (self.output / name).write_bytes(name.encode())
        script = self.root / 'hosted.ps1'
        script.write_text(r'''
param([string]$Repository, [string]$Stage)
. (Join-Path $Repository 'wasm/WasmCommon.ps1')
. (Join-Path $Repository 'wasm/SwarmAssets.ps1')
function Write-ReleaseNotices($DestinationDir) { Set-Content "$DestinationDir/LICENSES.txt" 'test' }
New-SwarmWasmPackage -ProjectDir $Stage -BuildDir "$Stage/web" -DepsDir $Stage -Version fixture
''', encoding='utf-8')
        command = ['pwsh', '-NoProfile', '-File', script, PROJECT, self.root]
        subprocess.run(command, check=True)
        path = self.root / 'output/swarm/kys-swarm-fixture-web.zip'
        with zipfile.ZipFile(path) as archive:
            self.assertEqual(set(archive.namelist()), runtime | {'index.html', 'kys/game/asset', 'LICENSES.txt',
                                                               '_headers'})
            self.assertEqual(archive.read('index.html'), b'swarm.html')
        self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)

    def test_manifest_only_serves_inventory_assets_and_generated_packs(self):
        self.write_inventory()
        self.game.mkdir(parents=True)
        (self.game / 'stale.txt').write_bytes(b'stale')
        with patch('wasm.music_banks.generate', self.generate_bank):
            stage_assets(self.source, self.output)
        for group, sprite in [('cloud', '0.webp'), ('item', '3.webp')]:
            with zipfile.ZipFile(self.game / f'resource/{group}.zip') as archive:
                self.assertEqual(archive.namelist(), [sprite])
                self.assertEqual(archive.read(sprite), (self.source / f'resource/{group}/{sprite}').read_bytes())
        manifest = self.output / 'kys_manifest.js'
        subprocess.run([sys.executable, PROJECT / 'wasm/gen_manifest.py', self.game, manifest], check=True)
        content = manifest.read_text(encoding='utf-8')
        for name in ('resource/fight/swarm.zip', 'resource/fight/fight001.zip', 'resource/swarm/kit-world.zip',
                     'config/swarm_effects.yaml', 'config/swarm_changelog.md', 'font/wasm/chinese.ttf',
                     'font/wasm/english.ttf', 'resource/cloud.zip', 'resource/item.zip'):
            self.assertIn(f'"/game/{name}"', content)
        self.assertGreater(len(MUSIC), 1)
        for name in MUSIC:
            self.assertIn(f'"/game/{name}"', content)
            self.assertIn(f'"/game/music/banks/{Path(name).stem}.bin"', content)
        for name in ('config/unlisted.yaml', 'save', 'setting.json', 'music/mid.sf2', 'music/2.mid',
                     'font/chinese.ttf', 'resource/cloud', 'resource/item', 'stale.txt'):
            self.assertFalse((self.game / name).exists(), name)
        self.assertEqual((self.source / 'save/swarm.json').read_bytes(), b'save/swarm.json')

    def test_invalid_inventory_leaves_last_site_and_desktop_stage_intact(self):
        self.game.mkdir(parents=True)
        previous = self.game / 'current.txt'
        previous.write_bytes(b'current')
        self.write_inventory(profile='full')
        with self.assertRaisesRegex(ValueError, 'Profile swarm'):
            stage_assets(self.source, self.output)
        self.write_inventory(extra=['resource/../save/swarm.json'])
        with self.assertRaisesRegex(ValueError, 'Invalid SWARM inventory'):
            stage_assets(self.source, self.output)
        self.write_inventory()
        with self.assertRaisesRegex(ValueError, 'separate directory'):
            stage_assets(self.source, self.root / 'desktop')
        (self.source / 'resource/swarm/kit-world.zip').unlink()
        with self.assertRaisesRegex(ValueError, 'kit-world.zip'):
            stage_assets(self.source, self.output)
        self.assertEqual(previous.read_bytes(), b'current')
        self.assertTrue((self.source / 'save/swarm.json').is_file())

    def test_interrupted_restage_restores_previous_tree(self):
        self.write_inventory()
        self.game.mkdir(parents=True)
        previous = self.game / 'current.txt'
        previous.write_bytes(b'current')
        replace = Path.replace

        def interrupt_publish(source, target):
            if source.name == 'game' and target == self.game:
                raise PermissionError('busy')
            return replace(source, target)

        with patch('wasm.music_banks.generate', self.generate_bank), patch.object(Path, 'replace', interrupt_publish):
            with self.assertRaisesRegex(PermissionError, 'busy'):
                stage_assets(self.source, self.output)
        self.assertEqual(previous.read_bytes(), b'current')

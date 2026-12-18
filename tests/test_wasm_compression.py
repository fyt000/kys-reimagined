import base64
import gzip
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from wasm.compress_wasm import compress_wasm
from wasm.pack_textures import pack_textures


class WasmCompressionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'tmp').mkdir(exist_ok=True)

    def test_texture_archive_tracks_the_whole_folder_and_ignores_timestamps(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            group = Path(directory) / 'item'
            group.mkdir()
            output = group.with_suffix('.zip')
            with self.assertRaisesRegex(ValueError, 'empty texture group'):
                pack_textures(group)
            (group / 'index.ka').write_bytes(b'offsets')
            icon = group / '7.webp'
            icon.write_bytes(b'first')
            pack_textures(group)
            original = output.read_bytes()
            os.utime(icon, (1000000000, 1000000000))
            pack_textures(group)
            self.assertEqual(output.read_bytes(), original)
            with ZipFile(output) as archive:
                self.assertEqual(archive.namelist(), ['7.webp', 'index.ka'])
                self.assertEqual(archive.read('index.ka'), b'offsets')

            (group / 'index.ka').unlink()
            (group / 'index.txt').write_bytes(b'new offsets')
            icon.write_bytes(b'other')
            pack_textures(group)
            with ZipFile(output) as archive:
                self.assertEqual(archive.namelist(), ['7.webp', 'index.txt'])
                self.assertEqual(archive.read('7.webp'), b'other')
                self.assertEqual(archive.read('index.txt'), b'new offsets')

    def test_manifest_tracks_content_even_when_size_and_path_are_unchanged(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            game = Path(directory) / 'game'
            game.mkdir()
            manifest = game.parent / 'kys_manifest.js'
            (game / 'a.zip').write_bytes(b'fixed')
            for payload in (b'first', b'other'):
                (game / 'b.zip').write_bytes(payload)
                subprocess.run([sys.executable, str(ROOT / 'wasm/gen_manifest.py'), str(game), str(manifest)], check=True)
                hashes = next(line for line in manifest.read_text().splitlines() if line.startswith('  hashes: '))
                self.assertEqual(json.loads(hashes.split(': ', 1)[1]), [
                    base64.b64encode(hashlib.sha256(data).digest()).decode() for data in (b'fixed', payload)
                ])

    def test_gzip_is_reproducible_and_preserves_the_executable(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            source = Path(directory) / 'game.wasm'
            binary = b'\0asm\1\0\0\0' + bytes(range(256)) * 20
            source.write_bytes(binary)
            output = compress_wasm(source)
            compressed = output.read_bytes()
            self.assertEqual(gzip.decompress(compressed), binary)
            self.assertEqual(source.read_bytes(), binary)
            self.assertLess(len(compressed), len(binary))
            self.assertEqual(compress_wasm(source).read_bytes(), compressed)
            fast = compress_wasm(source, level=1).read_bytes()
            self.assertEqual(gzip.decompress(fast), binary)
            self.assertEqual(compress_wasm(source, level=1).read_bytes(), fast)

    def test_incremental_build_skips_configuration_and_gzip_until_inputs_change(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            script = Path(directory) / 'build.ps1'
            script.write_text(r'''
param([string]$Repository, [string]$Stage)
. (Join-Path $Repository 'wasm/WasmCommon.ps1')
$env:EMSCRIPTEN_ROOT = $Stage
$script:calls = @()
function Invoke-NativeCommand($FilePath, $ArgumentList) {
    $script:calls += $FilePath
    if ($FilePath -eq 'emcmake') { Set-Content build.ninja 'configured' }
}
function Invoke-ProjectPython($ProjectDir, $ArgumentList) {
    $script:calls += "gzip-$($ArgumentList[-1])"
    Set-Content kyschess.wasm.gz 'compressed'
}
Set-Content (Join-Path $Stage 'kyschess.wasm') 'binary'
$argsForBuild = @{ WasmDir = "$Repository/wasm"; BuildDir = $Stage; DepsDir = $Stage }
Invoke-WasmConfigureBuild @argsForBuild -Development
Invoke-WasmConfigureBuild @argsForBuild -Development
[IO.File]::SetLastWriteTimeUtc("$Stage/kyschess.wasm.gz", [datetime]'2000-01-01')
Invoke-WasmConfigureBuild @argsForBuild -Development
if (($script:calls -join ',') -ne 'emcmake,emmake,gzip-1,emmake,emmake,gzip-1') {
    throw "Unexpected build calls: $script:calls"
}
''', encoding='utf-8')
            subprocess.run(['pwsh', '-NoProfile', '-File', str(script), str(ROOT), directory], check=True)

    def test_deployment_validators_require_gzip_and_reject_raw_and_oversized_executables(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            script = Path(directory) / 'validate.ps1'
            script.write_text(r'''
param([string]$Repository, [string]$Stage)
$ErrorActionPreference = 'Stop'
. (Join-Path $Repository 'wasm/WasmCommon.ps1')
Add-Type -AssemblyName System.IO.Compression.FileSystem
$dist = Join-Path $Stage 'dist'
foreach ($name in Get-WasmDeploymentArtifactNames) {
    $path = Join-Path $dist $name
    New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null
    [IO.File]::WriteAllText($path, 'fixture kyschess.html')
}
$manifestPath = Join-Path $dist (Get-WasmManifestFileName)
$fixtureBytes = [System.Text.Encoding]::UTF8.GetByteCount('fixture kyschess.html')
$manifestDirs = @('/game', '/game/config', '/game/font', '/game/font/wasm', '/game/music', '/game/music/banks', '/game/resource', '/game/save')
$manifestFiles = @(Get-WasmRequiredManifestGameAssetNames | ForEach-Object { "/game/$_" })
$manifestSizes = @(1..$manifestFiles.Count | ForEach-Object { $fixtureBytes })
$fixtureHash = [Convert]::ToBase64String([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes('fixture kyschess.html')))
$manifestHashes = @($fixtureHash) * $manifestFiles.Count
function New-FixtureManifest($Dirs = $manifestDirs, $Files = $manifestFiles, $Sizes = $manifestSizes, $Hashes = $manifestHashes) {
    $dirJson = ConvertTo-Json -InputObject $Dirs -Compress
    $fileJson = ConvertTo-Json -InputObject $Files -Compress
    $sizeJson = ConvertTo-Json -InputObject $Sizes -Compress
    $hashJson = ConvertTo-Json -InputObject $Hashes -Compress
    "var KYS_MANIFEST = {`n  dirs: $dirJson,`n  files: $fileJson,`n  sizes: $sizeJson,`n  hashes: $hashJson`n};`n"
}
$validManifest = New-FixtureManifest
[IO.File]::WriteAllText($manifestPath, $validManifest)
function Check-Package([bool]$ShouldPass) {
    $zip = Join-Path $Stage "$([guid]::NewGuid()).zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($dist, $zip)
    foreach ($check in @(
        { Assert-WasmDeploymentDirectory -DistDir $dist },
        { Assert-WasmDeploymentArchive -PackagePath $zip }
    )) {
        $passed = $true
        try { & $check } catch { $passed = $false }
        if ($passed -ne $ShouldPass) { throw 'Unexpected deployment validation result' }
    }
}
Check-Package $true
$unversionedZip = Join-Path $Stage 'unversioned.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($dist, $unversionedZip)
$versionPath = Join-Path $dist 'kys/game/config/release.ini'
$versionConfig = Get-ReleaseVersionConfigContent -Version '9.8.7'
[IO.File]::WriteAllText($versionPath, $versionConfig)
$versionedFiles = $manifestFiles + '/game/config/release.ini'
$versionedSizes = $manifestSizes + [Text.Encoding]::UTF8.GetByteCount($versionConfig)
$versionedHashes = $manifestHashes + [Convert]::ToBase64String([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($versionConfig)))
[IO.File]::WriteAllText($manifestPath, (New-FixtureManifest -Files $versionedFiles -Sizes $versionedSizes -Hashes $versionedHashes))
$versionedZip = Join-Path $Stage 'versioned.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($dist, $versionedZip)
Assert-WasmDeploymentArchive -PackagePath $versionedZip -ExpectedVersion '9.8.7'
foreach ($spec in @(
    @{ Zip = $versionedZip; Error = 'does not match version 9.8.6' },
    @{ Zip = $unversionedZip; Error = 'missing release.ini' }
)) {
    $errorMessage = $null
    try {
        Assert-WasmDeploymentArchive -PackagePath $spec.Zip -ExpectedVersion '9.8.6'
    } catch {
        $errorMessage = $_.Exception.Message
    }
    if ($errorMessage -notlike "*$($spec.Error)*") {
        throw "Unexpected version check result: $errorMessage"
    }
}
Remove-Item -LiteralPath $versionPath
$emptyManifest = New-FixtureManifest -Files @() -Sizes @() -Hashes @()
$zeroSizes = @($manifestSizes)
$zeroSizes[0] = 0
foreach ($invalid in @(
    "/*`n  files: $($manifestFiles | ConvertTo-Json -Compress)`n*/`n$emptyManifest",
    $emptyManifest,
    ($validManifest -replace 'dirs: \[.*\]', 'dirs: [=]'),
    (New-FixtureManifest -Dirs @('/game')),
    (New-FixtureManifest -Dirs (@('/game/resource') + $manifestDirs[0..5] + '/game/save')),
    (New-FixtureManifest -Files (,$manifestFiles)),
    (New-FixtureManifest -Sizes @($fixtureBytes)),
    (New-FixtureManifest -Dirs ($manifestDirs + '/game/resource/kit-palace-estate.zip')),
    (New-FixtureManifest -Dirs ($manifestDirs + '/game/resource/kit-palace-estate.zip/')),
    (New-FixtureManifest -Sizes $zeroSizes),
    (New-FixtureManifest -Hashes @())
)) {
    [IO.File]::WriteAllText($manifestPath, $invalid)
    Check-Package $false
}
foreach ($missing in @('/game/font/wasm/chinese.ttf', '/game/config/chess_roles.bin')) {
    $files = @($manifestFiles | Where-Object { $_ -ne $missing })
    $partial = New-FixtureManifest -Files $files -Sizes (@($fixtureBytes) * $files.Count) -Hashes (@($fixtureHash) * $files.Count)
    [IO.File]::WriteAllText($manifestPath, $partial)
    Check-Package $false
}
[IO.File]::WriteAllText($manifestPath, $validManifest)
$kitPath = Join-Path $dist 'kys/game/resource/kit-palace-estate.zip'
[IO.File]::WriteAllText($kitPath, 'changed kyschess.html')
Check-Package $false
[IO.File]::WriteAllBytes($kitPath, [byte[]]@())
Check-Package $false
[IO.File]::WriteAllText($kitPath, 'fixture kyschess.html')
$dupZip = Join-Path $Stage 'duplicate-entry.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($dist, $dupZip)
$dupArchive = [IO.Compression.ZipFile]::Open($dupZip, [IO.Compression.ZipArchiveMode]::Update)
try {
    $dupEntry = $dupArchive.CreateEntry('kys/game/config/chess_roles.bin')
    $writer = [IO.StreamWriter]::new($dupEntry.Open())
    try { $writer.Write('fixture kyschess.html') } finally { $writer.Dispose() }
} finally {
    $dupArchive.Dispose()
}
$dupPassed = $true
try { Assert-WasmDeploymentArchive -PackagePath $dupZip } catch { $dupPassed = $false }
if ($dupPassed) { throw 'Duplicate ZIP entry should have failed validation' }
$caseZip = Join-Path $Stage 'case-duplicate-entry.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($dist, $caseZip)
$caseArchive = [IO.Compression.ZipFile]::Open($caseZip, [IO.Compression.ZipArchiveMode]::Update)
try {
    $caseEntry = $caseArchive.CreateEntry('KYS/game/config/chess_roles.bin')
    $writer = [IO.StreamWriter]::new($caseEntry.Open())
    try { $writer.Write('fixture kyschess.html') } finally { $writer.Dispose() }
} finally {
    $caseArchive.Dispose()
}
$casePassed = $true
try { Assert-WasmDeploymentArchive -PackagePath $caseZip } catch { $casePassed = $false }
if ($casePassed) { throw 'Case-colliding ZIP entry should have failed validation' }
foreach ($spec in @(
    @{ Entry = 'kys/game/config/chess_roles.bin/'; Expected = 'file/directory path collision'; Prepend = $false },
    @{ Entry = 'kys/game/config/chess_roles.bin/'; Expected = 'file/directory path collision'; Prepend = $true },
    @{ Entry = 'kys/game/config/chess_roles.bin/nested.txt'; Expected = 'file/directory path collision'; Prepend = $false },
    @{ Entry = 'kys/game/config/chess_roles.bin/nested.txt'; Expected = 'file/directory path collision'; Prepend = $true },
    @{ Entry = ' index.html'; Expected = 'noncanonical archive entry'; Prepend = $false },
    @{ Entry = 'kys/game/resource//'; Expected = 'noncanonical archive entry'; Prepend = $false },
    @{ Entry = "kys/game/resource/COM$([char]0x00B9).txt"; Expected = 'noncanonical archive entry'; Prepend = $false },
    @{ Entry = 'kys/game/resource/NUL .txt'; Expected = 'noncanonical archive entry'; Prepend = $false },
    @{ Entry = 'kys/game/Resource/extra.txt'; Expected = 'case-colliding directory path'; Prepend = $false },
    @{ Entry = 'kys/game/music\mid.sf2'; Expected = 'native-only asset'; Prepend = $false },
    @{ Entry = 'kyschess.wasm/'; Expected = 'not kyschess.wasm'; Prepend = $false }
)) {
    $badZip = Join-Path $Stage "$([guid]::NewGuid()).zip"
    if ($spec.Prepend) {
        $baseZip = Join-Path $Stage "$([guid]::NewGuid()).zip"
        [IO.Compression.ZipFile]::CreateFromDirectory($dist, $baseZip)
        $src = [IO.Compression.ZipFile]::OpenRead($baseZip)
        $dst = [IO.Compression.ZipFile]::Open($badZip, [IO.Compression.ZipArchiveMode]::Create)
        try {
            $first = $dst.CreateEntry($spec.Entry)
            if (-not $spec.Entry.EndsWith('/')) {
                $w = [IO.StreamWriter]::new($first.Open())
                try { $w.Write('nested') } finally { $w.Dispose() }
            }
            foreach ($e in $src.Entries) {
                $copy = $dst.CreateEntry($e.FullName)
                $inStream = $e.Open()
                $outStream = $copy.Open()
                try { $inStream.CopyTo($outStream) } finally { $outStream.Dispose(); $inStream.Dispose() }
            }
        } finally {
            $dst.Dispose()
            $src.Dispose()
        }
    } else {
        [IO.Compression.ZipFile]::CreateFromDirectory($dist, $badZip)
        $badArchive = [IO.Compression.ZipFile]::Open($badZip, [IO.Compression.ZipArchiveMode]::Update)
        try {
            $badEntry = $badArchive.CreateEntry($spec.Entry)
            if (-not $spec.Entry.EndsWith('/')) {
                $writer = [IO.StreamWriter]::new($badEntry.Open())
                try { $writer.Write('nested') } finally { $writer.Dispose() }
            }
        } finally {
            $badArchive.Dispose()
        }
    }
    $err = $null
    try {
        Assert-WasmDeploymentArchive -PackagePath $badZip
    } catch {
        $err = $_.Exception.Message
    }
    if ($null -eq $err -or $err -notmatch [regex]::Escape($spec.Expected)) {
        throw "ZIP entry '$($spec.Entry)' (prepend=$($spec.Prepend)) expected '$($spec.Expected)', got: $err"
    }
}
$raw = Join-Path $dist 'kyschess.wasm'
[IO.File]::WriteAllText($raw, 'raw executable')
Check-Package $false
Remove-Item -LiteralPath $raw
$gzip = [IO.File]::OpenWrite((Join-Path $dist 'kyschess.wasm.gz'))
$gzip.SetLength(25MB + 1)
$gzip.Dispose()
Check-Package $false
''', encoding='utf-8')
            completed = subprocess.run(
                ['pwsh', '-NoProfile', '-File', str(script), str(ROOT), directory],
                text=True, encoding='utf-8', capture_output=True,
            )
            self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)

    def test_archive_validator_rejects_conin_under_turkish_culture_in_fresh_process(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            script = Path(directory) / 'validate_tr.ps1'
            script.write_text(r'''
param([string]$Repository, [string]$Stage)
$ErrorActionPreference = 'Stop'
# Set Turkish culture before loading or invoking any validator so regex caches cannot mask casing bugs.
[System.Threading.Thread]::CurrentThread.CurrentCulture = [System.Globalization.CultureInfo]::GetCultureInfo('tr-TR')
. (Join-Path $Repository 'wasm/WasmCommon.ps1')
Add-Type -AssemblyName System.IO.Compression.FileSystem
$dist = Join-Path $Stage 'dist'
foreach ($name in Get-WasmDeploymentArtifactNames) {
    $path = Join-Path $dist $name
    New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null
    [IO.File]::WriteAllText($path, 'fixture kyschess.html')
}
$manifestPath = Join-Path $dist (Get-WasmManifestFileName)
$fixtureBytes = [System.Text.Encoding]::UTF8.GetByteCount('fixture kyschess.html')
$manifestDirs = @('/game', '/game/config', '/game/font', '/game/font/wasm', '/game/music', '/game/music/banks', '/game/resource', '/game/save')
$manifestFiles = @(Get-WasmRequiredManifestGameAssetNames | ForEach-Object { "/game/$_" })
$manifestSizes = @(1..$manifestFiles.Count | ForEach-Object { $fixtureBytes })
$fixtureHash = [Convert]::ToBase64String([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes('fixture kyschess.html')))
$manifestHashes = @($fixtureHash) * $manifestFiles.Count
[IO.File]::WriteAllText($manifestPath, "var KYS_MANIFEST = {`n  dirs: $($manifestDirs | ConvertTo-Json -Compress),`n  files: $($manifestFiles | ConvertTo-Json -Compress),`n  sizes: $($manifestSizes | ConvertTo-Json -Compress),`n  hashes: $(ConvertTo-Json -InputObject $manifestHashes -Compress)`n};`n")
$badZip = Join-Path $Stage 'conin-tr.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($dist, $badZip)
$archive = [IO.Compression.ZipFile]::Open($badZip, [IO.Compression.ZipArchiveMode]::Update)
try {
    $entry = $archive.CreateEntry('kys/game/resource/conin$.txt')
    $writer = [IO.StreamWriter]::new($entry.Open())
    try { $writer.Write('nested') } finally { $writer.Dispose() }
} finally {
    $archive.Dispose()
}
$err = $null
try {
    Assert-WasmDeploymentArchive -PackagePath $badZip
} catch {
    $err = $_.Exception.Message
}
if ($null -eq $err -or $err -notmatch [regex]::Escape('noncanonical archive entry')) {
    throw "Expected Turkish-culture conin$.txt rejection, got: $err"
}
''', encoding='utf-8')
            completed = subprocess.run(
                ['pwsh', '-NoProfile', '-File', str(script), str(ROOT), directory],
                text=True, encoding='utf-8', capture_output=True,
            )
            self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)


if __name__ == '__main__':
    unittest.main()

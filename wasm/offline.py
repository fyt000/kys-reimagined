"""Build the cacheable launcher and index web assets in a player ZIP."""
import argparse
from base64 import b64encode
import hashlib
import json
from pathlib import Path
import re
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED, ZIP_STORED

HERE = Path(__file__).parent
SHELL = (
    'kyschess.html', 'kyschess.js', 'kyschess.wasm.gz', 'kys_manifest.js',
    'wasm-loader.js', 'music-loader.js', 'sprite-loader.js', 'offline.js', 'saves.js',
    'music-worker.js', 'sprite-worker.js', 'site.webmanifest',
    'favicon.png', 'apple-touch-icon.png', 'icon-192.png', 'icon-512.png',
)


def digest(data):
    return b64encode(hashlib.sha256(data).digest()).decode('ascii')


def write_launcher(build):
    hashes = {name: 'sha256-' + digest((build / name).read_bytes()) for name in SHELL}
    worker = (HERE / 'offline-worker.js').read_text(encoding='utf-8')
    revision = hashlib.sha256((json.dumps(hashes) + worker).encode()).hexdigest()
    (build / 'kys-sw.js').write_text(
        f"const revision = '{revision}';\nconst shell = {json.dumps(hashes)};\n" + worker,
        encoding='utf-8', newline='\n')


def write_pack(deployment, output, windows=None):
    # Both fresh and reused releases bundle the exact validated site archive.
    if deployment.resolve() == output.resolve():
        raise ValueError('Deployment and asset ZIP paths must differ')
    if windows and windows.resolve() in output.resolve().parents:
        raise ValueError('The output ZIP must be outside the Windows package')
    with ZipFile(deployment) as site:
        _bundle(site, output, windows)


def _bundle(site, output, windows):
    source = site.read('kys_manifest.js').decode('utf-8')
    manifest = {key: json.loads(value) for key, value in
                re.findall(r'^  (files|hashes|sizes): (\[.*\]),?\r?$', source, re.M)}
    if manifest.keys() != {'files', 'sizes', 'hashes'}:
        raise ValueError('Missing game asset metadata in kys_manifest.js')
    entries = zip(manifest['files'], manifest['sizes'], manifest['hashes'], strict=True)
    native = {p.relative_to(windows).as_posix(): p for p in windows.rglob('*') if p.is_file()} if windows else {}
    if windows and not {'bin/kys.exe', '金群自走棋.exe', 'LICENSES.txt'} <= native.keys():
        raise ValueError('Expected a staged Windows release')
    if any(name.startswith('web/') for name in native):
        raise ValueError('Reserved web/ directory in the Windows package')
    with ZipFile(output, 'w', ZIP_STORED, allowZip64=False) as archive:
        offsets = []
        for path, size, expected in entries:
            if not path.startswith('/game/') or '..' in path.split('/') or '\\' in path:
                raise ValueError(f'Invalid asset path: {path}')
            name = 'kys' + path
            data = site.read(name)
            if len(data) != size or digest(data) != expected:
                raise ValueError(f'Stale manifest: {path}')
            if windows and path.startswith('/game/music/banks/'):
                name = 'web' + path
            elif windows:
                # The launcher uses byte offsets. Windows keeps its native font paths.
                name = path[1:]
                if path.startswith('/game/font/wasm/'):
                    name = 'game/font/' + path.removeprefix('/game/font/wasm/')
                match = native.pop(name, None)
                if match is None or match.read_bytes() != data:
                    raise ValueError(f'Windows and web assets differ: {path}')
            # Fixed ZIP metadata makes repeated builds of the same pack identical.
            archive.writestr(ZipInfo(name), data)
            offsets.append(archive.fp.tell() - size)
        # Keep all native-only bytes after the last indexed slice so a browser
        # retaining a local copy can omit the entire Windows runtime.
        notices = 'web/LICENSES.txt' if windows else 'LICENSES.txt'
        archive.writestr(ZipInfo(notices), site.read('LICENSES.txt'))
        for name in sorted(native):
            archive.write(native[name], name, compress_type=ZIP_DEFLATED)
        # Store the byte index in the standard ZIP comment. No archive parser or
        # untrusted filenames are needed in the browser. All slices are verified.
        index = json.dumps(offsets, separators=(',', ':')).encode('ascii')
        fingerprint = digest(''.join(manifest['hashes']).encode()).encode('ascii')
        trailer = index + fingerprint + f'{len(index):08d}KYS1'.encode('ascii')
        if len(trailer) > 65535:
            raise ValueError('Asset index exceeds ZIP comment capacity')
        archive.comment = trailer
    print(f'Player ZIP: {output} ({len(offsets)} web assets, {output.stat().st_size:,} bytes)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='Launcher directory or validated dist.zip')
    parser.add_argument('pack', nargs='?', type=Path, help='Output asset ZIP for a validated dist.zip')
    parser.add_argument('--windows', type=Path, help='Include a staged Windows release in the player ZIP')
    args = parser.parse_args()
    if args.pack:
        write_pack(args.build, args.pack, args.windows)
    else:
        write_launcher(args.build)

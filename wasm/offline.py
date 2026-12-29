"""Build the cacheable launcher and index web assets in a player ZIP."""
import argparse
from base64 import b64encode
import hashlib
import json
from pathlib import Path
import re
from urllib.parse import quote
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


def version_launcher(build, hashes, worker):
    # Only stamp the staged site. Incremental builds and standalone bundles
    # use the original shell and filenames.
    def asset_url(name):
        return name + '?v=' + quote(hashes[name].removeprefix('sha256-'), safe='')

    # Stamp dependencies first so the manifest hash covers the final icon URLs.
    manifest = build / 'site.webmanifest'
    data = json.loads(manifest.read_bytes())
    icons = {icon['src'] for icon in data['icons']}
    for icon in data['icons']:
        icon['src'] = asset_url(icon['src'])
    contents = json.dumps(data, indent=2).encode()
    manifest.write_bytes(contents)
    hashes[manifest.name] = 'sha256-' + digest(contents)

    bootstrap = (HERE / 'launcher.js').read_text(encoding='utf-8')
    page = build / 'kyschess.html'
    html = page.read_text(encoding='utf-8')
    dynamic = {}
    # Emscripten strips attribute quotes in optimized builds.
    for name in SHELL:
        if name == page.name or name in icons:
            continue
        if name.endswith(('-worker.js', '.wasm.gz')):
            dynamic[name] = asset_url(name)
            continue
        script = name.endswith('.js')
        tag = r'script\b[^>]*?\bsrc' if script else r'link\b[^>]*?\bhref'
        integrity = f' integrity="{hashes[name]}"' if script else ''
        html, count = re.subn(
            rf'(<{tag}=)["\']?{re.escape(name)}["\']?(?=[\s>])',
            rf'\1"{asset_url(name)}"{integrity}', html)
        if count != 1:
            raise ValueError(f'Expected one launcher reference for {name}')
    # The page and worker share a cache ID. Hash all inputs before inserting
    # that ID into the page, then pin the finished page for the worker.
    version = hashlib.sha256((html + bootstrap + json.dumps(dynamic) + worker).encode()).hexdigest()[:24]
    inline = (f'<script>globalThis.kysLauncher = createLauncher("{version}", {json.dumps(dynamic)});\n'
              f'{bootstrap}</script>')
    html = html.replace('<script', inline + '<script', 1)
    page.write_text(html, encoding='utf-8', newline='\n')
    (build / 'kys-version.json').write_text(json.dumps(version), encoding='utf-8')
    hashes[page.name] = 'sha256-' + digest(page.read_bytes())
    return version, {name if name == page.name else asset_url(name): value for name, value in hashes.items()}


def write_launcher(build, *, hosted=False):
    hashes = {name: 'sha256-' + digest((build / name).read_bytes()) for name in SHELL}
    worker = (HERE / 'offline-worker.js').read_text(encoding='utf-8')
    if hosted:
        revision, hashes = version_launcher(build, hashes, worker)
    else:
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
    parser.add_argument('--hosted', action='store_true', help='Version URLs in a fresh deployment directory')
    args = parser.parse_args()
    if args.pack:
        write_pack(args.build, args.pack, args.windows)
    else:
        write_launcher(args.build, hosted=args.hosted)

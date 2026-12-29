"""Stage SWARM player assets for Windows or the online-only web shell."""
import argparse
import json
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

from wasm.pack_textures import pack_textures


PROJECT = Path(__file__).resolve().parents[1]
MUSIC = (
    'music/16.mid',
    *(f'music/{int(track)}.mid' for track in
      (PROJECT / 'src/BattleMusic.inc').read_text(encoding='utf-8').split(',')),
)
REQUIRED = (
    'config/swarm_effects.yaml', 'config/swarm_changelog.md', 'config/chess_roles.bin', 'config/chess_maps.bin',
    'resource/fight/swarm.zip', 'resource/swarm/0.webp', 'resource/swarm/effects.zip',
    'resource/swarm/kit-world.zip', 'font/chinese.ttf', 'font/english.ttf',
    *MUSIC, 'music/mid.sf2',
    *(f'resource/kit-{name}.zip' for name in (
        'shared-nature', 'mountain-sect', 'palace-estate', 'chess-hubs',
        'snow-mountain', 'mountain-cave', 'riverside')),
)


def build_shell(output: Path) -> None:
    # Keep the shared browser input, streaming loaders, audio lifecycle and recovery UI.
    html = (PROJECT / 'wasm/shell.html').read_text(encoding='utf-8')
    start = html.index('<section id="game-source"')
    end = html.index('<div id="startup-details">', start)
    html = html[:start] + html[end:]
    edits = {
        '<title>KYS-CPP</title>': '<title>群俠劫 SWARM</title>',
        '<link rel="manifest" href="site.webmanifest">': '',
        '<script src="offline.js"></script>': '',
        'chooseGameSource(globalThis.KYS_MANIFEST)': 'Promise.resolve()',
        # Keep browser controls clear of the skill icons and dash button in both input modes.
        '#fs-btn { bottom: 6px;': '#fs-btn { bottom: 19%;',
        '#context-menu-btn { bottom: 6px;': '#context-menu-btn { bottom: 19%;',
        "'kyschess.wasm.gz'": "'swarm.wasm.gz'",
        # IDBFS names databases after the mount point. Keep the virtual paths
        # used by both the SWARM profile and the shared settings implementation.
        "FS.mkdir('/persist')": "FS.mkdir('/swarm-persist')",
        "FS.mount(IDBFS, {}, '/persist');": (
            "FS.mount(IDBFS, {}, '/swarm-persist');\n"
            "                FS.symlink('/swarm-persist', '/persist');"
        ),
    }
    for before, after in edits.items():
        if html.count(before) != 1:
            raise ValueError(f'Unexpected WASM shell template, check {before!r}')
        html = html.replace(before, after)
    data = html.replace('金群自走棋', '群俠劫').encode('utf-8')
    target = output / 'swarm-shell.html'
    if not target.is_file() or target.read_bytes() != data:
        output.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)


def player_files(source: Path):
    # The bootstrap inventory deliberately excludes desktop saves and settings.
    stamp = json.loads((source / '.bootstrap-stamp.json').read_text(encoding='utf-8-sig'))
    if stamp.get('profile') != 'swarm':
        raise ValueError('Run bootstrap.ps1 -Profile swarm before packaging SWARM')
    files = set(stamp['files'])
    for name in REQUIRED:
        if name not in files or not (source / name).is_file():
            raise ValueError(f'Missing SWARM asset: {name}')
    for name in sorted(files):
        relative = Path(name)
        if relative.anchor or '..' in relative.parts:
            raise ValueError(f'Invalid SWARM inventory entry: {name}')
        if relative.parts[0] == 'music':
            if name not in MUSIC and name != 'music/mid.sf2':
                continue
        elif relative.parts[0] not in {'config', 'cc', 'resource', 'sound', 'font'}:
            continue
        if name != 'config/changelog.md':
            yield relative


def stage_windows(source: Path, output: Path) -> None:
    game = output / 'game'
    game.mkdir()
    for relative in player_files(source):
        target = game / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source / relative, target)


def stage_assets(source: Path, output: Path) -> None:
    from wasm.music_banks import generate

    destination = output / 'kys/game'
    if destination.resolve() != output.resolve() / 'kys/game' or destination.resolve() == source.resolve():
        raise ValueError('SWARM web assets require a separate directory')
    temp = PROJECT / 'tmp'
    temp.mkdir(exist_ok=True)
    with TemporaryDirectory(dir=temp) as scratch:
        stage = Path(scratch) / 'game'
        unpacked = Path(scratch) / 'unpacked'
        for relative in player_files(source):
            target = stage / relative
            if relative.parts[0] == 'font':
                # The chess release subset omits characters used only by SWARM.
                target = stage / 'font/wasm' / relative.name
            elif relative.parts[0] == 'music':
                target = unpacked / relative
            elif relative.as_posix().startswith(('resource/cloud/', 'resource/item/')):
                target = unpacked / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source / relative, target)

        for group in ('resource/cloud', 'resource/item'):
            folder = unpacked / group
            pack_textures(folder)
            folder.with_suffix('.zip').replace((stage / group).with_suffix('.zip'))
        generate(unpacked / 'music', stage / 'music/banks')
        for name in MUSIC:
            (unpacked / name).replace(stage / name)

        # Publish only the fresh tree. A retired asset must not survive a restage.
        destination.parent.mkdir(parents=True, exist_ok=True)
        previous = Path(scratch) / 'previous'
        if destination.exists():
            destination.replace(previous)
        try:
            stage.replace(destination)
        except OSError:
            if previous.exists():
                previous.replace(destination)
            raise


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('task', choices=('shell', 'assets', 'windows'))
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    if args.task == 'windows':
        stage_windows(PROJECT / 'build/swarm/game', args.output)
    elif args.output.resolve() not in {(PROJECT / 'build/swarm').resolve() / name for name in ('web', 'web-release')}:
        parser.error('Expected the SWARM development or release web directory')
    elif args.task == 'shell':
        build_shell(args.output)
    else:
        stage_assets(PROJECT / 'build/swarm/game', args.output)

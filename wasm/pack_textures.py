"""Build reproducible TextureManager archives from complete staged folders."""
from pathlib import Path
import sys
from zipfile import ZipFile, ZipInfo


def pack_textures(folder: Path) -> None:
    files = {path.relative_to(folder).as_posix(): path for path in folder.rglob('*') if path.is_file()}
    if not files:
        raise ValueError(f'Missing or empty texture group: {folder}')
    names = sorted(files)
    output = folder.with_suffix('.zip')
    with ZipFile(output, 'w') as archive:
        for name in names:
            # Store the original WebPs with fixed timestamps and platform metadata.
            info = ZipInfo(name)
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            archive.writestr(info, files[name].read_bytes())

    with ZipFile(output) as archive:
        if archive.namelist() != names:
            raise ValueError(f'Incorrect texture archive members: {output}')
        for name in names:
            if archive.read(name) != files[name].read_bytes():
                raise ValueError(f'Incorrect texture archive content: {output} / {name}')
    print(f'{output.name}: {len(names)} files, {output.stat().st_size} bytes')


if __name__ == '__main__':
    for directory in sys.argv[1:]:
        pack_textures(Path(directory))

#!/usr/bin/env python3
"""Generate the WASM SoundFont at Vorbis quality 4 and its HTTP gzip sidecar."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from functools import cache
import gzip
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import sys
import sysconfig

import numpy as np


VORBIS_QUALITY = 4
SAMPLE_HEADER = struct.Struct('<20sIIIIIBbHH')
ROOT = Path(__file__).resolve().parents[1]
CODEC_DIR = ROOT / 'tools/soundfont'
CODEC_INPUTS = [CODEC_DIR / name for name in ('soundfont.cpp', 'CMakeLists.txt', 'vcpkg.json')]


def host_cmake():
    # The WASM environment prepends an older CMake that may predate the host VS.
    if sys.platform == 'win32':
        vswhere = Path(os.environ['ProgramFiles(x86)']) / 'Microsoft Visual Studio/Installer/vswhere.exe'
        if vswhere.exists():
            paths = subprocess.check_output([
                vswhere, '-latest', '-products', '*', '-utf8', '-find',
                r'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
            ], encoding='utf-8').splitlines()
            if paths:
                return paths[0]
    return 'cmake'


@cache
def soundfont_codec():
    """Build the host-only extension once per Python ABI and load it in process."""
    abi = sysconfig.get_config_var('SOABI') or sys.implementation.cache_tag
    build = ROOT / 'build/soundfont' / abi
    module = build / 'Release' / ('_soundfont' + sysconfig.get_config_var('EXT_SUFFIX'))
    if not module.exists() or module.stat().st_mtime_ns < max(p.stat().st_mtime_ns for p in CODEC_INPUTS):
        import pybind11

        cmake = host_cmake()
        vcpkg = Path(os.environ.get('VCPKG_ROOT', 'D:/projects/vcpkg'))
        subprocess.run([cmake, '-S', CODEC_DIR, '-B', build, '-DCMAKE_BUILD_TYPE=Release',
                        f'-DCMAKE_TOOLCHAIN_FILE={vcpkg}/scripts/buildsystems/vcpkg.cmake',
                        f'-DPython_EXECUTABLE={sys.executable}', f'-Dpybind11_DIR={pybind11.get_cmake_dir()}'],
                       check=True)
        subprocess.run([cmake, '--build', build, '--config', 'Release'], check=True)
    spec = importlib.util.spec_from_file_location('_soundfont', module)
    codec = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(codec)
    return codec


def chunks(data):
    position = 0
    while position < len(data):
        if position + 8 > len(data):
            raise ValueError('Truncated RIFF chunk header')
        tag, size = struct.unpack_from('<4sI', data, position)
        end = position + 8 + size
        if end > len(data):
            raise ValueError(f'Truncated RIFF chunk: {tag!r}')
        yield tag, data[position + 8:end]
        position = end + size % 2


def chunk(tag, data, *, pad=True):
    return tag + struct.pack('<I', len(data)) + data + (b'\0' if pad and len(data) % 2 else b'')


def parse_sf2(original):
    if original[:4] != b'RIFF' or original[8:12] != b'sfbk':
        raise ValueError('Input must be an SF2 SoundFont')
    top = list(chunks(original[12:]))
    lists = {data[:4]: list(chunks(data[4:])) for tag, data in top if tag == b'LIST'}
    if struct.unpack('<HH', dict(lists[b'INFO'])[b'ifil'])[0] != 2:
        raise ValueError('Input must be SF2, not an already compressed SoundFont')
    sample_chunks = dict(lists[b'sdta'])
    if b'sm24' in sample_chunks:
        raise ValueError('24-bit SF2 samples are not supported by this converter')
    shdr = dict(lists[b'pdta'])[b'shdr']
    if len(shdr) < SAMPLE_HEADER.size or len(shdr) % SAMPLE_HEADER.size:
        raise ValueError('Invalid SF2 sample header table')
    headers = [list(values) for values in SAMPLE_HEADER.iter_unpack(shdr[:-SAMPLE_HEADER.size])]

    return top, lists, headers


def encode_samples(original):
    _, lists, headers = parse_sf2(original)
    pcm = np.frombuffer(dict(lists[b'sdta'])[b'smpl'], dtype='<i2')
    codec = soundfont_codec()

    def encode(header):
        if header[9] & (0x8000 | 0x10):
            raise ValueError('ROM or already compressed samples are not supported')
        start, end = header[1:3]
        if not 0 <= start < end <= len(pcm):
            raise ValueError(f'Invalid SF2 sample range: {header[0]!r}')
        # The SF2 offset supplies a deterministic Ogg stream serial.
        return codec.encode(pcm[start:end], header[5], start + 1, VORBIS_QUALITY / 10)

    with ThreadPoolExecutor(max_workers=4) as pool:
        return list(pool.map(encode, headers))


def convert_sf2(original, streams=None):
    top, lists, headers = parse_sf2(original)
    shdr = dict(lists[b'pdta'])[b'shdr']
    if streams is None:
        streams = encode_samples(original)
    assert len(streams) == len(headers)
    encoded_headers = []
    position = 0
    for header, stream in zip(headers, streams):
        converted = header.copy()
        # SF3 stores exclusive byte ranges and sample-relative loop points.
        converted[1:3] = position, position + len(stream)
        converted[3:5] = header[3] - header[1], header[4] - header[1]
        converted[9] |= 0x10
        encoded_headers.append(SAMPLE_HEADER.pack(*converted))
        position += len(stream)
    replacements = {
        (b'INFO', b'ifil'): struct.pack('<HH', 3, 0),
        (b'sdta', b'smpl'): b''.join(streams),
        (b'pdta', b'shdr'): b''.join(encoded_headers) + shdr[-SAMPLE_HEADER.size:],
    }
    result = b'sfbk'
    for tag, data in top:
        if tag == b'LIST':
            name = data[:4]
            body = b''.join(chunk(child_tag, replacements.get((name, child_tag), child_data),
                                  pad=name != b'sdta')
                            for child_tag, child_data in lists[name])
            # SF3's compressed sample data and enclosing LIST are not padded.
            result += chunk(tag, name + body, pad=name != b'sdta')
        else:
            result += chunk(tag, data)
    return chunk(b'RIFF', result, pad=False)


def write_atomic(path, data):
    temporary = path.with_name(path.name + '.tmp')
    temporary.write_bytes(data)
    temporary.replace(path)


def prepare_soundfont(source, output):
    output.parent.mkdir(parents=True, exist_ok=True)
    newest_input = max(path.stat().st_mtime_ns for path in (source, Path(__file__), *CODEC_INPUTS))
    if not output.exists() or output.stat().st_mtime_ns < newest_input:
        write_atomic(output, convert_sf2(source.read_bytes()))
    compressed = output.with_name(output.name + '.gz')
    if not compressed.exists() or compressed.stat().st_mtime_ns < output.stat().st_mtime_ns:
        write_atomic(compressed, gzip.compress(output.read_bytes(), compresslevel=9, mtime=0))
    print(f'SF3 quality {VORBIS_QUALITY}: {output} '
          f'({output.stat().st_size:,} bytes; gzip {compressed.stat().st_size:,} bytes)')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    prepare_soundfont(args.source, args.output)


if __name__ == '__main__':
    main()

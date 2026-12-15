"""Pack the runtime SF2 as shared Vorbis streams and per-song SF3 templates."""
import argparse
from collections import defaultdict
import gzip
from hashlib import sha256
import json
from pathlib import Path
import statistics
import struct

from tools.art.pack_runtime import subset_bank, usage
from wasm.prepare_soundfont import convert_sf2, encode_samples, write_atomic


def cluster(streams, tracks, target):
    """Fetch the title once. Minimize extra bytes when switching to later songs."""
    users = defaultdict(set)
    for song, ids in tracks.items():
        for i in ids:
            users[i].add(song)
    # The menu always requests song 16 first. Its samples are reused from the
    # loader cache by later songs, so splitting them only adds startup requests.
    title = set(tracks.get('16', ()))
    if title:
        yield sorted(title)
    remaining = set(users) - title
    while remaining:
        first = min(remaining, key=lambda i: (-len(users[i]), i))
        group = [first]
        remaining.remove(first)
        songs = users[first].copy()
        size = len(streams[first])
        while size < target:
            candidates = [i for i in remaining if len(streams[i]) + size <= target]
            if not candidates:
                break

            def cost(i):
                # New users must fetch the whole existing group and vice versa.
                extra = len(users[i] - songs) * size + len(songs - users[i]) * len(streams[i])
                return extra / len(streams[i]), i

            i = min(candidates, key=cost)
            if not songs.intersection(users[i]):
                break
            remaining.remove(i)
            songs.update(users[i])
            group.append(i)
            size += len(streams[i])
        yield group


def pack(streams, tracks, target):
    chunks, ranges = {}, {}
    for group in cluster(streams, tracks, target):
        payload = gzip.compress(b''.join(streams[i] for i in group), compresslevel=9, mtime=0)
        digest = sha256(payload).hexdigest()
        chunks[digest] = payload
        offset = 0
        for i in group:
            ranges[i] = digest, offset, len(streams[i])
            offset += len(streams[i])
    return chunks, ranges


def template(bank, ids, ranges):
    # The optimized bank has INFO, sdta/smpl and pdta, in SF2 order.
    info_size = struct.unpack_from('<I', bank, 16)[0]
    start = 20 + info_size + (info_size & 1) + 20
    assert bank[start - 12:start - 4] == b'sdtasmpl'
    end = start + struct.unpack_from('<I', bank, start - 4)[0]
    names = sorted({ranges[i][0] for i in ids})
    copies = [[names.index(ranges[i][0]), *ranges[i][1:]] for i in ids]
    header = dict(chunks=names, copies=copies, prefix=start, length=len(bank), sha256=sha256(bank).hexdigest())
    data = json.dumps(header, separators=(',', ':')).encode() + b'\n' + bank[:start] + bank[end:]
    return gzip.compress(data, compresslevel=9, mtime=0)


def verify(music, output):
    """Verify every copy range from disk before packaging or serving it."""
    decoded = {}
    for path in sorted(music.glob('*.mid')):
        blob = gzip.decompress((output / (path.stem + '.bin')).read_bytes())
        header, metadata = blob.split(b'\n', 1)
        plan = json.loads(header)
        for name in plan['chunks']:
            if name not in decoded:
                data = (output / (name + '.bin')).read_bytes()
                if sha256(data).hexdigest() != name:
                    raise ValueError(f'Music chunk checksum mismatch: {name}')
                decoded[name] = gzip.decompress(data)
        samples = b''.join(decoded[plan['chunks'][i]][start:start + size]
                           for i, start, size in plan['copies'])
        bank = metadata[:plan['prefix']] + samples + metadata[plan['prefix']:]
        if len(bank) != plan['length'] or sha256(bank).hexdigest() != plan['sha256']:
            raise ValueError(f'Invalid reconstructed SoundFont for {path.name}')


def generate(music, output, *, benchmark=False):
    source = (music / 'mid.sf2').read_bytes()
    streams = encode_samples(source)
    tracks, banks = {}, {}
    for path in sorted(music.glob('*.mid')):
        subset, ids = subset_bank(source, usage({path.name: path.read_bytes()}, report=False))
        tracks[path.stem] = ids
        banks[path.stem] = convert_sf2(subset, [streams[i] for i in ids])
    for kib in ([64, 128, 256] if benchmark else [64]):
        chunks, ranges = pack(streams, tracks, kib * 1024)
        templates = {song: template(banks[song], ids, ranges) for song, ids in tracks.items()}
        needs = {song: {ranges[i][0] for i in ids} for song, ids in tracks.items()}
        def size(song, cached=()):
            return len(templates[song]) + sum(len(chunks[k]) for k in needs[song] if k not in cached)
        print(f'{kib} KiB: {len(chunks)} chunks, total {sum(map(len, chunks.values())) + sum(map(len, templates.values())):,}, '
              f'title {size("16"):,} (sample requests {len(needs["16"])}), median {statistics.median(size(s) for s in tracks):,}, '
              f'after title {statistics.median(size(s, needs["16"]) for s in tracks):,}, '
              f'median requests {statistics.median(map(len, needs.values()))}')
        if benchmark:
            continue
        output.mkdir(parents=True, exist_ok=True)
        for key, data in {**chunks, **templates}.items():
            write_atomic(output / f'{key}.bin', data)
        verify(music, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('music', type=Path)
    parser.add_argument('--benchmark', action='store_true')
    args = parser.parse_args()
    generate(args.music, args.music / 'banks', benchmark=args.benchmark)

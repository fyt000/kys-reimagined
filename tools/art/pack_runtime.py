"""Build versioned game archives from the previous packages and verified authoring inputs."""
import argparse
from collections import defaultdict
from hashlib import sha256
import io
from pathlib import Path
import struct
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

import mido

from wasm.prepare_soundfont import SAMPLE_HEADER, chunk, chunks


def checked(path, digest):
    data = path.read_bytes()
    if sha256(data).hexdigest() != digest:
        raise ValueError(f'Unexpected SHA-256 for {path}')
    return data


def usage(files, *, report=True):
    notes = defaultdict(set)
    channels = set()
    bends = 0
    for name, data in sorted(files.items()):
        try:
            song = mido.MidiFile(file=io.BytesIO(data))
        except OSError as exc:
            if 'data byte must be in range' not in str(exc):
                raise
            print(f'{name}: clipping malformed data bytes for analysis only')
            song = mido.MidiFile(file=io.BytesIO(data), clip=True)
        pending = [[0, 0] for _ in range(16)]
        selected = [(0, 0, 0)] * 16
        for event in song.merged_track:
            if event.type == 'sysex' and event.data == (126, 127, 9, 1):
                pending = [[0, 0] for _ in range(16)]
                selected = [(0, 0, 0)] * 16
            if not hasattr(event, 'channel'):
                continue
            c = event.channel
            if event.type == 'control_change' and event.control in (0, 32):
                pending[c][event.control // 32] = event.value
            elif event.type == 'program_change':
                selected[c] = (*pending[c], event.program)
            elif event.type == 'pitchwheel':
                # Pitch changes affect playback rate, never the zone selected at note-on.
                bends += 1
            elif event.type == 'note_on' and event.velocity:
                channels.add(c + 1)
                msb, lsb, program = selected[c]
                # Keep the GS, GM and combined bank interpretations conservatively.
                banks = {128} if c == 9 else {0, msb, lsb, msb * 128 + lsb}
                for bank in banks:
                    notes[bank, program].add((event.note, event.velocity))
    if report:
        print(f'{len(files)} MIDI files, channels {sorted(channels)}, {bends} pitch bends')
    return notes


def zones(pdta, prefix, headers, index, link):
    bags = list(struct.iter_unpack('<HH', pdta[prefix + b'bag']))
    gens = list(struct.iter_unpack('<HH', pdta[prefix + b'gen']))
    mods = pdta[prefix + b'mod']
    result = []
    for header, following in zip(headers, headers[1:]):
        group = []
        for i in range(header[index], following[index]):
            g, m = bags[i]
            end, stop = bags[i + 1]
            ops = gens[g:end]
            target = ops[-1][1] if ops and ops[-1][0] == link else None
            if target is None and group:
                raise ValueError('Unexpected global zone')
            group.append((target, ops, mods[m * 10:stop * 10]))
        result.append(group)
    return result


def matching(notes, rules):
    keys, velocities = (rules.get(op, 0x7f00) for op in (43, 44))
    return {(key, velocity) for key, velocity in notes
            if (keys & 255) <= key <= (keys >> 8)
            and (velocities & 255) <= velocity <= (velocities >> 8)}


def layers(group, notes):
    common = {}
    for target, ops, mods in group:
        if target is None:
            common = dict(ops)
        else:
            hits = matching(notes, common | dict(ops))
            if hits:
                yield target, ops, mods, hits


def reachable(groups, requests):
    kept = {}
    children = defaultdict(set)
    for idx, notes in sorted(requests.items()):
        group = groups[idx]
        selected = []
        for target, ops, mods, hits in layers(group, notes):
            selected.append((target, ops, mods))
            children[target].update(hits)
        if selected:
            kept[idx] = ([group[0]] if group[0][0] is None else []) + selected
    return kept, children


def rebuild(pdta, prefix, headers, index, fmt, groups, remap):
    heads, bags, gens, mods = (bytearray() for _ in range(4))
    for idx, group in [*groups.items(), (-1, [])]:
        header = list(headers[idx])
        header[index] = len(bags) // 4
        heads.extend(struct.pack(fmt, *header))
        for target, ops, records in group:
            if target is not None and target not in remap:
                continue
            bags.extend(struct.pack('<HH', len(gens) // 4, len(mods) // 10))
            mods.extend(records)
            for op, value in ops:
                gens.extend(struct.pack('<HH', op, remap[value] if op in (41, 53) else value))
    pdta[b'phdr' if prefix == b'p' else b'inst'] = heads
    pdta[prefix + b'bag'] = bags + struct.pack('<HH', len(gens) // 4, len(mods) // 10)
    pdta[prefix + b'gen'] = gens + bytes(4)
    pdta[prefix + b'mod'] = mods + bytes(10)


def extend_ranges(name, group):
    # FluidR3 GM 3.1 and TimGM6mb have gaps at the top of these instruments. Keep both
    # stereo layers and the source root key so melodic notes transpose normally.
    extensions = {
        b'Violin': {(95, 96): (94, 96), (97, 101): (97, 102)},
        b'Palm Muted Guitar': {(66, 84): (66, 96)},
        b'Orchestral Harp': {(102, 108): (102, 112)},
        b'Harp LP': {(94, 108): (94, 112)},
    }
    result = []
    for target, ops, mods in group:
        keys = dict(ops).get(43, 0x7f00)
        bounds = keys & 255, keys >> 8
        if name in (b'Misc. Percussion', b'Power0') and bounds == (28, 28):
            # 90.mid plays non-GM key 26 over a kick. Reuse the kit's short
            # slap at its original pitch, leaving keys 27 and 28 untouched.
            # Power0 has a tuned root. Move it with the key to preserve the offset.
            clone = [(op, {43: 0x1a1a, 58: value - 2 if name == b'Power0' else 26}.get(op, value))
                     for op, value in ops]
            result.append((target, clone, mods))
        if bounds in extensions.get(name, {}):
            lo, hi = extensions[name][bounds]
            ops = [(op, lo | (hi << 8) if op == 43 else value) for op, value in ops]
        result.append((target, ops, mods))
    return result


def subset_bank(source, notes, *, repair=False):
    lists = {body[:4]: dict(chunks(body[4:])) for tag, body in chunks(source[12:]) if tag == b'LIST'}
    pdta = lists[b'pdta']
    pcm = lists[b'sdta'][b'smpl']
    pfmt, ifmt = '<20sHHHIII', '<20sH'
    presets = list(struct.iter_unpack(pfmt, pdta[b'phdr']))
    instruments = list(struct.iter_unpack(ifmt, pdta[b'inst']))
    samples = list(SAMPLE_HEADER.iter_unpack(pdta[b'shdr']))
    lookup = {(bank, program): i for i, (_, program, bank, *_) in enumerate(presets[:-1])}
    requests = defaultdict(set)
    fallback = set()
    for (bank, program), pairs in notes.items():
        key = bank, program
        if key not in lookup:
            fallback.add(key)
            key = (128, 0) if bank == 128 else (0, program)
        requests[lookup[key]].update(pairs)
    if repair:
        print('Bank requests resolved via GM fallback:', sorted(fallback))
    pg, inst = reachable(zones(pdta, b'p', presets, 3, 41), requests)
    groups = zones(pdta, b'i', instruments, 1, 53)
    if repair:
        for idx in inst:
            groups[idx] = extend_ranges(instruments[idx][0].rstrip(bytes(1)), groups[idx])
    ig, used = reachable(groups, inst)
    # A layered preset may distribute a single key across several instruments.
    for idx, pairs in requests.items():
        missing = pairs.copy()
        for target, _, _, hits in layers(pg.get(idx, []), pairs):
            for _, _, _, played in layers(ig.get(target, []), hits):
                missing -= played
        if missing:
            name, program, bank = presets[idx][:3]
            raise ValueError(f'Unmapped in {bank}/{program} {name.rstrip(bytes(1))!r}: {sorted(missing)}')
    ids = set(used)
    for i in used:
        if samples[i][9] & 14:
            ids.add(samples[i][8])
    mapping = {old: new for new, old in enumerate(sorted(ids))}
    audio, shdr = bytearray(), bytearray()
    for i in mapping:
        h = list(samples[i])
        start, end = h[1:3]
        delta = len(audio) // 2 - start
        h[1:5] = [v + delta for v in h[1:5]]
        h[8] = mapping[h[8]] if h[9] & 14 else 0
        audio.extend(pcm[start * 2:end * 2])
        audio.extend(bytes(92))
        shdr.extend(SAMPLE_HEADER.pack(*h))
    pdta[b'shdr'] = shdr + SAMPLE_HEADER.pack(*samples[-1])
    lists[b'sdta'][b'smpl'] = audio
    rebuild(pdta, b'i', instruments, 1, ifmt, ig, mapping)
    rebuild(pdta, b'p', presets, 3, pfmt, pg, {old: new for new, old in enumerate(ig)})
    result = chunk(b'RIFF', b'sfbk' + b''.join(
        chunk(b'LIST', name + b''.join(chunk(k, v) for k, v in entries.items()))
        for name, entries in lists.items()))
    if repair:
        print(f'{len(source):,} -> {len(result):,} bytes, {len(pg)} presets, {len(ig)} instruments, {len(ids)} samples')
        print('Presets (bank, program):', sorted((presets[i][2], presets[i][1]) for i in pg))
        print('Instruments:', ', '.join(instruments[i][0].rstrip(b'\0').decode('latin1') for i in ig))
    return result, list(mapping)


def optimize(source, notes):
    return subset_bank(source, notes, repair=True)[0]


def playlist_audio(files, fluid, src):
    # Use the same tracks for the archive and for SoundFont note coverage.
    tracks = {f'music/{int(track)}.mid'
              for pool in ('Chess', 'Battle')
              for track in (src / f'{pool}Music.inc').read_text(encoding='utf-8').split(',')}
    missing = tracks - files.keys()
    if missing:
        raise ValueError(f"Missing playlist tracks: {', '.join(sorted(missing))}")
    songs = {name: files[name] for name in tracks}
    audio = {name: data for name, data in files.items() if not name.endswith('.mid')}
    audio.update(songs)
    audio['music/mid.sf2'] = optimize(fluid, usage(songs))
    return audio


def package(path, files):
    with ZipFile(path, 'x') as archive:
        for name, data in sorted(files.items()):
            info = ZipInfo(name)
            info.create_system = 0
            archive.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    print(path, path.stat().st_size, sha256(path.read_bytes()).hexdigest())


def main(argv=None):
    parser = argparse.ArgumentParser(prog='kys-tools pack-runtime', description=__doc__)
    parser.add_argument('archives', type=Path, help='Directory with the original v1 audio and fonts ZIPs')
    parser.add_argument('cascadia', type=Path, help='Official CascadiaCode-2407.24.zip')
    parser.add_argument('fluid', type=Path, help='FluidR3_GM.sf2 from Debian 3.1-5.3')
    parser.add_argument('output', type=Path, help='New local archive directory')
    args = parser.parse_args(argv)
    with ZipFile(io.BytesIO(checked(args.cascadia, 'e67a68ee3386db63f48b9054bd196ea752bc6a4ebb4df35adce6733da50c8474'))) as z:
        font = z.read('ttf/static/CascadiaMono-Regular.ttf')
    fluid = checked(args.fluid, '74594e8f4250680adf590507a306655a299935343583256f3b722c48a1bc1cb0')
    args.output.mkdir(parents=True, exist_ok=True)
    for name, digest in [('audio', 'fa7663cbf46f80e032a5ddec4873c673cbe8305836a815e40e0ff2b4c660a09c'),
                         ('fonts', '5b7b77e936b0b7618cb598edae7d882d144ac4e1dfb0188d7b6c0893472b9565')]:
        with ZipFile(io.BytesIO(checked(args.archives / f'kys-runtime-{name}-v1.zip', digest))) as z:
            files = {entry.filename: z.read(entry) for entry in z.infolist() if not entry.is_dir()}
        if name == 'audio':
            files = playlist_audio(files, fluid, Path('src'))
        else:
            files['font/english.ttf'] = font
        notices = ['FluidR3-MIT'] if name == 'audio' else ['CascadiaMono-OFL', 'LXGW-ZhenKai-OFL']
        for notice in notices:
            files[f'licenses/{notice}.txt'] = Path(f'licenses/{notice}.txt').read_text(encoding='utf-8').encode()
        version = 4 if name == 'audio' else 2
        package(args.output / f'kys-runtime-{name}-v{version}.zip', files)

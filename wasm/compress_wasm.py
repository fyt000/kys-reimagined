"""為瀏覽器串流解壓縮產生可重現的 gzip WASM。"""
import argparse
import gzip
from pathlib import Path


def compress_wasm(source: Path, *, level: int = 9) -> Path:
    output = source.with_suffix(source.suffix + '.gz')
    binary = source.read_bytes()
    output.write_bytes(gzip.compress(binary, compresslevel=level, mtime=0))
    print(f'WASM gzip: {len(binary):,} -> {output.stat().st_size:,} bytes ({output})')
    return output


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--level', type=int, choices=(1, 9), default=9)
    args = parser.parse_args()
    compress_wasm(args.source, level=args.level)

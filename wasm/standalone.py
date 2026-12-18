"""Bundle a prepared WASM release as a local, self-contained game page."""
import argparse
from base64 import b64encode
from html import escape
from pathlib import Path
import re
import zipfile

HERE = Path(__file__).resolve().parent


def inline_script(path):
    source = path.read_text(encoding="utf-8")
    source = re.sub(r"</script", r"<\\/script", source, flags=re.I)
    return f"<script>\n{source}\n</script>"


def bundle(build, output):
    if build.is_file():
        with zipfile.ZipFile(build) as archive:
            if b"kysStandalone" not in archive.read("kyschess.html"):
                raise ValueError("WASM archive lacks standalone support. Rebuild it from this checkout.")
            assets = (entry.filename for entry in archive.infolist()
                      if not entry.is_dir() and entry.filename.startswith("kys/game/"))
            write_page(zipfile.Path(archive), assets, output)
    else:
        assets = (p.relative_to(build).as_posix()
                  for p in (build / "kys/game").rglob("*") if p.is_file())
        write_page(build, assets, output)


def write_page(build, assets, output):
    # Use the unminified Emscripten template so the insertion point is stable.
    shell = (HERE / "shell.html").read_text(encoding="utf-8")
    shell = re.sub(r' *<link rel="(?:apple-touch-icon|manifest)"[^>]*>\n', "", shell)
    icon = b64encode((HERE / "favicon.png").read_bytes()).decode("ascii")
    shell = shell.replace('href="favicon.png"', f'href="data:image/png;base64,{icon}"')
    shell = re.sub(r'<script src="([^"]+)"></script>',
                   lambda match: inline_script(build / match[1]), shell)
    before, after = shell.split("{{{ SCRIPT }}}")
    if re.search(r'<(?:link|script)\b[^>]*\b(?:src|href)="(?!data:)', shell):
        raise ValueError("Standalone shell still references external resources")

    files = ["kyschess.wasm.gz", "sprite-worker.js", "music-worker.js"]
    files.extend(sorted(name for name in assets if not name.endswith((".gz", ".br"))))
    if len(files) == 3:
        raise ValueError("Missing staged game assets")
    with output.open("wb") as page:
        page.write(before.encode())
        notices = (build / "LICENSES.txt").read_text(encoding="utf-8")
        page.write(f'<template id="licenses"><pre>{escape(notices)}</pre></template>\n'.encode())
        for name in files:
            page.write(f'<script type="application/octet-stream" id="asset:{escape(name)}">'.encode())
            page.write(b64encode((build / name).read_bytes()))
            page.write(b"</script>\n")
        page.write(inline_script(HERE / "standalone.js").encode())
        page.write(inline_script(build / "kyschess.js").encode())
        page.write(after.encode())
    print(f"Created {output} ({output.stat().st_size / 2**20:.1f} MiB)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="Prepared WASM directory or validated dist.zip")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    bundle(args.build, args.output)

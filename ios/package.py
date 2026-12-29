"""Pack the Xcode device bundle and only the bootstrap-owned release data."""

import argparse
import json
from pathlib import Path, PurePosixPath
import plistlib
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


def release_files(game: Path) -> list[str]:
    stamp = json.loads((game / ".bootstrap-stamp.json").read_text(encoding="utf-8"))
    if stamp["profile"] != "release":
        raise ValueError("Expected a release bootstrap stage")
    files = stamp["files"]
    required = {
        "config/changelog.md",
        "config/chess_maps.bin", "config/chess_roles.bin", "config/chess_submaps.yaml",
        "font/chinese.ttf", "font/english.ttf", "music/mid.sf2", "resource/chess-walk.zip",
    }
    if missing := required.difference(files):
        raise ValueError(f"Missing release assets: {sorted(missing)}")
    for name in files:
        path = PurePosixPath(name)
        if (not path.parts or path.parts[0] not in {"cc", "config", "font", "music", "resource", "sound"}
                or name.startswith(("resource/swarm", "resource/fight/swarm.", "config/swarm_"))
                or ".." in path.parts or "\\" in name or ":" in name or path.as_posix() != name):
            raise ValueError(f"Invalid runtime path: {name}")
        if not (game / name).is_file():
            raise FileNotFoundError(game / name)
    return files


def package(app: Path, game: Path, build: Path) -> Path:
    info = plistlib.loads((app / "Info.plist").read_bytes())
    if (info["CFBundleSupportedPlatforms"] != ["iPhoneOS"] or set(info["UIDeviceFamily"]) != {1, 2}
            or info["CFBundleExecutable"] != "KYSChess" or app.name != "KYSChess.app"):
        raise ValueError("Expected the KYSChess device bundle for iPhone and iPad")
    for name in ("_CodeSignature", "embedded.mobileprovision", "game"):
        if (app / name).exists():
            raise ValueError(f"Unexpected entry in unsigned app: {name}")

    files = release_files(game)
    version = info["CFBundleShortVersionString"]
    output = build / f"KYSChess-{version}-unsigned.ipa"
    prefix = f"Payload/{app.name}/"
    with ZipFile(output, "w", ZIP_DEFLATED, compresslevel=6) as ipa:
        binary = app / info["CFBundleExecutable"]
        executable = ZipInfo.from_file(binary, prefix + binary.name)
        executable.create_system = 3  # Unix permissions, including when testing on Windows.
        executable.external_attr = 0o100755 << 16
        ipa.writestr(executable, binary.read_bytes(), compress_type=ZIP_DEFLATED)
        for source in sorted(app.rglob("*")):
            if source != binary and source.is_file():
                ipa.write(source, prefix + source.relative_to(app).as_posix())
        ipa.write(build / "LICENSES.txt", prefix + "LICENSES.txt")
        for name in ("default-setting.json", "release.ini"):
            ipa.write(build / name, prefix + "game/config/" + name)
        for name in files:
            ipa.write(game / name, prefix + "game/" + name)

    with ZipFile(output) as ipa:
        executable = ipa.getinfo(prefix + "KYSChess")
        if not executable.file_size or not (executable.external_attr >> 16 & 0o111):
            raise ValueError("IPA must preserve the executable bit")
        if bad := ipa.testzip():
            raise ValueError(f"Invalid IPA entry: {bad}")
    print(f"{output} ({output.stat().st_size:,} bytes, {len(files)} game files)")
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("build", type=Path)
    args = parser.parse_args()
    package(args.app, args.game, args.build)

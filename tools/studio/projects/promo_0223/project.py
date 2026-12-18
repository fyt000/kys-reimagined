"""The approved 0.2.23 cut is independent of the installed game's replay format."""

from pathlib import Path

from ...delivery import PROFILES, encode
from ...media import Footage
from .timeline import CREDIT, FPS, NAME, TAG, TITLE, N, shots, subtitle

ID = "promo-0.2.23"
MANIFEST = Path(__file__).with_name("media.json")


def information():
    print(f"{NAME}  {len(shots)} shots  {N / FPS:g}s at {FPS} fps")
    for shot in shots:
        print(f"{shot.start / FPS:7.2f} - {shot.end / FPS:7.2f}   {shot.name:<16}  source {shot.src}")


def run(args):
    out = args.output
    if args.command == "inspect":
        return information()
    if getattr(args, "media_root", None) and out.resolve().is_relative_to((args.media_root / ID).resolve()):
        raise ValueError("Keep new outputs outside the source archive")
    if args.command != "sources":
        out.mkdir(parents=True, exist_ok=True)
    if args.command == "subtitles":
        return subtitle(out / f"{NAME}-简体中文.srt")
    if args.command == "score":
        from .score import compose

        return compose(out / "audio", args.soundfont, args.fluidsynth)

    if args.media_root is None:
        raise ValueError("Set KYS_STUDIO_MEDIA or pass --media-root pointing to the parent of promo-0.2.23")
    footage = Footage(args.media_root / ID, MANIFEST)
    try:
        return produce(args, out, footage)
    finally:
        footage.close()


def produce(args, out, footage):
    if args.command == "arrival":
        from .arrival import rebuild

        return rebuild(footage, out / "arrival.npz")
    if args.command == "sources":
        footage.verify()
        print(
            f"Verified {len(footage.clips)} clips, artwork, corrections, audio, capture sources and exports"
        )
        return
    if args.command == "mix":
        from .sound import master

        audio = out / "audio"
        audio.mkdir(exist_ok=True)
        return master(footage, audio, args.synthesize, args.rebuild_effects)

    from ...graphics import imgcv
    from .cover import designed
    from .film import check, render

    if args.command == "cover":
        imgcv(designed(footage, args.scene)).save(out / f"{NAME}-封面.png", compress_level=8)
        return
    check(footage)
    profile = PROFILES["preview" if args.preview else args.profile]
    first = round(args.start * FPS)
    stop = N if args.duration is None else first + round(args.duration * FPS)
    if not 0 <= first < stop <= N:
        raise ValueError("Render range must be inside 0–120 seconds")
    suffix = "preview" if args.preview else args.profile
    if args.clean:
        suffix += "-clean"
    if (first, stop) != (0, N):
        suffix += f"-{first}-{stop}"
    path = out / f"{NAME}-{suffix}.mp4"
    audio = args.audio or footage.directory / "audio/mix.wav"

    def picture(n):
        return render(footage, n, overlays=not args.clean, trial=profile == PROFILES["preview"])

    encode(
        path,
        picture,
        first,
        stop,
        profile,
        audio=audio,
        title=TITLE + " 0.2.23  ·  有空，来下一盘。",
        comment=TAG + " · " + CREDIT,
    )

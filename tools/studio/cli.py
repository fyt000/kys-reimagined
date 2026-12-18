"""Record gameplay, edit takes, rebuild archived films and check deliveries."""

import argparse
import os
import subprocess
import sys
from pathlib import Path

from . import capture
from .delivery import PROFILES
from .projects.promo_0223 import project


def parser():
    root = argparse.ArgumentParser(prog="kys-tools studio", description=__doc__)
    commands = root.add_subparsers(dest="command", required=True)
    capture.add_commands(commands)
    cut = commands.add_parser("cut", help="Edit recorded takes into a captioned MP4 and SRT")
    cut.add_argument("script", type=Path)
    cut.add_argument("--takes", type=Path, required=True)
    cut.add_argument("--output", type=Path, required=True)
    cut.add_argument("--data-root", type=Path, default=capture.GAME)
    cut.add_argument("--profile", choices=PROFILES, default="master")
    cut.add_argument("--clean", action="store_true", help="Write captions only to the SRT")
    sound = cut.add_mutually_exclusive_group()
    sound.add_argument("--music", type=Path)
    sound.add_argument("--mute", action="store_true")
    for name, help_text in [
        ("inspect", "List the cut and its source frames"),
        ("sources", "Verify all archived source checksums"),
        ("render", "Render and verify a film or excerpt"),
        ("cover", "Generate a 1920×1080 PNG cover"),
        ("arrival", "Rebuild the bamboo guest's turn and shadows"),
        ("subtitles", "Generate the Simplified Chinese SRT"),
        ("score", "Write original MIDI parts and optionally synthesize stems"),
        ("mix", "Master the music and timed effects to WAV"),
    ]:
        cmd = commands.add_parser(name, help=help_text)
        cmd.add_argument("project", choices=[project.ID])
        if name not in ("inspect", "score", "subtitles"):
            cmd.add_argument("--media-root", type=Path, default=os.getenv("KYS_STUDIO_MEDIA"))
        cmd.add_argument("--output", type=Path, default=Path("output/studio") / project.ID)
        if name == "cover":
            cmd.add_argument(
                "--scene",
                default="bamboo",
                choices=["bamboo", "garden", "ink", "card", "hall", "peach", "dusk", "snow"],
            )
        if name == "score":
            cmd.add_argument(
                "--fluidsynth", type=Path, default=Path("fluidsynth"), help="Path to FluidSynth executable"
            )
            cmd.add_argument("--soundfont", type=Path, help="Render the parts with FluidSynth and this .sf2")
        if name == "mix":
            cmd.add_argument(
                "--synthesize", action="store_true", help="Use the score command's synthesized stems"
            )
            cmd.add_argument(
                "--rebuild-effects",
                action="store_true",
                help="Recreate effects from game samples and sound cues",
            )
        if name == "render":
            cmd.add_argument("--profile", choices=PROFILES, default="master")
            cmd.add_argument("--preview", action="store_true")
            cmd.add_argument("--clean", action="store_true", help="Omit caption overlays")
            cmd.add_argument("--audio", type=Path, help="Alternative full-length WAV")
            cmd.add_argument("--start", type=float, default=0, help="Start in seconds")
            cmd.add_argument("--duration", type=float, help="Length in seconds")
    check = commands.add_parser("verify", help="Decode and check stream timing")
    check.add_argument("file", type=Path)
    check.add_argument("--frames", type=int)
    check.add_argument("--require-audio", action="store_true")
    for mode in ("sheet", "compare"):
        review = commands.add_parser(mode, help="Sample a movie or compare two synchronized takes")
        review.add_argument("video", type=Path)
        if mode == "compare":
            review.add_argument("other", type=Path)
            review.add_argument("--check", action="store_true", help="Fail on changed native state or frames")
        review.add_argument("--output", type=Path, required=True)
        review.add_argument("--samples", type=int, default=8)
    return root


def main(argv=None):
    args = parser().parse_args(argv)
    import yaml

    try:
        if args.command == "capture":
            capture.capture(args)
        elif args.command == "regress":
            capture.regress(args)
        elif args.command == "cut":
            from .cut import cut

            cut(args)
        elif args.command == "demo":
            capture.demo(args)
        elif args.command == "verify":
            from .delivery import verify_movie

            verify_movie(args.file, args.frames, require_audio=args.require_audio)
        elif args.command in ("sheet", "compare"):
            from .review import check_takes, sheet

            sheet(args.video, args.output, args.samples, getattr(args, "other", None))
            if getattr(args, "check", False):
                check_takes(args.video, args.other)
        else:
            project.run(args)
    except ModuleNotFoundError as exc:
        print(f"{exc}. Install the studio extra with uv sync --extra studio", file=sys.stderr)
        return 1
    except (subprocess.CalledProcessError, RuntimeError, yaml.YAMLError) as exc:
        print(str(exc), file=sys.stderr)
        return 1
    return 0

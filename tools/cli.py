"""List checkout tools without importing their optional GUI or imaging modules."""

import argparse
import sys
from importlib import import_module
from pathlib import Path

# Each command owns its argparse options. Only import the selected implementation.
GROUPS = {
    "Content": {
        "check-pool": ("content.verify_chess_pool", "Check role IDs, names and optional synergy thresholds"),
        "check-equipment": ("content.validate_equipment", "Check equipment and references to item data"),
        "export-pool": ("content.export_chess_pool_csv", "Export roster, skills and synergies to CSV"),
        "export-synergies": ("content.generate_synergy_csvs", "Export both directions of pool membership"),
    },
    "Art and sound": {
        "art": ("art.art", "Inspect or check out private SVN artwork for this worktree"),
        "audit-fighters": ("art.audit_chess_fight_frames", "Report missing fighter frames and styles as JSON"),
        "view-fighter": ("art.fight_frame_viewer", "Inspect fighter frames and offsets in Tk"),
        "capture-fighters": ("art.capture_fighters", "Render fixed fighter poses and selection boxes in Studio"),
        "fighter-sheet": ("art.fighter_sheet", "Inspect fighter poses on a common pivot grid"),
        "view-vfx": ("art.vfx_viewer", "Inspect battle effect clips in Tk"),
        "pack-vfx": ("art.pack_battle_vfx", "Build battle effect ZIPs from source sheets"),
        "pack-status": ("art.pack_chess_status_icons", "Build the status icon archive"),
        "pack-utility": ("art.pack_chess_utility_icons", "Update selected preparation and combat icons"),
        "pack-strips": ("art.build_stage_strips", "Build the stage banner archive"),
        "convert-index": ("art.convert_index_ka_to_txt", "Convert binary offsets in place"),
        "scale-index": ("art.scale_index_ka", "Scale archive or loose offsets in place"),
        "pack-runtime": ("art.pack_runtime", "Rebuild verified audio and font archives"),
        "midi": ("art.fix_midi_noteoffs", "Inspect MIDI notes, optionally repair files"),
    },
    "Maps": {
        "compile-maps": ("maps.compile_battle_maps", "Compile battle map YAML into chess_maps.bin"),
        "analyze-maps": ("maps.analyze_battle_maps", "Report battlefield placement and walkability"),
        "render-map": ("maps.render_subscenes", "Preview map YAML with optional historical tiles"),
        "pack-smap": ("maps.pack_chess_smap_zip", "Pack optional historical tiles for map previews"),
        "pack-atlas": ("maps.pack_smap_atlas", "Build an optional historical tile atlas"),
        "pack-biome": ("biome_kit.cli", "Build one or all biome kits from the manifest"),
    },
    "Development": {
        "campaign-bot": ("dev.campaign_bot", "Play and verify seeded Hard campaigns with decision logs"),
        "ui-fixtures": ("dev.generate_chess_ui_fixtures", "Build replayable UI fixtures with the native CLI"),
        "cpu-stacks": ("dev.summarize_cpu_stacks", "Summarize an exported CPU stack report"),
        "promo": ("promo.build_page", "Generate the HTML game guide with the native CLI"),
        "studio": ("studio.cli", "Record gameplay, edit trailers and verify media"),
    },
}


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure") and stream.encoding.lower() != "utf-8":
            stream.reconfigure(encoding="utf-8")

    commands = {name: module for group in GROUPS.values() for name, (module, _) in group.items()}
    lines = []
    for group, entries in GROUPS.items():
        lines.append(f"\n{group}")
        for name, (_, description) in entries.items():
            lines.append(f"  {name:20} {description}")
    parser = argparse.ArgumentParser(
        prog="kys-tools",
        description="KYS Reimagined tools. Run from the checkout root.\n" + "\n".join(lines),
        epilog="Use kys-tools COMMAND --help for inputs and options. See tools/README.md for setup.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("command", choices=commands, metavar="COMMAND", nargs="?")
    parser.add_argument("options", nargs=argparse.REMAINDER, help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if not args.command:
        parser.print_help()
        return 0

    root = Path(__file__).resolve().parents[1]
    if Path.cwd().resolve() != root or not (root / "kys.sln").is_file():
        parser.error("Use this checkout's environment from its root or run python -m tools there.")
    try:
        module = import_module(f"tools.{commands[args.command]}")
    except ModuleNotFoundError as exc:
        hint = "Install Python with Tk support." if exc.name in {"tkinter", "_tkinter"} else "See tools/README.md#setup."
        parser.error(f"{exc}. {hint}")
    try:
        return module.main(args.options) or 0
    except (OSError, ValueError) as exc:
        parser.error(str(exc))

---
name: kys-tools
description: Find, run or extend KYS Reimagined developer commands for game data checks, CSV exports, fighter audits, map rendering, art packing, UI fixtures, CPU reports and promo pages. Use when an older script path no longer exists or Python setup fails in a worktree.
---

# KYS developer tools

1. Confirm the assigned root with `git rev-parse --show-toplevel`. List the current commands with `python -m tools --help`, then inspect `python -m tools COMMAND --help` before writing files. Use [the guide](../../../tools/README.md) for input formats, output locations and non-Python tools.
2. Use this checkout’s Python environment. If missing, run `uv sync --locked --extra test` and activate `.\.venv\Scripts\Activate.ps1`. The guide also covers pip. Check the bootstrap stamp before working with staged assets. YAML checks and exports read the source tree directly.
3. For pool changes, run `python -m tools check-pool --strict-names` and select the easy pool with `--pool config/chess_pool_easy.yaml --check-synergies`. For equipment, run `python -m tools check-equipment`. Finish content work with the native Debug CLI’s `validate-content`.
4. Use `audit-fighters --game-dir assets` for the current tracked packs. See [fighter sources](../kys-chess-hd-fighters/SKILL.md), [biome kits](../map-asset-pipeline/SKILL.md), [UI](../kys-chess-ui/SKILL.md) and [profiling](../kys-reimagined-profiling/SKILL.md) for specialist workflows. Use `pack-vfx --source <directory> --skill <id>` for a martial art. Choose a separate destination for a draft.
5. Review outputs under `output/` or use scratch copies under `tmp/`. Keep approved art under `assets/resource/`. Refresh the full stage after tracked asset edits. Never point packers at another agent’s files.
6. When adding a command, register it in [the CLI](../../../tools/cli.py), exercise it with fixtures and verify its help in [the tool tests](../../../tests/test_tools.py). Keep optional dependencies out of top-level command discovery.

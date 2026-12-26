---
name: kys-tools
description: Find, run or extend KYS Reimagined developer commands for game data checks, CSV exports, fighter audits, map rendering, art packing, UI fixtures, CPU reports and promo pages. Use when an older script path no longer exists or Python setup fails in a worktree.
---

# KYS developer tools

Run `python -m tools --help` from the checkout root to find a command. Use
`uv run --frozen python -m tools COMMAND --help` for its options with the worktree’s dependencies. Check the
[tools guide](../../../tools/README.md) for dependencies, output paths and how to add commands.

Use the [test selection guide](../../../tools/README.md#choosing-tests) to run just the affected fixtures for an isolated tool edit. For command dispatch, run
`uv run --frozen --extra test python -m unittest discover -s tests -p 'test_tools.py' -k ToolTests`.
Keep fixtures independent of current game balance, installed services and player saves.

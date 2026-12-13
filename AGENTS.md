## Building & Testing
- After non-trivial changes, build and run all unit tests.
  - VS Code agents: run Debug build and tests via the VS Code test adapter.
  - Other agents: build with `.github/build-command.ps1`.
  - A final link failure while the game is running counts as a successful build.
- Match `.vscode/launch.json` when launching: Debug (`cwd=work/game-dev`, arg `.`); Release (`cwd=work`, arg `game-dev`).
- Call `configureConsoleErrorReporting()` in Windows test programs to report crashes without dialogs.

## Coding
- Pair every non-test, non-entry-point `.cpp` with a same-named `.h`; keep class implementations with their owning header (never split across neighboring `.cpp` files).
- Refactor to eliminate duplicate code. Drop backwards compatibility and migrate callers instead.
- Write comments in English; use Traditional Chinese (not Simplified) for player-facing string literals.
- No defensive boundary `if` checks for impossible states—assert invariants or omit them.
- Member initialization: use `{}` for fields overwritten later; reserve `= 0` / `= false` etc. for true required defaults.
- Do not write unit tests that depend on live config values.
- Do not edit `docs/更新日志.md`.

## Review
- Assume code is already built and tested; skip building/testing during review unless asked to fix tests.

## Config, UI & Assets
- Edit only top-level `config/chess_*.yaml` (including `chess_roles.yaml`, `chess_magics.yaml`, `chess_items.yaml`, `chess_submaps.yaml`; ignore per-build copies such as `android/`). Keep `.vscode` gitignored.
- Authoritative custom game artwork lives under `assets/` (mirroring runtime layout). Encode WebP assets at quality 80 (Q80).
- Run `.\bootstrap.ps1 -Profile <headless|full|release>` to stage `build/content/game/` (and sync `work/game-dev/` without touching local user saves) from tracked `assets/`, `config/`, and verified external runtime asset releases.
- For chess UI changes, follow [`.agents/skills/kys-chess-ui/SKILL.md`](.agents/skills/kys-chess-ui/SKILL.md), reuse shared styles/interactions, and prefer validating in the WASM build with Browser Use.
- Never stage or commit `work/`, `build/`, `output/`, `work/game-dev/resource/eft/`, or `work/game-dev/resource/fight/`.

## Temporary Files
- Put temp files in `tmp/` (never `work/`) so they can be removed with one delete; clean up one-off files and avoid over-documenting.
- Never use `-Force` with delete commands or combine `Get-ChildItem -Force` with deletion.

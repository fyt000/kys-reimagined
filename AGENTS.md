# KYS Reimagined

## Worktrees and concurrent agents

- Use the assigned checkout. Keep historical checkouts and other agents’ branches untouched.
- Independent changes belong on separate branches in separate worktrees. For manual creation, prefer sibling directories. Leave other agents on their own branches.
- For local MCP testing, use this worktree’s CLI with a distinct `--autosave-file` under `build/`. The installed MCP uses a shared active version and save. Deploy to it only when requested.
- Keep `main` linear.

## Building & Testing

- Use PowerShell 7 (`pwsh`) for all shell work, including delegated tasks and worktree bootstrap. Run scripts directly in pwsh or use `pwsh -File <script.ps1>`. Never invoke `powershell.exe` (Windows PowerShell 5.1).
- After non-trivial changes, build and run all unit tests. For a documentation-only edit, check links and examples. During review alone, assume existing builds and tests passed unless asked to investigate failures.
- Finish `.\.github\build-command.ps1` before running `.\x64\Debug\kys_tests.exe` and `python -m unittest discover -s tests -p 'test_*.py'`. See [Python setup](tools/README.md#setup) for missing dependencies. Use `-Target kys_chess_cli` for a CLI-only build.
- Launch Debug `x64/Debug/kys.exe` with working directory `work/game-dev` and argument `.`. Launch Release `x64/Release/kys.exe` from `work` with argument `game-dev`.
- Call `configureConsoleErrorReporting()` in Windows test programs to report crashes without dialogs.

## Coding

- Pair every non-test, non-entry-point `.cpp` with a same-named `.h`; keep class implementations with their owning header (never split across neighboring `.cpp` files).
- Refactor to eliminate duplicate code. Drop backwards compatibility and migrate callers instead.
- Write comments in English; use Traditional Chinese (not Simplified) for player-facing string literals.
- No defensive boundary `if` checks for impossible states, assert invariants or omit them.
- Member initialization: use `{}` for fields overwritten later; reserve `= 0` / `= false` etc. for true required defaults.
- Do not write unit tests that depend on live config values.
- Do not edit `docs/更新日志.md`.

## Config, UI & Assets

- Edit top-level `config/chess_*.yaml` only for chess content. Preserve stable IDs, Traditional Chinese names and deterministic behavior.
- Commit custom runtime art under `assets/resource/`. Encode WebP assets at quality 80 (Q80). Track native portraits under `assets/avatar-masters/` and export matching Q80 WebPs to `assets/resource/head/` by head ID. Keep fighter authoring packs outside the checkout. See [asset ownership](assets/README.md) for release-managed files.
- Follow the [UI skill](.agents/skills/kys-chess-ui/SKILL.md) for chess UI changes. Reuse shared styles and interactions. Prefer the WASM build for visual checks.
- Keep `.vscode/`, `work/`, `build/`, `output/`, `tmp/`, platform staging and dependency installs out of Git. This includes all generated fight and effect resources under `work/game-dev/`.

## Temporary Files

- Put temp files in `tmp/` (never `work/`) so they can be removed with one delete; clean up one-off files and avoid over-documenting.

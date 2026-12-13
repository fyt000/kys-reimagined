# KYS Reimagined

## Worktrees and concurrent agents

- Use the assigned checkout. Confirm `git rev-parse --show-toplevel`, `git status -sb` and `git remote get-url origin` before editing. The primary remote is `fyt000/kys-reimagined`. Keep historical checkouts and other agents’ branches untouched.
- Independent changes belong on separate branches in separate worktrees. T3 can create and bootstrap one for each new conversation. Reuse an assigned worktree. For manual creation, prefer sibling directories. Leave other agents on their own branches.
- Run tools from the current checkout root. Use its own `build/`, `work/`, `vcpkg_installed/`, binaries, saves and temporary files. Only share immutable archive and dependency caches. Use unique ports for simultaneous local servers.
- For local MCP testing, use this worktree’s CLI with a distinct `--autosave-file` under `build/`. The installed MCP uses a shared active version and save. Deploy to it only when requested.
- Check the diff before committing. Include only this task’s files. Keep unrelated work intact.
- Keep `main` linear. Rebase onto the latest `origin/main` or cherry-pick commits as needed. Only push fast-forward updates to `main`. Never create merge commits.

## Developer tools

- Follow the [tools guide](tools/README.md) and [KYS tools skill](.agents/skills/kys-tools/SKILL.md) for this checkout. Use `python -m tools --help` for commands and `python -m tools COMMAND --help` for options. These commands replace individual scripts from older personal skills.
- Keep `.venv/` local to each checkout. Run `uv sync --locked --extra test` to prepare it, then activate it with `.\.venv\Scripts\Activate.ps1`. With pip, install `requirements-test.txt` into a local Python 3.11+ environment. Bootstrap stages game data separately.
- Use [KYS Reimagined profiling](.agents/skills/kys-reimagined-profiling/SKILL.md) for the current renderer and replay tooling.

## Building & Testing

- See [setup and asset profiles](assets/README.md). Check `build/content/game/.bootstrap-stamp.json` before repeating setup. On a fresh checkout run `pwsh -NoProfile -File ./bootstrap.ps1 -Profile full`. For CLI-only work, `headless` is sufficient. Refresh after changing assets or YAML. Use `full` for an existing full checkout.
- After non-trivial changes, build and run all unit tests. For a documentation-only edit, check links and examples. During review alone, assume existing builds and tests passed unless asked to investigate failures.
  - VS Code agents use the Debug build and test adapter when configured.
  - Other agents use `.\.github\build-command.ps1`, `.\x64\Debug\kys_tests.exe` and `python -m unittest discover -s tests -p 'test_*.py'`. Use `-Target kys_chess_cli` for a CLI-only build.
  - A final link blocked by a running game counts as a successful build for this workflow. Disclose the locked executable and any unverified tests. Leave other agents’ processes running.
- Launch Debug `x64/Debug/kys.exe` with working directory `work/game-dev` and argument `.`. Launch Release `x64/Release/kys.exe` from `work` with argument `game-dev`.
- Call `configureConsoleErrorReporting()` in Windows test programs to report crashes without dialogs.

## Coding

- Pair every non-test, non-entry-point `.cpp` with a same-named `.h`; keep class implementations with their owning header (never split across neighboring `.cpp` files).
- Refactor to eliminate duplicate code. Drop backwards compatibility and migrate callers instead.
- Write comments in English; use Traditional Chinese (not Simplified) for player-facing string literals.
- No defensive boundary `if` checks for impossible states—assert invariants or omit them.
- Member initialization: use `{}` for fields overwritten later; reserve `= 0` / `= false` etc. for true required defaults.
- Do not write unit tests that depend on live config values.
- Do not edit `docs/更新日志.md`.

## Config, UI & Assets

- Edit top-level `config/chess_*.yaml` only for chess content. Roles, martial arts, items and submaps use the corresponding `chess_roles`, `chess_magics`, `chess_items` and `chess_submaps` files. Preserve stable IDs, Traditional Chinese names and deterministic behavior. Saves remain JSON.
- Commit custom runtime art under `assets/resource/`. Encode WebP assets at quality 80 (Q80). Track native portraits under `assets/avatar-masters/` and export matching Q80 WebPs to `assets/resource/head/` by head ID. Keep fighter authoring packs outside the checkout. See [asset ownership](assets/README.md) for release-managed files.
- Follow the [UI skill](.agents/skills/kys-chess-ui/SKILL.md) for chess UI changes. Reuse shared styles and interactions. Prefer the WASM build for visual checks.
- Keep `.vscode/`, `work/`, `build/`, `output/`, `tmp/`, platform staging and dependency installs out of Git. This includes all generated fight and effect resources under `work/game-dev/`.

## Temporary Files

- Put temp files in `tmp/` (never `work/`) so they can be removed with one delete; clean up one-off files and avoid over-documenting.
- Never use `-Force` with delete commands or combine `Get-ChildItem -Force` with deletion.

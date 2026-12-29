# KYS Reimagined

## Worktrees and concurrent agents

- Use the assigned checkout. Keep historical checkouts and other agents’ branches untouched.
- Independent changes belong on separate branches in separate worktrees. For manual creation, prefer sibling directories. Leave other agents on their own branches.
- For local MCP testing, use this worktree’s CLI with a distinct `--autosave-file` under `build/`. The installed MCP uses a shared active version and save. Deploy to it only when requested.
- Keep `main` linear.

## Building & Testing

- Use PowerShell 7 (`pwsh`) for all shell work, including delegated tasks and worktree bootstrap. Run scripts directly in pwsh or use `pwsh -File <script.ps1>`. Never invoke `powershell.exe` (Windows PowerShell 5.1).
- Match verification to the change using the [test selection guide](tools/README.md#choosing-tests). Check links and examples for docs or skill edits. During review alone, assume existing builds and tests passed unless asked to investigate failures or timing.
- For an isolated Python tool, run its fixture tests without a game build. For local C++ changes, build the affected targets and run the relevant Catch2 tags or cases. Include affected Python consumers for CLI, protocol or schema changes. For content or art alone, validate the changed data or assets and check the affected runtime behavior.
- In T3 worktrees, use `.\.venv\Scripts\python.exe` for `python` commands. See [setup](tools/README.md#setup) if missing.
- For broad changes to shared rules, formats, build or test infrastructure, or when impact is unclear, follow the [full test sequence](tools/README.md#full-test-sequence). Report which checks ran.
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

- For transparent assets, explicitly request a transparent PNG from ImageGen, enable native transparency when available, verify the alpha channel, and regenerate opaque results instead of removing backgrounds in post-processing.
- Edit top-level `config/chess_*.yaml` only for chess content. Preserve stable IDs, Traditional Chinese names and deterministic behavior.
- Commit custom runtime art under `assets/resource/`. Encode WebP assets at quality 80 (Q80). Track native portraits under `assets/avatar-masters/` and export matching Q80 WebPs to `assets/resource/head/` by head ID. Keep fighter authoring packs outside the checkout. See [asset ownership](assets/README.md) for release-managed files.
- Follow the [UI skill](.agents/skills/kys-chess-ui/SKILL.md) for chess UI changes. Reuse shared styles and interactions. Prefer the WASM build for visual checks.
- Use scripted headless tests, isolated WebAssembly playtests or hidden Studio captures for game verification. Do not control the user's desktop. Follow the [SWARM skill](.agents/skills/kys-swarm/SKILL.md) for 群俠劫.
- Keep `.vscode/`, `work/`, `build/`, `output/`, `tmp/`, platform staging and dependency installs out of Git. This includes all generated fight and effect resources under `work/game-dev/`.

## Temporary Files

- Put temp files in `tmp/` (never `work/`) so they can be removed with one delete; clean up one-off files and avoid over-documenting.
- Keep review screenshots and preview media in `tmp/` until after commit or user sign-off so embedded previews remain viewable.

# KYS Reimagined tools

From the checkout root, `python -m tools --help` lists commands using only the standard library. The installed `kys-tools` entry point rejects a mismatched working directory.

## Setup

Use PowerShell 7 (`pwsh`) and Python 3.11+. T3 creates `.venv` when it sets up a worktree. For a manual checkout, run `uv sync --frozen --extra test` from the root. Without uv, install `requirements-test.txt` with pip in a virtual environment.

Activate the environment in each new shell or use its Python executable directly.

```powershell
.\.venv\Scripts\Activate.ps1
python -m tools check-equipment
python -m unittest discover -s tests -p 'test_tools.py' -k ToolTests
```

GUI viewers require Tk.

## SWARM playtests

### Native regression tests

Build the Catch2 runner with `.\.github\build-command.ps1 -Target kys_tests`. The native tests use synthetic content and need no private SWARM stage. Choose one scope for each run.

| Scope | PowerShell command |
|---|---|
| Routine gameplay and UI changes | `.\x64\Debug\kys_tests.exe '[swarm]~[slow]~[integration]'` |
| Extended coverage including stage sweeps and stress cases | `.\x64\Debug\kys_tests.exe '[swarm]~[integration]'` |
| Full expedition through victory only | `.\x64\Debug\kys_tests.exe '[swarm][integration]'` |
| All SWARM cases with durations | `.\x64\Debug\kys_tests.exe '[swarm]' -d yes` |

The full expedition is hidden from unfiltered Catch2 runs. Explicit `[swarm]` selection includes it. For a focused run, combine `[swarm]` with `[combat]`, `[map]`, `[journey]`, `[encounters]`, `[stress]` or `[ui]`. For optimized simulation runs, build with `-Configuration Release -Target kys_tests` and use `x64/Release/kys_tests.exe`.

### Simulator

In PowerShell 7, stage private content once and refresh it after asset or configuration changes. The Swarm solution configuration builds the [desktop game](../docs/SWARM.md#開啟群俠劫) and the simulator in `build/swarm/Release/`.

```powershell
.\bootstrap.ps1 -Profile swarm
.\.github\build-command.ps1 -Configuration Swarm
.\build\swarm\Release\kys_swarm_sim.exe --seed 124 --runs 8 --benchmark
.\build\swarm\Release\kys_swarm_sim.exe --seed 124 --runs 8 --pressure 5 --benchmark
```

The simulator runs the same fixed 60 Hz combat steps and choices without opening a window. It emits one JSON report with consecutive seeds, outcomes, level and decision ticks, HP, kills, trials, crowd counts, arts, damage, 內功 and gear. Victories and defeats include 悟性 earned on a disposable copy of the profile. A timeout means the run was still alive at the limit, which defaults to 90 seconds after the scheduled boss. With `--benchmark` it warms up a separate ten-second run and times only `Game::tick` in microseconds. Setup, steering, menu selection and rendering are excluded. Compare Release runs with the same seeds and avoid concurrent builds.

Use `--policy idle|orbit|kite` and `--picks first|build` for movement and card selection. Orbit follows a circle, dashes after wounds and returns borrowed moves. Kite also steers away from nearby enemies. Build favors matching 內功 and upgrades. Use `--form 1`, `--form 2` or `--form 3` to choose the same branch for every art that reaches rank three. The third option enables all hidden forms for that simulation only. Use `--seconds` to cap a run. `--stage` selects 0–7, `--hero` selects 0–15, `--tier` selects 0–3 and `--pressure` overrides 引敵 from 0–5. A fresh profile is the default. `--profile <file>` reads the same starting save for each seed without writing to it. Selected heroes and stages count as unlocked for that simulation. `--all-studies` enables every character and map combination while keeping the supplied training and equipment.

For CMake desktop builds, request `kys_swarm` or `kys_swarm_sim` explicitly. For a custom stage, pass the private data directory as the first argument to the desktop app or use `--data-root` on the simulator.

### Private SWARM WebAssembly

After the same private bootstrap, build the site independently with Emscripten. For subsequent C++ edits use `.\wasm\swarm.ps1 -CodeOnly`. For a full refresh omit that switch.

```powershell
.\wasm\swarm.ps1
.\.venv\Scripts\python.exe -m http.server 8717 --bind 127.0.0.1 --directory build/swarm/web
```

Use `http://127.0.0.1:8717/swarm.html` in an isolated headless browser for automated input and captures. Verify that entering a run, picking a card, retreating and reloading preserve the settlement. The site uses its own IndexedDB mount and excludes desktop saves.

### SWARM release packages

Build either platform independently from the checkout root with PowerShell 7. Both commands refresh the SWARM bootstrap and leave chess packages untouched. A version can contain letters, digits, periods, underscores and hyphens, starting with a letter or digit. Omit it for a timestamp. Existing output is never replaced.

```powershell
$version = Get-Date -Format 'yyyyMMdd-HHmmss'
.\.github\build-command.ps1 -PackageSwarm -Version $version
.\wasm\swarm.ps1 -Release -Version $version
```

Each creates an unpacked directory and matching ZIP in `output/swarm/`. Extract `kys-swarm-<version>-win-x64.zip` to a writable folder and open `kys_swarm.exe`. Keep its `game/` directory and DLLs beside it. The web command uses `build/swarm/web-release/` for optimized compilation. Serve the contents of `kys-swarm-<version>-web/` at the site root. See the [SWARM skill](../.agents/skills/kys-swarm/SKILL.md#separate-swarm-releases) for verification and explicit Cloudflare publication.

## Cached Windows builds

Use `pwsh -NoProfile -File tools/Build-Cached.ps1` for MSVC Debug iteration across worktrees. It requires the VS 2026 x64 tools, CMake 3.25+, Ninja, ccache (tested with 4.13.6), and `VCPKG_ROOT`. Run from a regular PowerShell terminal. The script initializes the developer shell in the child process. Pass `-Target kys_chess_cli` for just the CLI, `-CleanFirst` to rebuild from cached objects, or `-Configure` after changing presets or toolchains.

Executables are under `build/windows-ninja-debug/src/`. Set `KYS_CHESS_CLI` to the absolute path of that CLI when testing this build with Python. Use the regular solution for Edit and Continue or release packaging. Cached Debug uses embedded symbols and may retain source paths from the checkout that populated the cache.

The full Windows presets and the solution share this worktree's `vcpkg_installed/x64-windows/` manifest installation. Ninja stages Debug DLLs once for its executables. After switching install roots, use `cmake --fresh --preset <preset-name>` if configuring manually. The build scripts refresh CMake's cached paths when the preset file changes.

The preset passes the ccache namespace and dependency settings directly to the compiler launcher, including when running Ninja from a developer shell. Keep depend mode enabled. MSVC's include trace gives ccache checkout-relative dependencies, while preprocessor line markers can reference headers in a different worktree. Inspect per-checkout statistics with `Get-Content build/ccache.stats | Where-Object { $_ -in 'direct_cache_hit', 'cache_miss' } | Group-Object`. The Windows build scripts share a per-checkout lock while updating dependencies and generated files. Avoid running raw Ninja alongside another build in the same checkout.

Use `pwsh -NoProfile -File tools/Build-Cached.ps1 -Headless` for CLI-only development. This preset uses `build/windows-ninja-headless-debug/` and a separate installation of the core vcpkg dependencies. It omits SDL, Boost.Cobalt and Catch2. The Visual Studio headless preset uses the same feature selection.

The regular solution precompiles stable C++ standard headers. For include diagnostics, run MSBuild with `/p:KysUsePch=false`. The Ninja preset compiles without precompiled headers so each source can be cached independently.

## WASM iteration

After full bootstrap, run `pwsh -NoProfile -File wasm/build.ps1 -Development`. This prepares assets, installs missing WASM dependencies on first use and writes a separate `wasm/build-dev/` site with fast gzip. Development compiles with `-Os` and links with `-O1`. Add `-CodeOnly` for subsequent C++ edits. Omit that switch after changing game content, fonts or assets. Ninja tracks build files, worker scripts and the HTML shell.

When ccache is on PATH and `EM_COMPILER_WRAPPER` is unset, the development script wraps Emscripten's Clang compiler with ccache. It uses the `kys-wasm-dev` namespace and appends statistics to `wasm/build-dev/ccache.stats`. Set `CCACHE_DISABLE=1` to troubleshoot a build without cache reuse.

For distribution, use `wasm/rebuild.ps1` and `wasm/package.ps1` as usual. They continue to use `wasm/build/`, `-O3` and level-9 compression.

The all-platform release script `package_all.ps1` creates a single Windows and offline web ZIP, versioned offline HTML, Android APK and hosted `dist.zip`. Both web offline formats use the validated site archive, including when supplied through `-WasmPackagePath`. Reuse an archive from the same checkout and release content. Running `wasm/package.ps1` on its own also produces a smaller web-only `KYSChess-<version>-assets.zip` unless you specify `-SiteOnly`. Deploy only the contents of `dist.zip` to the HTTPS host.

Publish the complete site together. Keep query strings in the cache key and set `Cache-Control: no-cache` for the game page, `kys-version.json` and `kys-sw.js`. Each launcher dependency and game asset has its own SHA-256 in `?v=`. Long cache lifetimes are appropriate for successful responses to these versioned URLs. A change to one music bank or fighter updates the asset manifest while preserving the URLs of unchanged files, including the engine.

The hosted launcher fetches the small build ID separately at startup to detect stale HTML and retries a failed online startup once. A screenshot of the recovery panel includes the first eight characters of the build ID. Compare them with `kys-version.json` and check the browser console for `[kys-diag]`. Clearing site data can delete browser saves.

Windows and web packaging subset the two fonts from the game text and both Chinese translations, then share the resulting TTF files and the `cloud.zip` and `item.zip` texture groups in the player ZIP. The packer verifies that the staged bytes match. Only the site needs the font gzip sidecars. Use the full development fonts when editing text and rebuild the packages after changing content so new characters are included.

Distribute the matching player ZIP separately. Windows players extract it normally. Web players select it intact on any device. Older Windows-only archives and repacked ZIPs lack the required byte index. The browser caches the launcher at first selection and reads each asset locally, checking its hash against the site manifest. Where supported it can remember a read-only file handle. Otherwise players can keep a separate copy of the web assets in browser storage or select the file each time. Use `kyschess.html?online` to bypass the picker on any device. See the [player instructions](../readme.md#網頁版離線遊玩) for iPhone and iPad setup.

For a single offline file, run `pwsh -NoProfile -File wasm/rebuild.ps1 -Standalone` after full bootstrap with the usual WASM dependencies. Share only `wasm/kyschess-standalone.html`. This mode skips the promo page and native CLI. Open the file directly in a modern desktop browser. The embedded game needs several hundred MiB of memory, and mobile file viewers may block scripts or workers. Export saves from the game before moving the file or switching browsers, since local browser storage may not follow it.

## Choosing tests

Run from the checkout root. For isolated changes, choose the affected checks below. Combine rows when a change crosses a boundary. For docs or skills alone, check links and examples.

| Change | Local verification |
| --- | --- |
| One Python tool | Run `python -m unittest discover -s tests -p 'test_promo_page.py'`, substituting the relevant file, e.g. `test_wugong_vfx_packing.py` or `test_biome_kit_packs.py`. These use fixtures and need no game build. Audio tests build their own [host extension](soundfont/CMakeLists.txt) on first use. |
| Developer command dispatch or content checks | Use the setup example above. The `-k ToolTests` filter skips PowerShell staging. Include `test_export_chess_pool_csv.py` for pool export changes. |
| Bootstrap or map staging | Run `test_tools.py` with `-k BootstrapTests` and `test_battle_map_catalog.py` with no filter. These use temporary directories and PowerShell 7. |
| Local C++ behavior | Build affected targets. For tests alone use `.\.github\build-command.ps1 -Target kys_tests`, then e.g. `.\x64\Debug\kys_tests.exe '[tournament]'`. Use `--list-tags` to find other groups. Include the game build and a visual check for UI changes. |
| Python MCP adapter or JSONL controller | With a current `kys_tests`, run `python -m unittest discover -s tests -p 'test_kys_chess_*.py' -k ChessProtocolTests -k McpAdapterTests`. The test executable hosts the native controller with synthetic data. |
| CLI startup, protocol or schemas | Build the affected native targets first. Run `test_kys_chess_*.py` without filters for the CLI and adapter, `test_chess_talents.py` for talents, or `test_chess_effect_schemas.py` for generated schemas. Use `-Target kys_chess_cli` for a CLI-only build. |
| Game data or art only | Validate YAML with a current `.\x64\Debug\kys_chess_cli.exe validate-content` and the relevant content checks. Refresh changed assets and inspect them in the affected screen or scene. |

The CLI startup tests use staged content to check executable-relative paths and native MCP startup. Protocol, adapter and talent identity tests use synthetic content from [TestMain.cpp](../tests/TestMain.cpp). Python copies each required executable and its DLLs under `tmp/`. Set `KYS_CHESS_CLI` to use a different build with `kys_tests` alongside the CLI. MCP tests use private saves and manifests.

### Full test sequence

For broad changes to shared rules, formats, build or test infrastructure, or when impact is unclear, run both suites. Start with a [full bootstrap](../assets/README.md#fresh-checkout-or-worktree) if the checkout is unstaged. Let the build finish before running tests.

```powershell
.\.github\build-command.ps1
.\x64\Debug\kys_tests.exe
.\x64\Debug\kys_tests.exe '[swarm][integration]'
python -m unittest discover -s tests -p 'test_*.py'
```

To find slow cases, add `--min-duration 0.1` to the Catch2 command or `--durations 10` to Python discovery on Python 3.12+. Compare warm runs separately from the first audio build.

## Common tasks

```powershell
python -m tools check-pool --strict-names
python -m tools check-pool --pool config/chess_pool_easy.yaml --check-synergies
python -m tools check-equipment
python -m tools export-pool
python -m tools audit-fighters --game-dir assets
python -m tools analyze-maps --battle-id 17
python -m tools pack-vfx --help
```

| Area | Commands | Inputs and effects |
| --- | --- | --- |
| [Game data](content/) | `check-pool`, `check-equipment`, `export-pool`, `export-synergies` | Read top-level YAML. CSVs go under `output/`. Pass `--config-dir` for a fixture. Use the native CLI’s `validate-content` for complete game rules. |
| [Fighters and effects](art/) | `audit-fighters`, `view-fighter`, `view-vfx` | `--game-dir assets` audits the tracked roster. The `ownership` section checks all roles. Use [archive options](../docs/legacy-fighter-review.md#unassigned-fight-archives) to include unstaged packs and older SQLite rosters. The viewers open a Tk window. |
| [Fighter calibration](#fighter-calibration) | `kys.exe --fighter-editor`, `fighter-sheet`, `capture-fighters` | Drag contact points and framing in the game, inspect source pivots and compare native renders. |
| [Art packing](art/) | `pack-vfx`, `pack-status`, `pack-utility`, `pack-strips` | These can replace tracked ZIPs. Provide original art with `--source` or `--atlas`. Defaults look under `tmp/asset-sources/`. For review use `--destination` for VFX or `--output` for the others. |
| [Archive maintenance](art/) | `convert-index`, `scale-index`, `midi` | Use scratch copies. Offset commands update files in place. MIDI is read-only until `--fix`. Keep private audio outside Git. |
| [Maps](maps/) | `compile-maps`, `analyze-maps`, `render-map`, `pack-smap`, `pack-atlas` | Read map YAML from `config/`. `compile-maps` builds the compact runtime catalog `chess_maps.bin` (also run automatically by builds, bootstrap, and packaging). The optional historical preview and packing commands require original SMAP artwork. Previews and candidate archives go under `output/`. |
| [Biome kits](biome_kit/README.md) | `pack-biome` | Reads the [manifest](biome_kit_manifest.json) and writes tracked ZIPs. Use `--pack` for one kit and a local manifest for alternate sources. |
| [Hard campaign playtests](#hard-campaign-playtests) | `campaign-bot` | Play seeded campaigns, test formations and challenge rewards, and verify the selected replay with the local CLI. |
| [UI and profiling](dev/) | `ui-fixtures`, `cpu-stacks`, `promo` | UI fixtures need the Debug CLI and a WASM build. Stack reports come from [the profiler](Profile-ChessReplay.ps1). The [guide generator](promo/) takes `--cli x64/Debug/kys_chess_cli.exe` and accepts `--output`. |
| [Gameplay recording and film editing](studio/README.md) | `studio` | Use the optional `studio` extra for capture, editing and review. Only new takes need the desktop `kys_studio` target. The original 0.2.23 film uses external lossless footage. |

After changing approved runtime assets, refresh `./bootstrap.ps1 -Profile full`.

`pack-vfx` keeps 2× clips at double resolution when the source provides enough pixels in both dimensions. For the shared fire ring, place a transparent `cue-fire.png` in the source directory with four columns and three rows in playback order, at least 76×76 pixels per cell. Without this sheet, a common repack retains an existing 2× ring. A clean build with only `common/cue_fire.zip` uses the legacy ring.

For directional melee art, run `python -m tools.art.pack_strikes` after the base packages exist. This updates the tracked ZIPs in place. Use `--destination` with a copy of the packages for review. The [offline painter](art/paint_strikes.cjs) requires Node.js and `@napi-rs/canvas@0.1.80` for regeneration only. Install it with `npm install --prefix tmp/strike-art --no-save @napi-rs/canvas@0.1.80` and set `$env:NODE_PATH = (Resolve-Path tmp/strike-art/node_modules).Path` in PowerShell. Each animated `strike` brush carries either 32 `pose` frames ordered by azimuth from +X toward +Y, or an animated `emblem` mirrored for leftward strikes. Both use the same contact anchor.

For 野球拳, run `node tools/art/paint_yeqiuquan.cjs tmp/yeqiuquan` and `python -m tools pack-vfx --source tmp/yeqiuquan --skill 109` to rebuild the base sheets and flight loop. Then run `python -m tools.art.pack_strikes` and `python -m tools.art.pack_impacts --melee --eft 685`. The [baseball](art/paint_baseball.cjs) shares the [fist renderer](art/paint_mesh.cjs) and spins through 14 emblem frames. The [splash](art/paint_yeqiuquan.cjs) follows the direction of the hit.

For procedural rings and chains, run `python -m tools.art.pack_forms` on the existing packages using the same Node setup as melee. A full run checks coverage against the configured attack forms. Use `--eft 370 489` to repaint selected packages or `--destination` with a directory of copied ZIPs for review. The [ring painter](art/paint_forms.cjs) and [chain painter](art/paint_chains.cjs) supply looping ribbons, tips, contact bursts and the lion cast. The [packer](art/pack_forms.py) sets world widths, signed turns, cycles per expansion, light colors and contact durations. Packages shared with other attacks use a separate `chainImpact` clip. Base sheet updates retain the procedural layers. Run `./bootstrap.ps1 -Profile full` after regenerating the tracked ZIPs.

Every ring, including 小無相功 (`--eft 529`), has a 16-frame `wave` clip. Each frame uses a single 128 × 2048 WebP marked in `sprites@2x`, just like the 2× hand and chain frames. Its logical strip stays 64 × 1024 with the pivot at (32, 512). SDL scales the same texture for every display.

For projectile hits, run `python -m tools.art.pack_impacts` after updating the base sheets, using the same Node setup. Use `--eft 226 285` for selected effects or `--destination` with a copy of the ZIPs. The [impact painter](art/paint_impacts.cjs) renders along +X at 4× and exports 2× frames. It reuses the contact canvas, pivot and duration.

Run `python -m tools.art.pack_impacts --melee` for all melee hits configured in [chess_magics.yaml](../config/chess_magics.yaml). Use `--eft 241 513` to select individual effects. The [melee painter](art/paint_melee_impacts.cjs) uses the same [brushes](art/impact_brushes.cjs) as the projectile painter. Textured hits also need the original transparent `contact-forms-a.png` and `contact-forms-b.png` sheets in the same `--source` directory as `pack-vfx`.

Each melee effect has its own `meleeImpact` clip at the existing pivot. Projectile and fan attacks, including equipment conversions, still use `impact`. Chains can supply `chainImpact`. A base sheet refresh preserves the separate melee layer. Run `./bootstrap.ps1 -Profile full` to stage the results.

## Hard campaign playtests

Build the local CLI with `./.github/build-command.ps1 -Target kys_chess_cli -Configuration Release`. Pick a new output directory per invocation. Every case gets a private JSONL session and temporary autosave under `build/`. The [player](dev/campaign_bot.py) checks the entire shop, plans experience and upgrades, previews lineups and equipment, and places units using the revealed map and enemy lanes. The [plans](dev/campaign_policy.py) prioritize 智將 or 奇門. Without search it gets no simulated combat results.

```powershell
python -m tools campaign-bot --seeds 1 2 3 --plans strategists qimen --talents gambler alliance --jobs 4 --output output/hard
python -m tools campaign-bot --seeds 0x1 --plans qimen --talents alliance --through 24 --reward-search 128 --sweep --output output/rewards
python -m tools campaign-bot --seeds 0x2d --plans strategists --talents alliance --through 13 --search-stages 13 --search 512 --lineup-search 64 --search-jobs 4 --output output/placements
python -m tools campaign-bot --seeds 0x6c --plans strategists --talents alliance --through 20 --search-stages (13..20) --search 128 --lineup-search 64 --reward-search 256 --output output/breakthrough
```

- Use `--formation fixed` to skip tactical positioning. The default player tries new placements on losses. A formation rescue requires the same map, seed, opponents, fighters and gear. Only the coordinates can change.
- `--challenges adaptive` holds expeditions in reserve until a loss or a planned deadline. Choose `early` for scheduled early clears, `rescue` to fight only when stuck, or `off` to skip them. The player considers the ten expeditions from 大勝關外 through 五費神通 and leaves the one-gold endgame trials and legendary shop alone. A challenge victory grants growth and may change the next map and seed. A follow-up win includes all those effects.
- `--search N` tests up to N other placements after a loss, including empty slots. For six fighters there are 332,640 placements including the lost one. To exhaust that fight, use `--search 332639 --sweep --search-batch 512` and restrict the search to its stage.
- `--lineup-search N` interleaves bench substitutions with equipment transfers, exchanges and combinations of on-field weapon and armor assignments. Illegal deployments are logged separately and leave the battle budget available.
- `--reward-search N` defaults to the placement budget and can be used independently. After winning a rescue challenge it tries legal reward categories and recipients, visible purchases or experience with gold, gear assignment and placement against the stalled fight. Set it to zero for the normal reward priorities.
- `--sweep` explores the whole budget or stops when the alternatives run out. Otherwise the bot picks the victory with the most surviving allies in the first winning batch. Keep `--search-batch` fixed for comparisons. Long searches report their live decision number, trials and wins every 15 seconds. `--search-stages 16 20 24` restricts trials to those campaign stages and their expeditions. `--jobs` runs cases concurrently and `--search-jobs` runs native trials per case.

Compare identical plans, talents, seeds and budgets across config roots. `settings.json` records the options. `summary.csv` separates completion from replay validity, including valid unfinished attempts. In `stages.csv`, divide `first_wins` by `reached` for first-try rates. The retry columns classify the winning attempt. `reward_search_wins` is a subset of `challenge_wins`. Read each case's `battles.csv` for positions and rewards, `decisions.jsonl` for reasons and alternate choices, and `searches.csv` for trial and shared-action counts when search ran. The bot writes a management save before finishing and verifies `replay.jsonl` against the same content.

### Local JSONL search

Only `kys_chess_cli --jsonl --search` enables `search_prefix` and `simulate_battles`. Read the prefix after starting or loading a game. Accepted compact actions provide its next `replay_sequence`, `evidence_hash` and `next_observation.state_hash`. Send those three fields in `params.prefix`, with `branches` as an array of action arrays and optional `jobs` (1–64). The engine rejects stale prefixes even when a board has returned to the same state.

Each request accepts 1–4096 branches of up to 64 actions. End each branch ready to start a fight. An empty branch tests an already prepared fight. Search also enables reward choices, visible shop purchases, XP, campaign preparation and challenge entry in `preview_actions`. Both methods use the normal legality checks. The engine shares identical action prefixes within a batch and returns trials in input order. A rejected branch reports its zero-based `failed_index`, using the branch length for a failed implicit battle start. Missing map choices include `map_candidates`.

Trials are marked `unverified`. They never advance the live RNG, consume a reward, update a save or enter the replay. Submit the selected actions and `start_battle` normally. Replay verification checks the resulting timeline. It does not certify that the player chose moves without trials.

## Private art library

Use `python -m tools art find R111` to see 游駒’s portrait H711 and fighter F140, their original folders and everyone using each asset. This reads the local [role table](../config/chess_roles.yaml) and [art catalog](../assets/art-catalog.csv) without SVN. Try `find 風清揚`, `find H711`, `find F208 --json`, `find D140` or `find D140/you-ju`. A bare D key includes the numbered Dragon face and all its alternate portraits. An H lookup follows a numbered portrait alias to its owner. For example, H093 finds the shared face at H092, while F093 finds the ninja bank. Results marked `bank` or `stance` show how Dragon uses a fighter. A library-only entry has no assigned role. Use the [current ID ranges and migration table](../docs/legacy-fighter-review.md#artwork-ids) before adding a character.

Use `python -m tools art find 玉簫劍法` to look up both the manual I123 and the painting W338. The [items](../config/chess_items.yaml) use **I** for 物品ID. `art find` resolves the item's 圖示ID, including [equipment overrides](../config/chess_equipment.yaml), for the drawing in `assets/resource/item/` and the number passed to `art checkout item`. 練出武功ID points to the move a book teaches. The [moves](../config/chess_magics.yaml) use **M** for 武功ID and **W** for 圖示ID. `find M038`, `find M120` and `find W338` return the same painting and list both moves. `find I300` and `find W300` refer to independent files. A numbered item lookup also finds stored drawings without an active item definition.

The optional [art command](art/art.py) matches game exports to fighter drawings, portrait masters, inventory icons and skill paintings in a separate SVN repository. Builds, calibration and gameplay do not require SVN. Only configure this for a clone with access to the private sources.

Run `python -m tools art setup <private-config.json>` once per clone. It checks the SVN repository and stores the configuration path in local Git settings shared by linked worktrees. Keep the JSON file outside the checkout. Set `repository` to the SVN root URL, `checkouts` to a private directory and optionally `svn` to the client executable. Relative paths resolve from the configuration file. Omit `svn` to use PATH.

```powershell
python -m tools art status
python -m tools art inspect fighter 058 --frame 0
python -m tools art reference fighter 058 --layers
python -m tools art inspect skill 409
python -m tools art checkout portrait 058 --owner portrait-revision
python -m tools art checkout item 037 --owner sword-icon
python -m tools art checkout skill 338 --also 350 367 --owner technique-icons
```

Pass the **game** number for the chosen asset kind. For example, `art inspect fighter 702 --frame 0` resolves 程靈素’s green costume to `Fighters/141`. Game F141 is 成不憂. In `Game/sources.json`, each asset key is its actual original folder and `gameId` selects the game export. The tool uses that game number for the ZIP, layers, calibration and coverage. Only direct, active SVN sources can be checked out for editing.

`inspect` and `reference` use committed game files and search for a matching SVN revision without taking locks. Use `--game-ref` to select a Git revision or `--art-rev` to pin an SVN revision. Revisions before the [ID migration](../docs/legacy-fighter-review.md#artwork-ids) use their original folder numbers and shared groups. For fighters, `reference --layers` packages the parts matched to each stored frame at that revision. It gives poses from different parts distinct keys, preserves holds and skips virtual reflections. A flattened or unmatched frame needs manual review before generating [coverage](art/fighter_masks.py).

`checkout` locks the latest SVN drawings for the whole shared group. It warns when the branch has older artwork. Edit only the locked `Art/` copy. For portraits, edit the printed original. When `reference.png` exists it is the full-size painting for both sizes. Use `svn add` for reviewed new files.

For fighters, read `Game/sources.json` for each stored frame. A held body can have different effects on adjacent ticks. Update its packed body when revising the native painting. Composite the listed FX once over the body, or under it for stored IDs in the part's `source.json` array `behind`. Every such ID needs its own FX file. The exported WebP already contains that composite. Keep separate skill effects out of the fighter pack. For new or reordered strips, check `fightframe.txt`, [idle and contact markers](../assets/README.md), offsets, calibration and coverage against the new frame IDs.

For items, use the drawing number in the `Items/` source returned by `art find`. For skills, use the W number. For example, `Items/037/master.webp` exports to `assets/resource/item/37.webp` and `Skills/409/master.webp` exports to `assets/resource/chess-magic-icons/409.webp`. Keep the shared item `index.ka` untouched. The optional `--also` on checkout locks the exact list of additional icons of the same kind. The exporter checks every icon before writing any files and preserves the compressed Q80 WebP bytes.

For a registered drawing, follow the `registration` and `sheet` fields in `Game/sources.json`. Keep the source, crop, lettering and SHA-256 values in `registration.json` current. Keep the unstamped martial painting in `clean.webp`. Shared sheets in `^/Skills/paint` and older exports in `^/Skills/archive` stay private. A sheet reference does not lock that sheet. Full and release builds run [the skill art check](content/skill_art.py) before staging. Run `python -m tools.content.skill_art` to check the local assignments and paintings independently.

Use the folder name printed by checkout. The [exporter](art/art_export.py) uses Pillow to rebuild changed Q80 frames, held uses and aliases or both portrait sizes. Review branch differences before exporting. Export also brings older game files up to date from SVN and protects unrelated local edits. To undo a preview, restore the original drawing and export again.

```powershell
python -m tools art export FOLDER
python -m tools art check FOLDER
python -m tools art commit FOLDER -m "Describe the reviewed art"
```

Keep repeated moves identical. A preview can have outdated [coverage](#separate-held-weapons-from-painted-effects). Resolve the reported masks and trails before `check` or `commit`. The latter checks the exports again, commits SVN and removes clean completed copies. Commit approved game exports separately in Git. To keep a draft and unlock it, use `python -m tools art release FOLDER`.

Before retiring a worktree, `python -m tools art settle --dry-run` lists its locks. Run `python -m tools art settle` to release them and retain drafts with a `recovery.txt` note. Settlement never commits artwork. Checkout also saves this command at `git rev-parse --git-path kys-art-settle.pyz` so T3 can still run it after a branch switch.

Run `python -m unittest discover -s tests -p 'test_art.py'` for the [art fixtures](../tests/test_art.py). With `svn` and `svnadmin` on PATH or in the configured client directory, the tests exercise two linked Git worktrees against a temporary SVN repository.

## Fighter calibration

### Edit in the desktop game

After a desktop build, launch the Debug editor from the checkout root in PowerShell.

```powershell
Start-Process -FilePath (Resolve-Path .\x64\Debug\kys.exe) -WorkingDirectory .\work\game-dev -ArgumentList '.', '--fighter-editor', '000'
```

The optional fighter ID defaults to 000. Click the ID at the top to choose another pack with a [calibration file](../assets/fighter-calibration/). The editor opens a separate arena without advancing a match or loading a player save. Pick a facing, action and thumbnail, then pause on the frame to edit. The coordinates on the right are readouts.

| To adjust | Drag on the stage with 標記 enabled |
| --- | --- |
| Ground contact | Drag the gold **1** or coral **2** marker or its label to the center of the corresponding sole. Hover over the 腳部特寫 close-up to drag the same points there. Use 雙腳 for two planted feet, select the foot to keep for a one-foot stance, or choose 騰空 for flight. |
| Position and size | Drag the fighter relative to the fixed cross. Select 站位 and drag the purple handle above the head to scale the **entire pack**. |
| Selection | Drag the cyan edge to move the fixed 72 × 120 click target. Combat geometry stays unchanged. |
| Shadow | **H** isolates the cast. Prefer 自動 to keep the whole weapon. If a manual crop is needed, choose 投影範圍 and drag the green corners. Drag inside to move the rectangle. 自動 removes the crop. |

Use the wheel to zoom, drag empty ground to pan and press **F** to fit the pose and its shadow. **M** swaps left and right at the same animation frame. **Q/E** rotate the 3D camera. **A/D** step through frames and **Space** plays or pauses. **G** toggles guides and **H** isolates the shadow. Compare against **已儲存** with **B** or choose **未校準** to see the original rendering.

**同步** lists every linked frame. Edit either side once. A drag on a left-facing pose updates the right-facing source with the reflected coordinates. Mirrored frames and repeated actions share one undo step, including **同姿勢** edits. The up and down views are still independent. Roles with a common fighter ID use a single calibration. The picker shows a named owner’s portrait when available.

Edits default to **僅此格**. **同姿勢** applies the edit to the displayed frame range. Each drag, nudge, range edit or scale change counts as one step. **Z/Y** undo and redo. Open **編輯紀錄** with **L** to scroll through the last 128 steps for this fighter. Click a row to return to that state and frame. Editing from an earlier step replaces the later steps.

Choose **試擊** (**T**) and use the arrows beside it to test eight incoming directions. **R** replays a standard ranged shot in slow motion. **J/K** step one frame at a time. **命中** returns to contact and **原落點** shows the unadjusted burst. The pose stays fixed. Only the contact effect can move toward an opaque edge inside the selection box. A three-unit margin avoids small shifts and a bounded correction allows extreme poses to miss visually. Projectile travel, penetration, timing and battle collision remain unchanged.

**S** saves the source JSON in `assets/fighter-calibration/` and marks that step in the log. Saving keeps undo available. You can switch fighters and return to a saved history during this session. Discarding unsaved changes, changing the file externally or exiting the editor clears that history. Reopening the editor reads the saved source immediately. For ordinary battles and Studio captures, close the game and run `.\bootstrap.ps1 -RefreshDesktop` or the next desktop build to bake the updated packs.

### Inspect the source art

Use an upright pose from each facing to choose one uniform scale for the pack. Compare head-to-sole height with the standing lineup, ignoring weapons, hair ornaments and sparks. Keep that scale through squats and attacks. Inspect the source ZIP before baking. The grid shows the root in cyan and planted soles in yellow. The pointer reports source coordinates even when zoomed.

For a [mirrored pack](../assets/README.md), author only right-up and right-down. Keep the gaps between actions in the JSON. For example, a 20-frame action at ID 0 stores frames 0–39. The game, `fighter-sheet` and `view-fighter` reconstruct 40–79. The next action starts at 80. Reflection negates the horizontal root, sole and selection offsets and maps the shadow crop's left edge to `-x-width`. The far foot keeps its own height.

Share the existing fighter ID when the animation, contact markers and calibration agree. The current [calibration catalog](../assets/fighter-calibration/catalog.json) has no aliases. Historical aliases reuse the canonical fighter's JSON, masks and trail ranges while retaining independent melee markers.

For identical consecutive moves, `repeatAfter` is the logical length of the first move across four facings. For example, [055](../assets/fighter-calibration/fight055.json) keeps both moves in its ZIP and shares the first move's marks and coverage with the second. Edit both copies of a drawing together. To split the moves, remove `repeatAfter` and give the second move its own poses and masks. The baker compares the original pixels and pivots before sharing.

```powershell
python -m tools fighter-sheet assets/resource/fight/fight089.zip --frames 0 20 40 60 --columns 2 --zoom 2 --calibration assets/fighter-calibration/fight089.json --output tmp/089.html
```

The [089 example](../assets/fighter-calibration/fight089.json) covers every numbered WebP exactly once with inclusive `frames` ranges. Measure `root` and `feet` from the original `index.txt` pivot in 1× units, positive right and down. The root places the art at the unit position. Keep it stable through intentional travel. Mark the lower sole first, then the far sole at its own height. Check adjacent frames and opposite facings before calling a foot raised. For example, frame 20 has two contacts ten units apart vertically. Frame 21 lifts the far leg. Use `"feet": []` for flight. Review single-foot calls with `--contacts 1`.

An optional `pick` shifts the fixed 72 × 120 selection target in **scaled game units** for a lunge or leap. An optional `shadow` rectangle `[x,y,width,height]` in pivot-relative source units clips the physical silhouette. A low blade can project past the soles without adding a ground contact. Movement and combat still use the simulation geometry.

### Separate held weapons from painted effects

Keep the fighter, clothing, held weapons and mounts in the physical silhouette. The shadow, white flash and visual contact search share this coverage. Short glints, sparks and swing cues stay visible by default. For oversized trails or detached spells that overlap the move's own VFX, limit the affected source frames in [trails.json](../assets/fighter-calibration/trails.json). Each range is inclusive, uses 1× source units and applies automatically to the mirrored facing.

| Range | Effect on the painted layer |
| --- | --- |
| `[first,last,keep,end]` | Keep the effect up to `keep` units from the nearest physical pixel, then fade it out by `end`. |
| `[first,last,x,y,width,height]` | Keep the effect only inside this window relative to the tight silhouette's top left. Use this for a hand spark beside a detached ground effect. |

The physical layer always survives. Removing a range restores the original effect. The [baker](art/bake_sprites.py) stores lossless alpha differences in the staged WebP's `KYSA` chunk and keeps the compressed color stream intact. `fighter-sheet` and `view-fighter` show the original art. Refresh desktop assets and use the editor or Studio to inspect the result. Check **H** at several **Q/E** angles and use **M** to verify the other facing.

For clean art with no painted effects the whole alpha already casts a shadow. For a painted effect, prepare candidate coverage with [fighter_masks](art/fighter_masks.py) and the matching [layer archive](../assets/README.md) or with verified identical poses in a flattened revision. Use the canonical pack for aliases. The exporter reads only the first strip of repeated moves. Only combine held frames whose body and weapon line up after applying their pivots.

```powershell
python -m tools.art.fighter_masks assets/resource/fight/fight058.zip --layers "$env:LOCALAPPDATA/kys-reimagined/asset-cache/fighter-sources-v1/kys-hd-fighter-sources-v2.zip" --output tmp/coverage
python -m tools.art.fighter_masks assets/resource/fight/fight057.zip --held 5 12 --held 18 25 --output tmp/coverage
```

An optional `layers/physical/<storedID>.png` in the matched part overrides body alpha. Use an 8-bit grayscale plane the size of the entire 2× WebP canvas. F138 includes the leather whip painted with the FX while excluding its blue flash. F157 excludes a luminous outline painted with the body. F000 uses body alpha for the separate sword arcs, including those behind the blade. Keep these distinctions when re-exporting.

Review the candidate before replacing the file in [coverage](../assets/fighter-calibration/coverage/). Each NPZ contains shared 2× uint8 alpha planes and a uint32 `frames` table with rows `[sourceID,planeID,x,y,WebPCRC]`. The offsets place the plane in the original 2× canvas. The baker rejects stale frames and coverage outside the painted alpha. Frames without a mask use the full original alpha.

### Compare battle captures

With current desktop assets and FFmpeg on PATH, create the [Studio demo checkpoints](studio/README.md#record-a-new-take) once and choose a fresh output directory per comparison.

```powershell
python -m tools studio demo
python -m tools capture-fighters tools/art/examples/fighters-feet.json tools/art/examples/fighters-paper.json tools/art/examples/fighters-classic.json --output output/fighters/check
```

Open the generated `index.html` locally. Each plan supplies a camera `[x,y]` for Classic or `[x,y,distance,height,azimuthDegrees]` for Paper. Each fighter is `[fighterId,facing,style,frame,right,towardCamera]`, with offsets from the camera target, facing 0–3 and a zero-based frame within the style. Use frame 0 with style −1 for idle or −2 for a fallen pose. Fallen fighters face away from their fall direction and have no click targets. Both captures use the same renderer and private save copies. The before process ignores the baked poses. Use the click overlay, mirrored stances and opposing light directions to check alignment. Stepping through poses does not simulate attack timing.

For impact comparisons, set `impactFrom` on every shot in a plan. The angle starts at screen right and turns toward the camera at 90°. The optional `impactStep` runs from −32 to 12, with 0 at contact and 2 as the default. In these comparisons both sides use the same calibrated art. The before side keeps the physical contact position.

## Role data

Edit [chess_roles.yaml](../config/chess_roles.yaml) for role definitions. Keep the stable `角色ID`. `頭像ID` selects the face and `戰鬥圖ID` selects the fighter. Both are required integers in KROL v2. Challenge NPCs inherit both from `外觀角色ID`. Builds and bootstrap run [the role compiler](content/compile_roles.py) to generate `chess_roles.bin`. Packaged games use the compiled catalog. Development runs can read the YAML directly when the catalog is missing or older than the source.

## Battle maps

Edit [chess_battle_maps.yaml](../config/chess_battle_maps.yaml) to move fighters. Each `[x, y]` pair uses zero-based grid coordinates. List order determines the formation slot, and length determines capacity. Keep slot order stable when adjusting a position. Set `輪替: true` to include a layout in campaign selection. Unfilled enemy slots are used for clones before the extra `敵方分身` slots.

`地形ID` links to [chess_battlefields.yaml](../config/chess_battlefields.yaml). Each terrain has two 64×64 layers. Rows run along x and advance in y. Use tile IDs directly, with zero for an empty building. Changing terrain affects all battles that share it. Builds, bootstrap, and packaging compile both YAML files into the compact runtime catalog `chess_maps.bin` (gitignored next to `config/` for default CLI runs and staged into runtime `config/chess_maps.bin` in place of the raw battle map YAMLs). The custom riverside battle uses its own [material grid](../src/ChessRiversideTerrain.inc) and [generator](../src/ChessBattleMapCatalog.cpp). PvP uses [mirrored positions](../src/ChessPvp.cpp).

Run `python -m tools analyze-maps --battle-id 17` for a text grid and a count of pairs within one projected grid step, excluding clones. Run `.\x64\Debug\kys_chess_cli.exe validate-content` to check slot uniqueness and reachability with the actual biome collision data.

[Leigu Mountain](../config/chess_submaps.yaml) uses scene ID 53, terrain grids in the same format, a building height grid, and sparse decoration and event positions. The runtime draws the map with the biome kits. The optional historical tools use separately supplied SMAP tiles. To preview the underlying IDs, run `python -m tools render-map --smap-zip tmp/asset-sources/smap.zip --submap-id 53 --layers all` or use `--mode battle --battle-id 17 --battle-layers all`. Map commands accept `--config-dir`. Neither bootstrap nor release packaging requires these preview archives.

## Other tools

- [Build](../.github/build-command.ps1), [release packaging](ReleasePackagingCommon.ps1), [CMake presets](Invoke-CMakePresetBuild.ps1) and [app icons](GenerateAppIcons.ps1) use PowerShell. The [Windows launcher](windows_launcher/) and [effect schema generator](kys_effect_schema_codegen/) are native projects.
- The [MCP adapter](kys_chess_mcp/pyproject.toml) remains independently deployable. Its transport uses the 1.x SDK. Tests leave the installed service unchanged. Use this checkout’s CLI and its own autosave for local sessions.
- [Tournament reports](tournament/) use Node. Run `node --test tools/tournament/usage-analysis.test.mjs` for the analysis suite.
- Packaging can run [build_page.py](promo/build_page.py) directly. The [promo](promo/requirements.txt) and [WASM](../wasm/requirements.txt) dependency lists support those standalone steps.
- WASM rebuild and packaging generate [shared music banks](../wasm/music_banks.py) from the staged SF2 and MIDI collection. The first conversion or audio test builds the [host Python extension](soundfont/CMakeLists.txt) in `build/soundfont/` with CMake and the checkout's usual vcpkg toolchain (`VCPKG_ROOT`). Its separate manifest supplies Xiph Vorbis and Ogg for encoding and the same stb decoder used by WASM. Run `python -m wasm.music_banks build/content/game/music --benchmark` to compare chunk sizes without writing banks. Run `node --test wasm/music-loader.test.mjs wasm/wasm-loader.test.mjs` to exercise asynchronous loading and cache behavior.

## Adding a command

Use package imports and register `main(argv=None)` in [cli.py](cli.py). Keep optional imports out of command discovery. Parse arguments before accessing files or launching a GUI. Cover the command with fixtures in [test_tools.py](../tests/test_tools.py).

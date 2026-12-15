# KYS Reimagined tools

From the checkout root, `python -m tools --help` lists commands using only the standard library. The installed `kys-tools` entry point rejects a mismatched working directory.

## Setup

Use PowerShell 7 (`pwsh`) and Python 3.11+. If the dependencies are already installed, run the commands directly. Otherwise prefix a command with `uv run --frozen` to reuse the checked-in lockfile and this worktree’s environment. Include `--extra test` for tests and audio packaging.

```powershell
uv run --frozen python -m tools check-equipment
uv run --frozen --extra test python -m unittest discover -s tests -p 'test_*.py'
```

For pip, run `python -m pip install -r requirements-test.txt` once in a local virtual environment. GUI viewers require Tk.

Before full discovery, run `.\bootstrap.ps1 -Profile full` and let `.\.github\build-command.ps1` finish. This generates the effect schemas and Debug CLI. Python runs the CLI and its DLLs from a private copy under `tmp/`. Narrow the pattern to a single file such as `test_tools.py` for independent tool checks.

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
| [Fighters and effects](art/) | `audit-fighters`, `view-fighter`, `view-vfx` | Audit JSON reports the selected directory. Full stages include legacy substitute candidates. `--game-dir assets` reads the tracked roster directly. The viewers open a Tk window. |
| [Art packing](art/) | `pack-vfx`, `pack-status`, `pack-utility`, `pack-strips` | These can replace tracked ZIPs. Provide original art with `--source` or `--atlas`. Defaults look under `tmp/asset-sources/`. For review use `--destination` for VFX or `--output` for the others. |
| [Archive maintenance](art/) | `convert-index`, `scale-index`, `midi` | Use scratch copies. Offset commands update files in place. MIDI is read-only until `--fix`. Keep private audio outside Git. |
| [Maps](maps/) | `compile-maps`, `analyze-maps`, `render-map`, `pack-smap`, `pack-atlas` | Read map YAML from `config/`. `compile-maps` builds the compact runtime catalog `chess_maps.bin` (also run automatically by builds, bootstrap, and packaging). The optional historical preview and packing commands require original SMAP artwork. Previews and candidate archives go under `output/`. |
| [Biome kits](biome_kit/README.md) | `pack-biome` | Reads the [manifest](biome_kit_manifest.json) and writes tracked ZIPs. Use `--pack` for one kit and a local manifest for alternate sources. |
| [UI and profiling](dev/) | `ui-fixtures`, `cpu-stacks`, `promo` | UI fixtures need the Debug CLI and a WASM build. Stack reports come from [the profiler](Profile-ChessReplay.ps1). The [guide generator](promo/) takes `--cli x64/Debug/kys_chess_cli.exe` and accepts `--output`. |

After changing approved runtime assets, refresh `./bootstrap.ps1 -Profile full`.

`pack-vfx` keeps 2× clips at double resolution when the source provides enough pixels in both dimensions. For the shared fire ring, place a transparent `cue-fire.png` in the source directory with four columns and three rows in playback order, at least 76×76 pixels per cell. Without this sheet, a common repack retains an existing 2× ring. A clean build with only `common/cue_fire.zip` uses the legacy ring.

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

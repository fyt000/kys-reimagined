# KYS Reimagined assets and setup

## Tracked Custom Assets (`assets/`)
The game uses the tracked `cc/` and `resource/` directories. Authoring files stay outside those paths.

- `assets/app_icon.png` — application icon source
- `assets/cc/` — OpenCC Chinese conversion tables (Apache-2.0, see `licenses/OpenCC-Apache-2.0.txt`)
- `assets/resource/fight/` — 98 HD chess-pool fighter archives (2x WebP Q80)
- `assets/resource/head/<headId>.webp` — 98 canonical portraits from `chess-avatars-ready.zip` (256×256 Q80, original bytes)
- `assets/avatar-masters/<headId>.png` — matching native 340×340 RGBA masters. Edit these and export to the same head ID. Only the WebPs ship.
- `assets/resource/battle_vfx/` — Q80 battle effects. Each clip uses one density. The optional `sprites@2x` entry lists whitespace-separated frame IDs stored at twice their logical width and height. All other frames are 1×. Keep `index.txt` anchors and `vfx.json` measurements in logical units.
- `assets/resource/kit-*.zip` — custom biome kit archives
- `assets/biome-materials/` — Q80 ice and shoal textures for [worktree riverside builds](../tools/biome_kit/README.md). These inputs stay out of the runtime directories.
- `assets/resource/chess-*.zip`, `chess-magic-icons/`, `chess_ui/` — custom chess UI, stage strips, and icons
- `assets/resource/sky/paper-sky/0.webp`, `assets/resource/title/337.webp` — custom background/title artwork

## Externalized Runtime Assets (`assets/external-runtime-assets.json`)
Audio, SoundFont, TrueType fonts, world and subscene assets, and legacy sprites live in the [runtime-assets-v2 release](https://github.com/fyt000/kys-reimagined/releases/tag/runtime-assets-v2). Its legacy sprite archive contains only portraits outside the chess pool. Bootstrap skips the retired battle files in the core maps archive. [Battle layouts and terrain](../tools/README.md#battle-maps) live in this checkout.

No credentials are committed to the repository. Archives are downloaded using authenticated `gh` into a reusable local cache (`%LOCALAPPDATA%\kys-reimagined\asset-cache`, overridable via `KYS_ASSET_CACHE` or `-CacheDir`) and verified against `assets/external-runtime-assets.json` before extraction.

## Fresh checkout or worktree

Use Git, PowerShell 7 and Python 3.11 or newer. On the first download, `gh auth status` must show access to the repository or you can supply local archives. Native Windows builds use Visual Studio with the C++ workload, the v145 toolset, Windows SDK and vcpkg MSBuild integration. See the [tools guide](../tools/README.md) to install Python dependencies in this worktree with uv or pip. There are no submodules or Git LFS steps.

### Parallel work

Use one branch and worktree for each independently edited task. In T3, select **Worktree** as the project default and enable the following command on worktree creation. This local project setting is separate from Git. It prepares assets without compiling the game.

```powershell
pwsh -NoProfile -File ./bootstrap.ps1 -Profile full
```

When T3 has already created a worktree, use it directly. Otherwise, a manual example from an existing clone is

```powershell
git fetch origin
git worktree add -b agent/example ../kys-example origin/main
Set-Location ../kys-example
pwsh -NoProfile -File ./bootstrap.ps1 -Profile full
```

Pick a unique directory and branch for each task. Use the appropriate local base for dependent work. Check `git status -sb` and `git remote get-url origin` before editing. New worktrees share Git history and the verified archive cache. Give each its own installed dependencies, builds, saves and local ports.

A refresh removes obsolete previously staged assets from the chosen content directory. It preserves unrelated files and player data. Release validation rejects unrecognized files. Use a dedicated `-ContentDir` for experiments. The local CLI reads top-level `config/` for the standard development stage in a Git checkout. Refresh bootstrap after asset edits and before packaging so staged copies match.

### Choosing a profile

Full setup downloads missing archives and verifies cached copies locally. Headless setup uses only tracked files and works offline. Switching profiles removes obsolete managed files from the stage.

```powershell
# Headless CLI / CI / MCP only (no external packages)
.\bootstrap.ps1 -Profile headless

# Full local development (stages build/content/game and safely syncs work/game-dev
# while preserving local save/*.json, save/setting.json, and config/release.ini)
.\bootstrap.ps1 -Profile full

# Stage for packaging without syncing work/game-dev
.\bootstrap.ps1 -Profile release

# Offline build from cached or local archives
.\bootstrap.ps1 -Profile full -Offline
.\bootstrap.ps1 -Profile full -LocalArchiveDir C:\path\to\release-assets
```

Inspect `build/content/game/.bootstrap-stamp.json` for the profile, release tag and managed files. Re-run bootstrap after changing tracked assets, external package versions or configuration. Use a fresh `-ContentDir` and pass it as `-GameDir` to packaging when a pristine tree is needed. Keep local releases and player files out of staged content.

### CLI and MCP

The commands below use the current checkout. Use separate autosave filenames for simultaneous native MCP processes. The installed MCP bridge has its own deployment and shared save location.

```powershell
# From the new worktree after headless or full bootstrap
.\.github\build-command.ps1 -Target kys_chess_cli
.\x64\Debug\kys_chess_cli.exe validate-content
.\x64\Debug\kys_chess_cli.exe --mcp --autosave-file "$PWD\build\agent-save.json"
```

For the Windows and WASM guides, install `tools/promo/requirements.txt` and build this checkout’s native CLI. WASM uses the Release CLI when available, then Debug. Android Debug builds use the standard per-user debug certificate if `android/debug.keystore` is absent. Release builds still require the project keystore. Keep it out of Git.

## Optional artwork sources

For art edits, download the original [fighter](https://github.com/fyt000/kys-reimagined/releases/tag/fighter-sources-v1), [battle VFX](https://github.com/fyt000/kys-reimagined/releases/tag/battle-vfx-sources-v1), [biome](https://github.com/fyt000/kys-reimagined/releases/tag/biome-sources-v1) or [UI](https://github.com/fyt000/kys-reimagined/releases/tag/ui-sources-v1) artwork from GitHub Releases.

The fighter archive includes lossless body and effect layers for 98 fighters, accepted source sheets, alignment and playback metadata, additional references and individual checksums. To edit fighters, run this in an authoring directory outside the checkout.

```powershell
gh release download fighter-sources-v1 --repo fyt000/kys-reimagined --pattern kys-hd-fighter-sources-v1.zip
$zip = 'kys-hd-fighter-sources-v1.zip'
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne 'b8c16aff879bb46e08eb7340752da5a27c28e188f9d1a8d3555efb0fef17292e') { throw 'Unexpected fighter source archive' }
Expand-Archive -LiteralPath $zip -DestinationPath .
```

## Origin & License Notices
The repository uses `fyt000/kys-reimagined` as `origin`. This standalone checkout only needs `origin`. No upstream remote is configured. Applicable third-party and upstream license notices are preserved in `licenses/` and the repository root `LICENSE`.

Windows and web packages include `LICENSES.txt` beside the HTML guide. Android packages include it under `assets/`. Packaging combines the code license, [upstream terms](../licenses/Upstream.txt), bundled notices and the target vcpkg installation’s copyright files.

### Rebuilding audio and fonts

Bootstrap and release packaging select MIDI files from the [preparation](../src/ChessMusic.inc) and [battle](../src/BattleMusic.inc) playlists. Keep title and map music IDs in these lists. The source audio archive retains the original collection, including identical copies 24/20 and 55/17. Only 20 and 17 are staged. Refresh bootstrap after playlist changes.

Use the locked test environment. Download [CascadiaCode-2407.24.zip](https://github.com/microsoft/cascadia-code/releases/tag/v2407.24) and extract `usr/share/sounds/sf2/FluidR3_GM.sf2` from [Debian fluid-soundfont-gm 3.1-5.3](https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont-gm_3.1-5.3_all.deb) (deb SHA-256 `6f531493ac4e4d9772fd96b2488ea1790af81c196135fbdd25997da0781fc60e`). [pack-runtime](../tools/art/pack_runtime.py) checks the source archive, bank and both v1 inputs by SHA-256. Use a new output directory.

```powershell
python -m tools pack-runtime "$env:LOCALAPPDATA/kys-reimagined/asset-cache/runtime-assets-v2" tmp/CascadiaCode-2407.24.zip tmp/usr/share/sounds/sf2/FluidR3_GM.sf2 build/runtime-assets-final
```

The static Regular font is unchanged (SHA-256 `06520d032ec274fa5040b22c6f4a1d829081b24ba40b2da56dae89bf10c7b481`). The web subset is named KYS Mono. FluidR3 retains stereo and original rates. The bank extends violin, harp and muted guitar ranges and maps the Power kit's key 26 to its slap. Rebuild and review mappings whenever MIDI changes. Compare hashes with the manifest before publishing new archives. Cached v1 packages cannot satisfy the new manifest.

### Distribution inventory

Based on installed vcpkg SPDX metadata, the Windows release DLLs, Android arm64 link inputs and WASM link response. Unless marked otherwise, libraries are DLLs on Windows and static on Android and WASM. The notice bundle includes installed build and test dependencies too. “Included” describes notice coverage only.

| Component | License | Platform and form | Obligation and status |
|---|---|---|---|
| SDL, Image, TTF, Mixer | Zlib plus SDL bundled Apache-2.0, BSD-3-Clause and MIT, Image also MIT | All, Android SDL Java packaged as bytecode | Notices included. Mixer uses WAV, AIFF, AU, VOC, raw, sine, FluidSynth and stb_vorbis (MIT option) |
| mpg123, LAME, dr_mp3 | Absent | None | Mixer port feature `mpg123` enables MP3 and MPG123, DRMP3 is off. WASM libsndfile explicitly omits MPEG |
| FluidSynth | LGPL-2.1-or-later | All, WASM uses a port overlay | Outstanding source and replacement or relinking obligations |
| libsndfile | LGPL-2.1-or-later | WASM static, SF3 | Outstanding source and relinking obligations |
| FLAC, Vorbis, Ogg, Opus | BSD-3-Clause per ports | WASM static | Retain bundled notices, review codec subcomponents |
| FreeType, PlutoSVG, PlutoVG | FTL OR GPL-2.0-or-later (use FTL), MIT for Pluto | FreeType all, Pluto WASM static | Notices included. Retain FreeType attribution |
| PNG, WebP incl. SharpYUV | libpng-2.0, BSD-3-Clause | All | Notices included |
| libzip, zlib, bzip2, Brotli | BSD-3-Clause, Zlib, bzip2-1.0.6, MIT respectively | All | Notices included |
| OpenSSL | Apache-2.0 | Android static link inputs | License included, check upstream NOTICE |
| Boost incl. Cobalt, yaml-cpp | BSL-1.0, MIT | All, Boost also headers | Notices included |
| Glaze, PicoSHA2, unordered-dense, GCEM | MIT, GCEM Apache-2.0 | All headers | Notices included |
| Catch2, vcpkg CMake helpers, Mido | BSL-1.0, MIT, MIT | Windows tests, build and authoring only | No runtime linkage |
| Cocos2d-x particle port, vendored SDL_mixer header, Hanz2Piny | MIT, Zlib, unknown respectively | All source | Cocos notice included. Review header drift and Hanz2Piny origin |
| Cascadia Mono, LXGW ZhenKai, FluidR3 GM, OpenCC tables | OFL-1.1, OFL-1.1, MIT, Apache-2.0 | All assets | Notices included. [FluidR3 provenance](../licenses/FluidR3-MIT.txt) covers contributor recordings and public-domain material collectively. LXGW and OpenCC upstream revisions need confirmation |

Before distribution review [upstream restrictions](../licenses/Upstream.txt), including the profit restriction. For [LGPL 2.1](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html) components retain corresponding source, patches, build scripts and notices, and establish a replacement or relinking path for each platform, including object files where needed. Review toolchain runtimes and Android Java dependencies separately. MIDI rights remain unresolved, including copyright records in `60.mid`, `62.mid` and `79.mid` and the archived-only `28.mid`. Legacy artwork, maps, sound effects and characters also need clearance.

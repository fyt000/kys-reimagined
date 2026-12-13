# KYS Reimagined assets and setup

## Tracked Custom Assets (`assets/`)
The game uses the tracked `cc/` and `resource/` directories. Authoring files stay outside those paths.

- `assets/app_icon.png` — application icon source
- `assets/cc/` — OpenCC Chinese conversion tables (Apache-2.0, see `licenses/OpenCC-Apache-2.0.txt`)
- `assets/resource/fight/` — 98 HD chess-pool fighter archives (2x WebP Q80)
- `assets/resource/head/<headId>.webp` — 98 canonical portraits from `chess-avatars-ready.zip` (256×256 Q80, original bytes)
- `assets/avatar-masters/<headId>.png` — matching native 340×340 RGBA masters. Edit these and export to the same head ID. Only the WebPs ship.
- `assets/resource/battle_vfx/` — custom battle VFX archives
- `assets/resource/kit-*.zip` — custom biome kit archives
- `assets/resource/chess-*.zip`, `chess-magic-icons/`, `chess_ui/` — custom chess UI, stage strips, and icons
- `assets/resource/sky/paper-sky/0.webp`, `assets/resource/title/337.webp` — custom background/title artwork

## Externalized Runtime Assets (`assets/external-runtime-assets.json`)
Audio, SoundFont, TrueType fonts, maps and legacy sprites live in the private [runtime-assets-v2 release](https://github.com/fyt000/kys-reimagined/releases/tag/runtime-assets-v2). Its legacy sprite archive contains only portraits outside the chess pool. Earlier revisions still use v1.

No credentials are committed to the repository. Archives are downloaded using authenticated `gh` into a reusable local cache (`%LOCALAPPDATA%\kys-reimagined\asset-cache`, overridable via `KYS_ASSET_CACHE` or `-CacheDir`) and verified against `assets/external-runtime-assets.json` before extraction.

## Bootstrapping a Fresh Checkout or Worktree

```powershell
# Headless CLI / CI / MCP only (fetches only core-maps ~4 MiB)
.\bootstrap.ps1 -Profile headless

# Full local development (stages build/content/game and safely syncs work/game-dev
# while preserving local save/*.json, save/setting.json, and config/release.ini)
.\bootstrap.ps1 -Profile full

# Clean release staging (stages build/content/game without touching work/game-dev)
.\bootstrap.ps1 -Profile release

# Offline build from cached or local archives
.\bootstrap.ps1 -Profile full -Offline
.\bootstrap.ps1 -Profile full -LocalArchiveDir C:\path\to\release-assets
```

Use a separate checkout or worktree per agent. Share the archive cache and vcpkg binary cache. Keep build outputs, installed dependencies, saves and MCP autosave paths local to each checkout.

```powershell
# From the new worktree after headless or full bootstrap
.\.github\build-command.ps1 -Target kys_chess_cli
.\x64\Debug\kys_chess_cli.exe validate-content
.\x64\Debug\kys_chess_cli.exe --mcp --autosave-file "$PWD\build\agent-save.json"
```

For the Windows and WASM guides, install `tools/promo/requirements.txt` and build this checkout’s native CLI. WASM uses the Release CLI when available, then Debug. Android Debug builds use the standard per-user debug certificate if `android/debug.keystore` is absent. Release builds still require the project keystore. Keep it out of Git.

## Optional fighter sources

The private [fighter-sources-v1 release](https://github.com/fyt000/kys-reimagined/releases/tag/fighter-sources-v1) preserves lossless body and effect layers for 98 fighters, accepted source sheets, alignment and playback metadata, additional references and individual checksums. Cloning, bootstrap and packaging never fetch it. To edit fighters, run this in an authoring directory outside the checkout.

```powershell
gh release download fighter-sources-v1 --repo fyt000/kys-reimagined --pattern kys-hd-fighter-sources-v1.zip
$zip = 'kys-hd-fighter-sources-v1.zip'
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne 'b8c16aff879bb46e08eb7340752da5a27c28e188f9d1a8d3555efb0fef17292e') { throw 'Unexpected fighter source archive' }
Expand-Archive -LiteralPath $zip -DestinationPath .
```

## Origin & License Notices
Derived from `scarsty/kys-cpp` (`upstream`, fetch-only). Applicable third-party and upstream license notices are preserved in `licenses/` and the repository root `LICENSE`.

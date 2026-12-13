# KYS Chess Assets & Bootstrap

## Tracked Custom Assets (`assets/`)
The `assets/` directory mirrors the runtime game layout and is the authoritative source for project-authored assets:

- `assets/app_icon.png` — application icon source
- `assets/cc/` — OpenCC Chinese conversion tables (Apache-2.0, see `licenses/OpenCC-Apache-2.0.txt`)
- `assets/resource/fight/` — 98 HD chess-pool fighter archives (2x WebP Q80)
- `assets/resource/battle_vfx/` — custom battle VFX archives
- `assets/resource/kit-*.zip` — custom biome kit archives
- `assets/resource/chess-*.zip`, `chess-magic-icons/`, `chess_ui/` — custom chess UI, stage strips, and icons
- `assets/resource/sky/paper-sky/0.webp`, `assets/resource/title/337.webp` — custom background/title artwork

## Externalized Runtime Assets (`assets/external-runtime-assets.json`)
Audio, SoundFont, TrueType fonts, and inherited legacy resources (maps, non-HD legacy fighters, portraits, item icons, clouds, legacy title frames) are stored as versioned, SHA256-verified archives in private GitHub Release `runtime-assets-v1` on `fyt000/kys-reimagined`.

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

## Origin & License Notices
Derived from `scarsty/kys-cpp` (`upstream`, fetch-only). Applicable third-party and upstream license notices are preserved in `licenses/` and the repository root `LICENSE`.

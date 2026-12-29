# KYS Reimagined assets and setup

## Tracked Custom Assets (`assets/`)
The game uses the tracked `cc/` and `resource/` directories. Authoring files stay outside those paths.

The [role table](../config/chess_roles.yaml) selects the portrait with `頭像ID` (H) and the combat pack with `戰鬥圖ID` (F). The stable key is `角色ID` (R). For example, R111 游駒 uses H711 and F140. Look up a name, role or Dragon key with [`python -m tools art find R111`](../tools/README.md#private-art-library). The [art catalog](art-catalog.csv) indexes active and archived sources. Its numbers address game files. An SVN folder can have a different number. Dragon owns the numbered portraits and fighters below 700. Use the [assignment guide](../docs/legacy-fighter-review.md#artwork-ids) for reserved aliases, alternative costumes and local roles at R900 and above.

- `assets/app_icon.png` — application icon source
- `assets/cc/` — OpenCC Chinese conversion tables (Apache-2.0, see `licenses/OpenCC-Apache-2.0.txt`)
- `assets/resource/fight/` — 100 standard-pool fighters and 135 other fighters (2× WebP Q80). All 235 have a fallen pose.
  - [楊過 (058)](resource/fight/fight058.zip) stores all four directions with independent pivots and [pose marks](fighter-calibration/fight058.json). Keep his right sleeve empty and his sword in his left hand. Omit `mirror-x` when repacking him.
  - Fallen poses are independent of `mirror-x`. The game draws `dead.webp` with the head on the left and uses `dead-right.webp` for the opposite direction when available. Keep both drawings for 楊過. Packs with only `dead.webp` reflect it for the second direction.
  - The other 234 packs use an empty `mirror-x` ZIP entry. Each strip of `n` frames per facing stores only the first `2n` numbered WebPs and matching `index.txt` offsets (right-up and right-down). Leave the next `2n` IDs empty for the reflected facings. Start the next strip after all `4n` logical frames. The game reflects art, pivots and pose data on load.
  - Assign every strip in `fightframe.txt` by 武功類型 in ascending order (0 醫療, 1 拳掌, 2 御劍, 3 耍刀, 4 奇門). Each count covers one facing. Keep `fightframe.ka` in sync when present. The baker rejects unassigned frames. See the [assignment notes](../docs/legacy-fighter-review.md#hd-action-assignments).
  - Optional `idle-style.txt` selects the standing pose by style. Use a single digit naming a populated strip. A missing or blank file selects the first populated strip. For example, [霍都](resource/fight/fight084.zip) stands in 御劍 (`2`) at frames 80, 89, 98 and 107 after the new 20-tick 拳掌 strip. This setting leaves attack fallback and contact timing alone.
  - Optional `melee-contact.txt` in a fighter ZIP marks the first extended pose for each melee animation. Each line is a zero-based `style, frame` pair, e.g. `4, 4` for the fifth image of style 4. Count within one facing of the actual strip in `fightframe.txt`. All four facings share the marker. Unmarked animations use `floor(frameCount × 0.4)` with a minimum of 1 for moving strips. Preserve these markers when repacking and update them if the pose sequence changes.
- `assets/fighter-calibration/fightNNN.json` — one [battle pose calibration](../tools/README.md#fighter-calibration) per distinct appearance. Multiple roles share a fighter by using the same F number. The [calibration alias list](fighter-calibration/catalog.json) is empty. The baker includes the resolved calibration in the cache key and writes `fighter-pose.txt` inside each staged ZIP. Recheck the marks when replacing fighter art.
- Each runtime frame already includes its painted effects. [Physical coverage](fighter-calibration/coverage/) separates the fighter and held equipment for shadows, flashes and visual contact on 622 stored positions in 29 packs. [trails.json](fighter-calibration/trails.json) has no trim overrides. Rebuild [masks](../tools/README.md#separate-held-weapons-from-painted-effects) when editing these frames. Check feet, weapons and shadows in both directions.
- `assets/resource/head/<headId>.webp` — 258 HD portraits (256×256 Q80). The [exporter](../tools/art/art_export.py) renders from a PNG source using Lanczos.
- `assets/avatar-masters/<headId>.png` — matching 340×340 RGBA masters. If the [private art library](../tools/README.md#private-art-library) has a full-size `reference.png`, export both sizes directly from it. This includes the brown hero and the [restored identities](../docs/legacy-fighter-review.md#dragon-action-review). Otherwise export the WebP from the 340×340 master. Only the WebPs ship.
- `assets/resource/item/<iconId>.webp` — 287 inventory drawings by 圖示ID. The shared `index.ka` is unchanged. The 320×320 Q80 set includes 117 Dragon manuals, 33 shared or restored pieces and 15 Reimagined designs at I300–314. See [equipment IDs](#equipment-ids).
- `assets/resource/chess-magic-icons/<iconId>.webp` — 137 skill paintings at 320×320 Q80. The [move definitions](../config/chess_magics.yaml) map 武功ID (M) to 圖示ID (W). The 118 martial illustrations have a small white glyph in a vermilion seal. The 19 內功 paintings have a large ink glyph and transparent edges. M038/M120 share W338, M050/M121 share W350 and M067/M124 share W367. Each pair keeps both move definitions. The unnamed M116 uses -1. Use [art find](../tools/README.md#private-art-library) to resolve the mapping before editing a painting.
- `assets/resource/battle_vfx/` — Q80 battle effects. Each clip uses one density. The optional `sprites@2x` entry lists whitespace-separated frame IDs stored at twice their logical width and height. All other frames are 1×. Keep `index.txt` anchors and `vfx.json` measurements in logical units.
- `assets/resource/chess-walk.zip` (default 2×) and `assets/resource/chess-walk@1x.zip` (native 1×) — four directions with seven frames each (idle, then six steps). Both use identical logical pivots in `index.txt`. Only the 2× pack includes the empty `sprites@2x` marker. Bootstrap stages the selected pack as `resource/chess-walk.zip`.
- `assets/resource/kit-*.zip` — custom biome kit archives
- `assets/resource/swarm/0.webp` is the Q80 selection painting for SWARM. Full and release bootstrap build `resource/fight/swarm.zip` using [the crowd packer](../tools/art/pack_swarm.py). It copies compressed idle, contact and fallen frames, preserving authored directions, offsets and pose marks. The selected hero and stage boss use their full fight packs. Legacy fighters without a prone drawing use a rotated pose during the fall.
- `assets/resource/swarm-effects.zip` contains 13 Q80 field, pickup and warning sprites. Rebuild it with `python -m tools.art.pack_swarm_effects <fields.png> <pickups.png> assets/resource/swarm-effects.zip`. The [packer](../tools/art/pack_swarm_effects.py) reads a transparent 2×2 field sheet followed by a transparent 3×3 item and warning sheet in `Swarm::EffectArt` order.
- `assets/resource/swarm-world.zip` contains 226 Q80 subscene frames and their offsets and shoreline keys. The [scenery packer](../tools/art/pack_swarm_world.py) reads the Dragon exports under `scene-original-ids/smp`, `village-dragon/smp` and `biomes`. Run `python tools/art/pack_swarm_world.py <dragon-output> assets/resource/swarm-world.zip` only when refreshing the artwork. Builds, packaged games and WASM use the checked-in archive. SWARM combines its bamboo wall runs, landscape tiles, pond edges, props and weather masks with the regular chess biome kits. Door openings, interior floors and railings come from the subscene layout.
- `assets/biome-materials/` — Q80 ice and shoal textures for [worktree riverside builds](../tools/biome_kit/README.md). These inputs stay out of the runtime directories.
- `assets/resource/chess-*.zip`, `chess_ui/` — custom chess UI, stage strips, and icons
- `assets/resource/sky/paper-sky/0.webp`, `assets/resource/title/337.webp` — custom background/title artwork

Full and release bootstrap use [the sprite baker](../tools/art/bake_sprites.py) to add crop geometry to staged battle effects and 2× fighters, including fighter alpha and shadow data. The decoder allocates only the cropped surface. Waves, links, fallback ribbons and ground planes keep their full canvases. The original compressed WebP pixels and tracked ZIPs stay unchanged. The first build needs Pillow and NumPy. Later builds reuse archives in the asset cache under `baked-sprites/`, keyed by pack type, source ZIP, baker contents and the pack's calibration, coverage and trail settings.

## Equipment IDs

The [item table](../config/chess_items.yaml) assigns a stable 物品ID to each inventory entry. Its 圖示ID selects `assets/resource/item/<iconId>.webp`. The [equipment table](../config/chess_equipment.yaml) assigns rules by 物品ID. A named equipment override can inherit its inventory drawing. An entry without a base item needs its own name and 圖示ID. I060 金絲甲 and I061 南海鱷甲 share the Dragon paintings for 金絲背心 and 鱷皮護甲. The six restored Dragon items remain available in the library. Look up existing IDs before assigning new local equipment above I314.

| Previous I | Restored Dragon design | Current Reimagined equipment |
| --- | --- | --- |
| 038, 039, 041 | 周公劍, 白龍劍, 凝碧劍 | I300 越女劍, I301 柔雲劍, I302 七星劍 |
| 051, 054, 063 | 金龍鞭, 亮銀槍, 皮衣 | I303 金針囊, I304 射鵰弓, I305 貂裘 |
| 237–239 | Reserved | I306 聖火令, I307 碧海玉簫, I308 流雲護心甲 |
| 240–242 | Reserved | I309 木劍, I310 七弦琴, I311 五行輪 |
| 243–245 | Reserved | I312 靈蛇杖, I313 空手套, I314 天龍法袍 |

The role and equipment ID migrations change the rules fingerprint. Use the corresponding game build and data to verify earlier replays and checkpoints. Skill art can change independently of the rules.

To add 內功, define a named move and its W painting, then assign its M number to a tier and supply effects in [chess_neigong.yaml](../config/chess_neigong.yaml). A manual is optional. The catalogue compares up to 20 skills per page. Reward selection shows up to ten with prices and the lineup strip. Larger sets divide evenly across pages after filtering, so 21 catalogue entries split into 11 and 10. This leaves the configured offer size and eligibility rules unchanged.

## Externalized Runtime Assets (`assets/external-runtime-assets.json`)
Bootstrap reads the [art catalog](art-catalog.csv) and stages only the legacy portraits or fighters requested by the full roster. The sole external portrait is H913, from v3 head 106. H106 now belongs to 王元霸. All fighters and item icons come from Git. The verified v3 archive retains every original. For an archived design, check its source and [former owners](../docs/legacy-fighter-review.md) before assigning a role. Refresh the stage after changing either table.

Audio, SoundFont, TrueType fonts and legacy sprites live in the [runtime-assets-v2 release](https://github.com/fyt000/kys-reimagined/releases/tag/runtime-assets-v2). [Leigu Mountain](../config/chess_submaps.yaml) and [battle layouts and terrain](../tools/README.md#battle-maps) live in this checkout. The other seven hubs are generated by the [hub catalog](../src/ChessSubSceneCatalog.cpp). All eight use the tracked biome kits.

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

A refresh removes obsolete previously staged assets from the chosen content directory. It preserves unrelated files and player data. Release validation rejects unrecognized files. Use a dedicated `-ContentDir` for experiments. The local CLI reads top-level `config/` for the standard development stage in a Git checkout.

### Choosing a profile

Full setup downloads missing archives and verifies cached copies locally. Headless setup uses only tracked files and works offline. Switching profiles removes obsolete managed files from the stage.

```powershell
# Headless CLI / CI / MCP only (no external packages)
.\bootstrap.ps1 -Profile headless

# Full local development (stages build/content/game and safely syncs work/game-dev
# while preserving local save/*.json, save/setting.json, and config/release.ini)
.\bootstrap.ps1 -Profile full

# Use native 1× walking frames. Omit -WalkDensity to restore the 2× default.
.\bootstrap.ps1 -Profile full -WalkDensity 1

# Stage for packaging without syncing work/game-dev
.\bootstrap.ps1 -Profile release

# Offline build from cached or local archives
.\bootstrap.ps1 -Profile full -Offline
.\bootstrap.ps1 -Profile full -LocalArchiveDir C:\path\to\release-assets
```

After full setup, Windows game builds refresh tracked assets offline. Rerun bootstrap for external package changes or before packaging. Inspect `build/content/game/.bootstrap-stamp.json` for the profile, walk density and managed files. Use a fresh `-ContentDir` and pass it as `-GameDir` to packaging when a pristine tree is needed. Keep local releases and player files out of staged content.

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

For art edits, download the original [fighter](https://github.com/fyt000/kys-reimagined/releases/tag/fighter-sources-v1), [battle VFX](https://github.com/fyt000/kys-reimagined/releases/tag/battle-vfx-sources-v1), [biome](https://github.com/fyt000/kys-reimagined/releases/tag/biome-sources-v1) or [UI](https://github.com/fyt000/kys-reimagined/releases/tag/ui-sources-v1) artwork from GitHub Releases. The [UI sources v2 archive](https://github.com/fyt000/kys-reimagined/releases/download/ui-sources-v1/kys-ui-sources-v2.zip) updates `chess-talents/` with the five 1024×1024 wuxia talent masters and runtime manifest.

The [battle VFX v2 sources](https://github.com/fyt000/kys-reimagined/releases/download/battle-vfx-sources-v1/kys-battle-vfx-sources-v2.zip) include the painted masters and procedural tools for directional strikes, rings, chains and 2× contacts. See the [VFX packing guide](../tools/README.md#common-tasks) for selective updates. The matching [December 19 runtime archive](https://github.com/fyt000/kys-reimagined/releases/download/runtime-assets-v2/kys-battle-vfx-20261219.zip) mirrors the tracked `resource/battle_vfx/` files. Keep the individual ZIPs intact. Separate melee hits require a build with `meleeImpact` support.

The v2 fighter archive contains the December 15 baseline for 219 fighters and 220 portrait masters. The [December 19 editing supplement](https://github.com/fyt000/kys-reimagined/releases/download/fighter-sources-v1/kys-hd-fighter-edits-20261219.zip) adds the revised full-frame PNGs for heads 57, 69, 97, 145, 161, 603, 605 and 690, plus five updated portraits. Each archive has its own manifest. Check the runtime hash against the current checkout before editing. The archived four-facing packs predate `mirror-x`. For those conversions compare the retained WebPs and preserve the sparse IDs when exporting. Run these commands in an authoring directory outside the checkout.

```powershell
$archives = @{
    'kys-hd-fighter-sources-v2.zip' = '568d00a290a85875d24d6605347c18a4acec176a48fe6f3d12e3c28aacc5eea2'
    'kys-hd-fighter-edits-20261219.zip' = '987a5aba6c52ee5662a1e1ef44eb2a064f2e7b8c07ac7a0651b619f0838180a2'
}
foreach ($zip in $archives.Keys) {
    gh release download fighter-sources-v1 --repo fyt000/kys-reimagined --pattern $zip
    if ($LASTEXITCODE -ne 0) { throw "Download failed for $zip" }
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $archives[$zip]) { throw "Unexpected checksum for $zip" }
    Expand-Archive -LiteralPath $zip -DestinationPath .
}
```

## Origin & License Notices
The repository uses `fyt000/kys-reimagined` as `origin`. This standalone checkout only needs `origin`. No upstream remote is configured. Applicable third-party and upstream license notices are preserved in `licenses/` and the repository root `LICENSE`.

Windows and web packages include `LICENSES.txt` beside the HTML guide. Android packages include it under `assets/`. Packaging combines the code license, [upstream terms](../licenses/Upstream.txt), bundled notices and the target vcpkg installation’s copyright files.

### Rebuilding audio and fonts

The [v4 audio archive](https://github.com/fyt000/kys-reimagined/releases/download/runtime-assets-v2/kys-runtime-audio-v4.zip) contains only the MIDI files in the [preparation](../src/ChessMusic.inc) and [battle](../src/BattleMusic.inc) playlists. The packer uses those same files to select the FluidR3 samples for `music/mid.sf2`. Keep title and map music IDs in these lists. When playlist membership changes, rebuild the audio archive from the original v1 inputs, publish a new version, update [the manifest](external-runtime-assets.json) and refresh bootstrap.

Use the locked test environment. If the v1 inputs are missing from your cache, download the [original audio](https://github.com/fyt000/kys-reimagined/releases/download/runtime-assets-v2/kys-runtime-audio-v1.zip) and [original fonts](https://github.com/fyt000/kys-reimagined/releases/download/runtime-assets-v2/kys-runtime-fonts-v1.zip) into the input directory below. Download [CascadiaCode-2407.24.zip](https://github.com/microsoft/cascadia-code/releases/tag/v2407.24) and extract `usr/share/sounds/sf2/FluidR3_GM.sf2` from [Debian fluid-soundfont-gm 3.1-5.3](https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont-gm_3.1-5.3_all.deb) (deb SHA-256 `6f531493ac4e4d9772fd96b2488ea1790af81c196135fbdd25997da0781fc60e`). [pack-runtime](../tools/art/pack_runtime.py) checks the source archive, bank and both v1 inputs by SHA-256. Use a new output directory.

```powershell
python -m tools pack-runtime "$env:LOCALAPPDATA/kys-reimagined/asset-cache/runtime-assets-v2" tmp/CascadiaCode-2407.24.zip tmp/usr/share/sounds/sf2/FluidR3_GM.sf2 build/runtime-assets-final
```

The static Regular font is unchanged (SHA-256 `06520d032ec274fa5040b22c6f4a1d829081b24ba40b2da56dae89bf10c7b481`). The web subset is named KYS Mono. FluidR3 retains stereo and original rates. The bank extends violin, harp and muted guitar ranges and maps the Power kit's key 26 to its slap. Rebuild and review mappings whenever MIDI changes. Compare hashes with the manifest before publishing new archives. Cached v1 packages cannot satisfy the new manifest.

### Distribution inventory

This inventory uses the vcpkg SPDX metadata, Windows DLL imports, Android build manifests and WASM build inputs. Recheck the actual package for each release. Unless marked otherwise, libraries are DLLs on Windows and static on Android and WASM. The notice bundle includes installed build and test dependencies too. “Included” describes notice coverage only.

| Component | License | Platform and form | Obligation and status |
|---|---|---|---|
| SDL, Image, TTF, Mixer | Zlib plus SDL bundled Apache-2.0, BSD-3-Clause and MIT, Image also MIT | All, Android SDL Java packaged as bytecode | Notices included. Mixer plays sound effects and mixes synthesized music into the output |
| TinySoundFont | MIT | Native game and standalone WASM music worker | [Pinned vcpkg port](../ports/tinysoundfont/portfile.cmake) with a [patch](../ports/tinysoundfont/kys-synthesis.patch) for effects sends, channel vibrato and velocity filters. [Notice](../licenses/TinySoundFont.txt) included |
| stb_vorbis | MIT option | WASM worker decodes SF3 samples, also used by Mixer | [Notice](../licenses/stb_vorbis.txt) included |
| Xiph libvorbis and libogg, pybind11 | BSD-3-Clause | [Host-only SoundFont tool](../tools/soundfont/CMakeLists.txt) | No game or worker linkage. Retain notices if redistributing build tools |
| FluidSynth, libsndfile, mpg123, LAME, dr_mp3 | Absent from current audio path | None | The Python packer no longer uses soundfile. Exclude obsolete DLLs from reused staging directories |
| FreeType, PlutoSVG, PlutoVG | FTL OR GPL-2.0-or-later (use FTL), MIT for Pluto | FreeType all, Pluto WASM static | Notices included. Retain FreeType attribution |
| PNG, WebP incl. SharpYUV | libpng-2.0, BSD-3-Clause | All | Notices included |
| libzip, zlib, bzip2, Brotli | BSD-3-Clause, Zlib, bzip2-1.0.6, MIT respectively | All | Notices included |
| OpenSSL | Apache-2.0 | Android static link inputs | License included, check upstream NOTICE |
| Boost incl. Cobalt, yaml-cpp | BSL-1.0, MIT | All, Boost also headers | Notices included |
| Glaze, PicoSHA2, unordered-dense, GCEM | MIT, GCEM Apache-2.0 | All headers | Notices included |
| UTF8-CPP, Tessil HAT-trie, GLM | BSL-1.0, MIT, MIT | Headers, GLM only in graphics | Notices collected from vcpkg |
| CLI11 | BSD-3-Clause | Native CLI headers | Notice collected from vcpkg |
| Jinja2, MarkupSafe | BSD-3-Clause | Promo page generator only | No runtime linkage |
| Catch2, vcpkg CMake helpers, Mido | BSL-1.0, MIT, MIT | Windows tests, build and authoring only | No runtime linkage |
| Cocos2d-x particle port | MIT | All source | Cocos notice included |
| Cascadia Mono, LXGW ZhenKai, FluidR3 GM, OpenCC tables | OFL-1.1, OFL-1.1, MIT, Apache-2.0 | All assets | Notices included. [FluidR3 provenance](../licenses/FluidR3-MIT.txt) covers contributor recordings and public-domain material collectively. LXGW and OpenCC upstream revisions need confirmation |

Before distribution review [upstream restrictions](../licenses/Upstream.txt), including the profit restriction. Review toolchain runtimes and Android Java dependencies separately. MIDI rights remain unresolved, including copyright records in `60.mid`, `62.mid` and `79.mid` and the archived-only `28.mid`. Legacy artwork, maps, sound effects and characters also need clearance.

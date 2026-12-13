---
name: map-asset-pipeline
description: Generate, process, package, and verify modular 2x HiDPI map and biome kit assets for KYS Chess battlefields, subscenes, and procedural maps. Use when adding or updating terrain tiles, autotiled walls, props, biome packs, or map visual styling.
---

# Map asset generation & packaging

Use this skill in the assigned KYS Reimagined checkout. Source paths and commands are relative to that checkout. Follow `AGENTS.md` for builds, tests, WebP Q80 encoding, and keeping temporary files in `tmp/`.

## File structure

- `../asset-sources/biome-kits/<biome>/` — Untracked raw generated master sheets (seamless ground textures, flat wall/fence elevations, and magenta-backed prop sheets). Keep outside the git repo.
- `tools/biome_kit_manifest.json` — Declarative pack registry mapping each `kit-*.zip` to its source paths, output path, HiDPI scale (`2`), and WebP quality (`80`).
- `python -m tools pack-biome` — Deterministic asset packer: synthesizes 4×4 periodic grounds, C0-continuous soil transition overlays, 3D 4-bit autotiled walls/fences/balustrades, chroma-keyed props, logical 1× `index.txt`, and `kit_schema.txt`.
- `assets/resource/kit-*.zip` — Tracked 2× HiDPI WebP Q80 archives. Bootstrap stages the selected worktree’s content for native and WASM builds.
- `src/BiomeKit.{h,cpp}` — Sprite ID contracts, schema tag validation, and deterministic map-to-kit resolution shared by Classic 2D, Paper 2.5D, and battle simulation occupancy.
- `src/BattleAtmosphere.{h,cpp}` & `src/BattleAtmosphereRenderer.{h,cpp}` — Procedural ground shadows, cloud modulation, sunbeams, and weather particles.
- `tmp/` — One-off contact sheets and full-scene preview renders for visual verification.

## Visual style & generation rules

- **Target look**: Semi-realistic high-definition painted wuxia—rich surface grain, weathered stone/wood/foliage detail, and strong value contrast. Avoid both flat cartoon outlines and noisy raw photography.
- **Consistent lighting**: Key sunlight from upper-left; give architectural surfaces clear sunlit-vs-cool-shaded face separation (~40% contrast) plus eave/baseboard occlusion so structures read as 3D volumes.
- **Source formats**:
  - *Grounds*: Seamless tileable top-down/isometric-friendly square material textures (pack as 4×4 periodic tiles to hide repetition).
  - *Walls, fences, balustrades*: Clean front-elevation strips (roof/cap, wall body, plinth) so the packer can extrude watertight 4-bit autotiles aligned to the isometric grid (`+tile_h` vertical alignment, zero corner cutoffs).
  - *Props & foliage*: Isolated on solid `#FF00FF` magenta backgrounds in 2×2 or 3×3 sheets; use tight chroma keying + edge despill on warm/yellow foliage to prevent pink halos.
  - *Multi-tile hero props*: Keep 2×2 furniture/landmarks uncut and anchor on the frontmost footprint cell (avoid vertical slicing seams); ensure every covered footprint cell is reflected in shared collision occupancy.
- **Material & silhouette contrast**: Pair warm structures/furniture against cooler floors (or vice versa) and vary ground materials and landmarks per biome so arenas are immediately distinguishable.

## Packaging workflow

1. Check the source paths in `tools/biome_kit_manifest.json`. If raw art is elsewhere, use the [local manifest procedure](../../../tools/biome_kit/README.md). Runtime builds already have the seven packs in Git.
2. Add or update the pack builder under `tools/biome_kit/packs/`, register it in `tools/biome_kit/cli.py` and update matching sprite IDs/resolver rules in `src/BiomeKit.{h,cpp}`.
3. If existing sprite IDs are reassigned or removed incompatibly, bump the `kit_schema.txt` tag in `tools/biome_kit/archive.py` and `kBiomeKitExpectedSchemaTag` in `src/BiomeKit.h`, and repack all affected packs.
4. Build packs:
   ```powershell
   python -m tools pack-biome                 # all packs
   python -m tools pack-biome --pack <name>   # single pack
   python -m tools pack-biome --pack kit-riverside --from-packs  # rebuild from tracked kits and materials
   ```
5. Review the changed ZIPs, then run `.\bootstrap.ps1 -Profile full`. For WASM, rebuild from this staged content to refresh `wasm/build/kys_manifest.js`.

## Verification checklist

- Render target scenes (and close-up crops of tight furniture/character alignments) into `tmp/` and visually inspect for wall seams, prop scale/facing, alpha halos, and occlusion before finalizing.
- Keep occupancy changes shared between rendering and simulation (`BattlefieldData` / `ChessGameContent` replay fingerprint) and cover new resolver or schema rules in `tests/BiomeKitUnitTests.cpp`.
- Verify Classic 2D and Paper 2.5D parity (wall footprints, prop scaling, periodic border extension) and run native + WASM manifest checks before committing.

# Biome kit builder

The game uses prebuilt, tracked `assets/resource/kit-*.zip` archives. The raw sheets are only needed for art changes. Run the builder from the current worktree root with Python 3.11 or newer.

```sh
python -m pip install -e .
python -m unittest discover -s tests -p "test_biome_kit*.py"
python -m tools pack-biome --pack kit-chess-hubs
```

Tests generate small synthetic sheets under `tmp/`. Actual builds use the masters
listed in `tools/biome_kit_manifest.json`, normally under `../asset-sources/biome-kits/`.
Omit `--pack` to build all seven packs. Use `--manifest PATH` to select a different
manifest. Relative paths inside it resolve from the repository root.

If a worktree has no adjacent authoring directory, copy the manifest to `tmp/biome-local.json`. Set only its `sources` entries to the absolute locations of your sheets, leave `layout` and `output_zip` relative to this worktree, and run `python -m tools pack-biome --manifest tmp/biome-local.json --pack kit-chess-hubs`. Keep machine paths out of the tracked manifest.

For `kit-riverside` layout and theme changes, the worktree build uses the tracked kits plus two Q80 material samples in `assets/biome-materials/`. Only the compiled ZIP ships. The packer samples the river and ford in map coordinates so the same four tiles cannot repeat across the crossing. Keep the outer five rows at each end uniform for Paper's ground extension.

```sh
python -m tools pack-biome --pack kit-riverside --from-packs
```

Review the resulting `assets/resource/kit-*.zip` diff and run `.\bootstrap.ps1 -Profile full` before launching or rebuilding WASM. Commit the intended ZIP and any recipe changes together.

## Changing a pack

- Edit its recipe in `packs/`. Each `build(spec)` returns a mapping from runtime
  sprite ID to a Pillow image or a list of equal-sized frames, paired with one
  anchor in physical pixels. Keep IDs aligned with `src/BiomeKit.h`.
- Share pixel operations in `sampling.py` and `props.py`, ground materials in
  `terrain.py` and `transitions.py`, and wall projection in `walls/`.
- Register a new recipe in `cli.BUILDERS` and the manifest. Give it a test
  that exercises its ID ranges and anchors using generated inputs.
- `archive.py` handles the 2× to logical anchor conversion, Q80 WebP encoding,
  index and schema. Each ZIP is staged under `tmp/` and replaced only when its
  bytes change. Keep outputs on the same filesystem as `tmp/` for atomic replacement.

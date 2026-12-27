---
name: kys-chess-hd-fighters
description: Restore KYS Chess fight sprites at 2×, recolor existing sheets with Nano Banana, or diagnose and correct animation drift in fightNNN packs.
---

# HD fight sprites

For a fresh checkout, see [the asset guide](../../../assets/README.md) for the optional lossless fighter source pack. It contains the accepted artwork and metadata. The generation scripts below belong to the separate local authoring workspace. Copy reviewed Q80 archives to `assets/resource/fight/`, then run `./bootstrap.ps1 -Profile full`. Native portrait sources live in `assets/avatar-masters/` and their runtime exports in `assets/resource/head/`.

Resolve `角色ID` to `戰鬥圖ID` for the tracked `fightNNN.zip` and to `頭像ID` for portraits in `config/chess_roles.yaml`. Check the current pool and run `python -m tools art find R111` with the actual role ID. The [art catalog](../../../assets/art-catalog.csv) maps game numbers to the original folders. Inspect or check out by the current game number and use the printed SVN path. An older folder with the same number may belong to a different character. Start from lossless layers for active frames. Preserve original bytes for unchanged or inactive frames.

The legacy authoring workspace usually has a directory named `hd-chess-pool/`. It is external and optional. Use its scripts below only when available. Inspect their output paths before running them, since they may still target a historical checkout. Keep separate working copies of the sheets and layers per agent.

## Restore or revise

- **First restoration.** Read `fightframe.txt` and the per-frame pivots in `index.txt` or `index.ka`. Map distinct body poses in `poses.txt` and run `prepare.py`. Reuse the same painting for held frames, even as effects change. Derive timing per move and facing. 喬峰’s three poses are specific to his move.
- **Generate.** Use Gemini Helium (`gemini-helium`) in Antigravity. Select Low only if the provider lists it for Helium. Otherwise omit the effort setting. Give Nano Banana up to three actual image inputs in order. Use the distinct-pose sheet for exact layout, `full.png` for motion and `portrait.png` for likeness. Request a transparent 3:4 PNG, exact rows and columns, elevated isometric camera, consistent painted wuxia style and separated figures without effects. Save each result as `<stem>-out.png`.
- **Revisions.** Feed the accepted HD sheet back as image 1. Request one precise change and lock the rest. For example, “Recolor only pink fabric to apricot. Preserve every face, fold, outline, pose, position and transparent pixel.” Use an already recolored sheet as palette reference. For a retouch, specify rows and columns and import only those cells. Keep distinct stems for trials. See `original-edits.json`.

## Pack and check

1. Run `python -X utf8 pack.py --rebuild 593` with the intended fight IDs. Check alpha, cell separation and clipping. Keep body and effects separate until compositing. Encode WebP Q80 at twice the canvas dimensions with root marker `sprites@2x`. Keep pivots in game units and preserve frame numbers and counts.
2. Run `python -X utf8 motion_check.py --play 593` and inspect the candidate `play-*.webp` alongside the original. Check all four facings, feet, held poses, turns and effect alignment. Compare mirrored motion before correcting a pivot. Keep intentional jumps and lunges.
3. Review generated packs and verify IDs and hashes before copying just the approved archives into the active worktree. Use `python -m tools audit-fighters --game-dir assets` for a tracked roster audit. For legacy substitute candidates refresh the full stage, run `python -m tools audit-fighters` and inspect the result at 1× and 2× in the game.

Keep the lossless fighter source archive outside Git. Commit the approved runtime packs under `assets/resource/fight/`.

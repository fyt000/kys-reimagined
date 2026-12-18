---
name: kys-chess-studio
description: Record KYS Reimagined gameplay, edit trailers or short clips, rebuild the 金群自走棋 0.2.23 film, and review covers, subtitles, music or replay footage. Use for native capture, offline duel comparisons, promo editing and media verification.
---

# KYS gameplay films

Read the [studio guide](../../../tools/studio/README.md) for commands and [examples](../../../tools/studio/examples/) for the take and cut formats. Work from the assigned checkout with PowerShell 7 and the optional studio dependencies.

## Choose the material

- For a new film, use matching staged content, CLI and `kys_capture`. Rehearse with `studio demo`, then capture the requested current checkpoints. Use a private temporary directory for any replay prefixes. Keep source saves unchanged.
- For an existing edit, verify the external archive with `studio sources`. The 0.2.23 [timeline](../../../tools/studio/projects/promo_0223/timeline.py) edits historical RGB footage independently of current rules. If a save fails audit, report the incompatible build and use verified footage or the corresponding historical renderer. Preserve replay checks.
- Keep lossless takes and their JSON together outside Git. Retain approved exports and checksums. Commit reusable tools, shot recipes and creative decisions. Avoid personal paths and private logs in recipes.

## Direct the shots

- Default to understated Simplified Chinese for this series. Show a choice and its consequence before describing it. Credit the 《金庸群侠传》 MOD and the open-source kys-cpp project. Keep claims specific to the build shown.
- Give the classic isometric camera most of the running time. Use only a few brief paper-view shots. Show purchases and drags from pickup through release, let synergy thresholds and equipment changes register, and distinguish campaign challenges from offline duels.
- Check eyelines, feet and cast shadows at full size. At the go table, put the guest across the board facing 苏星河. For the original opening and cover, keep the shared arrival correction consistent.

## Verify the cut

Review a contact sheet, then inspect fast cuts, the first and last frames, text legibility, pointer alignment and audio sync. Compare battle digests across angles of the same completed duel. Verify both picture and sound with `studio verify --require-audio` on each sound delivery. Run [the studio fixtures](../../../tests/test_studio.py) after tool changes and follow the repository test guide for native changes.

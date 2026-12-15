# Chess polish decisions

The numbers match the [playtest checklist](chess-playtest.md). This note covers the questions that needed an investigation or a design choice.

## 1 · What prepares a scene?

The old title gate requested four interface archives, the full biome packs for hub 53 and the title music. Loading a save could then prepare 53 again before the actual destination. Decoding sprites, building shadow metadata, staging textures and uploading atlas pages took time even when most of a sheet was offscreen.

- The first title frame now appears before that work. The menu accepts input while the control icons warm up. WASM music loads independently. The roadmap, status and synergy views request their own art.
- Hub entry queues the destination's referenced sprites. It skips resident frames and only shows a loading panel if the queue still needs work after a budgeted pass. Required assets support retry. The archive still travels as a whole when a sprite inside it is needed.
- The pre-battle overview is visible while portraits, gear, manuals, fighter poses, effects, glyphs, terrain and music are prepared. Opening a detail view holds a pending request to continue.

[The frame scheduler](../src/ScenePreloader.cpp) allows **12 ms native or 11 ms WASM** when idle and **5 ms** with pointer motion. It reserves 2 ms before starting another step, yields after the current step on a discrete input and prioritizes atlas flushing at 2 MiB staged. Native decoding uses 2–6 workers. WASM yields on pending downloads. These are soft limits. One decode, archive read or GPU upload can run long. Configuration parsing and restoring a save still include synchronous work. No end-to-end browser time is inferred from these budgets.

## 2, 4, 5, 17, 18 · Reading a fight

- **Melee** now runs for 14 presentation frames, up from 10. At double speed that gives nine visible ticks instead of seven. One fading pose trails by two frames, with at most one extra sprite draw on six ticks. It uses fixed storage, adds no lighting pass and preserves hit timing. Direction falls back from movement to the target vector and then facing. The landed strike stays anchored through the fade.
- **Feet** use a clamped span of solid pixels near the bottom of each decoded pose. Both camera modes adjust the existing contact shadow and reduce it during jumps. The long cast shadow stays directional. This works across uneven stances without regenerating fighter packs. A cloak touching the ground or a horse can still skew the estimate.
- **Walls** keep their original depth. A wall or cliff drawn in front starts fading past 30% coverage of a visible living fighter's torso. It remains at least 54% opaque. Classic uses a small cached alpha mask, Paper estimates coverage from projected faces. Curved corners, several overlapping walls and faces crossing the near plane are the hard cases. Low fences, props, fog-hidden enemies and bodies do not trigger the fade.
- **Motion** uses a projectile's last incoming segment for a lethal kick and a radial direction for waves. Redirected hits and hits without usable travel retain the old fallback. Walking and movement dashes follow displacement visually. Attack aim and forced knockback retain combat facing.

These costs come from draw paths and frame tests. GPU timings on a crowded board still need a device measurement.

## 10 · Music on the web

**Recommendation** — Keep the current instruments for now. The next replacement worth listening to is one small TimGM6mb bank through the existing synthesizer. The packaging tools now know how to repair its missing keys. No alternative soundfont is bundled.

**Current coverage** — All 35 MIDI files resolve in the staged 72,507,878-byte FluidR3-derived SF2. The scan covered 9,393 bank, program, note and velocity combinations including alternate bank interpretations. The 51 fallback bank/program requests resolve to General MIDI presets. No notes lack a sample after fallback and the existing repairs. The packer extends violin to cover keys 94 and 102, palm-muted guitar through 96 and harp through 112. Percussion key 26 in `90.mid` reuses the short slap on 28. Tracks 0, 7, 19, 23 and 53 required malformed MIDI data bytes to be clipped during analysis only. The source files are unchanged.

**Smaller bank** — [Debian’s TimGM6mb 1.3](https://packages.debian.org/sid/timgm6mb-soundfont) weighs 5,969,788 bytes. Its [license record](https://sources.debian.org/copyright/license/timgm6mb-soundfont/1.3-5/) lists GPL-2. The original missed harp keys 110 and 112 in `0.mid` and kit key 26 in `90.mid`. Extending the high harp zone and cloning percussion key 28 to 26 with the root moved from 40 to 38 covered all 35 tracks. The optimized result contains 60 presets, 97 instruments and 213 samples. It measures 3,073,030 bytes as SF2 or **1,231,866 bytes as Q4 SF3** before HTTP compression. [MuseScore also lists FluidR3Mono_GM.sf3](https://musescore.org/en/handbook/2/soundfonts-and-sfz-files) at 13.8 MB, larger than the current web bank set.

**What ships** — [The packer](../wasm/music_banks.py) now groups the title's samples into a single cacheable object. The template remains separate. The title goes from 17 sample requests to one, and from 873,698 to 829,506 bytes including its template. The 35-song set goes from 8,019,397 to 7,966,707 bytes. Median additional bytes after the title are nearly unchanged at 604,587. A cold song started without the title cache grows from a median 992,514 to 1,430,378 bytes because it can pull the larger shared object. These are compressed payload sizes measured by reconstructing the banks. MIDI, network latency and playback startup are separate.

**Web Audio** — It can play rendered tracks or schedule individual decoded samples. [Audio decoding](https://developer.mozilla.org/en-US/docs/Web/API/BaseAudioContext/decodeAudioData) takes encoded audio data. A MIDI translator would need to [schedule notes](https://developer.mozilla.org/en-US/docs/Web/API/AudioBufferSourceNode/start), handle tempo, controllers, sustain, drums and loops, and reproduce 7,348 pitch bends through [playback rate](https://developer.mozilla.org/en-US/docs/Web/API/AudioBufferSourceNode/playbackRate). Pre-rendering each song to compressed audio would simplify playback at the cost of storing every full track. A single small SF3 preserves the current MIDI handling and could remove most splitting code if the instruments pass a listening comparison.

## 11 · What damage terms mean

The simulation, config keys and balance stay unchanged. The [glossary](../src/ChessGlossary.h), guide, log, inspector and effect descriptions use these distinctions.

| Player term | Meaning |
| --- | --- |
| 攻擊 | A character stat used with move power and target defence. A stat increase and a final damage multiplier can have different results. |
| 武功傷害 | Direct hits from both 普攻 and 絕招. A bonus to this covers both. |
| 打擊傷害 | The wider hit category, including 武功傷害, scripted sword projectiles and returned damage. This replaces the overlapping 物理傷害 and 攻擊傷害 labels. |
| 持續傷害 | Poison and bleeding ticks, including poison triggered early. A poisoned strike resolves the hit and poison separately. |
| 效果傷害 | Separately resolved effects such as repeated fire-zone pulses. Pure and execute damage have special rules within this channel. |

A rule about being directly hit can still have a narrower trigger. For example, poison and bleeding leave 劍意護身 intact. A pulse happening repeatedly does not by itself determine its channel.

## 12, 19 · What happened to SMAP and MMAP?

MMAP held the old overworld. SMAP provided classic local tiles and the main character's walking frames. The chess game now opens the active hub directly. The old overworld, 105 unused submaps and the external core-maps package are gone from the runtime. Optional historical map tools still accept a separately supplied SMAP archive. One retired preview archive lacked tile 772. That tile is unnecessary for the live BiomeKit renderer.

The [Leigu scene data](../config/chess_submaps.yaml) preserves hub ID 53, its original grids and six event locations. The other seven hubs keep IDs 1001–1007. Loading an obsolete location recovers via campaign progress, while a valid location retains its position and facing. The [walking pack](../assets/resource/chess-walk.zip) contains 28 shadow-free poses at double density. The renderer supplies the shadow. Winning a boss stage now updates the hub and spawn before rewards and autosave, even when 整備 remains open.

The first transition exposed a second problem. Loading stalled at 66% because the riverside packer only considered the battle layout. The ferry hub's bank on row 22 needs four additional animated tiles, IDs 4216–4219. The packer now includes all 24 frames. A native audit across 107 scene and theme combinations found every referenced sprite. All 120 hub river frames decoded with six distinct poses per tile.

A native test simulated the first boss victory with 整備 open. The background switched to the ferry hub, and a fresh process restored the autosave at (31, 33) with the same facing and shop. This check skipped combat.

## 6, 27, 30 · Where does scenery move?

The courtyard uses full windows on straight wall sections and blank corners. Chair orientation follows the backing wall. These are presentation changes. An occupancy comparison found no changes in 40,960 cells across ten authored battlefields.

Riverside water already uses animated overlays in the hub and in combat. Bronze braziers and stone basins now use the same phased six-frame animation path as other props. Their extra decoded frames total about 852 KiB when both are resident. Grass varies in larger patches with less pixel noise. The ferry clearing now has uninterrupted packed earth. Random isolated stepping stones are gone, authored paths remain, and the summit uses cut paving.

## 13, 23, 28 · Which art changed?

李文秀 uses role 614 and head 306. The rear-facing dismount and remount flipped her head or saddle side. Reference-based replacements cover archive frames 7, 14, 15 and their opposite-facing counterparts 49, 56, 57. The other 78 frames and pivots were preserved.

The remaining EFT numbers are effect identifiers. [Effect lookup](../src/BattleWugongVfx.cpp) resolves them to shared clips or dedicated martial-art packages. The old-looking guardian ward was a low-resolution shared clip. It now has 12 double-density frames at its original logical size. The 20-frame ground fire uses four painted phases, with transitions between them and transparent edges. It is authored top-down because each renderer projects it onto the ground.

## 14 · What changed in setup and tests?

Use the repository bootstrap and [build script](../.github/build-command.ps1). PowerShell staging no longer requires Python. Python commands use `uv run --frozen` with the relevant extras, which reuses a matching environment. Full discovery runs once. Removing repeat execution of 28 tests and merging overlapping integration cases saves four additional CLI launches.

Python takes a private executable and DLL snapshot under the checkout's temporary directory. The build script and snapshot or schema reads synchronize through a Windows file lock. Tests release the lock before running their copy. This costs one copy per Python process. Direct IDE builds bypass the script's lock. No overall build-time speedup has been assumed.

## 22, 24–26, 29 · Rules and trade-offs

- Expedition progress counts configured challenges. After the last first-win reward, 遠征大捷 shows the deployed lineup, equipped items, active synergies and learned 內功. Reopening shows the **current deployed lineup** so changes in 整備 are reflected. It adds no historical roster to saves. The button preserves access to replays, which do not grant the first-win reward again.
- The 93 playable YAML layouts plus 蘆灣雙渡 fit 11 allies and at least 12 enemies. Normal runs use one validated rotation independent of roster size. Standalone maps remain available by ID. Oversized custom CLI requests and restored selections still have capacity checks. Changes to map content can affect fingerprint-validated replays or saves.
- Expedition themes use the saved seed and challenge identity. Preview, reload and battle agree without advancing gameplay RNG. Repeats can legitimately choose the same theme.
- When one side has a single survivor, idle fighters on cooldown can take a short diagonal or sideways step. Melee gets up to 10 frames every 72 frames and stays within melee reach plus three-quarters of a tile. Ranged uses 56-frame cycles, holds on alternate cycles and stays within reach. That gives up to 10 frames of retreat every 112 frames. Each fighter has its own offset. Crowding corrections still run. 踏雪無痕 retains its separate escape dash against a target within 65% of reach when ready, plus its cast movement.

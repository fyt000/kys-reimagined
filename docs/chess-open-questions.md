# Chess polish decisions

The numbers match the [playtest checklist](chess-playtest.md). This note covers the questions that needed an investigation or a design choice.

## 1 · What prepares a scene?

The old title gate requested four interface archives, the full biome packs for hub 53 and the title music. Loading a save could then prepare 53 again before the actual destination. Decoding sprites, building shadow metadata, staging textures and uploading atlas pages took time even when most of a sheet was offscreen.

- The first title frame now appears before that work. The menu accepts input while the control icons warm up. WASM music loads independently. The roadmap, status and synergy views request their own art.
- [New Game](../src/TitleScene.cpp) starts courtyard preparation once for the difficulty and talent screens. Going back to difficulty keeps the task alive. Leaving New Game cancels it. Talent icons appear when uploaded, so drawing the menu never waits for a decode.
- Hub entry queues the destination's referenced sprites. It skips resident frames and only shows a loading panel if work remains. The archive still travels as a whole when a sprite inside it is needed.
- The pre-battle overview is visible while portraits, gear, manuals, fighter poses, effects, glyphs and terrain are prepared. Music can start independently. Opening a detail view holds a pending request to continue.

The [browser loader](../wasm/wasm-loader.js) allows two speculative fetches before map selection and yields to foreground requests. Once the encounter is confirmed, it can prefetch six files at a time alongside a foreground request. It keeps the same 8 MiB limit on retained prefetch data. The [overview](../src/ChessBattleOverview.cpp) queues the required attack and impact clips while fighter sheets are loading. One ordered queue publishes terrain and all four idle facings before opening formation. Later atlas uploads cannot move that milestone backwards. The simulation starts only after the final combat upload. With position swapping disabled, the overview waits for the final upload.

A failed speculative request can be fetched normally when needed. The browser gives a foreground fetch one extra attempt on a network error or HTTP 408, 502, 503 or 504. Optional loads may be skipped. A required failure stops the queue. Web players can reload the game and native players can exit. Both actions are explicit and discard unsaved changes. The [post-battle autosave policy](../src/ChessGameSession.cpp) remains unchanged.

In the local 1280×720 courtyard test, the 36 WAV files totaled about 410 KiB. Serial requests occupied the last 5.8–6.4 seconds of the original loads. With six prefetches, the final WAV arrived 4.1–4.2 seconds after preparation began, ahead of the remaining art. Full preparation took 6.81–7.06 seconds in seven runs. The original single runs took 18.04 seconds in Classic and 21.37 seconds in Paper. The difference includes artwork scheduling and depends on the server, cache and connection.

[The frame scheduler](../src/ScenePreloader.cpp) allows **12 ms native or 11 ms WASM** when idle and **5 ms** with pointer motion. It reserves 2 ms before starting another step, yields after the current step on a discrete input and prioritizes atlas flushing at 2 MiB staged. Cobalt coroutines submit up to 24 sprites across active queues, await results in order and publish complete animations. Each encounter owns its producer through inspection and formation. Screens wait for the appropriate atlas upload milestone.

[SpriteDecodeJob](../src/SpriteDecodeJob.cpp) posts native work to a 2–6 thread Asio pool and delivers results on the UI executor. The [browser pool](../wasm/sprite-loader.js) starts one worker on demand at the title screen. After a game action it can grow when every worker has at least four pending jobs. The cap is one for two or fewer reported processors, two for three to seven and four for eight or more. Workers share a single download of the self-contained script and each has its own WASM heap. SDL frame entry delivers completion notifications. If a worker fails, the game decodes its stranded jobs from retained sources and keeps healthy workers. Native and web builds share the [decoder](../src/TextureUpload.cpp) for pixels, crops, shadow measurements and white masks.

These are soft frame limits. The main thread still reads archives, uploads textures and processes configuration and saves. On-demand images outside the preloader can still decode during drawing.

### Browser battle preparation

Before the terrain refresh in `3228d7c0`, a local test compared `c76ce96b` with the single-worker changes now in `d758eca7` using headless Chromium 156.0.8078.4 at 1280×720 and the [no-zhijiang fixture](../tools/dev/generate_chess_ui_fixtures.py) with 10 allies, 5 enemies and position swapping disabled. Each run loaded a fresh page, continued the save, entered the courtyard battle and requested Start immediately. The timed interval began at confirmed battle prefetch and ended when that scope closed before combat. It excludes page startup and the worker download. Each build got a warm-up pair, then four alternating comparisons with a fresh HTTP cache followed by a second page in the same browser context. The OS file cache stayed warm.

| Build and HTTP cache | Preparation median (range) | Frame gaps sampled | Mean / p50 / p95 / p99 / max gap in ms |
| --- | --- | ---: | --- |
| `c76ce96b`, cold | 9.08 s (8.69–9.63) | 1,336 | 27.2 / 26.9 / 32.2 / 34.3 / 36.6 |
| Worker, cold | 6.67 s (6.48–7.42) | 1,489 | 18.2 / 17.9 / 21.1 / 24.9 / 29.9 |
| `c76ce96b`, warm | 9.04 s (8.77–9.39) | 1,330 | 27.1 / 26.7 / 32.3 / 34.8 / 37.8 |
| Worker, warm | 6.68 s (6.51–7.21) | 1,483 | 18.2 / 17.9 / 20.6 / 24.6 / 26.1 |

Gaps measure consecutive browser animation callbacks during preparation. They include rendering and scheduling time. The worker completed 2,680 decodes per page including menu and hub, with at most 24 outstanding. The worker script was 1,548,507 bytes before HTTP compression. These measurements compare the full loading changes on localhost. They do not predict the download cost on a remote connection.

The coroutine build ran the same pre-refresh fixture on a Ryzen 7 9800X3D with a warm HTTP cache and fresh pages. Chromium reported 2, 4 or 8 logical processors to select each pool size. After one warm-up per setting, six rounds covered all orderings. The game completed 2,680 sprite jobs per page and peaked at 24 outstanding for every setting. A separate cold-cache run fetched the decoder script once for four workers.

| Workers | Median preparation (range) | p95 / p99 frame gap |
| ---: | --- | --- |
| 1 | 6.62 s (6.52–7.09) | 21.4 / 26.0 ms |
| 2 | 4.63 s (4.48–5.05) | 23.2 / 26.1 ms |
| 4 | 3.66 s (3.64–4.04) | 23.9 / 26.9 ms |

## 2, 4, 5, 17, 18 · Reading a fight

- **Melee** now runs for 14 presentation frames, up from 10. At double speed that gives nine visible ticks instead of seven. One fading pose trails by two frames, with at most one extra sprite draw on six ticks. It uses fixed storage, adds no lighting pass and preserves hit timing. Direction falls back from movement to the target vector and then facing. The landed strike stays anchored through the fade.
- **Feet** use a clamped span of solid pixels near the bottom of each decoded pose. Both camera modes adjust the existing contact shadow and reduce it during jumps. The long cast shadow stays directional. This works across uneven stances without regenerating fighter packs. A cloak touching the ground or a horse can still skew the estimate.
- **Walls** keep their original depth. A wall or cliff drawn in front starts fading past 30% coverage of a visible living fighter's torso. It remains at least 54% opaque. Classic uses a small cached alpha mask, Paper estimates coverage from projected faces. Curved corners, several overlapping walls and faces crossing the near plane are the hard cases. Low fences, props, fog-hidden enemies and bodies do not trigger the fade.
- **Motion** uses a projectile's last incoming segment for a lethal kick and a radial direction for waves. Redirected hits and hits without usable travel retain the old fallback. Walking and movement dashes follow displacement visually. Attack aim and forced knockback retain combat facing.

### Frame costs in a crowded fight

A temporary native Release fixture ran a live 11-vs-8 courtyard battle with seed 777, stage 23, map 21, fog off, 1280×720 and SDL 3.4.22 D3D11 with VSync disabled. The fixture advanced playback on display ticks to compare identical combat states. Each build and camera got a warm-up and five alternating runs. Simulation frames 11–250 produced 440 presentations per run, including holds and up to 13 concurrent attacks. The frame and attack counts agreed for every presentation. Results compare the local pre-optimization build at `e7009d67` with the optimized code. Each entry is the median of five per-run statistics, in milliseconds.

| Work | Mean before → after | Median before → after | p95 before → after | p99 before → after |
| --- | --- | --- | --- | --- |
| Classic rendering | 0.661 → 0.591 | 0.624 → 0.556 | 0.991 → 0.908 | 1.191 → 1.036 |
| Paper rendering | 0.837 → 0.788 | 0.825 → 0.768 | 1.051 → 1.005 | 1.286 → 1.199 |
| Movement with physics, Classic | 0.044 → 0.037 | 0.043 → 0.036 | 0.056 → 0.049 | 0.098 → 0.056 |
| Movement with physics, Paper | 0.044 → 0.038 | 0.044 → 0.037 | 0.056 → 0.048 | 0.067 → 0.064 |

Rendering covers drawing through UI submission before Present. The worst observed render was 1.714 → 1.138 ms in Classic and 2.075 → 1.960 ms in Paper. Present medians stayed around 0.028 and 0.131 ms respectively. GPU completion and actual display pacing remain unmeasured. The combined simulation and drawing p99 for Paper varied from 1.414 to 1.428 ms. An isolated movement sample reached 0.196 ms. This fight alone cannot establish a universal frame rate.

Other backends used the same frame sequence. In D3D12, Classic took 0.585 → 0.510 ms in one pair. Paper slowed in the first pair (0.822 → 0.924 ms) and improved in all four repeats. Across all five pairs its median went from 0.829 to 0.777 ms. A single OpenGL pair showed a median of 0.727 → 0.663 ms in Classic and 0.927 → 0.918 ms in Paper, with Paper p95 rising from 1.159 to 1.214 ms. The single pairs are spot checks.

Classic reuses terrain lookups per frame, skips offscreen quads and waits for real lighting contributions before flushing batches. Average engine submissions fell from 249 to 230. Paper stayed around 172. It filters static scenery against the camera before processing it, keeps offscreen shadow casters, reuses wall projections and samples diffuse lighting once even when a channel overflows. Both views reject distant torso checks and offscreen strike meshes. Movement reuses steering storage, ordered unit references, collision indices and deterministic dash queries. Random selectors still run in their original order.

The optimized preload took 1.14–1.27 seconds with warmed files. The slowest loading step reached 12.14 ms. Private memory rose from about 296 MiB to 1,752–1,777 MiB at readiness and ended around 1,813–1,827 MiB in Classic and 2,164–2,187 MiB in Paper. These totals include the instrument bank and driver allocations.

### Browser frame costs

A separate local WASM run used an isolated stage 23 save, 11 allies against 7 opponents, seed 777, Chromium WebGL 1 via ANGLE D3D11 on an RTX 3080 and a 120 Hz display. The table pools presentations during simulation frames 11–190 at 1280×720, including holds. CPU time covers scene drawing through UI submission. Intervals measure the time between successive calls to present. GPU completion is outside these measurements.

| Camera | Runs | Presentations | Render median | Render p95 | Render p99 | Interval p99 | Longest interval |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Classic | 4 | 2,717 | 1.5 ms | 2.1 ms | 2.4 ms | 9.2 ms | 13.8 ms |
| Paper | 3 | 2,037 | 1.8 ms | 2.5 ms | 2.9 ms | 11.3 ms | 16.0 ms |

One 1920×1080 Paper run measured 2.0 ms median and 2.9 ms p99 CPU rendering. Main WASM heap capacity stayed at 256 MiB, excluding workers, JS and GPU storage. The longest observed preload step took 20.5 ms. Loading can still exceed the frame budget.

## 3, 9 · Reading the health and action bars

Yellow covers the protected portion at the full height of the HP bar. A small cyan pause symbol marks stun. The existing action progress pauses with the cooldown and resumes from the same point. Neither status adds a bar.

## 10 · Music in native and web builds

[TinySoundFont](../others/tsf.h) is the sole MIDI synthesizer. The instruments come from the same FluidR3-derived bank. [SDL_mixer](../src/Audio.cpp) handles sound effects and final output. The game requests stereo at 22,050 Hz. Using the reported device rate for the post-mix input would change tempo and pitch on devices that resample.

- Native code loads one bank on a background thread. The decoded samples occupy about 145 MB. The worker sleeps when the queue is full and waits for a new request while stopped. The application stops the worker before releasing SDL audio.
- Web builds fetch, check and assemble each song's compressed SF3 asynchronously. A [worker](../wasm/music-worker.js) decodes samples and renders audio. The previous song can play until its replacement is ready. Battle entry never waits for music. The page recycles four transferable buffers per worker and pumps at most 64 KiB every 40 ms. A live test caught a dropout on a static title screen when refills depended on drawing. The timer now runs independently of animation frames. Long main-thread stalls or browser throttling can still exhaust the queue.
- The game’s mix callback only consumes a preallocated single-producer, single-consumer queue and applies gain and transitions. The queue holds 16 blocks of 2,048 stereo frames. Its atomics are checked for lock-free operation. SDL, device scheduling and the producer are outside that guarantee.

The local TinySoundFont patch exposes chorus and reverb amounts from each instrument region. The [synth](../src/MusicSynth.cpp) combines them with MIDI controllers 93 and 91 respectively, renders each voice once and preserves its stereo pan. The [ambience processor](../src/MusicAmbience.h) uses modulated stereo delays and eight damped reverb lines with a nominal 1.75-second decay. Reflections carry over a loop and clear on a song change. All delay storage belongs to the producer.

Twenty scores use channel pressure and four use the modulation wheel (CC1). Each adds vibrato to its own channel at [half the usual depth](../src/MusicSynth.h), 25 cents × value / 128. The full setting produced a pronounced wobble on track 88's held horns. Each voice keeps the instrument's vibrato rate and follows controller changes during held notes. Reset All Controllers clears both contributions on that channel. GM reset, loops and song changes clear all channels.

The bank's left and right brass layers use note velocity to adjust cutoff and resonance. The loader resolves these two instrument mappings once and each voice applies its own values at note-on. Other zones that explicitly disable velocity filtering remain unchanged. Arbitrary SoundFont modulation routes and polyphonic key pressure are outside this implementation.

In a native sweep of all 35 scores through their loop points, a 92.88 ms block took 0.387 ms median and 1.492 ms p99 to synthesize dry, or 0.534 ms median and 1.801 ms p99 with ambience. Peak sample magnitude reached 0.847. In a separate measurement the unchanged queue mix took 0.0104 ms median and 0.0114 ms p99. The first bank load took 56 ms off the main thread. These component timings exclude device scheduling.

With vibrato and brass filtering enabled, native synthesis measured 0.528 ms median and 1.788 ms p99 per block in a separate run. The compiled web worker rendered all 35 compressed banks through one second beyond the loop point. Ten tracks matched the previous output sample for sample. Track 48 isolated the brass filter change because it uses neither vibrato controller. An earlier 33-second browser capture covered preparation, courtyard loading, combat and victory. After playback began, the longest exact silence was one sample at 44.1 kHz.

All 56,500 note starts in the 35 scores matched bank regions, including 13,023 percussion events. The [sequencer](../src/MidiSequence.cpp) preserves the 7,348 pitch bends and handles malformed data bytes in tracks 0, 7, 19, 23 and 53 without modifying the originals. Repeated sustained keys release older layers to limit voice exhaustion.

The [packer](../wasm/music_banks.py) uses a [host-only Xiph encoder](../tools/soundfont/CMakeLists.txt). The title needs one sample object plus its template, 829,411 compressed bytes. The 149 shared chunks and 35 templates total 7,965,627 bytes. Median sample and template transfer is 1,430,726 bytes cold or 605,027 additional bytes after the title. These figures exclude MIDI and network latency. The smaller TimGM6mb trial remains outside the build.

## 11 · What damage terms mean

The [damage system](../src/battle/BattleDamageSystem.cpp) uses typed filters, three modifier paths and a single pass for defensive interceptors. The formula, order of reductions, thresholds and configuration IDs remain intact. High-HP thresholds use wider arithmetic. The log announces an execution only when the final settlement actually kills the target. The [glossary](../src/ChessGlossary.h) translates the simulation categories and attack origins for the guide, log, inspector and effect descriptions.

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

Riverside water already uses animated overlays in the hub and in combat. Bronze braziers and stone basins now use the same phased six-frame animation path as other props. Their extra decoded frames total about 852 KiB when both are resident. Grass uses an 8×8 repeat with sunlit patches, cooler shadows and daisies. The ferry clearing now has uninterrupted packed earth. Random isolated stepping stones are gone, authored paths remain, and the summit uses cut paving.

In the stage 23 courtyard test, the SnowMountain theme gave window light a cool tint. Light rectangles on the carpet are additive window projections. The wall art also has a cool shaded face. Foreground grasses and flowers used to cover the ground projection. Both views and the hub now sample the existing shade field at the plant roots, without darkening the wall itself.

The [shadow renderer](../src/BattleAtmosphereRenderer.cpp) measures the actual blend result once per renderer. Matching color and alpha MAX equations let desktop OpenGL use the same non-stacking mask as D3D. A transparent white mask needs one tint pass before multiplying the ground. The WebGL 1 test with `EXT_blend_minmax` returned 178 for a 50% caster followed by a 25% caster, confirming the stronger shadow wins. With the extension hidden, source-over coverage returned 158. That fallback still multiplies the ground once, though overlaps can darken. SDL 3.4.22 software rendering rejects the required custom blends and keeps direct alpha, which can mix blue into red cloth.

## 13, 23, 28 · Which art changed?

李文秀 uses role 614 and head 306. The rear-facing dismount and remount flipped her head or saddle side. Reference-based replacements cover archive frames 7, 14, 15 and their opposite-facing counterparts 49, 56, 57. The other 78 frames and pivots were preserved.

The remaining EFT numbers are effect identifiers. [Effect lookup](../src/BattleWugongVfx.cpp) resolves them to shared clips or dedicated martial-art packages. The old-looking guardian ward was a low-resolution shared clip. It now has 12 double-density frames at its original logical size. The 20-frame ground fire uses four painted phases, with transitions between them and transparent edges. It is authored top-down because each renderer projects it onto the ground.

## 14 · What changed in setup and tests?

Use the repository bootstrap and [build script](../.github/build-command.ps1). PowerShell staging no longer requires Python. Python commands use `uv run --frozen` with the relevant extras, which reuses a matching environment. Full discovery runs once. Removing repeat execution of 28 tests and merging overlapping integration cases saves four additional CLI launches.

Python takes a private executable and DLL snapshot under the checkout's temporary directory. The build script and snapshot or schema reads synchronize through a Windows file lock. Tests release the lock before running their copy. This costs one copy per Python process. Direct IDE builds bypass the script's lock. No overall build-time speedup has been assumed.

## 22, 24–26, 29 · Rules and trade-offs

- Expedition progress counts configured challenges. After the last first-win reward, 遠征大捷 shows the deployed lineup, equipped items, active synergies and all 19 possible 內功 on a single screen. The bench stays out of the keepsake. Reopening shows the **current deployed lineup** so changes in 整備 are reflected. It adds no historical roster to saves. The button preserves access to replays, which do not grant the first-win reward again.
- During reward selection, 目前陣容 separates deployed and reserve fighters, active and inactive 羈絆, and learned manuals and equipment. The combo table shows deployed contributors and right-aligned counts. Column headings stay visible while scrolling.
- The 93 playable YAML layouts plus 蘆灣雙渡 fit 11 allies and at least 12 enemies. Normal runs use one validated rotation independent of roster size. Standalone maps remain available by ID. Oversized custom CLI requests and restored selections still have capacity checks. Changes to map content can affect fingerprint-validated replays or saves.
- Expedition themes use the saved seed and challenge identity. Preview, reload and battle agree without advancing gameplay RNG. Repeats can legitimately choose the same theme.
- When one side has a single survivor, idle fighters on cooldown can take a short diagonal or sideways step. Melee gets up to 10 frames every 72 frames and stays within melee reach plus three-quarters of a tile. Ranged uses 56-frame cycles, holds on alternate cycles and stays within reach. That gives up to 10 frames of retreat every 112 frames. Each fighter has its own offset. Crowding corrections still run. 踏雪無痕 retains its separate escape dash against a target within 65% of reach when ready, plus its cast movement.

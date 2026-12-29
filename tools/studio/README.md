# KYS Studio

Use [the sample cut](examples/cut.yaml) to make a short gameplay clip from current saves. Use [the 0.2.23 project](projects/promo_0223/) to edit the original two-minute film without loading any saves. Both workflows use the same camera crop, shop framing, pointer, lettering, audio processing, encoder and review tools.

## Setup

Run from the checkout root in PowerShell 7. Install FFmpeg and ffprobe on PATH with libx264 and libx264rgb enabled. The [tools guide](../README.md#setup) covers Python and uv.

```powershell
uv sync --frozen --extra studio --extra test
.\.venv\Scripts\Activate.ps1
python -m tools studio --help
```

For Chinese titles and captions, the editor reads `NotoSerifSC-VF.ttf`, `NotoSansSC-VF.ttf` and `simkai.ttf` from the Windows Fonts directory. Set `KYS_STUDIO_FONTS` to another directory containing those files if needed. Capture, inspection, SRT export and review sheets need no title fonts. Desktop builds include the native capture host without requiring Python Studio packages or FFmpeg.

## Record a new take

Start with [staged game assets](../../assets/README.md#fresh-checkout-or-worktree). Build the CLI and [capture host](../../studio/StudioMain.cpp) from the same checkout. Normal desktop solution and CMake builds include both. Release packages omit the capture host. It starts the real SDL game renderer in a hidden window. It needs a working desktop video driver. Python passes a validated job and private copies of the saves into an isolated temporary working directory. FFmpeg receives BGRA pixels over a pipe. No raw video is staged on disk.

```powershell
pwsh -NoProfile -File .github/build-command.ps1
python -m tools studio demo
$local = 'output/studio/demo/local.json'
$opponent = 'output/studio/demo/opponent.json'
$shots = 'output/studio/shots'
python -m tools studio capture tools/studio/examples/hub.yaml --save $local --output "$shots/hub.mkv"
python -m tools studio capture tools/studio/examples/shop.yaml --save $local --output "$shots/shop.mkv"
python -m tools studio capture tools/studio/examples/battle.yaml --save $local --output "$shots/battle.mkv"
python -m tools studio capture tools/studio/examples/offline.yaml --save $local --opponent $opponent --output "$shots/offline.mkv"
python -m tools studio capture tools/studio/examples/paper.yaml --save $local --opponent $opponent --output "$shots/paper.mkv"
```

`demo` plays two seeded hard-mode starts through the JSONL CLI, buys two pieces per team and exports checkpoints. It also exports the three opening choices before any decision in `backbone.json`, `alliance.json` and `gambler.json`. For `lineup.json` it plays three Easy campaign fights and stops at equipment selection with a deployed team. It continues from there to the first boss reward for `neigong.json`. Substitute a private save or a checkpoint from a later decision to record a themed hub, challenge or final encounter. To reconstruct an earlier decision from a compatible replay, use the CLI's sequence number and choose a fresh output path.

```powershell
.\x64\Debug\kys_chess_cli.exe replay-prefix $local --sequence 1 --output output/studio/demo/first-purchase.json --data-root work/game-dev --config-root config
```

Use `--host`, `demo --cli` and `--data-root` to override the default Windows executables in `x64/Debug/` and staged `work/game-dev` directory. For cached CMake builds, point both executable options to the corresponding binaries under `build/windows-ninja-debug/src/`. Match the rules, assets and executable. The recorder audits the journal and compares the reconstructed state, randomness and snapshot hash. Offline takes use the game's hard-mode verifier on **both** saves and the same arena setup as the game. A rules mismatch stops the take. Keep verified historical footage or use the matching historical build when simulation changes invalidate a replay.

### Take scripts

All [examples](examples/) start at the first presentation of the requested scene. Frame numbers start at zero and advance at 60 Hz independently of encoding speed. Loading screens before the requested view are excluded.

| Field | Meaning |
| --- | --- |
| `scene`, `frames` | Choose `title`, `hub`, `shop`, `reward`, `formation`, `battle` or `offline` and the exact frame count. A short recording fails. For a [full duel](examples/duel.yaml), `until_end: true` instead requires combat to finish within the supplied frame limit. |
| `width` | 1280 by default. Also 1920, 2560 or 3840, always 16∶9. Use 2560 for a 1440p crop source. |
| `pose` | Hubs start at `spawn`. The `table` pose uses the guest seat and faces the board. |
| `view`, `hud` | Battles default to `classic` and `full`. Use `paper` for a short orbit. Choose `bars` for health bars alone or `none` for clean combat. Hubs accept `full` or `none`. Title, shop, reward and formation scenes need `full`. |
| `simplified`, `fog` | Both default to true. They set local presentation preferences. |
| `seed`, `map` | Offline requires a 32-bit unsigned seed. Formation previews and campaign battles use the prepared map or the first legal choice. Request a specific legal ID with `map`. |
| `camera` | Optional battle keys `[frame, world_x, world_y]`, starting at zero. For [paper shots](examples/paper.yaml) append distance, height and angle in degrees to every key. Interpolation is linear and the final key holds. Omit keys for the game camera. |
| `events` | Use `[frame, move, x, y]`, `down`, `up`, `wheel-up` and `wheel-down` in logical 1280×720 coordinates. A `click` presses on that frame and releases on the next. Use `[first, drag, x, y, last, to_x, to_y]` for a smooth drag. Start at frame 1 or later with one event per frame. [The shop example](examples/shop.yaml) benches a piece and buys a replacement. |

Use `[frame, key, Tab]` to press and release a key within one frame. Supported keys are `Tab`, `Shift+Tab`, `Return`, `Escape`, `Space`, `Up`, `Down`, `Left`, `Right`, `PageUp`, `PageDown`, `Home` and `End`.

Each new take writes a lossless RGB MKV and a JSON file of the same name. Keep them together. The JSON records the script, clip and input checksums, host hash, checkout HEAD, game version, scene details, formation and sound cues. HEAD identifies the checkout at recording time and can differ from the binary's source if the tree was dirty. A completed battle also records the simulation end frame and digest. Compare those across angles. Lighting and pixels may vary by driver. Existing takes are protected from accidental overwrites.

### Native UI regression checks

Run the batch once before editing and again after rebuilding the host. It reuses the six demo checkpoints, records each screen workflow and the shop drag, and writes comparison sheets in the new directory. The title workflow starts without a save and preloads icons before frame zero. It covers menu interaction and excludes cold-start timing.

```powershell
python -m tools studio demo
python -m tools studio regress --output output/studio/before
# Make the change and rebuild kys_studio.
python -m tools studio regress --reference output/studio/before --output output/studio/after
```

For individual scripts, omit `--save` for `title`. Use the demo local checkpoint for ordinary takes. For each `reward` scene, use the matching demo save. Both `conversion.yaml` and `keyboard.yaml` use `backbone.json`. For example, `alliance.yaml` takes `--save output/studio/demo/alliance.json`. After rebuilding `kys_studio`, repeat with a fresh output path. Use the same save, staged assets and renderer. The suggested sample counts show the checkpoints in each script about every five frames.

| Take | Frames | Samples | What to check |
| --- | ---: | ---: | --- |
| [Talents](examples/talents.yaml) | 96 | 20 | Choose Hard, browse all five talents by mouse and keyboard, then return through difficulty to the title. |
| [Settings](examples/ui.yaml) | 126 | 26 | Reset restores only blur and transparency. Edit again and select Original. Cancel restores all seven preferences. Nested dialogs return to the expanded inspector. |
| [Catalogue](examples/catalogue.yaml) | 156 | 32 | Favorites agree with member details and stay open when emptied. All 內功 effects are visible together. Visit a timing link and return from 效果 with the tier filter and selection intact. |
| [Inspector](examples/inspector.yaml) | 93 | 19 | Ability links, equipment tabs, health and synergy members return to the correct panel. |
| [Campaign](examples/progression.yaml) | 51 | 11 | Stage and legend previews update. Back restores the previous preparation page. |
| [Expedition](examples/expedition.yaml) | 51 | 11 | Inspect 喬峰, check 鐵掌 and 降龍十八掌, then open his stats without preparing a fight. Both Back controls restore the selected challenge and its first-win rewards. |
| [Save slots](examples/slots.yaml) | 41 | 9 | An empty load shows an error. Save omits the auto slot. Both menus can be cancelled. |
| [Keep the pool](examples/backbone.yaml) | 51 | 11 | Cancel, inspect a filtered role, then keep the original pool. The talent records that choice. |
| [Keyboard](examples/keyboard.yaml) | 41 | 9 | Tab reaches the header. Return cancels by default. Shift+Tab returns to the grid, then Escape reopens the prompt. |
| [Convert a piece](examples/conversion.yaml) | 26 | 6 | Use the same Backbone save. The talent names the filtered piece and shows its tier change. |
| [Defer a synergy](examples/alliance.yaml) | 46 | 10 | Inspect a synergy and defer it. Reopen the same selection from preparation and confirm it. |
| [Opening bans](examples/gambler.yaml) | 36 | 8 | Banned roles stay selected and disabled. Cancel and confirm skipping the remaining choices. |
| [Reward lineup](examples/lineup.yaml) | 66 | 14 | Inspect an ally under a paid offer. The footer opens details. Return to the same price, inspect the lineup, then claim the free 金刀. |
| [Internal skill](examples/neigong.yaml) | 43 | 9 | Compare three free offers and one paid offer at full width. Open the timing glossary and the lineup, return and buy 純陽無極功 for 4 gold. |
| [Formation](examples/formation.yaml) | 71 | 15 | A list swap and a map swap restore the original order. A drag across HUD buttons activates neither. |
| [Character](examples/character.yaml) | 91 | 19 | Inspect stats, abilities, equipment and synergies. Return from a nested list and reopen a second ally with keyboard focus restored. |
| [Battle log](examples/log.yaml) | 66 | 14 | Both unit filters, reset, follow, pause, reopen and resume work in a live battle. |

Reward reports include the accepted reward IDs in journal order. The lineup example ends with only `equipment:47` and all 20 gold. The internal skill example ends with `equipment:47` and `neigong:99`. The formation take waits for the battle assets before frame zero so loading speed does not change the recording. Its report includes the ordered swaps while a battle is prepared. The [shop drag](examples/shop.yaml) and [hub view](examples/hub.yaml) also work as reference takes.

```powershell
python -m tools studio capture tools/studio/examples/ui.yaml --save $local --output "$shots/ui-before.mkv"
python -m tools studio capture tools/studio/examples/ui.yaml --save $local --output "$shots/ui-after.mkv"
python -m tools studio compare "$shots/ui-before.mkv" "$shots/ui-after.mkv" --samples 26 --output "$shots/ui.png" --check
```

`--check` verifies both source checksums, matches inputs and game reports (including formation and sound cues), then compares **every** frame. It fails at the first pixel differing by more than two channel levels. The sheet is written even on a mismatch. Review intentional changes before replacing local references. Keep recordings and saves outside Git.

## Cut and review

```powershell
python -m tools studio cut tools/studio/examples/cut.yaml --takes $shots --profile preview --output output/studio/review.mp4
python -m tools studio sheet output/studio/review.mp4 --samples 6 --output output/studio/review.png
python -m tools studio compare "$shots/offline.mkv" "$shots/paper.mkv" --samples 4 --output output/studio/angles.png
python -m tools studio verify output/studio/review.mp4 --require-audio
```

A cut is an ordered YAML list. Each row names a `take` under `--takes`. Optional `first` and `frames` select a source range. `lens: [zoom, x, y]` crops around a logical screen point. A short `caption` creates a matching SRT entry and on-screen text. `--clean` leaves those subtitles off the picture. The editor reconstructs the pointer from input events and mixes attacks and impacts from the staged game's WAVs. Add a 48 kHz stereo or mono track with `--music` or omit sound with `--mute`.

| Profile | Delivery |
| --- | --- |
| `master` | 1920×1080 at 60 fps |
| `share` | 1280×720 at 60 fps |
| `preview` | 1152×648 at 30 fps |
| `vertical` | 1080×1920 at 60 fps with the full board over a blurred background |

The editor verifies source hashes, decodes the finished video and checks presentation timestamps, frame count, stream duration and any audio before replacing the MP4. Inspect the sheet and play key moments at full size. Check which way each actor faces, the contact shadows and last stride, drag targets, prices, caption readability and whether the action matches the words.

## Rebuild the 0.2.23 film

Set `KYS_STUDIO_MEDIA` to the **parent** of the external `promo-0.2.23` directory, or supply `--media-root`. Its [manifest](projects/promo_0223/media.json) pins the game revision, lossless source ranges, portraits, sound assets and correction data. Keep MKVs, WAVs, private saves, fonts, soundfonts, executable archives and exports outside Git. New edits default to `output/studio/promo-0.2.23`. Use another `--output` directory for variants.

```powershell
python -m tools studio inspect promo-0.2.23
python -m tools studio sources promo-0.2.23
python -m tools studio render promo-0.2.23 --preview --start 4 --duration 6
python -m tools studio cover promo-0.2.23
python -m tools studio subtitles promo-0.2.23
python -m tools studio render promo-0.2.23 --profile master
python -m tools studio render promo-0.2.23 --profile share
```

The [timeline](projects/promo_0223/timeline.py) uses 200 beats of 36 frames each at 100 BPM. The [picture edit](projects/promo_0223/film.py) addresses the 40 recordings by original frame, including handles for dissolves and ink transitions. The remaining two shots are the portrait montage and end card. The cover and opening share the turn in `media/arrival.npz`. The archived approved MP4s in `exports/` remain the delivery reference. New encodes can differ from those patched masters.

```powershell
python -m tools studio arrival promo-0.2.23
python -m tools studio score promo-0.2.23
python -m tools studio mix promo-0.2.23 --rebuild-effects
```

`arrival` regenerates the cropped pose and shadow file in the output directory. Compare it to the archived correction before changing any source. `score` writes fourteen MIDI parts. `mix` uses archived stems by default. The rebuild option draws on [selected sound cues](projects/promo_0223/tracks/sounds.json) and UI tracks. To resynthesize the original instruments, run `score` with `--soundfont "$env:KYS_STUDIO_MEDIA/promo-0.2.23/audio/mid.sf2"` and optionally `--fluidsynth <executable>`, then run `mix` with `--synthesize`. Pass the new full-length WAV to `render --audio`. The default render uses the archived mix.

For local changes run `python -m unittest discover -s tests -p 'test_studio.py'` with the studio extra and FFmpeg available. For changes to shared game code or builds also follow [Choosing tests](../README.md#choosing-tests).

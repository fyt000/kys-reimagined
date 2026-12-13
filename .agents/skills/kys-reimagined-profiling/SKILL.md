---
name: kys-reimagined-profiling
description: Profile, benchmark, and optimize KYS Chess simulation, rendering, asset preloading, memory usage, and SDL3 render backends (Direct3D 11, OpenGL, Direct3D 12, and WASM WebGL). Use when investigating performance bottlenecks, comparing optimizations, or validating frame budgets and RAM footprint.
---

# Chess performance profiling

Run from the assigned KYS Reimagined checkout. Use `headless` or `full` bootstrap for replay work and `full` for rendering. Follow the repository's `AGENTS.md` for builds, tests, and placing temporary files under `tmp/`.

The replay script calls `tools/dev/summarize_cpu_stacks.py`. When using a separately installed callback probe, check its anchors on scratch copies first. The current `BattleSceneHades::draw` passes `activeRuntimeSession()->runtime().movement.frame` to `BattleSceneHud::drawBattleClockPanel`. Record that expression immediately before the call inside the non-preview branch. An older probe looking for a local `const double fps` does not match this renderer.

## Measurement discipline

- **Measure real execution**: Benchmark the real scene loop, preloaded asset pipeline, and realistic maps/unit counts (full `kys` Release runtime or full `kys_chess_cli verify` replay). Use synthetic microbenchmarks only to isolate a confirmed hotspot, never as the sole acceptance proof.
- **Control the environment**: Run on an idle machine with no concurrent builds, tests, or captures. Separate cold vs. warm OS file-cache measurements, and always run a warm-up before timed samples.
- **Use unprofiled runs for timing**: Never report wall/frame timing collected while a sampling profiler or capture is attached.
- **Report distributions, not single numbers**: Record `avg`, `p50`, `p95`, `p99`, and `max` alongside sample counts and exact binary/config/input identity.
- **Track the full budget**:
  - **Frame loop**: separate CPU work from `Present` wait time, and record draw call counts (`Engine::getRenderTimes()`).
  - **Preloading**: measure total preload duration and `maxTick` against the per-frame budget in `src/ScenePreloader.cpp`.
  - **Memory**: track process `PrivateUsage` RAM before/after preloading and across steady-state frames.

## Live battle rendering benchmarks

When benchmarking battle rendering, drive a **live battle** through `BattleSceneHades` + `UiSession` (so flying projectiles, wugong/status VFX, dynamic combat lights, air tearing, ground slams, floating text, HUD, and live simulation all execute together) instead of relying only on static unit snapshots:

- **Run pre-battle loading first**: before timing combat frames, execute the full `ChessBattleOverview` `ScenePreloader::LoadQueue` (portraits, fighter sheets, `battle_vfx/*` groups + profiles, floating-text glyphs via `BattleSceneRenderCommon::queueFloatingTextGlyphs`, biome kit packs + `whiteMasks`, `PaperSky::PanoramaGroup`, and `Audio::preloadBattleAudio` for music, attack, and impact sounds). Record preload `totalMs` and `maxTickMs` separately so mid-battle lazy archive/audio loads are never mistaken for steady-state combat spikes.
- **Match `UiSdlDriver::present()`**: any custom `UiSession::Driver::present` hook must call `engine->renderMainTextureToWindow()`, `UIRenderer::getInstance()->execute()`, `engine->renderPresent()`, and `engine->setRenderMainTexture()` so HUD commands flush every frame instead of leaking into `UIRenderer`'s command buffer.
- **Verify active combat**: log `simF` and live projectile counts (`runtime.attacks.attacks.size()`) alongside `CPU ms` (`avg/p50/p95/p99/max`), `Present ms` (`p50/p95/p99/max`), draw calls, and per-frame allocations across `direct3d11`, `opengl`, and `direct3d12`.

## Rendering & multi-backend comparison

Debug links incrementally by default. For MSVC `/PROFILE`, run `.\.github\build-command.ps1 -Target kys -Profile`. Add `-Configuration Release` for an optimized build.

Compare rendering and texture/upload changes across SDL3 backends rather than assuming one driver represents all targets:

- **Windows backends**: test `direct3d11`, `opengl`, and `direct3d12` (selectable via `renderer=<driver>` in `work/game-dev/config/kysmod.ini`, applied in `Engine::init`). Launch Release builds per `AGENTS.md` (working directory `work`, argument `game-dev`).
- **WASM backend**: verify WebGL/GLES2 behavior in the browser build (`wasm/rebuild.ps1`).
- **Backend differences to watch**: driver staging buffers, texture upload pitch/repack costs, native `SDL_PIXELFORMAT_INDEX8` support vs. RGBA32 fallback, and VSync/frame-pacing behavior in `Present`.

## Per-frame memory discipline

- Prefer `std::pmr::monotonic_buffer_resource` (`frameMemory` in battle simulation and `BattleSceneHades`) or reused member buffers over per-frame heap allocations.
- Avoid `static` local vectors/buffers (shared state across instances, tests, and lifetimes).
- Let growing buffers use geometric capacity growth (`push_back` / `emplace_back` or doubling) instead of repeated `reserve(size + delta)` calls, which can degrade to quadratic reallocation.

## Headless replay profiling (Windows)

When a campaign replay is available to profile simulation, content loading, or battle CPU hotspots, run from the repository root in PowerShell 7 using `tools/Profile-ChessReplay.ps1` and `python -m tools cpu-stacks` (requires Visual Studio Diagnostics, Windows Performance Toolkit's `xperf.exe`, and Python).

```powershell
.\.github\build-command.ps1 -Configuration Release -Target kys_chess_cli
pwsh -NoProfile -File .\tools\Profile-ChessReplay.ps1 -Replay $replayPath
```

The script runs `kys_chess_cli.exe verify` with `--data-root build/content/game` and `--config-root config`, executes 1 warm-up + 7 unprofiled runs (each must exit 0 and end with `重播驗證成功`), then captures a separate CPU sampling run with `VSDiagnostics.exe` (`CpuUsageHigh.json`) and exports stacks via `xperf.exe`.

- Options: `-Runs <N>`, `-CliPath <exe>` (keep matching `.pdb` beside the executable), `-XperfPath <xperf.exe>`, `-OutputPrefix <fresh-prefix>` (capture/extract directories cannot be reused).
- Outputs under `output/profiles/` (gitignored): `*-benchmark.json`, `*.diagsession`, `*-stacks.md`, `*-stacks.json`, and `*-stacks.html`.
- To regenerate summaries from an exported HTML stack report (pass `--process` if the executable name is not `kys_chess_cli.exe`):

```powershell
python -m tools cpu-stacks $stackReportPath --process kys_chess_cli.exe
```

### Reading sampled stacks

- Inspect `*-stacks.md` or `*-stacks.json`: start with self costs, then follow inclusive paths and `*-stacks.html` caller/callee tables to map hotspots to source lines before changing code.
- Inclusive percentages overlap; allocator samples reflect CPU spent allocating/freeing, not allocation count or bytes. Optimized/inlined functions may appear under their caller.
- Sanity-check sample accounting: summed self samples should match process total, and self samples must not exceed inclusive samples.

## Comparing optimizations & verification

- **A/B discipline**: Preserve the baseline executable, matching `.pdb`, and runtime DLLs (e.g. under `tmp/`) before rebuilding. Warm up both binaries, then run baseline and candidate serially in alternating order with identical inputs, working directory, backend, and config. Compare medians, tail percentiles, variability, and pairs won.
- **Verify correctness after every optimization**: Run the full unit test suite (`kys_tests` + schema tests) and validate visual parity in the WASM build (see `.agents/skills/kys-chess-ui/SKILL.md`).
- **Re-benchmark after fixes**: If testing or visual inspection requires a correctness fix, re-run the benchmark on the final verified build before reporting gains.

---
name: kys-swarm
description: Build, simulate, playtest and separately package or deploy 群俠劫 (SWARM) for Windows and Cloudflare Pages.
---

# SWARM playtests

- Never drive the user's desktop, mouse or keyboard. Use isolated headless browser input for SWARM visuals or a hidden Studio capture when the scene is supported.
- From the checkout root in PowerShell 7, run `.\bootstrap.ps1 -Profile swarm`, then `.\.github\build-command.ps1 -Configuration Swarm`.
- For balance and CPU cost run `.\build\swarm\Release\kys_swarm_sim.exe --seed 124 --runs 8 --benchmark`. Compare identical seeds and policies. Report tick time separately from rendering.
- For web checks run `.\wasm\swarm.ps1` and test `build/swarm/web/swarm.html` over loopback with fresh browser storage. See [test commands](../../../tools/README.md#swarm-playtests). Keep player saves untouched.

## Separate SWARM releases

Use PowerShell 7 from the checkout root. Each command refreshes its own SWARM assets. Choose a fresh version for each release, using the same value on both platforms. Without `-Version`, each command uses its start timestamp.

```powershell
$version = Get-Date -Format 'yyyyMMdd-HHmmss'
.\.github\build-command.ps1 -PackageSwarm -Version $version
.\wasm\swarm.ps1 -Release -Version $version
```

- Run only the requested platform commands. Under `output/swarm/` each writes a folder and matching ZIP. Leave chess packaging, chess deployment projects and personal saves alone.
- For Windows, extract `kys-swarm-<version>-win-x64.zip` into a fresh directory. Verify `kys_swarm.exe`, runtime DLLs, licenses and `game/config/release.ini`. Smoke test the extracted data with the simulator's `--data-root` option. The package includes only default settings under `game/save/`.
- For web, serve `kys-swarm-<version>-web/` locally at `/` and test with isolated browser storage. Verify startup, a run and reload. Upload only the packaged site, never the compiler tree or the Windows ZIP.
- When publication is requested, check `wrangler whoami` and confirm the `kys-swarm` project's `production_branch` in Cloudflare. For the current production branch run `wrangler pages deploy "output/swarm/kys-swarm-$version-web" --project-name kys-swarm --branch main --commit-message "SWARM $version"`. Verify [the live game](https://kys-swarm.pages.dev/), `swarm.js`, `swarm.wasm.gz` and `kys/game/config/release.ini` against this package.

---
name: kys-swarm
description: Build, simulate, profile and playtest 群俠劫 (SWARM) in KYS Reimagined without controlling the desktop.
---

# SWARM playtests

- Never drive the user's desktop, mouse or keyboard. Use isolated headless browser input for SWARM visuals or a hidden Studio capture when the scene is supported.
- From the checkout root in PowerShell 7, run `.\bootstrap.ps1 -Profile swarm`, then `.\.github\build-command.ps1 -Configuration Swarm`.
- For balance and CPU cost run `.\build\swarm\Release\kys_swarm_sim.exe --seed 124 --runs 8 --benchmark`. Compare identical seeds and policies. Report tick time separately from rendering.
- For web checks run `.\wasm\swarm.ps1` and test `build/swarm/web/swarm.html` over loopback with fresh browser storage. See [test commands](../../../tools/README.md#swarm-playtests). Keep release packaging and player saves untouched.

# UI verification

Verify the requested behavior on the 1280×720 logical canvas. The game scales this canvas to the physical window. Verify additional input methods or physical sizes when they are relevant to the reported issue.

## Choose the entry path

- For repeatable native checks, follow [Studio's UI regression steps](../../../../tools/studio/README.md#native-ui-regression-checks). Record a reference before editing, rebuild the capture host and use `studio compare --check` with the same isolated checkpoint, script, renderer and assets. Inspect changed frames and verify the resulting formation and decisions.

- For title, difficulty, or talent picker checks, start at the title screen and follow the normal flow. For a selection crash, verify that the original choice renders and confirming it reaches the next screen. For table overflow, use a long example and check that the last row is reachable, the footer stays usable, and switching entries resets or restores scrolling as intended.
- For preparation, deployment, or other states that are difficult to reach on demand, use a current-schema synthetic checkpoint in an isolated save store. For oversized tables that depend on configuration, use a fixture-specific copy of the relevant config.
- If browser testing is requested, build the current WASM game and use the browser controls. Exercise the relevant click, wheel, drag, keyboard, or touch path. Check that copy wraps clearly, controls remain usable, and overlays stay within their intended bounds.

## Preparation fixtures

1. After full bootstrap, build the current Debug CLI and WASM game. From the checkout root run `python -m tools ui-fixtures`. The generator uses `build/content/game/` with top-level `config/`.
2. Serve the checkout with `python -m http.server 8083 --bind 127.0.0.1` using an available port for this worktree. Open the relevant page under `/tmp/chess-ui-fixtures/`. The pages inject synthetic checkpoints into an isolated in-memory save store.
3. Choose Continue to enter preparation. Press Q to reopen it if collapsed.

Regenerate the fixtures after rule or checkpoint schema changes. When testing deployment capacity, cover no 智將, the partial threshold, active +1, and bonus loss with overflow. Check the denominator colors, tooltip targets, and floating controls.

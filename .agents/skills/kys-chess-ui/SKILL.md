---
name: kys-chess-ui
description: Design, implement, or verify KYS Chess screens or the companion promo page in this repository. Covers layout, presentation, input behavior, and UI regression testing.
---

# KYS Chess UI

Work from the assigned KYS Reimagined checkout. Follow `AGENTS.md` for builds and tests. Use full bootstrap for visual work. Edit `assets/resource/` and refresh staging with `./bootstrap.ps1 -Profile full` after changing tracked art. The [asset guide](../../../assets/README.md) covers portrait masters and runtime exports.

## Native game UI

- Keep the 1280×720 logical canvas. The presentation layer scales it and maps pointer coordinates. Use `UiRect`, `UiPoint`, and `UiSize` for layout and reuse `src/UiGeometry.h`. ImGui tooling is exempt.
- Reuse `src/ChessUiStyle.h` and established controls. Use preparation (整備) as the visual baseline. Write in-game copy in Traditional Chinese and describe the actual game rules.

## References by task

Open only the references needed for the requested work.

- [Screen design](references/screen-design.md) for changes to layout, copy, visual styles, or the design of interactions.
- [UI verification](references/verification.md) for testing a rendered screen. Start with the normal entry path and use a fixture when a needed state is difficult to reach or reproduce.
- [Coroutines and input ownership](references/coroutines.md) when changing or debugging how UI tasks start, await, or cancel, how screens mount or unmount, or how modal input, focus, or gestures are routed. A crash during screen use alone is insufficient evidence of a coroutine issue. For a talent table overflow fix or smoke test using the existing scroll control, use the verification reference.
- [Promo page](references/promo-page.md) for changes to the companion page or its screenshot assets.

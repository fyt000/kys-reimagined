# Native UI coroutines and input

- The caller owns a screen and waits on `co_await ui.run(view)`. Use `UiScreen<Result>` and `co_await complete(value)`. The framework mounts the view, manages input readiness, and cancels and joins its tasks before unmounting. Use `onOpen` for per-open initialization and `ui.run(view, work)` for work lasting for the screen's lifetime.
- Bind regular controls with `onClick`. A foreground action starts after input dispatch returns and holds the input gate through any nested dialog. Use `onDismiss` for Escape or Back and `onContextMenu` for right-click or the platform menu. Use `onBack` when both should perform the same action.
- Registered task factories keep their lambda closure alive while the task runs. Widget removal can destroy a captured object even while its action continues. Carry a stable ID or a value snapshot across an await when the underlying widget or data may be replaced.
- Use `onHover` for bounded previews and synchronous RAII for cancellation cleanup. The framework cancels when targets change, input ownership changes, or focus is lost. Use `PointerPhase::Cancel` to clean up custom gestures and `UiPressGesture` for custom piece controls. Keep widgets stable across layout passes so pressed targets survive until release.
- Use the shared focus, input, and scrolling controls. The widget tree owns focus and routing. Screens own selection, filters, and page state. Focus the receiving control when opening an overlay and restore the originating control when closing it.
- Prepare geometry in `layout()`, draw the widget itself in `draw()`, and let the framework draw children. Reserve `drawBackground()` and `drawTopmostOverlay()` for presentation roots. Select the background policy on the screen.
- Route SDL text and IME events through `TextInput`. Keep preedit separate from committed text and reuse `drawInputText()` for custom appearance. Test Enter, Escape, Backspace, and space during composition, and clear preedit when text input ends. Check the current SDL backend before assuming browser composition support.

Implementation entry points are `src/UiFlow.h`, `src/UiScreen.h`, and `src/Widget.h`.

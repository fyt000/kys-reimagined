# In-game replay and takeover

Open **載入進度** from the title screen or **讀取進度** during preparation. Choose **重播** beside a slot, or **開啟重播檔** to open a save JSON directly. The [save reader](../src/ChessSessionCheckpoint.cpp) accepts both a standalone checkpoint and a save slot containing one. Direct viewing leaves the slot list, active game and browser recovery alone. No changes to the save format are needed.

Verification runs first and can be cancelled. The [viewer](../src/ChessReplayScreen.cpp) opens paused at step 0. It shows what the player decided using the saved actions and the game rules. Mouse positions, incidental menu visits, elapsed thinking time and clicks are absent from the recording.

## Watch and study

| Control | Behavior |
| --- | --- |
| **播放** or Space | Play or pause. At the end, **重頭播** starts from the opening. The pace button cycles through 0.5×, 1×, 2×, 4× and 8×. Battle speed has its own control. |
| **上一步**, **下一步** or Left and Right | Pause at the previous or next settled decision. A whole battle counts as one decision. |
| **上一戰**, **下一戰** or Shift with Left and Right | Jump to the preparation boundary of an encounter. Separate attempts at the same fight have separate markers. |
| Timeline or **決策紀錄** | Drag to preview a step and release to seek, or click a history row. Home and End jump to the beginning and end. |
| **操作前** and **操作後** | Compare the two sides of the selected action. For action k, the slider shows k−1 before it and k afterward. |
| Click a card, unit or option | Pause and inspect it. **返回決策紀錄** or Escape closes the inspector. |
| **離開重播** | Return to the save list and leave the live run untouched. |

The viewer outlines an offer or unit before applying an action, animates card moves and shows resource changes. Choices use the same alternatives as the [live menus](../src/ChessSelectionData.cpp). Gold marks **原局選擇**. Inspecting another option leaves that mark in place. At a partial save ending in a pending choice, **待選獎勵** or **待選戰場** lets you inspect the remaining options. An opening choice is visible at step 0.

## Battles

**播放** from the preceding step watches combat in the [battle scene](../src/BattleSceneHades.cpp). **下一步** goes straight to the result. The battle runs in a disposable session using the recorded action, including its original surrender frame when present.

- **跳過本戰** during loading or **跳過** in combat goes to the verified report and pauses. The in-battle shortcut is S. This also works while paused.
- **自動跳戰** in combat skips this battle and future battles. Toggle it in the viewer to turn it off. When enabled, automatic playback bypasses the battle's graphics loading.
- **重播本戰** watches a fight again, even when automatic skipping is on. The in-battle timeline button returns to the preceding decision.
- **詳細戰報** rebuilds the detailed log for just that fight. Seeking within a fight is unavailable.

## Take over

**接手…** keeps the displayed boundary. To keep a recorded reward, use it after the choice. To make your own choice, use **從選擇前接手…**. Inspecting an alternative never preselects it. For a reward recorded at step 140, choosing again keeps steps 1–139 and reopens the normal reward menu.

Confirming **結束重播並接手** ends viewing and replaces any current live progress. Cancelling leaves the viewer paused. Takeover is unavailable during combat and at a completed run's terminal state. Seek to a playable step first. Continuing from a battle report keeps the result. Continuing from battle preparation resumes map selection or positioning.

The handoff writes no save. Normal saves, autosaves and browser recovery resume with live play. An autosave used as the source may subsequently be replaced. Reopen the original slot or JSON in a new replay to watch later decisions again.

Favorites belong to the source slot and stay the same at every step in its replay. Taking over a standalone checkpoint keeps the current game's favorites if a game is open. The encounter determines where you resume in the hub.

## Implementation and checks

The [timeline](../src/ChessReplayTimeline.cpp) drives the [audit](../src/ChessReplayVerifier.cpp) incrementally. It checks the recording and footer, then compares the final state, RNG and snapshot hash using the same check as [save verification](../src/ChessPvp.cpp). A failed audit never opens the viewer.

The index keeps action descriptions, affected pieces, resource changes, battle summaries and aggregate statistics. It caches state and RNG at the opening, every 25 decisions and on both sides of each battle. A seek restores the nearest earlier snapshot with the original journal prefix and rechecks at most 24 noncombat actions. No earlier battle has to run again.

Takeover captures the displayed session as a prefix checkpoint. The [session host](../src/ChessApplicationSessionHost.cpp) prepares and commits a full live session through [the game hook](../src/ChessModHook.cpp). The [GUI adapter](../src/ChessGuiSessionAdapter.cpp) routes that session to preparation, a pending reward or a prepared fight. Ordinary [save-slot eligibility](../src/ChessGuiSavePolicy.h) stays unchanged.

[GUI replay tests](../tests/ChessGuiSessionParityUnitTests.cpp) compare seeks with `reconstructPrefix`, check altered inputs and verify alternate decisions, repeated challenges and surrender frames. Run them with `./x64/Debug/kys_tests.exe "[chess][gui][replay]"` after building.

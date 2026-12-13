# Screen design

## Shared presentation

- Use the warm charcoal, translucent panels in `src/ChessUiStyle.h`. Use ivory for body text, muted taupe for secondary text, gold for emphasis and primary actions, cyan for contextual information, and green/red for positive/negative states. Preserve the semantic colors for piece tiers, stars, gold, experience, and difficulty.
- Flat chess controls use a background change for hover, a bottom marker for selection, and an outline for keyboard focus. Save/load slots keep their labels at the left. The system-close menu uses its own hover/press outline.
- Default type sizes are 24 for page titles, 22 for section titles, 18 for body, and 16 for metadata. Dense tables may use 14. Simplify columns and copy before shrinking text. Fit artwork at its original aspect ratio and give names a subtle backing where art affects legibility.
- Default outer margin is 16, section gap 12, and padding 24. Panel and button radii are 6 and 4. Use one shallow translucent panel behind an action bar over scenery. Leave 12 px between the bar and adjacent panels and room for focus outlines.
- Keep the dedicated saturated green/red battlefield HP fills visible under shield and protection indicators. HP, blue MP, and control/cooldown bars use a stable shared anchor and remain readable at 48×6.

## Inspectors and controls

- Keep the main list or board visible. Hover previews and click pins the selection. Expand details in the same inspector where possible. On return or refresh, preserve selection, page, filters, and focus.
- Pair shared icons with short labels. Distinguish Back from Return to Start. Keep contextual help available to pointer and touch and check that dismissing it leaves the underlying control untouched.
- Put frequent actions in the action bar and explain unavailable actions near their controls. Anchor guided help to the relevant controls with cyan highlights. Dismissing guidance should require no resource expenditure.
- During loading, show the current stage and meaningful progress. Keep dependent actions unavailable until ready. During ordinary updates, keep affected cards, counts, or status in place.

## Dense content and copy

- Use a common column layout and right-aligned numbers for comparable roster tables. Put skill damage next to its name and equipment names next to icons. Keep detailed mechanics in the inspector.
- Group inspector content into identity/equipment, resources, and combat stats. Use slim green HP and blue MP bars with labels and values above the fills. Paginate between complete status cards and distinguish timed, consumable, and ongoing effects.
- Fit talent, 內功, and 羈絆 comparisons on one screen when practical. Use the existing scroll controls or pagination for overflow at the established text size. Keep long guides and challenge lists organized by tabs.
- Write standalone effect rows as attribute and value, without trailing punctuation. Describe triggered effects in timing, target, result order. Start a new sentence when the action, target, or timing changes.
- Keep reports readable on their own. Put secondary logs behind an explicit control and require deliberate navigation to leave the report.

Use `src/ChessPreparationScreen.cpp` for preparation and inspectors, `src/ChessSelectionScreen.cpp` for selection and tabs, `src/ChessBattleOverview.cpp` for pre-battle summaries, and `src/BattleStatsView.cpp` for post-battle reports.

# Chess playtest checklist

Use a fresh run for the map and campaign checks. See the [investigation notes](chess-open-questions.md) for measurements, limitations and design decisions. Each line is a suggested manual check.

| # | Where | What to try |
| --- | --- | --- |
| 1 | Cold start and resume | Click before the menu icons finish loading. Resume a later hub, then reload it warm. Check for an unnecessary wait or a flashing loading panel. |
| 2 | Melee | At 1× and 2× watch a close slash and a diagonal lunge. Look for a readable fading stroke, correct aim and smooth motion in a crowd. |
| 3 | Shields | Shield both teams. Yellow (#FAC800) should cover the protected part of HP at full height, then recede as the shield breaks. |
| 4 | Feet | Compare a wide robe, a mounted unit and a jumper in both views. Contact should stay under the feet and soften in the air. |
| 5 | Wall contact | Push a fighter behind a wall, rotate Paper and pass a low fence. Only obstructing wall faces should fade, with depth still visible. |
| 6 | 庭院圍戰 · 21 | Look around the throne and corners for half windows. Check the Go table and three chairs at (44–46, 32). Compare 長廊夾擊 · 54. |
| 7 | 江湖賽程圖 | Sweep across stages and gaps. The last preview should stay put. Test arrow keys, 返回, right-click and Esc. |
| 8 | 戰前總覽 | Hover, then click both teams’ rows, gear and 內功. Press continue while loading and confirm an open inspector keeps the overview visible. |
| 9 | Stun | Stun someone mid-cooldown. The gold fill should hold its position beside a small cyan pause icon, then resume as the icon disappears. |
| 10 | Web music and effects | Start cold, allow audio, then leave the title still for ten seconds. Listen for gentle reflections between notes. Enter a fight quickly and check that the first hits have sound. Mute, resume and return to 整備. Listen for gaps, doubled songs, wrong pitch or reflections from the previous song. |
| 11 | Damage | Read a 武功傷害 bonus and a poison hit in the log. The initial hit should say 打擊傷害 and the poison tick 中毒傷害. |
| 12 | Hub walking | Watch the intro, walk all four directions, use the table and Q, then save and reload. Check foot placement and the direction of the restored pose. |
| 13 | 李文秀 | Watch both rear-facing dismounts and remounts at 1×. Her head and the side she climbs onto should stay consistent. |
| 14 | Developer workflow | Run Python discovery alongside a scripted CLI rebuild. The existing test process should keep its own DLLs and the build should finish. |
| 15 | 羈絆一覽 | Favourite a member, find them through another combo and clear the bookmark. Check the shop indicator. |
| 16 | 踏雪無痕 | Read the short and expanded descriptions. Scroll a longer effect to its last line and check the ending. |
| 17 | Defeat | Move the shooter after launching a homing shot. A defeated target should fly along the incoming segment. Compare a radial wave. |
| 18 | Movement | Follow a sideways step and a dash through the last step in both cameras. Walking follows displacement in four sprite directions. Attacks keep their aim and knockback can push someone backwards. |
| 19 | Boss exit | Keep 整備 open through the first boss and rewards. Check that the riverbank appears without a stall at 66%, then reload the autosave and verify the new spawn. |
| 20 | 晚成 | Cross the three-to-four-star threshold. The blue hint circle should stay gone without losing the breakthrough. |
| 21 | Equipment rewards | Check ascending tier, then weapons before armour. Buy a reordered option and verify the actual item and price. |
| 21 | 目前陣容 | From rewards, compare both roster columns. In 羈絆 check active and inactive rows, members, counts, and drill-down. Scroll 內功與裝備 to the bag and return without losing your place. |
| 22 | 遠征 | Compare a cleared entry and an outstanding one. Look for the count, victory icon and replay reward warning. |
| 23 | Guardian effect | Trigger a protective ward at two zoom levels. Check that the new ring is sharp and stays centred at its original size. |
| 24 | Full formation | Deploy 11 allies against a large challenge on a narrow map. Check every starting slot and the availability of the same rotation with a smaller team. |
| 25 | Challenge theme | Try several challenges or run seeds. Reload one preview and check that its theme matches the battle. |
| 26 | 遠征大捷 | Win the last challenge and finish its rewards. Check 11 deployed fighters, both items each, active 羈絆 and up to 19 learned 內功 on one page without scrolling. Bench members stay hidden. Reopen 遠征戰績 and try 再戰遠征. |
| 27 | 長廊夾擊 · 54 | Watch the brazier (53, 29) and basin (11, 16) for several cycles. Compare the palace hub braziers and riverside water. |
| 28 | Fire zone | Trigger 火焰刀法. Check the moving coals, irregular flame edge and grounding in both camera modes. |
| 29 | Ranged pursuit | Leave one pursuer alive. Compare up to ten melee movement frames per 72 against up to ten ranged retreat frames every other 56-frame window. Crowding and 踏雪無痕 can still move a unit separately. |
| 30 | Terrain | Inspect the ferry clearing for stray cracked stones, grass at 山門死戰 · 56 (31, 31) and silver paving at 側殿突圍 · 26 (30, 30). Check both zoom extremes and look for the wall shadow crossing the tall grass on the right of 庭院圍戰. |

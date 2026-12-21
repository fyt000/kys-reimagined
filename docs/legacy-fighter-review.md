# Legacy fighter cleanup

This is a review list for the non-pool HD pass. All role IDs and files remain in place. Check [role definitions](../config/chess_roles.yaml) before removing anything. Both the portrait and fight archive use `頭像ID`, which can differ from `角色ID`. A retired role can still share its artwork with a live one.

## HD action assignments

Use the equipped skill's 武功類型 to select a strip. 攻擊形態 controls delivery independently. These counts are per facing. All 11,020 logical HD frames now have declared strips.

| Head | Animation and frame count | Basis |
| --- | --- | --- |
| 017 王難姑 | 醫療 10, 拳掌 7 | Confirmed by the RPG's `fight017.zip` and the first five motion counts in its role table. This role has no current skill. |
| 038 石破天 | 拳掌 20, 耍刀 13 | 太玄神功 and 羅漢伏魔功 both use 拳掌. The redrawn saber strip is available for a future blade skill. |
| 053 段譽 | 拳掌 14, 御劍 17 | 一陽指 and 六脈神劍 respectively. The RPG labeled the second strip 4. The current 六脈神劍 uses type 2, so that is where the redrawn two-hand cast plays. |
| 088 祖千秋 | 拳掌 11 | 五毒神掌 |
| 101 朱丹臣 | 奇門 11 | 毒龍鞭法. The existing pose is a hand strike. |
| 149 方證 | 御劍 14 | 金蛇劍法. The existing artwork shows a staff. |
| 205 番僧 | 奇門 8 | Roles 251–260 use 中平槍法. |

## Marked for possible deletion

The four strongest candidates are the duplicate 李沅芷 and three entries named 無用. The other 92 belong to crossover content. Retiring those is an editorial choice. All 96 are outside the [standard pool](../config/chess_pool.yaml), [easy pool](../config/chess_pool_easy.yaml) and active [expedition lineups](../config/chess_challenge.yaml). Keep IDs reserved for existing saves until references and compatibility have been checked.

| Role IDs | Head IDs | Reason and dependency |
| --- | --- | --- |
| 93 | 93 | Second 李沅芷. Keep role 92. The 36 frame silhouettes match, but head 93 has an unrelated portrait and also serves roles 497–515. |
| 497–515 | 93 | Crossover characters, several with damaged names, all using 李沅芷’s animation. |
| 516–536, 537–557, 558–577 | 217, 219, 218 respectively | Three crossover groups with one shared appearance per group. Retire these assets only if dropping the groups. |
| 578–588 | 201 | Footballer names attached to 五毒教徒. Keep head 201 for roles 221–230. |
| 590, 601, 602 | 995, 230, 106 respectively | Named 無用. Head 995 duplicates 黃裳 (604). Keep head 230 for 莫聲谷 (172). Role 106 王元霸 uses head 690. |

Only heads **93, 106, 217, 218, 219 and 995** would lose all owners if every candidate above were retired. Check the external legacy archive as well as tracked overrides. Removing an override alone can expose the old art again.

## Consolidate duplicate characters

Compare stats, moves and save references before retiring any of these older records. Preserve distinct motion variants until reviewed.

| Legacy role → current role | Artwork |
| --- | --- |
| 30 → 55 郭靖, 591 → 14 韋一笑, 592 → 13 謝遜, 595 → 82 宋青書 | Each pair already shares a head. Keep the shared art. |
| 597 → 171 宋遠橋, 598 → 609 俞蓮舟 | Legacy roles 597 and 598 are now named 無用. Heads 105 and 16 have identical originals, including timing, pivots and portrait pixels, to 171 and 609 respectively. |
| 599 → 610 俞岱巖 | Head 227 matches the face of 610 but uses different canvases and pivots. Its legacy frame images also occur under 228 and 606. |
| 596 → 607 黛綺絲 | Head 126 has 48 frames, head 607 has 80. Keep the alternate motion available. |
| 594 → 605 趙敏 | Head 209 shares the legacy face of 605. Resolve the ten other owners below first. |

## Repair before repainting

| Head | Problem | Proposed treatment |
| --- | --- | --- |
| 20 | 莫大 has a portrait and motion that appear to depict a different character. | Find an appropriate likeness and motion reference before restoration. |
| 140 | 游駒 (111) and 風清揚 (140) share a fan animation. | Separate the identities. There is a spare portrait 111 but no matching fight archive. |
| 209 | 全真教徒 (291–300) share 趙敏’s appearance. The standing sprite sits roughly 34 game units above the pivot. | Retain the old variant for comparison. Give the disciples their own appearance and check the ground line. |
| 216 | 大鱷魚 (311–319) and 火蟾 (440) share a toad. | Preserve unassigned crocodile art 214 for the crocodiles. Review the red sprite and blue portrait for 火蟾 separately. |
| 211 | 莽牯朱蛤 (190) declares 44 frames but has no numbered images or index. | Restore the portrait only. Keep the missing animation visible in the inventory. |

## Shared art that stays

The legacy comparison covered 249 populated archives, including unassigned resources. Seventeen groups have byte-identical numbered frame sequences. That comparison excludes timing, pivots and portraits. For example, 丹青生 (31), 讀 (122) and 朱長齡 (165) share the same drawings but have distinct identities. Give them separate likenesses. Heads 203 and 208 even share a portrait while their motions differ.

| Legacy frame groups by head ID | Treatment |
| --- | --- |
| (16, 609), (105, 171), (604, 995) | Same source portraits and frame metadata. Reuse the existing HD art while these IDs exist. |
| (31, 122, 165), (101, 210), (107, 108), (119, 207), (120, 134, 203), (121, 187, 193) | Preserve each archive’s own move assignments. These groups include timing differences. |
| (32, 132), (133, 202), (167, 168), (180, 190), (600, 610) | Distinguish each character by face and costume details. |
| (11, 139), (226, 229), (227, 228, 606) | Heads 11, 226, 228 and 229 have no role owners. Preserve them as legacy references. |

Keep the 98 pool appearances intact. The following non-pool roles share a pool head with a different name and would need separate artwork if brought into play.

| Non-pool role | Shared head and current pool character |
| --- | --- |
| 24 余滄海 | 24 岳不群 |
| 127 郝大通 | 127 謝遜 |
| 128 孫不二 | 128 張無忌 |
| 141 成不憂 | 141 程靈素 |
| 144 桃干仙 | 144 胡斐 |
| 145 桃枝仙 | 145 田歸農 |
| 179 黎剛 | 179 閻基 |

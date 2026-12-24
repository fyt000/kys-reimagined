# Legacy fighter cleanup

Both the portrait and fight archive use `頭像ID`, which can differ from `角色ID`. Check the entire [role catalog](../config/chess_roles.yaml), including roles outside the chess pools. Challenge NPCs inherit their appearance from a role.

## Unassigned fight archives

All 220 tracked HD packs have an owner. Of the 31 external v3 packs, 12 have owners and 19 are omitted from desktop and release staging. Those 19 contain 1,052 frames (5,011,128 bytes in the inner ZIPs). The source archive and portraits remain available. Assign a head in the role catalog and refresh the stage to restore its ZIP.

| Head IDs | Archived ownership |
| --- | --- |
| 104, 172, 214, 226, 228, 229, 310 | No matching `头像` in the checked 320-role RPG or 615-role chess databases, or in current YAML. These seven packs contain 328 frames. |
| 001, 002, 004, 009, 011, 012, 013, 014, 019, 028 | The RPG assigned these to 胡斐, 程靈素, 閻基, 張無忌, 楊逍, 殷天正, 謝遜, 韋一笑, 岳不群 and 平一指 respectively. Their current heads are 144, 141, 179, 128, 123, 124, 127, 125, 024 and 612. |
| 072, 082 | RPG head 072 was 孔八拉, with no corresponding fight ZIP in that copy. Head 082 was 衡山弟子 (171–180). Its old ZIP has 36 frames and the later one has 44. The ID alone cannot identify the artwork. |

The 615-role SQLite releases (0.2.19 and 0.2.20) and the pre-YAML snapshot have the same 19 unassigned IDs as current YAML. The RPG check used both `save/0.db` and `1.db` inside `save/0.zip`. Read the columns `编号, 头像, 名字` by name because their order differs. The audit reports roles named 無用 separately. Heads 016, 105, 106 and 995 still have those owners.

Artwork crossed IDs between versions. Comparing all poses against the RPG sprites identifies the crocodile motion in 214 under RPG head 100 (大鱷魚, roles 311–319). The motion in 104 resembles RPG 005 張三丰, and 172 resembles RPG 068 丘處機. In v3 the numbered images and pivots match exactly for 226/229 and 227/228. The first pair also shares 24 of 36 original drawings with pre-HD 608. No clear match surfaced for 310. These comparisons do not change any character assignment.

Run with the local sprite cache and any available historical databases. The optional database arguments accept a single-DB ZIP or an extracted database. Only the audit reads SQLite, using an in-memory copy.

```powershell
$sprites = Join-Path $env:LOCALAPPDATA 'kys-reimagined/asset-cache/runtime-assets-v2/kys-runtime-legacy-sprites-v3.zip'
uv run --frozen python -m tools audit-fighters --game-dir assets --legacy-archive $sprites --legacy-db tmp/0.zip --legacy-db tmp/game.db | ConvertFrom-Json | Select-Object -ExpandProperty ownership
```

## HD action assignments

Use the equipped skill's 武功類型 to select a strip. 攻擊形態 controls delivery independently. These counts are per facing. All 11,084 logical HD frames now have declared strips.

| Head | Animation and frame count | Basis |
| --- | --- | --- |
| 017 王難姑 | 醫療 10, 拳掌 7 | Confirmed by the RPG's `fight017.zip` and the first five motion counts in its role table. This role has no current skill. |
| 038 石破天 | 拳掌 20, 耍刀 13 | 太玄神功 and 羅漢伏魔功 both use 拳掌. The redrawn saber strip is available for a future blade skill. |
| 053 段譽 | 拳掌 14, 御劍 17 | 一陽指 and 六脈神劍 respectively. The RPG labeled the second strip 4. The current 六脈神劍 uses type 2, so that is where the redrawn two-hand cast plays. |
| 088 祖千秋 | 拳掌 11 | 五毒神掌 |
| 101 朱丹臣 | 奇門 11 | 毒龍鞭法. The existing pose is a hand strike. |
| 149 方證 | 御劍 14 | 金蛇劍法. The existing artwork shows a staff. |
| 205 番僧 | 奇門 8 | Roles 251–260 use 中平槍法. |
| 695 阿青 | 御劍 16 | The 64 original frames show one bamboo sword sequence in four directions. Role 601 uses this strip for 柔雲劍術 and 御劍要術. |

## Marked for possible deletion

The three strongest candidates are the duplicate 李沅芷 and two entries named 無用. The other 92 belong to crossover content. Retiring those is an editorial choice. All 95 are outside the [standard pool](../config/chess_pool.yaml), [easy pool](../config/chess_pool_easy.yaml) and active [expedition lineups](../config/chess_challenge.yaml). Keep IDs reserved for existing saves until references and compatibility have been checked.

| Role IDs | Head IDs | Reason and dependency |
| --- | --- | --- |
| 93 | 93 | Second 李沅芷. Keep role 92. The 36 frame silhouettes match, but head 93 has an unrelated portrait and also serves roles 497–515. |
| 497–515 | 93 | Crossover characters, several with damaged names, all using 李沅芷’s animation. |
| 516–536, 537–557, 558–577 | 217, 219, 218 respectively | Three crossover groups with one shared appearance per group. Retire these assets only if dropping the groups. |
| 578–588 | 201 | Footballer names attached to 五毒教徒. Keep head 201 for roles 221–230. |
| 590, 602 | 995, 106 respectively | Named 無用. Head 995 duplicates 黃裳 (604). Role 106 王元霸 uses head 690. |

Former placeholder 601 now belongs to 阿青 (head 695). 莫聲谷 (172) retains head 230.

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
| 216 | 大鱷魚 (311–319) and 火蟾 (440) share a toad. | Use archived 214 as the crocodile reference. Review the red sprite and blue portrait for 火蟾 separately. |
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

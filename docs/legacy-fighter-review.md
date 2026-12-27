# Legacy fighter cleanup

Both the portrait and fight archive use `頭像ID`, which can differ from `角色ID`. Check the entire [role catalog](../config/chess_roles.yaml), including roles outside the chess pools. Challenge NPCs inherit their appearance from a role.

## Unassigned fight archives

All 238 tracked HD packs have owners. The 615 roles use 241 heads after full staging. Of the 31 v3 legacy packs, only 106, 126 and 227 still supply game art. Tracked copies override 020, 093, 140, 209, 211, 214 and 216–219. The other 18 are unassigned and omitted from staging. Their inner ZIPs contain 1,016 frames and total 4,904,097 bytes. The source archive and portraits remain available. Assign a head in the role catalog and refresh the stage to restore its ZIP.

| Head IDs | Archived ownership |
| --- | --- |
| 104, 172, 226, 228, 229, 310 | No matching `头像` in the checked 320-role RPG or 615-role chess databases, or in current YAML. These six packs contain 292 frames. |
| 001, 002, 004, 009, 011, 012, 013, 014, 019, 028 | The RPG assigned these to 胡斐, 程靈素, 閻基, 張無忌, 楊逍, 殷天正, 謝遜, 韋一笑, 岳不群 and 平一指 respectively. Their current heads are 144, 141, 179, 128, 123, 124, 127, 125, 024 and 612. |
| 072, 082 | RPG head 072 was 孔八拉, with no corresponding fight ZIP in that copy. Head 082 was 衡山弟子 (171–180). Its old ZIP has 36 frames and the later one has 44. The ID alone cannot identify the artwork. |

The 615-role SQLite releases (0.2.19 and 0.2.20) and the pre-YAML snapshot also left 214 unassigned. The RPG check used both `save/0.db` and `1.db` inside `save/0.zip`. Read the columns `编号, 头像, 名字` by name because their order differs. The audit reports roles named 無用 separately. Heads 016, 105, 106 and 995 still have those owners.

Artwork crossed IDs between versions. The crocodile motion in 214 matches RPG head 100 (大鱷魚, roles 311–319). Those roles now use 214. The motion in 104 resembles RPG 005 張三丰, and 172 resembles RPG 068 丘處機. In v3 the numbered images and pivots match exactly for 226/229 and 227/228. The first pair also shares 24 of 36 original drawings with pre-HD 608. No clear match surfaced for 310.

Run with the local sprite cache and any available historical databases. The optional database arguments accept a single-DB ZIP or an extracted database. Only the audit reads SQLite, using an in-memory copy.

```powershell
$sprites = Join-Path $env:LOCALAPPDATA 'kys-reimagined/asset-cache/runtime-assets-v2/kys-runtime-legacy-sprites-v3.zip'
uv run --frozen python -m tools audit-fighters --game-dir assets --legacy-archive $sprites --legacy-db tmp/0.zip --legacy-db tmp/game.db | ConvertFrom-Json | Select-Object -ExpandProperty ownership
```

## HD action assignments

Use the equipped skill's 武功類型 to select a strip. 攻擊形態 controls delivery independently. Counts are per facing. All 12,472 logical HD frames have declared strips.

| Head | Animation and frame count | Basis |
| --- | --- | --- |
| 017 王難姑 | 醫療 10, 拳掌 7 | Confirmed by the RPG's `fight017.zip` and the first five motion counts in its role table. This role has no current skill. |
| 038 石破天 | 拳掌 20, 耍刀 13 | 太玄神功 and 羅漢伏魔功 both use 拳掌. The redrawn saber strip is available for a future blade skill. |
| 053 段譽 | 拳掌 14, 御劍 17 | 一陽指 and 六脈神劍 respectively. The RPG labeled the second strip 4. The current 六脈神劍 uses type 2, so that is where the redrawn two-hand cast plays. |
| 088 祖千秋 | 拳掌 11 | 五毒神掌 |
| 101 朱丹臣 | 奇門 11 | 毒龍鞭法. The existing pose is a hand strike. |
| 149 方證 | 御劍 14 | 金蛇劍法 selects the staff and palm sequence in the restored gold and scarlet costume. |
| 205 番僧 | 奇門 8 | Roles 251–260 use 中平槍法. |
| 695 阿青 | 御劍 16 | The 64 original frames show one bamboo sword sequence in four directions. Role 601 uses this strip for 柔雲劍術 and 御劍要術. |

## Dragon action review

This review compares Dragon `60bc8ff`, KYS-Art `^/Dragon@394` (the r395 `handoff-r394.json`) and Reimagined `44a61be`. The 40 sheets contain 43 registered actions and 437 separate FX layers. The game adopts **34 actions** covering 1,456 logical positions. Nine other actions stay deferred. A shared Dragon strip counts once even when two roles address it by different styles.

**D** identifies a Dragon bank, **R** a role index and **H** a Reimagined head. Match by role, costume and action before looking up H. All 615 role IDs, names, stats and skills remain unchanged. Only 19 head assignments changed. The 37 updated packs serve 131 roles. The other two reassigned roles use already completed packs H092 and H605.

Portraits were checked separately against the later `^/Dragon/dragon-portraits@396` registration. Seventeen full-size cells supply H020, H093, H111, H209, H211, H214, H216–219 and H696–702. Use the named `ninja` and `you-ju` cells for H093 and H111. Dragon's numbered 111 depicts an innkeeper. H000 and H140 use dedicated portraits matching the brown vest and the white-haired swordsman in black. Dragon's hooded 風清揚 variant stays separate.

Counts below are ticks per facing. Frame IDs span all four facings. Tick numbers and contact markers start at zero. An explicit contact applies only to melee delivery. Other attacks retain the [usual timing](../assets/README.md). The simulation clock is unchanged.

### Main character

**Replace H000 / R000 小蝦米.** The brown sleeveless vest with red trim, white trousers, tan boots and red wrist wraps follow the original DOS sprites. The portrait and fallen pose use the same costume. The previous guard remains in the private library. The new guard shows a diagonal stance with the back and chest distinguished by facing. Only the weapon actions carry blades.

| Action | Logical IDs | Ticks | Registration |
| --- | --- | ---: | --- |
| 醫療 | 0–39 | 10 | Hold the gesture and follow the hand with the healing light on ticks 4–8. |
| 拳掌 | 40–87 | 12 | Contact 5. Keep the hand trails separate through the extension and recovery. |
| 御劍 | 88–131 | 11 | Straight blade. Draw the arcs behind the actor on ticks 4–6. |
| 耍刀 | 132–175 | 11 | Curved blade. Contact 6 is the airborne reversal with no planted foot. |
| 奇門 | 176–235 | 15 | Keep the gold silhouette at tick 8 and clear the sparks by the final tick. |

The five lengths, melee markers and 1.055 scale are preserved. There are 52 registered body poses across 118 stored frames, 72 with FX. The other 118 frames reflect the corresponding stored drawing, pivot and sole marks.

### Active styles and replacements

| D | Decision and owner | Ticks, calibration and retained art |
| --- | --- | --- |
| 084 | **Add** 拳掌 20 for R084 霍都, H084 | Contact 13. Keep 御劍 9 at ID 80 for idle, contact 4. Scale 1.045. |
| 099 | **Add** 御劍 7 for R099 葉二娘, H099 | Use D40–67, including the hand strike selected by the sword skills. Keep 耍刀 10 at ID 28 for idle. Scale 1.035. |
| 100 | **Add** 拳掌 12 for R100 雲中鶴, H100 | Flash 235 at tick 5, airborne at 7, landing and contact at 8. Keep 奇門 11 at ID 48 for idle. Scale 0.915. |
| 129 | **Add** 拳掌 15 for R129 王重陽, H129 | Preserve the crouch and yin-yang timing. Keep 御劍 9 at ID 60 for idle. Scale 1.005. |
| 036 | **Replace** 御劍 13 for R036 林平之, H036 | Use D52–103. The three poses hold for 1, 3 and 9 ticks. Restore the green tunic and matching fallen pose. Scale 1.05. |
| 149 | **Replace** 御劍 14 for R149 方證, H149 | Keep the staff, palm strike and gold and scarlet robes through the fallen pose. Scale 0.98. |
| 002 | **Keep** R002 程靈素 on H141 | Retain the green basket outfit, 醫療 16 and fallen pose. Retag the second 16 ticks from 御劍 to 奇門 for both equipped skills. Identical art uses `repeatAfter` 64 and scale 1.075. D141 is 成不憂. |
| 020 | **Replace** R020 莫大 on H020 with 御劍 10 | Blue robe, hat, erhu and blade. Contact 7. The old purple appearance belongs to a different fighter. |
| 211 | **Add** 拳掌 11 for R190 莽牯朱蛤, H211 | The old archive lacked images and pivots. Restore the olive toad, tongue return and portrait. Contact 5. |

### Seven banks and 94 original owners

The seven banks cover 20 + 2 + 9 + 1 + 21 + 20 + 21 role records in `remaining-banks.csv`. The native `Dragon-seven-fighters.mp4` turns and `dragon_pivots.csv` supply the check for 093 and 217–219. All 140 attack positions across four facings retain the corrected registration. Reflect the horizontal root and feet with the image. The actor's support points stay independent of the weapon and its turn.

| D | Decision and owners | Timing and visual check |
| --- | --- | --- |
| 093 | **Split owners**. R093 李沅芷 joins R092 on H092. R497–515 use H093. | Keep 李沅芷’s 御劍 9. The 19 masked ninjas use 拳掌 10, contact 8. Preserve the short blades and throw. |
| 140 | **Split owners**. R111 游駒 moves to H111. R140 風清揚 keeps H140. | Give 游駒 the Dragon polearm, 奇門 10 with 1, 3 and 6 tick holds. Give 風清揚 his own white hair, dark robe and straight sword, 御劍 10 with contact 6. |
| 214 | **Split owners**. Move R311–319 大鱷魚 from H216 to H214. | 奇門 9. Keep the two-tick open mouth, turning bite and return. |
| 216 | **Replace** R440 火蟾 on H216 | Keep the scarlet toad's 11-tick tongue strike. Bind Dragon 奇門 to 拳掌 for skill 000 普通攻擊. Contact 5. |
| 217 | **Replace** R516–536 on H217 | 御劍 10. Short advancing draw, held cuts and rotating resheath. |
| 218 | **Replace** R558–577 on H218 | 拳掌 5. Keep both sandals planted through the musket aim and recoil. |
| 219 | **Replace** R537–557 on H219 | 耍刀 10. Preserve both blades and the full turn. Anchor at the sandals. |

**R093 remains unresolved.** Reimagined uses the H092 appearance as a fallback for the stored name. Dragon keeps the physical 093 bank, the numbered 李沅芷 face and a guarded ninja portrait for R497–515. The two 李沅芷 rows differ in HP, sex flag and motion. Neither the unused battle 18 listing nor the loose portrait establishes R093's identity.

Use the R index for matching. Many rows share the internal `ListNum` 290. The raw names are R502 `加藤段??`, R506 `柘植清??`, R515 `??珍` and R519 `??本龍馬`. Dragon's `japanese-names.md` suggests 加藤段蔵, 柘植清広, 円珍 and 坂本龍馬 respectively. These are unconfirmed display leads. The `3F 3F` bytes and matching names remain intact.

### Other owner splits

Each new head has its own portrait, fallen pose and calibration. The previous pool owners keep their art and combat data.

| D | Split owners | Adopted action |
| --- | --- | --- |
| 209 | R291–300 全真教徒 keep H209. R594 趙敏 joins R605 on H605. | 御劍 9. Ground the disciples on their soles, removing the old floating stance. Keep 趙敏’s 御劍 18. |
| 024 | R024 余滄海 → H696. R019 岳不群 keeps H024. | 御劍 11, with a different cut for each camera angle. |
| 127 | R127 郝大通 → H697. R013 and R592 謝遜 keep H127. | 御劍 11, dark robe and blue knot. |
| 128 | R128 孫不二 → H698. R009 張無忌 keeps H128. | 御劍 9, grey robe, gold collar and purple hairpiece. |
| 141 | R141 成不憂 → H699. R002 程靈素 keeps H141. | 御劍 12, silver hair and yellow top. |
| 144 | R144 桃干仙 → H700. R001 胡斐 keeps H144. | 奇門 8, contact 1, violet and blue. |
| 145 | R145 桃枝仙 → H701. R072 田歸農 keeps H145. | 奇門 8, contact 1, blue and red. |
| 179 | R179 黎剛 → H702. R004 閻基 keeps H179. | 御劍 10, black tunic and blue ribbon. |

### Other added actions

Each D number in this table also identifies the sole R owner and H head. Existing scales, standing art and fallen poses remain in use. ID offsets are absolute within the game ZIP.

| D / R / H | Add | Keep and calibrate |
| --- | --- | --- |
| 083 何鐵手 | 拳掌 12, contact 5 | Keep 奇門 7 at ID 48 for idle. Draw FX behind the first facing on ticks 5–7. Scale 1.095. |
| 090 鍾靈 | 拳掌 15, contact 6 | Keep 耍刀 9 at ID 60 for idle. Preserve the jump path and clear airborne sole marks. Scale 1.02. |
| 138 瓦耳拉齊 | 奇門 9 at ID 44 | Keep 拳掌 11. Include the physical whip from the effects layer and exclude the blue flash. Scale 1.09. |
| 157 瀟湘子 | 奇門 13 at ID 36, contact 8 | Keep 御劍 9. Exclude the charge outline on ticks 1–4 from physical coverage. Scale 0.995. |
| 163 丁不四 | 奇門 9 at ID 36, contact 4 | Keep 拳掌 9. Preserve the rising block and trails. Scale 1.14. |
| 164 謝煙客 | 御劍 15 at ID 36 | Keep 拳掌 9. Retain the hand gesture and blue qi for 兩儀劍法. Scale 0.945. |
| 173 妙風使 | 拳掌 7 | Keep 奇門 8 at ID 28 for idle. Gold hair, scarlet robe and crossed hooks. Scale 1.06. |
| 174 流雲使 | 拳掌 7 | Keep 奇門 8 at ID 28 for idle. Black cap and white beard. Scale 1.065. |
| 175 輝月使 | 拳掌 7 | Keep 奇門 8 at ID 28 for idle. White turban and central ruby. The 174/175 costumes follow the named owners despite the swapped legacy standing art. Scale 1.03. |
| 176 何紅藥 | 奇門 14 at ID 44, contact 10 | Keep 拳掌 11. Retain the hooked cane and arcs. Scale 1.085. |
| 182 劉培生 | 拳掌 11 | Keep 御劍 12 at ID 44 for idle. Carry the blue uniform through 綿掌. Scale 1.08. |

### Deferred actions

| D | Defer | Reason |
| --- | --- | --- |
| 002 | R002 程靈素 醫療 8 and 拳掌 10 | The black tunic, medicine vial and kicks form a separate costume. Both strips, portrait and fallen pose are preserved privately under H703, with no public assignment. Keep H141 consistent across healing and 奇門. |
| 036 | R036 林平之 拳掌 13 | D0–51 duplicates the adopted sword action. The equipped skill uses 御劍. |
| 099 | R099 葉二娘 醫療 10 | D0–39 is a separate gesture. Both current skills select 御劍. |
| 106 | R106 王元霸 奇門 8 | Keep H690 拳掌 10 and 耍刀 10. Both current skills use 耍刀. H106 belongs to R602. |
| 118 | R118 李秋水 醫療 10 | Keep H118 拳掌 13 for the equipped skills. |
| 154 | R154 駱冰 醫療 10 | Keep H154 耍刀 9 for 鴛鴦刀法. |
| 166 | R166 班淑嫻 醫療 10 | Keep H166 御劍 14 for 兩儀劍法. |
| 189 | R189 蕭半和 奇門 8 | Keep H189 拳掌 9 for 混元功. |

Separately, neither Dragon release supplies a fight archive for D101 朱丹臣, D102 枯榮, D104 阿朱, D105 阿碧, D112 蕭遠山, D113 慕容博, D115 蘇星河, D116 無崖子 or D117 天山童姥. These nine gaps have no source timing to import.

### Registration and verification

Use Dragon's registered cells, holds, roots, feet, cutoffs, flash, outline and per-frame FX order. For Reimagined scale `S`, divide the body and FX sampling factors by `S` independently. Double the native baked pivot offsets for `index.txt`. Mark each sole at `(foot − root) × factor / (2 × S)` using the native body factor. New heads use scale 1. Leave feet empty in flight. Preserve the existing root and sole coordinates of retained strips when changing their frame numbers.

Match every stored frame to the body and optional FX listed in the [private source record](../tools/README.md#private-art-library). The WebP already includes its trail. Keep Dragon EFT separate. The 344 retained stored frames on 16 heads retain their original WebP bytes and pivots. Rebuild [physical coverage](../tools/README.md#separate-held-weapons-from-painted-effects) against the final frame IDs and inspect the calibrated result in Classic and Paper.

## Historical retirement candidates

The previous audit flagged 95 roles outside the [standard pool](../config/chess_pool.yaml), [easy pool](../config/chess_pool_easy.yaml) and active [expedition lineups](../config/chess_challenge.yaml). The art pass keeps all roles for matching and existing saves. The crossover groups now have separate appearances. Check content and save references before considering any retirement.

| Role IDs | Head IDs | Reason and dependency |
| --- | --- | --- |
| 93 | 92 | The second 李沅芷 now shares role 92's portrait and motion. |
| 497–515 | 93 | The masked ninjas have their own portrait, action and fallen pose. |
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
| 594 → 605 趙敏 | Both now use H605. The ten 全真教徒 have their own appearance on H209. |

## Shared art that stays

The legacy comparison covered 249 populated archives, including unassigned resources. Seventeen groups have byte-identical numbered frame sequences. That comparison excludes timing, pivots and portraits. For example, 丹青生 (31), 讀 (122) and 朱長齡 (165) share the same drawings but have distinct identities. Give them separate likenesses. Heads 203 and 208 even share a portrait while their motions differ.

| Legacy frame groups by head ID | Treatment |
| --- | --- |
| (16, 609), (105, 171), (604, 995) | Same source portraits and frame metadata. Reuse the existing HD art while these IDs exist. |
| (31, 122, 165), (101, 210), (107, 108), (119, 207), (120, 134, 203), (121, 187, 193) | Preserve each archive’s own move assignments. These groups include timing differences. |
| (32, 132), (133, 202), (167, 168), (180, 190), (600, 610) | Distinguish each character by face and costume details. |
| (11, 139), (226, 229), (227, 228, 606) | Heads 11, 226, 228 and 229 have no role owners. Preserve them as legacy references. |

The seven non-pool roles that previously shared other characters' pool appearances now use [H696–702](#other-owner-splits).

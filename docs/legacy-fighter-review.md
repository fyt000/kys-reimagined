# Fighter and portrait review

## Artwork IDs

Look up the [role](../config/chess_roles.yaml) first. **R** is the stable role ID. **H** is the portrait selected by `頭像ID`. **F** is the combat bank selected by `戰鬥圖ID`, including the fallen pose, calibration and masks. Challenge NPCs inherit both fields from their appearance role. **D** is a Dragon number, with an optional key for a guarded portrait. An equal number alone never establishes identity.

Dragon owns R000–588. The 26 additional Reimagined records moved from R589–614 to R900–925 in the same order. Add 311 to these former role IDs only. Start new local roles at the next free R900+ slot. The two pools, equipment synergies, combo memberships, challenge encounters and test lineups use the new IDs. Names, stats, skills and memberships are unchanged for all 615 characters. Relative to `44a61be`, 144 roles change H and 58 change the number used for combat. Now 91 roles have different H and F numbers.

Dragon's numbered designs retain their physical IDs below 700. Reserve an aliased number even when its bytes live at another ID. Numbered portraits use D keys. The catalog's `dragon_fighter` marks 209 combat banks and nine shared stances. Those nine match the same published drawings in Dragon and keep their Reimagined actions. R002, R093 and R140 are the only Dragon role rows that use a different F number. Use 700–899 for separate costumes and guarded portraits and 900–999 for local characters' own art. A matching shared design keeps its existing number.

| Prior role IDs | Local records and exceptions |
| --- | --- |
| 589–599 | R900 胡一刀, R904 周芷若 and nine records sharing existing artwork. See [consolidations](#consolidate-duplicate-characters). |
| 600–611 | R911–922 in order. 阿青 moved from H695/F695 to H912/F912. The unnamed monk uses H913/F070. |
| 612–614 | R923 韋小寶 keeps H225 and uses F923. R924 袁冠南 moves from 420 to H924/F924. R925 李文秀 keeps H242 and uses F925. |

Use [`python -m tools art find R111`](../tools/README.md#private-art-library) or search the [art catalog](../assets/art-catalog.csv). It indexes 311 portrait sources and 239 fighter sources, including inactive variants. The game uses 259 portraits and 235 fighters. A blank field leaves that kind unassigned. A direct SVN path points to an editable original. A revision pin, a registered sheet cell or a legacy archive path identifies a preserved source. Use the game ID for art commands. The private folders keep their established numbers.

The following table records the earlier alignment of game IDs from `589f333f` to `5019c13d`. Apply the local assignments above and the F702 costume split below afterward. Where both artwork types move together, an arrow applies to H and F.

| Owners | Previous → aligned |
| --- | --- |
| 胡斐, 程靈素, 閻基, 張無忌, 楊逍, 殷天正, 謝遜, 韋一笑 | 144→001, 141→002, 179→004, 128→009, 123→011, 124→012, 127→013, 125→014 |
| 胡青牛, 岳不群, 平一指, 田歸農, 宋青書, 阿朱, 阿碧, 王元霸 | 889→016, 024→019, 612→028, 145→072, 231→082, 668→104, 967→105, 690→106 |
| 馬鈺, 譚處端, 劉處玄, 王處一, 莫聲谷, 李文秀 | 234→123, 235→124, 236→125, 238→126, 230→172, 306→242 |
| The seven [restored owners](#other-owner-splits) | 696→024, 697→127, 698→128, 699→141, 700→144, 701→145, 702→179 |
| 游駒, 風清揚, island ninjas | 111→H711/F140, 140→H740/F740, 093→H797/F093 |
| Old duplicate and placeholder rows | See [consolidated characters](#consolidate-duplicate-characters). The earlier 016 and 105 referred to different people. |

The role catalog is KROL v2. Rebuild the compiled table together with the executable. The role migration changes the rules fingerprint. Role IDs in older checkpoints, replays and local favorites refer to the earlier roster. Keep the corresponding historical game build and data for older verified replays and release checkpoints. Future portrait and fighter reassignments leave the rules fingerprint unchanged.

## Dragon portrait review

Dragon r396 binds 267 numbered portraits and 27 alternate keys. It uses 203 published Reimagined images across 206 numbered IDs, plus 87 unique Dragon paintings. D140 and D249 share one registered painting. D030/D055 use H055, D092/D093 use H092, and D000/D259 use H000. These are image aliases only. Preserve each Dragon record and its own checks.

Of the 87 paintings, **40** now supply 178 role rows. Seventeen came with the fighter pass and another 23 distinguish 67 roles without duplicating a fighter. The remaining 47 stay in the library. They include the hooded master, 41 scene or dialogue drawings and five unassigned pictures (D222, D228, D230, D231 and D233). The absence of an owner or a literal dialogue cue precludes naming those five. R093 is a separate role question.

| Role owners | Portraits | Shared combat art |
| --- | --- | --- |
| R441–446 官兵, R447–450 大內高手, R460 王氏門人 | H741, H747, H760 | F208, also used by R281–290 鐵掌幫眾 |
| R451 高三娘, R452 范一飛, R453 呂正平, R454 風良 | H751–754 respectively | F191, F203, F195, F192 respectively |
| R455–457 丁氏門人 | H755 | F199 |
| R458 解風, R459 史火龍 | H758, H759 | F207 |
| R461–478 少林木人, R479–496 少林銅人 | H761, H779 | F210, also used by R400–409 少林弟子 |
| R578–588 金龍幫 | H878–888, one portrait per role | F201, also used by R221–230 五毒教徒 |

H876 and H877 are the village speaker and coach. Keep them as Dragon dialogue keys. H111 is the 20-tael innkeeper. H140 is the hooded 風清揚 option, independent of F140 游駒. The four island groups keep four shared portraits for 81 roles. See the [seven-bank review](#seven-banks-and-94-original-owners) for the exact owners.

## Unassigned fight archives

All 235 tracked packs have owners. The 31 v3 legacy fight ZIPs stay archived. Twenty-five share numbers with current packs, including unrelated characters such as legacy 106 and current F106. Only v3 portrait 106 still ships, as H913. The other 108 v3 portraits remain in the verified archive. Use the source path in the catalog when investigating a legacy design.

| Legacy numbers | Historical evidence |
| --- | --- |
| 104, 172, 226, 228, 229, 310 | No matching `头像` in the checked 320-role RPG or 615-role chess databases. These six packs contain 292 frames. |
| 001, 002, 004, 009, 011, 012, 013, 014, 019, 028 | The RPG assigned these to 胡斐, 程靈素, 閻基, 張無忌, 楊逍, 殷天正, 謝遜, 韋一笑, 岳不群 and 平一指. The current portraits use the same numbers. 程靈素 uses F702 for her green uniform. |
| 072, 082 | RPG 072 was 孔八拉 with no corresponding fight ZIP in that copy. RPG 082 was 衡山弟子. Its original ZIP had 36 frames and the later one had 44. |
| 214, 216 | The legacy 214 crocodile matches RPG head 100. Dragon's corrected split gives the nine crocodiles F214 and 火蟾 F216. |
| 226/229, 227/228 | Each pair shares its numbered images and pivots. The first pair also shares 24 of 36 original drawings with pre-HD 608. |

The optional database arguments accept a single-DB ZIP or an extracted database. The audit reads SQLite in memory and reports legacy head numbers separately from current fighters.

```powershell
$sprites = Join-Path $env:LOCALAPPDATA 'kys-reimagined/asset-cache/runtime-assets-v2/kys-runtime-legacy-sprites-v3.zip'
python -m tools audit-fighters --game-dir assets --legacy-archive $sprites | ConvertFrom-Json | Select-Object -ExpandProperty ownership
```

## HD action assignments

Use the equipped skill's 武功類型 to select a strip. 攻擊形態 controls delivery independently. Counts are per facing. All 12,328 logical HD frames have declared strips.

| Fighter | Animation and frame count | Basis |
| --- | --- | --- |
| 017 王難姑 | 醫療 10, 拳掌 7 | Confirmed by the RPG's `fight017.zip` and the first five motion counts in its role table. This role has no current skill. |
| 038 石破天 | 拳掌 20, 耍刀 13 | 太玄神功 and 羅漢伏魔功 both use 拳掌. The redrawn saber strip is available for a future blade skill. |
| 053 段譽 | 拳掌 14, 御劍 17 | 一陽指 and 六脈神劍 respectively. The RPG labeled the second strip 4. The current 六脈神劍 uses type 2, so that is where the redrawn two-hand cast plays. |
| 088 祖千秋 | 拳掌 11 | 五毒神掌 |
| 101 朱丹臣 | 奇門 11 | 毒龍鞭法. The existing pose is a hand strike. |
| 149 方證 | 御劍 14 | 金蛇劍法 selects the staff and palm sequence in the restored gold and scarlet costume. |
| 205 番僧 | 奇門 8 | Roles 251–260 use 中平槍法. |
| 912 阿青 | 御劍 16 | The 64 original frames show one bamboo sword sequence in four directions. Role 912 uses this strip for 柔雲劍術 and 御劍要術. |

## Dragon action review

This review compares Dragon `60bc8ff`, KYS-Art `^/Dragon@394` (the r395 `handoff-r394.json`) and Reimagined `44a61be`. The 40 sheets contain 43 registered actions and 437 separate FX layers. The game adopts **34 actions** covering 1,456 logical positions. Nine other actions stay deferred. A shared Dragon strip counts once even when two roles address it by different styles.

The 37 updated packs serve 131 roles. The displaced 李沅芷 and 趙敏 rows share F092 and F916 respectively. The [portrait review](#dragon-portrait-review) covers the later registration and independent head assignments. The brown hero and white-haired swordsman in black have dedicated portraits.

Counts below are ticks per facing. Frame IDs span all four facings. Tick numbers and contact markers start at zero. An explicit contact applies only to melee delivery. Other attacks retain the [usual timing](../assets/README.md). The simulation clock is unchanged.

### Main character

**Replace H000/F000 for R000 小蝦米.** The brown sleeveless vest with red trim, white trousers, tan boots and red wrist wraps follow the original DOS sprites. The portrait and fallen pose use the same costume. The red costume remains in the private library at H704/F704. In upper-facing guards and open attacks the lacing stays visible while the head looks away. Preserve the deliberate back turns, including the sword spin. Only the weapon actions carry blades.

| Action | Logical IDs | Ticks | Registration |
| --- | --- | ---: | --- |
| 醫療 | 0–39 | 10 | Hold the gesture and follow the hand with the healing light on ticks 4–8. |
| 拳掌 | 40–87 | 12 | Contact 5. Keep the hand trails separate through the extension and recovery. |
| 御劍 | 88–131 | 11 | Straight blade. Draw the arcs behind the actor on ticks 4–6. |
| 耍刀 | 132–175 | 11 | Curved blade. Contact 6 is the airborne reversal with no planted foot. |
| 奇門 | 176–235 | 15 | Keep the gold silhouette at tick 8 and clear the sparks by the final tick. |

The corrections in `cb214c9c` affect 36 stored upper-facing positions, including 21 with FX. The flash at 184 follows 185’s silhouette. The five lengths, melee markers and 1.055 scale are preserved. There are 52 registered body poses across 118 stored frames, 72 with FX. The other 118 frames reflect the corresponding stored drawing, pivot and sole marks.

The turned-away guard for F046 丁春秋 is shared at 0, 52 and 60. F054 袁承志 shares one drawing at 0 and 36. Left-up mirrors the corrections. Both lower facings, these two fighters’ attack poses, all falls and all timings are unchanged.

### Active styles and replacements

| D | Decision and owner | Ticks, calibration and retained art |
| --- | --- | --- |
| 084 | **Add** 拳掌 20 for R084 霍都, H084/F084 | Contact 13. Keep 御劍 9 at ID 80 for idle, contact 4. Scale 1.045. |
| 099 | **Add** 御劍 7 for R099 葉二娘, H099/F099 | Use D40–67, including the hand strike selected by the sword skills. Keep 耍刀 10 at ID 28 for idle. Scale 1.035. |
| 100 | **Add** 拳掌 12 for R100 雲中鶴, H100/F100 | Flash 235 at tick 5, airborne at 7, landing and contact at 8. Keep 奇門 11 at ID 48 for idle. Scale 0.915. |
| 129 | **Add** 拳掌 15 for R129 王重陽, H129/F129 | Preserve the crouch and yin-yang timing. Keep 御劍 9 at ID 60 for idle. Scale 1.005. |
| 036 | **Replace** 御劍 13 for R036 林平之, H036/F036 | Use D52–103. The three poses hold for 1, 3 and 9 ticks. Restore the green tunic and matching fallen pose. Scale 1.05. |
| 149 | **Replace** 御劍 14 for R149 方證, H149/F149 | Keep the staff, palm strike and gold and scarlet robes through the fallen pose. Scale 0.98. |
| 002 | **Keep** R002 程靈素 on H002/F702 | Retain the green basket outfit, 醫療 16 and fallen pose. Retag the second 16 ticks from 御劍 to 奇門 for both equipped skills. Identical art uses `repeatAfter` 64 and scale 1.075. D141 is 成不憂. |
| 020 | **Replace** R020 莫大 on H020/F020 with 御劍 10 | Blue robe, hat, erhu and blade. Contact 7. The old purple appearance belongs to a different fighter. |
| 211 | **Add** 拳掌 11 for R190 莽牯朱蛤, H211/F211 | The old archive lacked images and pivots. Restore the olive toad, tongue return and portrait. Contact 5. |

### Seven banks and 94 original owners

The seven banks cover 20 + 2 + 9 + 1 + 21 + 20 + 21 role records in `remaining-banks.csv`. The native `Dragon-seven-fighters.mp4` turns and `dragon_pivots.csv` supply the check for 093 and 217–219. All 140 attack positions across four facings retain the corrected registration. Reflect the horizontal root and feet with the image. The actor's support points stay independent of the weapon and its turn.

| D | Decision and owners | Timing and visual check |
| --- | --- | --- |
| 093 | **Split owners**. R093 uses R092 李沅芷’s H092/F092 as a fallback. R497–515 use H797/F093. | Keep 李沅芷’s 御劍 9. The 19 masked ninjas use 拳掌 10, contact 8. Preserve the short blades and throw. |
| 140 | **Split owners**. R111 游駒 uses H711/F140. R140 風清揚 uses H740/F740. | Give 游駒 the Dragon polearm, 奇門 10 with 1, 3 and 6 tick holds. Give 風清揚 his own white hair, dark robe and straight sword, 御劍 10 with contact 6. |
| 214 | **Split owners**. Move R311–319 大鱷魚 from 216 to H214/F214. | 奇門 9. Keep the two-tick open mouth, turning bite and return. |
| 216 | **Replace** R440 火蟾 on H216/F216 | Keep the scarlet toad's 11-tick tongue strike. Bind Dragon 奇門 to 拳掌 for skill 000 普通攻擊. Contact 5. |
| 217 | **Replace** R516–536 on H217/F217 | 御劍 10. Short advancing draw, held cuts and rotating resheath. |
| 218 | **Replace** R558–577 on H218/F218 | 拳掌 5. Keep both sandals planted through the musket aim and recoil. |
| 219 | **Replace** R537–557 on H219/F219 | 耍刀 10. Preserve both blades and the full turn. Anchor at the sandals. |

**R093 remains unresolved.** Reimagined uses the H092 appearance as a fallback for the stored name. Dragon keeps the physical 093 bank, the numbered 李沅芷 face and a guarded ninja portrait for R497–515. The two 李沅芷 rows differ in HP, sex flag and motion. Neither the unused battle 18 listing nor the loose portrait establishes R093's identity.

Use the R index for matching. Many rows share the internal `ListNum` 290. The raw names are R502 `加藤段??`, R506 `柘植清??`, R515 `??珍` and R519 `??本龍馬`. Dragon's `japanese-names.md` suggests 加藤段蔵, 柘植清広, 円珍 and 坂本龍馬 respectively. These are unconfirmed display leads. The `3F 3F` bytes and matching names remain intact.

### Other owner splits

Each restored character has a portrait, fallen pose and calibration. The previous pool owners keep their art and combat data.

| D | Split owners | Adopted action |
| --- | --- | --- |
| 209 | R291–300 全真教徒 use H209/F209. R905 趙敏 joins R916 on H916/F916. | 御劍 9. Ground the disciples on their soles, removing the old floating stance. Keep 趙敏’s 御劍 18. |
| 024 | R024 余滄海 → H024/F024. R019 岳不群 uses H019/F019. | 御劍 11, with a different cut for each camera angle. |
| 127 | R127 郝大通 → H127/F127. R013 and R903 謝遜 use H013/F013. | 御劍 11, dark robe and blue knot. |
| 128 | R128 孫不二 → H128/F128. R009 張無忌 uses H009/F009. | 御劍 9, grey robe, gold collar and purple hairpiece. |
| 141 | R141 成不憂 → H141/F141. R002 程靈素 uses H002/F702. | 御劍 12, silver hair and yellow top. |
| 144 | R144 桃干仙 → H144/F144. R001 胡斐 uses H001/F001. | 奇門 8, contact 1, violet and blue. |
| 145 | R145 桃枝仙 → H145/F145. R072 田歸農 uses H072/F072. | 奇門 8, contact 1, blue and red. |
| 179 | R179 黎剛 → H179/F179. R004 閻基 uses H004/F004. | 御劍 10, black tunic and blue ribbon. |

### Other added actions

Each D number in this table also identifies the sole R owner, H portrait and F bank. Existing scales, standing art and fallen poses remain in use. ID offsets are absolute within the game ZIP.

| D / R / H / F | Add | Keep and calibrate |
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
| 002 | R002 程靈素 醫療 8 and 拳掌 10 | The black tunic, medicine vial and kicks form a separate costume. Both strips, portrait and fallen pose are preserved privately under H703/F002, with no role assignment. Keep F702 consistent across healing and 奇門. |
| 036 | R036 林平之 拳掌 13 | D0–51 duplicates the adopted sword action. The equipped skill uses 御劍. |
| 099 | R099 葉二娘 醫療 10 | D0–39 is a separate gesture. Both current skills select 御劍. |
| 106 | R106 王元霸 奇門 8 | Keep F106 拳掌 10 and 耍刀 10. Both current skills use 耍刀. The old monk portrait is H913. |
| 118 | R118 李秋水 醫療 10 | Keep F118 拳掌 13 for the equipped skills. |
| 154 | R154 駱冰 醫療 10 | Keep F154 耍刀 9 for 鴛鴦刀法. |
| 166 | R166 班淑嫻 醫療 10 | Keep F166 御劍 14 for 兩儀劍法. |
| 189 | R189 蕭半和 奇門 8 | Keep F189 拳掌 9 for 混元功. |

Separately, neither Dragon release supplies a fight archive for D101 朱丹臣, D102 枯榮, D104 阿朱, D105 阿碧, D112 蕭遠山, D113 慕容博, D115 蘇星河, D116 無崖子 or D117 天山童姥. These nine gaps have no source timing to import.

### Registration and verification

Use Dragon's registered cells, holds, roots, feet, cutoffs, flash, outline and per-frame FX order. For Reimagined scale `S`, divide the body and FX sampling factors by `S` independently. Double the native baked pivot offsets for `index.txt`. Mark each sole at `(foot − root) × factor / (2 × S)` using the native body factor. New Dragon banks use scale 1. Leave feet empty in flight. Preserve the existing root and sole coordinates of retained strips when changing their frame numbers.

Match every stored frame to the body and optional FX listed in the [private source record](../tools/README.md#private-art-library). The WebP already includes its trail. Keep Dragon EFT separate. The 344 retained stored frames on 16 fighters retain their original WebP bytes and pivots. Rebuild [physical coverage](../tools/README.md#separate-held-weapons-from-painted-effects) against the final frame IDs and inspect the calibrated result in Classic and Paper.

## Consolidate duplicate characters

Repeated role rows retain their own skills and stats. The following decisions share art only. The original files remain available in the private library or the v3 archive.

| Same character or appearance | Selection and timing |
| --- | --- |
| R030/R055 郭靖, R902/R014 韋一笑, R903/R013 謝遜, R906/R082 宋青書 | Keep one portrait and fighter per pair at 055, 014, 013 and 082 respectively. |
| R908/R171 宋遠橋, R909/R920 俞蓮舟 | Share 171 and 920 respectively. Former 105 and 016 duplicated the portrait, actions and pivots. Retain the two placeholder names. |
| R901/R915 黃裳 | Share 915. The two nine-tick strips, pivots and portraits match. Retire the duplicate 995. Its implicit contact was 3 during windup. Keep F915’s marked extension at tick 6. |
| R905/R916 趙敏 | Share 916 and its 18-tick 御劍 action. Keep the disciples at 209 independent. |
| R907/R918 黛綺絲 | Share 918. The older 12-tick whip gives way to the calibrated 20-tick HD strip with contact 10. Keep the old face and motion at library 706. |
| R910/R921 俞岱巖 | Share 921. Keep the 11-tick sword action with the HD canvas and pivots. Library 707 retains the prior 227 version. |
| R913 無用 | Keep the unnamed monk’s own H913 portrait. All 56 cropped original poses match both F070 and F149 historically. F070 preserves the original 14-tick 拳掌 style for both equipped skills. Its contact is 6 at palm extension, up from the unmarked default of 5. This assigns no new identity to R913. |

The black-clad 程靈素 at H703/F002, former red hero at 704 and former horned red toad portrait at 705 are library variants. Refer to the exact original revisions in the catalog.

## Shared art that stays

A shared historical animation does not establish character identity. Seventeen groups shared byte-identical numbered sequences in the older archive comparison. Comparing cropped poses identifies more matches where the padding differs. Preserve the names, costumes and style choices of distinct characters, including 玄慈 and 方證. The table uses **historical** numbers.

| Legacy frame groups | Treatment |
| --- | --- |
| (16, 609), (105, 171), (604, 995) | Consolidated as above. |
| (31, 122, 165), (101, 210), (107, 108), (119, 207), (120, 134, 203), (121, 187, 193) | Distinct owners or timings. Keep separate. |
| (32, 132), (133, 202), (167, 168), (180, 190), (600, 610) | Distinguish the characters by likeness and costume. |
| (11, 139), (226, 229), (227, 228, 606) | Preserve the legacy references and avoid reassigning characters by matching motion alone. |

# 音效来源与许可（audio/）

本轮重做的枪声、脚步、敌人语音、交互与破坏音效全部来自 **OpenGameArt** 上的免费素材包。处理方式统一为：用 raylib 解码 → 按时间段截取（去掉前后静音）→ 峰值归一化 → 首尾短淡入淡出 → 16-bit WAV 导出（临时工具 `audio_tool.c`，不在仓库内）。**没有合成、变调生成或自行录制**。

| 游戏内文件 | 来源包（OpenGameArt） | 作者 | 许可 | 原始文件 → 截取范围 |
|---|---|---|---|---|
| `pistol.wav` | [Gunshot Sounds](https://opengameart.org/content/gunshot-sounds) | tabasco | CC0 | `sounds.zip` → `sounds/cz.wav` [0.245, 0.85] s |
| `shotgun.wav` | 同上 | tabasco | CC0 | `sounds/shotty.wav` [0.125, 0.70] s |
| `smg.wav` | 同上 | tabasco | CC0 | `sounds/sks.wav` [0.325, 0.56] s |
| `enemy_shot.wav` | [The Free Firearm Sound Library](https://opengameart.org/content/the-free-firearm-sound-library) | bart | CC0 | `ak47.ogg` [0.26, 0.68] s |
| `step_stone1..4.wav` | [Footsteps on different surfaces](https://opengameart.org/content/footsteps-on-different-surfaces) | congusbongus（素材衍生自 freesound：swuing、ceberation） | **CC-BY 3.0** | `footsteps/tile/0..3.ogg`，整段归一化 |
| `step_wood1..4.wav` | [100 CC0 SFX #2](https://opengameart.org/content/100-cc0-sfx-2) | rubberduck | CC0 | `sfx100v2_footstep_wood_01..04.ogg` |
| `step_carpet1..4.wav` | [Footsteps Leather, Cloth, Armor](https://opengameart.org/content/footsteps-leather-cloth-armor) | haeldb | OGA-BY 3.0 / CC0 双许可（按 CC0 使用） | `footsteps/step_cloth1..4.ogg` |
| `enemy_alert.wav` | [Monster Sound Effects Pack](https://opengameart.org/content/monster-sound-effects-pack) | ogrebane | CC0 | `monster-3.wav` |
| `enemy_pain.wav` | 同上 | ogrebane | CC0 | `monster-4.wav` |
| `enemy_death.wav` | 同上 | ogrebane | CC0 | `monster-6.wav` |
| `inquisitor_alert.wav` | 同上 | ogrebane | CC0 | `monster-8.wav` |
| `player_hurt.wav` | [Grunts of male death and pain](https://opengameart.org/content/grunts-male-death-and-pain) | thebardofblasphemy | CC0 | `death pain grunts.wav` [6.94, 7.33] s |
| `reload.wav` | [Gun reload sounds](https://opengameart.org/content/gun-reload-sounds) | springyspringo | CC0 | `gunreload1.wav` [0, 1.35] s |
| `shell.wav` | 同上 | springyspringo | CC0 | `shotguncock_0.wav` [0, 0.47] s |
| `door_open.wav` | [Door Lock Sounds](https://opengameart.org/content/door-lock-sounds) | cough-e | CC0 | `DoorLockSounds/DoorOpen.wav` |
| `gate_open.wav` | [100 CC0 SFX #2](https://opengameart.org/content/100-cc0-sfx-2) | rubberduck | CC0 | `sfx100v2_metal_01.ogg` |
| `secret_open.wav` | 同上 | rubberduck | CC0 | `sfx100v2_lock_open_01.ogg` |
| `fire_stone.wav` | [75 CC0 breaking / falling / hit SFX](https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx) | rubberduck | CC0 | `bfh1_rock_hit_01.ogg` |
| `fire_wood.wav` | 同上 | rubberduck | CC0 | `bfh1_wood_hit_01.ogg` |
| `fire_kill.wav` | [100 CC0 SFX #2](https://opengameart.org/content/100-cc0-sfx-2) | rubberduck | CC0 | `sfx100v2_hit_01.ogg` |
| `hitmarker.wav` | 同上 | rubberduck | CC0 | `sfx100v2_hit_03.ogg` |
| `dry_fire.wav` | 同上 | rubberduck | CC0 | `sfx100v2_switch_01.ogg` [0, 0.09] s |
| `switch.wav` | 同上 | rubberduck | CC0 | `sfx100v2_switch_02.ogg` |
| `ui_move.wav` | 同上 | rubberduck | CC0 | `sfx100v2_switch_01.ogg` [0, 0.10] s |
| `ui_select.wav` | 同上 | rubberduck | CC0 | `sfx100v2_switch_02.ogg` [0, 0.20] s |
| `pickup_ammo.wav` | 同上 | rubberduck | CC0 | `sfx100v2_items_01.ogg` |
| `pickup_health.wav` | 同上 | rubberduck | CC0 | `sfx100v2_items_02.ogg` |
| `pickup_armor.wav` | 同上 | rubberduck | CC0 | `sfx100v2_metal_hit_02.ogg` |
| `pickup_sigil.wav` | 同上 | rubberduck | CC0 | `sfx100v2_glass_03.ogg` |
| `crate_break.wav` | [75 CC0 breaking / falling / hit SFX](https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx) | rubberduck | CC0 | `bfh1_wood_breaking_03.ogg` |
| `barrel_break.wav` | 同上 | rubberduck | CC0 | `bfh1_metal_hit_02.ogg` [0, 0.55] s |

本轮未改动的音频（沿用上一轮）：`ambience_dungeon.ogg`、`music_organ.wav`、`victory.wav`、`fire_hit.wav`。

## CC-BY 3.0 署名

`step_stone1..4.wav` 来自 **Footsteps on different surfaces**（打包：congusbongus，https://opengameart.org/content/footsteps-on-different-surfaces，CC-BY 3.0），其中的石砖 / 瓷砖脚步音效衍生自：

- “footstep-concrete.wav” by **swuing** — https://freesound.org/people/swuing/sounds/38873/
- “Squeaky footstep.wav” by **ceberation** — https://freesound.org/people/ceberation/sounds/235524/

两者均以 Creative Commons Attribution 3.0（https://creativecommons.org/licenses/by/3.0/）发布；本项目仅做了截取静音与响度归一化，未改变音效内容。

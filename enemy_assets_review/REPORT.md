# v2.4 敌人 3D 素材调研（待确认，不改代码）

> 调研日期：2026-12-27。本轮**只搜集 / 下载 / 实机渲染预览，没有修改 `src/`、`resources/` 或任何游戏数据，也没有把素材接入游戏**。
> 所有候选文件都在 `enemy_assets_review/` 下；预览图是用本项目自己的 `bin/Release/raylib.lib`（raylib 6.5-dev）实际加载 GLB、应用骨骼动画后用 `DrawModel` 渲染的，不是素材站宣传图。
>
> **后续（同日）：用户已确认“肯定要僵尸”，选择本报告的方案 B（vinish.dev Zombie 系列，CC BY 4.0）。正式接入已完成**：`resources/models/enemies/{walker,rotten,runner,bloated,brute}.glb`、`src/enemy3d.c`、6 个原型 / 18 个出生点、三种攻击（melee/slam/spit），详见根 `README.md` 的 v2.4 段与 `resources/DEVELOPMENT_NOTES.md`。本报告保留为素材评审存档。

## 0. 先说结论

| 方案 | 素材 | 许可 | 实机预览 | 结论 |
|---|---|---|---|---|
| **A（推荐）** | KayKit：Skeletons 1.1 + Character Animations 1.1 + Mystery Monthly 里的暗黑奇幻角色（Black Knight / Monstrosity / Witch / Marksman / Vampire / Orc Brute …） | **CC0 1.0** | 见 `previews/sheet_k_*.png` | 素材完整、可实机跑通：多个敌人、贴图内嵌、4.6k–12.3k 三角面、每个角色都能套用包含 Idle / Walk / Run / 近战 / 远程（弓、枪、魔法、召唤）/ Hit / Death 的动画库。**唯一需要你拍板的是画风：Q 版（大头小身）低多边形。** |
| **B（写实备选）** | vinish.dev Zombie 系列 12 个僵尸（Walker / Runner / Brute / Crawler …） | **CC BY 4.0**（需署名） | `previews/sheet_v_walker.png` | PS2 风格的写实血腥僵尸，8 条动画含 **Idle / Walk / Run / Attack / Bite / Hit / Death / Scream**，状态最全；但**现代服装**（衬衫牛仔裤）、**83k 三角面**（对逐帧 CPU 蒙皮偏重）、**全部是近战**（Attack / Bite），没有远程型。 |
| C（仅参考） | Lowbit Lab · Free PSX Horror NPCs Sampler | CC0 | 未下载 | PS1 味最对，但 6 个角色**只有 idle / walk / attack 3 条动画，没有受击 / 死亡**，不满足你的核心要求，未列为候选。 |

**需要你确认**：选 A、选 B，还是“再找更暗黑写实的别的素材”（我也可以继续找，但同类免费可商用、带完整 Hit/Death 的写实素材明显更少）。确定方向后再改代码。

---

## 1. 现有代码对敌人的硬约束（为什么素材要这样挑）

- `src/enemy.c → Enemy_GetFrame` 现在完全按 **8 方向列 × 7 状态行** 的像素图集取格：行 0 待机、1..4 行走、5 受击/倒地、6 攻击；`EST_DYING` 按 0.10s 一帧取 `(5, 0..5)`，`EST_DEAD` 取 `(5,5)`。这是**对现有 enemy_guard / enemy_elite 图集写死的**，换成 3D 模型后必然要重写动画驱动（`LoadModelAnimations` / `UpdateModelAnimation` 或离线烘焙）。
- `resources/defs/enemies.json` 的 `sheet` 是 8×7 图集；`g_enemyDefs[].boss/painSound/...` 是原型字段，可复用。
- 现有状态机有 6 个状态：`EST_IDLE / EST_CHASE / EST_ATTACK / EST_PAIN / EST_DYING / EST_DEAD`，并且**每个敌人只有一种攻击方式（点射）**。
- 所以新素材应至少覆盖：**Idle、移动（Walk / Run）、Attack、Hit（受击）、Death（倒地 / 尸体）**。下表里的两个可选方案都覆盖了这些。

### 状态 → 动画 clip 对照（KayKit 方案，均为库中真实 clip 名）

| 现有 `EnemyState` | 建议 clip（Rig_Medium） | 时长 |
|---|---|---|
| `EST_IDLE` | `Idle_A` / `Idle_B`（骷髅专用 `Skeletons_Idle`） | 1.07s / 2.13s |
| `EST_CHASE` | `Running_A` / `Running_B` / `Walking_A` | 0.80s / 1.07s |
| `EST_ATTACK`（近战） | `Melee_1H_Attack_Chop` / `Melee_1H_Attack_Slice_Diagonal` / `Melee_1H_Attack_Stab` / `Melee_2H_Attack_Chop` … | 1.0–1.6s |
| `EST_ATTACK`（魔法） | `Ranged_Magic_Raise` → `Ranged_Magic_Shoot`（蓄力 + 发射）；`Ranged_Magic_Spellcasting_Long`；`Ranged_Magic_Summon` | 2.10s → 0.93s / 2.53s / 4.30s |
| `EST_ATTACK`（弓 / 枪） | `Ranged_Bow_Draw` → `Ranged_Bow_Release`；`Ranged_1H_Shoot`；`Ranged_2H_Shoot` | 1.33s → 1.33s / 1.07s |
| `EST_PAIN` | `Hit_A` / `Hit_B` | 0.67s / 0.87s |
| `EST_DYING` | `Death_A`（0.80s）/ `Death_B`（2.63s）；骷髅专用 `Skeletons_Death`（2.0s） | — |
| `EST_DEAD` | `Death_A_Pose` / `Death_B_Pose`（0 时长定格姿势）；或用 Death 末尾帧 | — |
| 出生（新增） | `Spawn_Ground` / `Spawn_Air`；骷髅 `Skeletons_Awaken_Standing` / `Skeletons_Awaken_Floor` / `Skeletons_Spawn_Ground` | 1.0–3.57s |

> `Hit_A / Hit_B / Death_A / Death_B / Idle_A / Idle_B` 在 `Rig_Medium_General.glb`；`Running_A` 等在 `Rig_Medium_MovementBasic.glb`；近战在 `Rig_Medium_CombatMelee.glb`；远程在 `Rig_Medium_CombatRanged.glb`；骷髅专属在 `Rig_Medium_Special.glb`。Rig_Large 的库命名略不同（`Melee_2H_Attack` / `Melee_Unarmed_Smash` / `Melee_2H_Slam` …），见下。

---

## 2. 方案 A：KayKit（CC0 1.0，推荐）

### 2.1 来源与许可

- 作者：**Kay Lousberg**（KayKit，https://www.kaylousberg.com ）。
- 官方入口：Skeletons 1.1 · https://kaylousberg.itch.io/kaykit-skeletons ；Character Animations 1.1 · https://kaylousberg.itch.io/kaykit-character-animations ；Adventurers 2.0 · https://kaylousberg.itch.io/kaykit-adventurers ；Mystery Monthly 系列为作者的 Patreon 月度赠品，收录于官方合集 *The Complete KayKit Collection v6*。
- 本机环境直连 itch.io 超时，实际下载用的是公开镜像 [`GeorgeQLe/assets-kaykit-3d-characters`](https://github.com/GeorgeQLe/assets-kaykit-3d-characters)（完整 KayKit Collection v6 的整理仓库）里的原始 GLB 文件；**许可原文见 `kaykit/KayKit-CC0-License.txt`**（“License: Creative Commons Zero, CC0 … free to use in personal, educational and commercial projects … 如需署名可写 ‘Kay Lousberg, www.kaylousberg.com’（非强制）”）。仓库 README 与 manifest 也逐项标 `CC0-1.0`。
- 结论：**CC0，可商用、可修改、可随仓库分发，无需署名**；建议在 README 致谢里写 Kay Lousberg。

### 2.2 角色候选（全部 23 根骨、贴图内嵌、无内嵌动画，动画来自下面的库）

| 文件（`kaykit/`） | 定位 | 三角面 | 高（约） | 贴图 | 画风 |
|---|---|---:|---:|---|---|
| `Skeleton_Warrior.glb` | **骷髅战士 · 近战劈砍**（推荐主力） | 5,934 | 2.17 m | 1 张内嵌 | Q 版骷髅（牛角盔 + 围巾） |
| `Skeleton_Rogue.glb` | 骷髅盗贼 · 快速刺击 | 5,278 | 2.17 m | 1 | Q 版兜帽骷髅 |
| `Skeleton_Mage.glb` | **骷髅法师 · 远程魔法**（法杖 / 法术） | 4,588 | 2.17 m | 1 | Q 版巫师帽骷髅 |
| `Skeleton_Minion.glb` | 小骷髅杂兵 · 徒手 | 5,288 | 2.17 m | 1 | Q 版白骨骷髅 |
| `Necromancer.glb` | **死灵法师 · 召唤 / 暗魔法**（可做精英） | 6,032 | 2.44 m | 1 | Q 版长须亡灵法师 |
| `Skeleton_Golem.glb` | **骸骨巨像 · 重击 / 震地**（Rig_Large） | 5,822 | 4.23 m | 1 | Q 版重甲巨型骷髅 |
| `BlackKnight.glb` | **黑骑士 · 重甲近战**（Rig_Large） | 8,696 | 4.69 m | 1 | 暗蓝铠甲 + 红羽 + 紫披风 |
| `Monstrosity.glb` | **血肉巨怪 · 徒手重砸**（Rig_Large） | 10,898 | 4.11 m | 1 | 棕色皮衣怪物，最像“怪物”的一个 |
| `Marksman.glb` | **神射手 · 远程枪 / 弩**（Rig_Medium） | 7,655 | 2.22 m | 3 | 橄榄绿兜帽 + 发光绿眼护目镜 |
| `OrcBrute.glb` | 兽人蛮兵 · 重型劈砸（Rig_Large） | 12,314 | 4.19 m | 1 | 绿色红纹兽人 |
| `Vampire.glb` | 吸血鬼 · 近战爪击 / 近身 | 6,004 | 2.22 m | 1 | 红礼服 Q 版伯爵 |
| `Witch.glb` | 女巫 · 远程魔法（配色较亮） | 6,210 | 2.62 m | 1 | 橙帽粉发女巫 |
| `Tiefling.glb` | 提夫林 · 远程施法 | 9,040 | 2.34 m | 1 | 红肤蓝绿发 Q 版 |
| `Werewolf_Wolf.glb` / `Werewolf_Man.glb` | 狼人（狼形 / 人形）· 近战 | 3,684 / 3,408 | 2.30 / 2.31 m | 1 / 1 | 狼头 / 狼人 |
| `OrcRaider.glb` | 兽人掠夺者（**该文件没有贴图，仅几何 + 材质色**，仅作备选） | 5,849 | 2.46 m | 0 | 低模兽人 |
| `Monster.glb` | 万圣节怪兽装（不推荐，像服装道具） | 3,776 | 2.44 m | 1 | 绿色怪兽连体衣 |

**没有下载/没有列出的**：Adventurers 2.0（Knight / Mage / Ranger / Rogue / Barbarian / Druid / Engineer）是同一套 Q 版“英雄”画风，适合当远程弓手 / 施法者，但更偏“正派冒险者”；如需要可补下。**所有角色 GLB 本身都不带武器**：KayKit 把剑 / 斧 / 法杖 / 弓 / 弩 / 盾等做成独立 glTF（如 `Skeleton_Blade.gltf`、`Skeleton_Staff.gltf`、`Skeleton_Crossbow.gltf`），要挂到 `handslot.l / handslot.r` 骨骼上；**本轮预览均未挂武器**（所以图上都是空手挥击的姿势）。

### 2.3 动画库（`kaykit/Rig_*.glb`，均 CC0）

| 文件 | 适用 | clip 数 | 覆盖 |
|---|---|---:|---|
| `Rig_Medium_General.glb` | 2.17–2.6 m 的角色 | 15 | `Idle_A/B, Hit_A/B, Death_A/B (+Pose), Spawn_Air/Ground, Interact, PickUp, Throw, Use_Item` |
| `Rig_Medium_MovementBasic.glb` | 同上 | 11 | `Walking_A/B/C, Running_A/B, Jump_*` |
| `Rig_Medium_MovementAdvanced.glb` | 同上 | 13 | `Crawling, Crouching, Dodge_*, Sneaking, Running_HoldingBow/Rifle, Running_Strafe_*, Walking_Backwards` |
| `Rig_Medium_CombatMelee.glb` | 同上 | 22 | `Melee_1H_Attack_Chop / Slice_Diagonal / Slice_Horizontal / Stab / Jump_Chop`；`Melee_2H_Attack_Chop / Slice / Spin / Spinning / Stab`；`Melee_Block*`；`Melee_Unarmed_Attack_Kick / Punch_A`；`Melee_Dualwield_Attack_*` |
| `Rig_Medium_CombatRanged.glb` | 同上 | 20 | `Ranged_1H_Aiming/Shoot/Shooting/Reload`；`Ranged_2H_Aiming/Shoot/Shooting/Reload`；`Ranged_Bow_Idle/Draw/Release/Aiming_Idle`；`Ranged_Magic_Raise/Shoot/Spellcasting/Spellcasting_Long/Summon` |
| `Rig_Medium_Special.glb` | 骷髅专属 | 15 | `Skeletons_Awaken_Floor/Long, Awaken_Standing, Spawn_Ground, Death, Death_Resurrect, Death_Pose, Idle, Inactive_Floor_Pose, Inactive_Standing_Pose, Taunt, Taunt_Longer, Walking` |
| `Rig_Medium_Simulation.glb` | 同上 | 14 | `Lie_Down/Idle/StandUp, Sit_*, Cheering, Waving …`（非战斗） |
| `Rig_Medium_Tools.glb` | 同上 | 29 | 砍柴 / 挖矿 / 钓鱼 / 锤子 / Lockpick 等（本轮用不到） |
| `Rig_Large_General.glb` | 4 m 以上的大型角色（Golem / BlackKnight / OrcBrute / Monstrosity） | 6 | `Idle_A/B, Hit_A, Death_A (+Pose), T-Pose` |
| `Rig_Large_MovementBasic.glb` | 同上 | 3 | `Walking_A, Running_A` |
| `Rig_Large_MovementAdvanced.glb` | 同上 | 5 | `Dodge_*` |
| `Rig_Large_CombatMelee.glb` | 同上 | 16 | `Melee_1H_Slash/Stab, Melee_2H_Attack/Idle/Slam, Melee_Block*, Melee_Dualwield_Slash*, Melee_Unarmed_Idle/Kick/Punch/Smash` |
| `Rig_Large_Simulation.glb` | 同上 | 2 | `Flexing` |

> 没下 `Rig_Large_Special.glb`（镜像 403，文件不可用，已删）；大型敌人目前没有大型专属魔法 / 受击 B 等，用 General + CombatMelee 已足够做“重装近战”。Rig_Large 没有 CombatRanged 库 —— **大型敌人做近战，远程交给 Rig_Medium 的法师 / 女巫 / 神射手 / 死灵法师**。

### 2.4 建议的首批敌人组合（若选 A）

| 敌人（`enemies.json` id 建议） | 模型 | 类型 | 攻击方式（与其他敌人不同） | 动画映射 |
|---|---|---|---|---|
| `skeleton_warrior` 骷髅战士 | `Skeleton_Warrior.glb` | 近战步兵（HP 中） | 举剑劈砍（短前摇） | General `Idle_A`/`Hit_A`/`Death_A` + MovementBasic `Running_A` + CombatMelee `Melee_2H_Attack_Chop` |
| `crypt_mage` 墓穴法师 / `skeleton_mage` | `Skeleton_Mage.glb` | 远程法系 | **发射魔法弹**（可做可躲的投射物）；`Ranged_Magic_Raise` 蓄力 → `Ranged_Magic_Shoot` 发射 | General + MovementBasic `Walking_A` + CombatRanged |
| `bone_colossus` 骸骨巨像 或 `black_knight` 黑骑士 | `Skeleton_Golem.glb` / `BlackKnight.glb` | 重型近战（精英 / BOSS 候补） | **重砸 / 震地**（慢前摇、大伤害、大范围），与步兵劈砍区分 | Rig_Large_General `Idle_A`/`Hit_A`/`Death_A` + Rig_Large_MovementBasic `Running_A` + Rig_Large_CombatMelee `Melee_2H_Attack` / `Melee_2H_Slam` |
| `necromancer` 死灵法师（可选精英） | `Necromancer.glb` | 召唤师 | **召唤小骷髅 / 蓄力暗魔法**（`Ranged_Magic_Summon` / `Ranged_Magic_Summon` 4.3s） | General + MovementBasic + CombatRanged |
| `marksman` 神射手（可选） | `Marksman.glb` | 远程物理 | **弩 / 短枪射击**（`Ranged_2H_Shoot`，可加装填 `Ranged_2H_Reload`） | General + MovementBasic `Walking_A` + CombatRanged |

这批里至少有 **3 种攻击逻辑**：近战劈砍、跟踪 / 直线魔法弹、重砸（近身 AOE），如加神射手再多一种“带弹道的远程物理弹”。`EST_PAIN` 统一用 `Hit_A`（可选 `Hit_B`），`EST_DYING` 用 `Death_A`，`EST_DEAD` 定格 `Death_A_Pose` 或 Death 最后一帧。现有 `Enemy_GetFrame` 的 8 方向选列逻辑将废弃，改为模型自身旋转 + 3D 动画；这是后续代码工作，本轮没做。

### 2.5 我实际验证过的技术点（重要）

1. **角色文件本身没有动画**：6 个 Skeleton / Necromancer / BlackKnight 等全部 `animations: NONE`；动画在独立的 `Rig_Medium_*.glb` / `Rig_Large_*.glb` 里。角色的 23 根骨与动画模型的 23 根骨**同名但顺序不同**（例：`Skeleton_Warrior` 的顺序是 `root,hips,spine,chest,upperarm.r,…`，`Rig_Medium_General` 是 `root,hips,upperleg.l,…,spine,chest,head,…`）。raylib 6.5 `UpdateModelAnimation` 按**骨骼下标**写姿态 → 直接套用会把角色打成“瘫倒 / 折叠”。
2. **`IsModelAnimationValid()` 会误报**：未重映射时它仍然返回 `15 / 15 valid`（只比了数量 / 结构，没比名字），不能拿它当“动画可用”的依据。必须按 `model.skeleton.bones[i].name` 与动画骨架的关节名做重映射（或离线把库动画烘焙进每个角色）。
3. **按名字重映射后完全正常**：`preview_raylib.c` 的 `RemapAnimations()` 把每个 keyframe 按角色骨骼顺序重排；日志 `remap: matched 23 / 23 character bones by name`。本报告所有 `sheet_k_*.png` 都是在 raylib 里加载真实 GLB + 重排后的库动画、调用 `UpdateModelAnimation` 后 `DrawModel` 渲染的。**也就是说素材本身合格、可在这个引擎里跑**；集成时要么在 C 里做同样的映射，要么用脚本预烘焙（相同工作量级）。
4. **体型 / 比例**：模型以米为单位，草原型约 2.17–2.62 m，大型 4.1–4.7 m；地面在 y≈0（`Skeleton_Rogue` 的 bind pose 包围盒下沿 -1.12 是因为有垂到地面下的部件，运行时以脚底对齐即可，预览图中站在地面正常）。已确认原朝向为 **+Z**（预览相机放在 +Z 一侧时看到正面）。
5. **贴图**：每个角色 1 张内嵌 PNG（Marksman 3 张），无外部依赖；raylib 的默认材质就能显示（预览图即为默认 shader，无额外灯光/后期）。
6. **兼容性**：raylib 6.5 `LoadModel` / `LoadModelAnimations` / `UpdateModelAnimation` 已实测可加载所有上述角色与动画库。`ModelAnimation` 在 6.5 里的字段是 `keyframeCount / keyframePoses`（没有 `frameCount / fps`）；glTF 动画按 60fps 重采样，`frame = time * 60`。现有 `src/assets3d.c` 只做了静态模型，不处理动画，需扩展（本轮未改）。

### 2.6 方案 A 的风险 / 你可能不满意的地方

- **画风是最大问题**：KayKit 是低多边形 Q 版（大头、大眼、明亮蓝紫配色），和现在的 640×400 暗黑复古像素场景（写实贴图 + 低分辨率）**不是同一美术路线**。BlackKnight / Monstrosity / Necromancer / Vampire 已经是最“暗黑”的几个，但依然是可爱比例（见预览图）。如果必须“吓人 / 像 DOOM 恶魔”，KayKit 可能不合格。
- 如果只是先让敌人“站起来、有动作”，KayKit 的性价比最高：素材小（角色 0.2–0.75 MB，库 0.6–1.5 MB）、面数低（4.6k–12.3k）、CC0、动画状态覆盖最全。
- 可尝试的缓解：引擎里压暗贴图 / 加偏冷色 tint、加强火光轮廓、提高对比度；但比例改不了。

---

## 3. 方案 B：vinish.dev Zombie 系列（CC BY 4.0，写实备选）

- 来源：https://vinish.dev/free-3d-models/zombies （2026-12-27 访问）。全部由 vinish.dev 自制，**CC BY 4.0**：“Free for commercial games under Creative Commons Attribution 4.0 (CC BY 4.0). Just credit vinish.dev.” 页面每张卡给出可直接复制的署名行，Walker 的为：`"Zombie Walker" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0`。需在 README / 致谢里新增一条署名（现有仓库已有 CC-BY 3.0 素材，不冲突，只是不再全是 CC0）。
- 12 个模型（全部为 65/66 骨 Mixamo 命名骨架、贴图内嵌 JPEG、GLB 可直接下）：

| 模型 | 三角面 | 体积 | 尺寸（宽×深×高） | clips |
|---|---:|---:|---|---|
| Zombie Walker | 83,292 | 3.6 MB | 1.85 × 0.36 × 1.80 m | 8 |
| Zombie Brute | 64,708 | 3.0 MB | 2.44 × 0.43 × 2.07 m | 8 |
| Zombie Runner | 85,780 | 3.6 MB | 1.68 × 0.34 × 1.71 m | 8 |
| Zombie Crawler（无腿） | 79,146 | 3.3 MB | 1.86 × 0.28 × 1.17 m | 6 |
| Zombie Bloated | 78,382 | 3.3 MB | 1.80 × 0.37 × 1.75 m | 8 |
| Zombie Rotten | 59,721 | 2.6 MB | 1.84 × 0.29 × 1.78 m | 8 |
| Zombie Soldier / Worker / Nurse / Prisoner / Woman / Office Worker | 74k–91k | 3.1–3.9 MB | ≈1.8–1.9 m | 8 |

- **Walker 实测的 8 条动画**（`inspect_glb.py`）：`Idle` 4.0s、`Walk` 1.9s、`Run` 0.72s、`Attack` 1.4s、`Bite` 1.7s、`Hit` 0.9s、`Death` 3.0s、`Scream` 2.6s。**受击 `Hit` 与两种近战 `Attack` / `Bite` 都齐**，是这批候选里状态覆盖最接近理想表的。
- 状态 → clip：Idle→`Idle`；CHASE→`Walk`/`Run`；ATTACK→`Attack` 或 `Bite`（可以让 Walker 用 Attack、Runner 用 Bite 做差异；Brute 慢重击、Crawler 低矮扑咬）；PAIN→`Hit`；DYING→`Death`；DEAD→Death 末帧定格；`Scream` 可用于警觉 / 出场。
- 预览：`previews/sheet_v_walker.png`（由 raylib 实际渲染：Idle / Walk / Attack / Bite / Hit / Death 六格）。
- **实机验证踩到的坑**：本仓库的 raylib 构建 `config.h` 默认 `SUPPORT_FILEFORMAT_JPG 0`，Vinish 的 GLB 内嵌的是 JPEG 贴图 → 直接加载出现大量 `WARNING: IMAGE: Data format not supported / Failed to load image data`，模型无贴图。`tools/glb_jpeg_to_png.py` 把 GLB 里 9 张 JPEG 重编码成 PNG 并重指向 bufferView（几何 / 骨骼 / 动画不动），生成 `vinish/zombie-walker-png.glb`（5.63 MB）后正常加载、无警告。**集成时要二选一**：重编 raylib 打开 `SUPPORT_FILEFORMAT_JPG`，或离线批量转 PNG（推荐后者，不动 vendor）。
- 风险：
  - **现代服装**：蓝衬衫 / 牛仔裤 / 运动鞋 / 护士服等，与中世纪“黑曜堡”世界观冲突（可解释为被诅咒的异界来客 / 附属墓地爬出来的现代尸体，但需要你接受）。
  - **高模**：单个 6–9 万三角面；raylib 的 `UpdateModelAnimation` 是 CPU 蒙皮逐帧上传顶点。放 10 个僵尸对帧率的影响需要先做性能测试，可能要减面或限制同屏数量。
  - **攻击方式同质**：全部是近战，只有 `Attack` / `Bite` 动作上的差别，没有远程。若选 B 做“多种攻击方式”，需要另配一个远程敌人（可混 KayKit 法师，但画风混搭）或由引擎给它设计“吐酸 / 投掷”技能（动作没有对应 clip，只能复用 Attack）。
  - **许可**：CC BY 4.0 必须署名（页面给了标准署名行）；相对现有素材的 CC0 更麻烦一点。

---

## 4. 看过但排除的素材（省得你再花时间）

| 素材 | 许可 | 排除原因 |
|---|---|---|
| **Lowbit Lab · Free PSX Horror NPCs Sampler**（6 个 PS1 恐怖角色：僵尸 / 护士 / 警察 / 亡灵犬 / 瓷娃娃 / 兜帽人；496–668 三角面，128×128 图集） | CC0 | 风格与 PS1 低模最贴合，但**只有 idle / walk / attack 3 条 24fps 动画，没有受击、死亡**；付费完整包里才有更多角色，不符合“多种状态帧 / 受击动画”的要求。https://lowbitlab.itch.io/free-psx-horror-npcs-sampler |
| **Quaternius · Animated Monster Pack**（Skeleton / Bat / Dragon / Slime） | CC0 | 实测（`previews/rejected/sheet_q_*.png`）：扁色、无贴图、造型极简（Skeleton 是一堆分离棕色块）；Skeleton / Slime 没有 Hit；Zombie GLB 在 raylib 6.5 里蒙皮直接“炸开”；Dragon 颜色过暗（近黑）。只适合当占位。 |
| **Quaternius · Animated Zombie Pack**（Zombie / ZombieSmooth，2116 三角面，41 骨，6 clips） | CC0 | 在 raylib 6.5 下蒙皮炸开 + 无贴图（白色）；`Idle 5.5s / Attack 3.8s` 节奏过长；无 Hit。 |
| **Quaternius · RPG Character Pack**（Warrior / Ranger / Wizard / Rogue / Cleric / Monk；3.8k–6.7k 面，32 骨，11–15 clips，含 RecieveHit / Death / Sword_Attack / Bow_Attack / Spell1/2） | CC0 | 动画集其实最理想（单个 GLB 内嵌全套状态）；但 HF 镜像的 GLB **丢失了贴图**（材质只有名字 `Warrior_Texture`，无 image），渲染全白；官方包（OpenGameArt `rpg_characters_-_nov_2020.zip`，12.85 MB）只有 FBX / OBJ / Blend，**没有 glTF**，需要 Blender 才能带贴图转 GLB（本机没有 Blender）。另外也是 Q 版四头身风格。若你愿意接受这套，我可以装 Blender/写脚本烘焙后再评估（工作量比 A 大）。 |
| **CSAF · PSX Characters Sampler**（19/46 个 PS1 风格角色，45 条共享动画，含受击 / 死亡） | 自定义（禁转售 / 再分发原始素材） | 风格和动画最对路，但许可不允许把模型 / 贴图 / 动画再分发；公开 GitHub 仓库托管这套文件有侵权风险。且页面自述贴图由 AI 生成，与当前 README“没有任何 AI 生成内容”的声明冲突。排除。 |
| **Gobkit Minion Pack**（8 个低模小怪） | CC0 | 只有 `idle / attack / dead`，没有受击；仓库里是单条混合轨（要按帧段切）；自动生成向素材，质量与来源不透明。 https://github.com/Ariescar/gobkit-free-assets |
| **founden-bot · Orc Cook / War Boar** | CC0 | README 明说由 AI 3D pipeline 生成；Orc Cook 有 walk/idle/run/attack/hurt，War Boar 只有 walk；仅 1 个可用角色，且 AI 生成与仓库声明冲突。 |
| vinish.dev 的 Wolf / Bear 等动物 | CC BY 4.0 | 下载 Wolf 检查：只有 Idle / Walk / Run 3 条，**没有攻击 / 受击**，且不是 skinned 网格（节点动画），排除。 |

---

## 5. 预演图索引与素材清单

所有 sheet 都在 `previews/`：

- KayKit 骷髅：`sheet_k_warrior.png`（近战 2H 劈砍）、`sheet_k_mage.png`（Ranged_Magic_Shoot）、`sheet_k_rogue.png`、`sheet_k_golem.png`（Melee_2H_Attack）、`sheet_k_necromancer.png`（Ranged_Magic_Summon）、`sheet_k_minion` 未单独出图（可补）。
- KayKit Mystery 暗黑系：`sheet_k_blackknight.png`、`sheet_k_monstrosity.png`、`sheet_k_orcbrute.png`、`sheet_k_vampire.png`、`sheet_k_witch.png`、`sheet_k_marksman.png`、`sheet_k_werewolf.png`、`sheet_k_tiefling.png`。
- vinish 僵尸：`sheet_v_walker.png`。
- 已排除素材的实机渲染：`previews/rejected/sheet_q_*.png`（Quaternius）。

素材文件：

- `kaykit/`：6 个 Skeleton 包角色 + 11 个 Mystery Monthly 角色 + 13 个可用动画库 + `KayKit-CC0-License.txt` + 官方 Skeleton 包预览图 `kaykit_skeletons_official_preview.png`。
- `vinish/`：`zombie-walker.glb`（原始下载，JPEG 贴图，raylib 当前构建缺 JPG 支持时无法显示贴图）与 `zombie-walker-png.glb`（PNG 贴图版，预览用，5.63 MB）。

工具（可复现，全部在 `tools/`，未进游戏构建）：

- `inspect_glb.py`：纯标准库解析 GLB，输出三角面 / 骨骼名 / clip 名 / 时长 / 贴图 / 包围盒。
- `preview_raylib.c`：独立 raylib 渲染器（`LoadModel` + `LoadModelAnimations` + 按骨名重排 + `UpdateModelAnimation` + `DrawModel`），生成逐帧 PNG。本轮编译到 `bin/Release/preview_raylib.exe`（`bin/` 被 .gitignore 忽略，不计入仓库）。
  - 重编译：`gcc -O2 -std=c17 -DPLATFORM_DESKTOP -DGRAPHICS_API_OPENGL_33 -D_WIN32 -Ibuild/external/raylib-master/src enemy_assets_review/tools/preview_raylib.c bin/Release/raylib.lib -lwinmm -lgdi32 -lopengl32 -o bin/Release/preview_raylib.exe`
- `make_sheets.py`：定义各 sheet 的 clip / 时间点 / 标题，调用上面的 exe 并用 Pillow 拼图。用法：`python enemy_assets_review/tools/make_sheets.py k_warrior v_walker`（无参数渲染全部）。
- `glb_jpeg_to_png.py`：把 Vinish GLB 的内嵌 JPEG 转成 PNG 并重写 GLB（预览 / 后续集成用）。
- `bench_raylib.c`：独立的小基准（本机 `bin/Release/bench_raylib.exe`），测 `UpdateModelAnimation` 在 1 / 4 / 8 / 12 个实例时的 CPU 蒙皮耗时；v2.4 接入时用它 + autoshot 真实帧循环确认 18 只可稳 60fps（16.75ms/帧带 VSync）。

**复现提示**：`preview_raylib.exe` 放在 `bin/Release/` 下时能初始化 GL；放在 `enemy_assets_review/tools/` 下运行时 GLFW 报 65544，原因未深究（与素材无关）。所有预览图由该 exe 实际渲染，未做手工修图（仅用 Pillow 裁剪 / 拼图 / 加文字标题）。

---

## 6. 等待你确认的问题

1. **画风方向**：A（KayKit，CC0，Q 版但角色 / 动画最全，推荐先做）？B（vinish 写实僵尸，CC BY 4.0，仅近战）？还是“都不够暗黑，继续找写实暗黑系”（我会继续找，但可能只能接受 FBX 转换或缺少部分状态）？
2. 若选 A：首批是否就按 **骷髅战士（近战劈砍） + 骷髅法师（魔法弹） + 骸骨巨像 / 黑骑士（重砸） + 死灵法师（召唤，可选）** 这 3–4 个做？要不要给近战角色挂 KayKit 的武器（剑 / 法杖 / 斧，需要额外附件）？Q 版比例能不能接受（我会在接入时压暗 / 调 tint 贴近暗黑城堡）？
3. 若选 B：能接受现代服装 + CC BY 4.0 署名 + 约 6–9 万面（先做减面 / 同屏上限测试）吗？要不要同时保留一个 A 方案里的法师做远程？
4. 是否同意把这份 `enemy_assets_review/`（约 30 MB）随仓库 commit 作为素材评审存档？（本轮已把它作为独立归档 commit 提交，`src/`、`resources/` 一个字没动；确认后我再把选中的素材迁进 `resources/` 并开始改代码。）

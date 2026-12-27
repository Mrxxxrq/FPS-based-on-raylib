# 内容包与引擎边界（v2）

> 原则：**引擎（`src/`）只实现机制，内容（`resources/`）定义“这款游戏是什么”。**
> 关卡布局、敌人 / 武器数值、道具与掉落、拾取物、规则、文案、贴图与配色、光照参数
> 都可能在后继版本改变——它们应只改资源，不改、不重编译引擎。
> 引擎侧的固定数组上限（`game.h` 的 `MAX_WEAPONS` 等）只是性能 / 存储边界，不代表内容数量。

## 1. 入口与加载顺序

`src/content.c` 在 `Assets_Load()` 最开头读取 `resources/game.json`：

```json
{
  "format": "obsidian-content-pack", "version": 2,
  "level": "levels/obsidian_keep.json",
  "weapons": "defs/weapons.json",
  "enemies": "defs/enemies.json",
  "pickups": "defs/pickups.json",
  "props": "defs/props.json",
  "loot": "defs/loot.json",
  "rules": "defs/rules.json",
  "models": "defs/models.json",
  "locale": "locale/zh-CN.json"
}
```

`Content_Load()` 依次加载：locale → weapons → pickups（按 id 引用 weapon）→ loot（引用 pickup / weapon id）
→ enemies（引用 loot id、音效 key、model 路径、clip 名）→ props（引用 loot id、关卡材质名、可选 model id）→ rules（引用 weapon id、door id）
→ `Assets3D_LoadManifest(models)`（道具用静态 3D 模型注册表，当前可为空）→ `Enemy3D_LoadAll()`（加载 `enemies.json` 的 3D 僵尸模型与骨骼动画，解析 clip 下标 / 时长）。
随后 `Level_ReloadLayoutAndSpawn()` 调 `World_LoadLevel(Content_LevelPath())`，读取关卡并按原型实例化。
每次重开一局只重读关卡与实例化，不重读原型、不重载贴图。

加载后在日志中可见一行汇总：

```
Content pack loaded: locale=… weapons=… enemies=… pickups=… propTypes=… lootTables=… objectives=…
Level loaded: 23 materials, 119 brushes, 4 doors, 48 lights, 45 prop defs, 19 pickups, 18 enemies
```

## 2. 引擎认识什么 vs 内容决定什么

| 领域 | 引擎（src）只提供 | 内容（resources）决定 |
|---|---|---|
| 世界几何 | 盒体 / 参数化楼梯的渲染与碰撞、射线、楼梯连续坡面、门动画、寻路网格反推 | `levels/*.json → brushes/doors`（尺寸、位置、材质、层高） |
| 材质与光照 | 材质槽、动态点光 / 冷色主光 / 环境光、法线贴图生成、曝光色调映射、接地阴影 | `materials{}`、`lights[]`、`atmosphere{}` |
| 武器 | 持枪状态机、开火 / 散布 / 换弹 / 切枪机制、准星绘制、视图模型动画档案 | `defs/weapons.json` 的属性、贴图、锚点、音效 key、准星与反馈参数 |
| 敌人 | AI 状态机（IDLE / CHASE / ATTACK / PAIN / DYING / DEAD）、BFS 寻路、视线、三种通用攻击（近战 melee / 砸地 slam / 喷吐酸液弹 spit）、受击 / 死亡流程、3D 蒙皮动画驱动（`enemy3d.c`） | `defs/enemies.json` 的原型数值、模型路径、clip 名、攻击类型与参数、掉落表；`models/enemies/*.glb` 模型文件 |
| 拾取物 | 5 种通用效果解释器（health / armor / ammo / weapon / sigil）、拾取判定、浮动绘制 | `defs/pickups.json` 的效果参数、贴图、大小、提示模板、颜色、音效 |
| 道具 | 盒体 / 圆柱网格、三向投影材质、受击 / 破坏 / 碎片流程、通用掉落表解释器；`"model"` 非空时改用导入的 3D 模型外观 | `defs/props.json` 原型 + `levels/*.json → props[]` 实例 + `defs/loot.json` + `defs/models.json` |
| 3D 模型资产 | `assets3d.c` 负责道具可选静态模型的注册表 / 懒加载；`enemy3d.c` 负责敌人蒙皮模型 + `LoadModelAnimations` + `UpdateModelAnimation` + `DrawModelEx` | `defs/models.json` 列出道具模型；`defs/enemies.json → model` 直接指向 `models/enemies/*.glb`；`models/enemies/SOURCES.md` 记录来源与许可 |
| 规则与目标 | 条件匹配器（doorOpen / doorClosed / relicsAtLeast / dev 开关） | `defs/rules.json`（开局、遗物与铁闸需求、目标提示顺序） |
| 界面 | 9-slice 绘制、HUD / 菜单布局、字体与配色方案 | `locale/zh-CN.json` 全部文案模板；`ui/` 贴图资源；`fonts/ui_glyphs.txt` |

反例（引擎里**不应**再出现的东西）：`"霰弹枪"` 这样的具体武器名与数值表、`ENEMY_INQUISITOR` 这种固定下标特判、
`LOOT_CRATE` 掉落分支、`"拾取 绷带 +15"` 这样的写死提示、`castle.map` 的字符含义、固定坐标的关卡布置。

## 3. 关卡格式（levels/*.json，单位米）

坐标：`+X` 东、`+Y` 上、`+Z` 南。`cell: 2.2` 与 `grid: [40,36]` 只用于敌人寻路格子（由几何反推），
不参与玩家碰撞；你可以把几何画在网格之外，只要保持一个 40×36 的可行走区域即可（超出地图边界的寻路格视为阻挡）。

```jsonc
{
  "format": "obsidian-keep-level", "version": 2,
  "atmosphere": {
    "ambientSky": [0.19,0.21,0.30], "ambientGround": [0.09,0.08,0.10],
    "keyDir": [-0.30,0.85,0.42], "keyColor": [0.22,0.25,0.34],
    "fogColor": [0.034,0.041,0.082], "fogStart": 10, "fogEnd": 58, "fogDensity": 0.86, "exposure": 2.3
  },
  "materials": {
    "wall_stone": { "texture": "wall_stone", "uvMeters": 2.2, "roughness": 0.86, "metalness": 0,
                    "normalStrength": 0.85, "emissive": 0, "tint": [1,1,1] }
  },
  "brushes": [
    { "role": "floor", "type": "box", "min": [28.6, -0.35, 26.4], "max": [59.4, 0, 52.8],
      "material": "floor_flag", "collide": true },
    { "role": "floor", "type": "stairs", "min": [41.8, 0, 17.6], "max": [46.2, 2.8, 24.2],
      "material": "floor_step", "steps": 12, "highSide": "north" },
    { "role": "trim", "type": "box", "min": [...], "max": [...], "material": "beam_wood", "collide": false }
  ],
  "doors": [
    { "id": "front_door", "kind": "wood", "min": [41.8,0,55.0], "max": [46.2,4.2,55.26],
      "material": "door_wood", "swing": 1, "openSeconds": 0.9, "navCells": [[19,24],[20,24]] },
    { "id": "gate", "kind": "gate", "min": [41.8,0,26.4], "max": [46.2,4.4,26.68],
      "material": "door_gate", "rise": 4.0, "openSeconds": 1.8, "navCells": [[19,11],[20,11]] }
  ],
  "lights": [
    { "style": "sconce", "pos": [38.5,1.95,63.954], "color": [1,0.714,0.478], "radius": 8.2,
      "intensity": 1.05, "scale": 1.0, "flicker": 0.14 },
    { "style": "fill", "pos": [44,4.7,3.74], "color": [0.518,0.647,1], "radius": 9.6,
      "intensity": 1.35, "flicker": 0 }
  ],
  "props": [ { "type": "crate", "pos": [36.3,0,71.5], "size": [1.05,1.05,1.05] } ],
  "pickups": [ { "kind": "sigil", "pos": [36.3,0.9,49.5] } ],
  "enemies": [ { "type": "guard", "pos": [40.7,0,47.3], "yawDeg": 200 } ],
  "zones": [ { "name": "古堡大厅", "min": [24.2,26.4], "max": [66.0,52.8] } ],
  "landmarks": [
    { "kind": "banner", "pos": [36.3,2.45,26.26], "size": [0.74,1.48] },
    { "kind": "portal", "pos": [44,2.83,2.21], "size": [1.72,2.30], "yawDeg": 0,
      "trigger": [44,2.8,4.29], "triggerRadius": 1.05 }
  ],
  "spawn": { "pos": [42.9,0,70.84], "yawDeg": 0 }
}
```

- `role=floor`：可行走面（顶面参与 `World_GroundY`），也可被射线命中；`solid`：墙 / 柱等实体盒；`ceiling`：天花板；`trim`：纯装饰（不参与碰撞，`collide:false`）。
- `type=stairs`：`min.y` 为低端高度、`max.y` 为高端高度；`highSide` 指定高端在哪一侧。视觉按 `steps` 生成台阶盒体；碰撞 / 地面 / 射线对连续坡面求交——所以玩家 / 敌人上下楼是平滑的。
- 门：`kind: wood` 生成两扇绕外门轴旋转的门板（`swing: 1/-1` 控制开向，门宽沿 X 或 Z 较长的轴自动判断）；`gate` 按 `rise` 上升。关闭的门参与碰撞 / 射线；`World_OpenDoor` 一开始就更新寻路（`navCells` 列出关闭时阻断的寻路格）。
- 光源：`sconce` / `brazier` 额外生成精灵火焰（`g_torches`），光源中心 = `pos.y + 0.95*scale`（sconce）或 `+1.15*scale`（brazier）；`fill` 只有光没有精灵。
- 地标 `landmarks[]`：`kind: banner` 是**面向相机**的 billboard 布片，不需要朝向字段；`kind: portal` 是**朝向固定**的墙挂拱门面片（不再随相机旋转），用 `yawDeg` 指定朝向（度；0 = 面向 +Z，90 = 面向 +X，180 = 面向 -Z，-90 = 面向 -X；即面片法线方向为 `(sin(yaw), 0, cos(yaw))`）。`pos` 是底边中心、`size` 是宽高（米）；`trigger` / `triggerRadius` 是胜利判定点与半径，和面片位置/朝向互相独立。贴在墙上时把面片放在墙面外约 0.01 m（圣所北墙内表面 z=2.2 → `z=2.21`），避免 z-fighting。想在另一面墙上开传送门：改 `pos` 并让 `yawDeg` 与墙面法线一致（面片只有正面可见）。
- 材质 `texture` 填写 `assets.c worldPaths[]` 的贴图短名（`wall_stone`、`floor_flag`、…，见 `WorldTexId` 枚举顺序）；`uvFit:true` 时每个面把贴图 0..1 贴满（彩窗 / 门）；法线贴图由对应漫反射贴图的亮度场在启动时自动生成。
- `props[]` 的 `type` 引用 `defs/props.json`；`pickups[].kind` 引用 `defs/pickups.json`；`enemies[].type` 引用 `defs/enemies.json`。三者都按 **id 字符串**，顺序无关。
- **`props[].pos` 是“中心 XZ + 底面 Y”**：`pos.y` 就是道具脚底接触面的高度（站在矮台上就写台面高度、叠放就写下面箱子的顶面高度），不是几何中心。引擎会按原型的 `shape`（box / cylinder）自动选择基本体并处理各自的网格 pivot，把关卡里写的高度当作底面来画；你不需要为圆柱类道具（油桶 / 火盆）额外加半个身高。

## 4. 原型定义文件（defs/*.json）

### weapons.json（数组顺序 = 槽位；上限 `MAX_WEAPONS=8`）

必填：`id, nameCN, nameEN, magSize, maxReserve, pellets, damage, spreadDeg, fireDelay, reloadTime, autoFire, range, recoilPitch, recoilYaw, headMult, sound`（音效 key：`pistol/shotgun/smg/…`）。
表现：`viewProfile`（`pistol | shotgun | smg`，选择引擎内置的换弹 / 上膛 / 泵动动画与准星习惯）、`sprites{idle,fire,fireB?,ui}`、`anchor`、`muzzleIdle`、`muzzleFire`、`muzzleFireB?`、`flashSize`、`muzzleTime/muzzlePower`、`shake`、`viewKick/fovKick`、`noiseRadius`、`fireVolume/impactVolume`、`comboTime`、`kick{x,y,roll,equipRoll,reloadDrop}`、`gunOffset`、`reticle{gap,spread,arm,color?}`。
`shake` 现在专指**开火镜头抖动冲量**（v2.3 起；受伤 / 击杀 / 铁闸用另一套通用抖动，互不覆盖）：每次开火把 `shake` 加到 `Player.fireShake`（上限 2.0），以 `exp(-8*dt)` 衰减；展示相机 `Player_GetCamera` 把它映射成 yaw 0.055 rad、pitch 0.045 rad、roll 0.020 rad、相机 X 0.010 m / Y 0.014 m 每单位的高频抖动，瞄准相机 `Player_GetAimCamera` 不含它。当前值 **手枪 0.40 < 冲锋枪 0.44 < 霰弹 1.35**，单发峰值约 1.16° / 1.28° / 3.95°；冲锋枪 0.085 s 连发的稳态冲量约 `0.44/(1-exp(-8*0.085)) ≈ 0.89`，即持续约 2.6° 的晃动。`damage` 是单颗弹丸伤害（霰弹还要乘 `pellets` 并按距离衰减，见 `ResolveFiring`）；当前 手枪 32、冲锋枪 18、霰弹 16×8（v2.3 由 22 / 13 / 11 上调）。

### enemies.json（数组顺序 = 原型下标；上限 `MAX_ENEMY_TYPES=8`）

**v2.4：敌人是 3D 蒙皮模型。** 模型在 `resources/models/enemies/*.glb`（来自 vinish.dev 的 Zombie 系列，**CC BY 4.0**，署名与修改说明见 [models/enemies/SOURCES.md](models/enemies/SOURCES.md)）：每只 66 根骨、6–9 万三角面、PNG 贴图内嵌、8 条动画内嵌（`Idle 4.0s / Walk 1.9s / Run 0.72s / Attack 1.4s / Bite 1.7s / Hit 0.9s / Death 3.0s / Scream 2.6s`，raylib 按 60fps 重采样）。旧的 8×7 图集字段（`sheet / aimTime / shotInterval / burst / spreadDeg / muzzleColor / shotPitch`）已整体移除，`Enemy_GetFrame / Enemy_GetTexture` 也已删除。

通用字段：`id, nameCN, hp, speed, scale, radius, height, attackRange, sightRange, damage, cooldown, alertVol, score, boss, tint[3], staggerThreshold, staggerChance, stagger{normal,head}, lootTable, model, anims{idle,move,attack,hit,death}, attackType, hitTime, attackAnimSpeed, hitAnimSpeed, moveAnimSpeed, lungeSpeed, slamRadius, projectileSpeed, splashRadius, sounds{alert,alertPitch?,attack?,attackPitch?,attackVol?,deathPitch?,pain}, deathMessageKey?, deathMessageColor?`。

| 字段 | 含义（v2.4） |
|---|---|
| `model` | 相对 `resources/` 的 GLB 路径，如 `models/enemies/walker.glb`；同一路径只加载一次（`abomination` 复用 `brute.glb`） |
| `anims` | 5 个状态对应的 clip 名：`idle`→IDLE（或 CHASE 原地等待）/ `move`→CHASE 移动 / `attack`→ATTACK / `hit`→PAIN / `death`→DYING 与 DEAD 定格。当前 6 个原型全部为 `Idle / Walk 或 Run / Attack 或 Bite / Hit / Death`；缺失会告警并退回 idle |
| `radius, height` | 玩家射线 / 酸液弹判定和移动碰撞用的竖直圆柱（米）；`height` 的 80% 以上算爆头。`scale` 只缩放模型视觉，不缩放这两个值（`abomination` 用 `scale 1.65` + 手写 `radius 0.90, height 3.42`） |
| `attackType` | **`melee`**：近身挥击（hitTime 时判定面前 ±80°、水平距离 ≤ `attackRange+0.35m`、通视的玩家）；**`slam`**：砸地 AOE（hitTime 时在面前 `slamRadius*0.35m` 落点，`slamRadius+0.25m` 内的同层玩家全部受伤 + 扬尘）；**`spit`**：远程吐酸（hitTime 时生成酸液弹，见下） |
| `hitTime` | 进入 ATTACK 后多少秒结算一次伤害 / 生成酸液弹（必须 < `durAttack / attackAnimSpeed`；实际动画时长由 clip 长度和 `attackAnimSpeed` 决定） |
| `attackAnimSpeed / hitAnimSpeed / moveAnimSpeed` | 攻击 / 受击 / 移动动画播放倍率（`实际时长 = clip 秒数 / 倍率`；移动倍率只影响脚步观感） |
| `lungeSpeed` | 攻击前摇期间朝玩家前冲的速度（m/s，`0` = 原地）；`runner` 用 5.2 做撕咬突进。前冲不会越过玩家（距离 >1.05m 才走，步长 ≤ dist−0.9） |
| `slamRadius` | SLAM 落点半径（米）。`brute` 3.0、`abomination` 4.3；玩家在 hitTime 前离开范围即可躲开 |
| `projectileSpeed / splashRadius` | SPIT 酸液弹初速（m/s）与命中 / 落地后的溅射半径（米）。`bloated` 12.5 / 1.9；酸液弹最多 32 枚，生命周期 6s，直击 / 溅射：离命中点 <0.6m 全额，否则 65% 伤害 |
| `staggerThreshold / staggerChance / stagger{normal,head}` | 受击硬直：爆头必定触发；单发伤害 ≥ 阈值必定触发；否则按 `staggerChance`%（0–100）随机。硬直期间播放 `hit` clip、本次攻击作废，`stateTimer` 到（head 取 `stagger.head`，否则 `stagger.normal`）回 CHASE |
| `sounds` | `alert`（必填，警觉音 key）、`alertPitch`（≤0 随机）、`attack?`（攻击命中帧音效，可省略；`bloated` 用 `enemy_shot` 低速低音模拟吐酸）、`attackPitch / attackVol`、`deathPitch`、`pain`（是否播受击音）。可用 key 见 `content.c → s_sfxBindings` |
| `cooldown` | 一次 ATTACK 结束后的等待（秒）。进入 CHASE 后若玩家仍在 `attackRange*0.92` 内且冷却未完：原地待机等下一次攻击；否则继续接近 |
| `boss` | 为 true 时：`Enemy_GetBoss()` 返回它；`deathMessageKey` 文案在死亡时通过 `FX_Message` 播报；`score` 照常累计 |

`boss` 与 `painSound` 等是通用特性，不按名字 / 下标特判。当前 v2.4 的 6 个原型：

| id | nameCN | 模型 | 定位 | 攻击方式 | HP / 速度 / 伤害 / 冷却 |
|---|---|---|---|---|---|
| `walker` | 游荡行尸 | walker.glb | 基础步兵（近战） | melee（Attack，0.62s 结算） | 70 / 1.9 / 11 / 1.5s |
| `rotten` | 腐烂行尸 | rotten.glb | 更快更脆的杂兵 | melee（Attack，0.60s） | 46 / 1.65 / 8 / 1.35s |
| `runner` | 疾行尸 | runner.glb | 高速突进（Bite + lunge 5.2） | melee（Bite，0.42s 结算，1.45×） | 42 / 4.6 / 8 / 0.95s |
| `bloated` | 喷吐尸 | bloated.glb | 远程压制 | **spit**（12.5 m/s 酸液弹，1.9m 溅射，13m 射程） | 95 / 1.15 / 12 / 2.6s |
| `brute` | 腐肉暴徒 | brute.glb | 重型近战精英 | **slam**（半径 3.0m） | 260 / 1.45 / 24 / 2.1s |
| `abomination` | 腐潮暴君（BOSS） | brute.glb（×1.65） | 圣所高台 BOSS | **slam**（半径 4.3m，前摇更短、范围更大） | 680 / 2.0 / 32 / 1.8s |

关卡 `enemies[]` 只写 `type` + `pos`（脚底世界坐标，米；高台写 `y=2.8`）+ `yawDeg`（初始朝向，度）。当前 18 个出生点：大厅 6、军械库 3、礼拜堂 5、圣所高台 4（含 BOSS）。`yawDeg` 采用和玩家相同的约定：0 = 北（-Z），正值向 +X 转；模型原始朝 +Z，绘制时引擎旋转 `180° - facingYaw`。

**引擎如何播放动画（`enemy3d.c`）**：`EST_IDLE`→idle 循环；`EST_CHASE` 且本帧真的移动→`move`（`animTime * moveAnimSpeed` 循环），原地等冷却→idle；`EST_ATTACK`→`attack`（`actionTime * attackAnimSpeed`）；`EST_PAIN`→`hit`；`EST_DYING`→`death` 一次；`EST_DEAD`→`death` 最后一帧定格。绘制前对每个敌人单独 `UpdateModelAnimation`（CPU 蒙皮，raylib 6.5 按 60fps 采样，`frame = 秒×60`），再 `DrawModelEx`。受击 `hurtFlash` 把模型 G/B 压暗形成红闪。模型不接收世界动态光照 / 雾（默认 unlit 材质），以 `tint` 统一调暗。

**增加新敌人（不改引擎）**：把 PNG 贴图的 GLB 放进 `resources/models/enemies/`，在 `enemies.json` 加一个原型（`model` / `anims` / 数值 / `attackType` 用现有 melee|slam|spit 之一），在 `loot.json` 加掉落表，再在关卡 `enemies[]` 里 `type` 引用它。**注意 JPEG 贴图**：随附 raylib 构建 `SUPPORT_FILEFORMAT_JPG=0`，内嵌 JPEG 的 GLB 会无贴图（警告 `IMAGE: Data format not supported`）；用 `enemy_assets_review/tools/glb_jpeg_to_png.py` 重编码为 PNG（本目录的 GLB 已处理），或重编 raylib 开启 JPG。新攻击方式（如自爆 / 冲锋撞击）属于引擎扩展：在 `EnemyAttackType` + `Enemy_AttackHit` 增加通用分支，不在 JSON 里写死敌人名。

### pickups.json（数组顺序 = 原型下标；上限 `MAX_PICKUP_TYPES=24`）

`id, name, effect, amount, weapon?, reserveMin?, texture, size, radius, bobAmp, bobSpeed, pulse, tint, message, sound, volume, color`。
`effect`: `health`（+amount 生命）/ `armor`（+amount 护甲）/ `ammo`（给 `weapon` id 对应武器 +amount 备弹）/
`weapon`（获得 `weapon` id 对应武器：满弹匣、备弹至少 reserveMin、自动切枪）/ `sigil`（遗物计数 +1）。
`message` 是 locale key，模板里可用 `{name}{n}{key}{got}{need}`。

### props.json（按 id 索引；上限 `MAX_PROP_TYPES=32`）

`shape: box|cylinder`、`material`（关卡材质名）、`size`、`tint`（0..1，超过会夹到 1）、`solid`、`hp`（>0 可破坏）、`damageClass: stone|wood|metal`、`lootTable`（id，可省略）。
关卡 `props[]` 可用 `size` 覆盖原型尺寸（例如不同大小的木箱），`tint` 可覆盖色调。
可选模型字段：`"model": "<models.json 的 id>"` 用导入模型替换方块 / 圆柱外观；`"modelScale"`（默认 1，乘模型的 `scale`）、`"modelYawDeg"`（绕 Y 朝向）。此时碰撞 / 地面支撑 / 射线仍完全由本原型的 `shape/solid/size` 决定（`round` 沿用 `shape=cylinder`）。

### loot.json

`tables{ 表名: [条目…] }`。条目：`weight`（>0 的有权条目按权重抽一项；省略 / 0 表示必掉）、`pickup`（pickup id、`null` 或条件对象 `{ifOwnedWeapon,then,else}`）、`offset`（相对掉落点偏移）。
`enemies[].lootTable` 与 `props[].lootTable` 都引用这里的表名。返回值经 `Level_DropLootTable` 统一解释。

### rules.json

`maxHealth/maxArmor`、`startHealth/startArmor/startPitchRad`、`relicName/relicShort/relicRequired`、
`gateRequiresRelics`、`startWeapon`、`startLoadout[{weapon,mag,reserve}]`、`allRelicsMessageKey`、`objectives[]`。
`objectives[]` 顺序匹配，第一项满足所有条件者生效；可用条件：`ifDoorOpen`（door id）、`ifDoorClosed`、`ifRelicsAtLeast`（数字）、`ifDevAllRelics:true`、`ifDevUnlocked:true`；`text` 是 locale key，可含 `{relic}{got}{need}{missing}`。
注意：`gateRequiresRelics` 与 `objectives` 里的阈值需要内容作者保持一致（当前都是 3），引擎不会替你把 `ifRelicsAtLeast` 改写成 `relicRequired`。

`movement{}`（v2.3 新增，玩家手感全部在内容包里调，不用重编译）：

| 字段 | 含义 | 默认 / 当前值 | v2.3 之前 |
|---|---|---|---|
| `walkSpeed` | 地面步行速度（X/Z 水平，m/s） | 4.8 | 3.5（硬编码） |
| `sprintSpeed` | 按住 Shift 前进的冲刺速度（X/Z 水平，m/s） | 7.6 | 5.6 |
| `crouchSpeed` | 下蹲移动速度（X/Z 水平，m/s） | 2.8 | 2.1 |
| `jumpVelocity` | 起跳瞬间的竖直速度（Y 轴，m/s）；跳跃高度 = v²/(2g) ≈ 1.28 m | 6.2 | 5.3 |
| `gravity` | 重力加速度（m/s²） | 15.0 | 15.0 |
| `groundAccel` | 地面速度趋近速率（指数插值 `1-exp(-a*dt)`，越大起步 / 停步越干脆） | 18.0 | 16.0 |
| `airAccel` | 空中速度趋近速率（空中转向响应） | 6.0 | 4.5 |

这些字段都不是必填：缺省 / 非正数会回落到上表默认值（见 `content.c LoadRules`）。脚步节拍以 `walkSpeed` 为基准（`stepTimer -= dt * hs / walkSpeed`），所以提高移速不会让脚步声成倍加速。

### locale/zh-CN.json

扁平的 `key → 文案模板` 映射（`comment` 键忽略）。`Loc_Fmt(key, "name", value, …, NULL)` 替换 `{name}` 占位符，返回轮转的静态缓冲；同一表达式里需要多次返回值时请立即 `snprintf` 拷贝。
修改文案（新增汉字）后运行：

```bash
python tools/update_glyphs.py   # 只收集 C 字符串字面量 + JSON 文案值里的非 ASCII 字，写入 resources/fonts/ui_glyphs.txt
```

## 5. 添加 / 修改内容的检查清单

**只改数值 / 改名 / 换贴图 / 换掉落 / 改关卡**：改对应 JSON → 运行游戏即可；不需要改 C，也不需要重新编译。
（换贴图路径时确保文件在 `resources/` 下存在；法线贴图自动从亮度生成。）

**新增一把武器**：
1. 在 `defs/weapons.json` 里加一项（槽位为数组下标，最多 8 个）。可复用 `viewProfile` 并给出自己的 `sprites/锚点/枪口偏移/reticle/参数`。
2. 若需要可拾取：在 `defs/pickups.json` 加一项 `effect:"weapon"`；在关卡 `pickups[]` 放一个该 id 的实例（`pos` 为底边中心世界坐标）。
3. 若希望初始拥有：改 `rules.json → startLoadout`；检查 `help.key.weapon`、`game.version` 等文案按需更新（locale 属于内容）。
4. 跑 `tools/run_autoshot.ps1` 确认。引擎自动处理数字键 1–8、滚轮、HUD 图标（`ui` 贴图按 112×56 采样）、缺省 / 菜单逻辑。

**新增敌人**：把贴图为 PNG 的 GLB 放进 `models/enemies/`，在 `defs/enemies.json` 加一项（`model` 指向它、`anims` 填 5 个 clip 名、`attackType` 选现有 `melee | slam | spit` 并给参数、`lootTable` 指向 `loot.json` 的表；若模型是新来源，在 `models/enemies/SOURCES.md` 补署名），再在关卡 `enemies[]` 用 `type:"<id>"` / `pos` / `yawDeg` 放置。模型需要是蒙皮骨架 + 内嵌动画（raylib 的 `LoadModelAnimations` 可读的 glTF/GLB）。若需要**新的攻击逻辑**（自爆、召唤、飞行冲锋等），那属于引擎扩展：在 `EnemyAttackType` + `Enemy_AttackHit`（以及必要的 update 分支）加通用机制，再到 JSON 里使用；不要把具体敌人名写进引擎分支。

**新增道具**：在 `defs/props.json` 加原型；关卡 `props[]` 放置；如可破坏，在 `loot.json` 加掉落表并填 `lootTable`。掉落物可引用任意已定义的 pickup id。

**改地图布局**：直接编辑 `levels/obsidian_keep.json` 的 brushes / doors / lights / props / pickups / enemies / zones。`zones` 是 HUD 左上角区域名；`navCells` 要覆盖关闭的门阻断的寻路格；`spawn` 与传送门 `trigger` 是世界坐标。旧字符地图仅用于迁移溯源，不参与运行时。

**新增一种“效果 / 行为”**（例如爆炸桶、新拾取物效果、自爆僵尸）：这是引擎能力缺口，应该在 `src/` 增加通用机制字段并在 `content.c` / 对应系统解释它，再在 JSON 里使用；不要把具体物品名写进引擎的分支。

## 6. 引擎上限一览（`game.h`）

| 常量 | 值 | 含义 |
|---|---|---|
| `MAX_WEAPONS` | 8 | 武器槽 / 武器原型数 |
| `MAX_ENEMY_TYPES` | 8 | 敌人原型数 |
| `MAX_PICKUP_TYPES` | 24 | 拾取物原型数 |
| `MAX_PROP_TYPES` | 32 | 道具原型数 |
| `MAX_LOOT_TABLES` / `MAX_LOOT_ENTRIES` | 16 / 16 | 掉落表数 / 每表条目数 |
| `MAX_LEVEL_MATERIALS` / `MAX_BRUSHES` | 40 / 384 | 关卡材质 / 盒体与楼梯数 |
| `MAX_DOORS` / `MAX_DOOR_NAV_CELLS` | 16 / 8 | 动态门数 / 每扇门关闭时阻断的寻路格 |
| `MAX_WORLD_LIGHTS` / `MAX_GPU_LIGHTS` | 96 / 64 | 关卡光源数 / 每帧提交给着色器的光源数（超出取离相机最近的 64 盏） |
| `MAX_LOC_ENTRIES`（content.c） | 320 | 文案 key 数 |
| `MAX_OBJECTIVES`（content.c） | 16 | 目标提示规则数 |
| `BuildGlyphList` 码点上限 | 1024 | 含 ASCII 32..126（95 个） |

引擎不支持任意多边形 / 斜面自由几何（只有 box 与 stairs 两类 brush）；如果需要曲面、斜坡、多层重叠楼层、可破坏墙体，需要先扩展世界碰撞与网格生成机制，再数据化。

## 7. 3D 模型资产导入接口（assets3d，接口已就绪，当前未导入模型）

实现：`src/assets3d.c` / 声明 `src/assets3d.h`（随 `game.h` 自动包含）；注册表 `resources/defs/models.json`（由 `game.json → "models"` 指向，当前 `"models": {}` 为空）。

### 7.1 支持格式（取决于随附的 raylib 6.5）

| 格式 | 说明 |
|---|---|
| `.glb`（glTF 2.0 二进制） | **推荐**：几何、PBR 贴图、骨骼数据可自包含在单文件里；raylib `LoadModel` 原生支持 |
| `.gltf` + 外部 `.bin` / 贴图 | 支持，但外部文件必须一起放进 `resources/models/`（建议直接导出为 `.glb` 更省心） |
| `.obj`（+ 可选 `.mtl`） | 支持静态网格；无骨骼动画 |
| `.iqm` | 支持（骨骼 / 顶点动画数据可被 raylib 读取，当前项目尚未接动画播放） |
| `.m3d` / `.vox` | raylib 自带加载器支持 |
| `.fbx` / `.dae` / `.stl` / `.blend` | **不支持**：请先在 Blender 等 DCC 中导出 / 转换为 `.glb` |

单位约定：导入后的世界是米；模型的原始单位 / 朝向 / 原点由 `scale` 与 `pivot` 校正（见 7.3）。

### 7.2 资源根与路径安全（基于 resource_dir.h）

`src/main.c` 的 `SetupPaths()` 调用模板 `resource_dir.h` 的 `SearchAndSetResourceDir("resources")`，把进程工作目录切到 `resources/`。
`assets3d.c` 显式 include `resource_dir.h`，在 cwd 不是 resources（例如测试 / 工具直接调用 API）时用同一入口兜底定位，并记录资源根绝对路径（`Assets3D_ResourceRoot()`）。
`models.json` 里的 `file` 一律是相对 `resources/` 的路径。加载前 `Assets3D_ValidatePath()` / `NormalizeAssetPath()` 会拒绝：

- 空路径、控制字符、冒号；
- 绝对路径（以 `/`、`\` 开头）、盘符路径（`C:`）；
- `.` / `..` 段、空段（`a//b`）——防止越出 `resources/`；
- 没有扩展名或扩展名不在 `glb/gltf/obj/iqm/m3d/vox`；
- 文件在 `resources/` 下不存在（诊断里给出解析后的完整路径，`ModelAsset.error` 同样记录）。

### 7.3 `defs/models.json` 格式

```jsonc
{
  "models": {
    "statue": {
      "file": "models/statue.glb",     // 必填：相对 resources/ 的路径（正斜杠）
      "scale": 1.0,                    // 导入缩放：模型单位 → 米（默认 1）
      "pivot": [0.0, 0.0, 0.0],        // 模型局部坐标中应对齐到“摆放点”的点（米，缩放前）
      "preload": false                 // true = 启动清单时立即 LoadModel；默认懒加载（第一次用到时）
    }
  }
}
```

- **pivot**：默认原点；想让模型“底部中心”落在摆放点（道具的 `pos` 即底部中心）时，把 `pivot` 设为模型几何的底部中心（如 `[0, 0.0, 0]` 若建模时底部就在 y=0，或 `[0, -1.0, 0]` 若原点在模型中心、高 2 m）。`Assets3D_DrawById` 会按 `position - RotateY(yaw, pivot*scale)` 自动补偿。
- **preload**：导入新素材时先设 `true` 跑一次 `tools/run_autoshot.ps1`，在 `screenshots/autoshot_v2.log` 看 `Assets3D: loaded '<id>' meshes=… materials=… triangles=… bounds=…`；失败会得到 `Assets3D: model '<id>' rejected: …` 或 `LoadModel(...) failed` 警告。
- 额外字段当前不解释（保留扩展，如未来网格碰撞 colliders）。

### 7.4 在引擎 / 关卡里使用

**零代码接入（道具外观）**：在 `defs/props.json` 的某个原型里加 `"model": "statue"`（可选 `"modelScale": 1.0`、`"modelYawDeg": 0.0`），关卡 `props[]` 照常放 `{ "type": "statue", "pos": [...], "size": [...] }`：

- `World_DrawProps()` 在 `g_propTypes[p->type].modelIndex >= 0` 时调用 `Assets3D_DrawById(...)`（内部懒加载 + 绘制）；模型缺失 / 损坏时记录警告并自动回退到内置方块 / 圆柱，不会让道具消失。
- 碰撞体 = 该原型的 `shape`（box / cylinder）+ `size` + `solid`：通用的道具圆柱 / AABB 碰撞、顶部支撑（可以跳上去站住）、射线命中、接地阴影、寻路阻挡已经就绪（v2.1 的底层修复正是为了让任何实心道具——无论外观来自方块还是导入模型——都有一致的三维碰撞行为）。
- 纯装饰模型可令 `solid:false`，则只绘制、不参与碰撞 / 支撑。

**C API（任意位置绘制 / 自定义系统）**：

```c
ModelAsset *a = Assets3D_Load("statue");            // 懒加载；返回 model / bounds / error
if (a) Assets3D_Draw("statue", pos, yawDeg, 1.0f, WHITE);   // pos = pivot 对齐的世界点
int n = Assets3D_Count();                           // 注册表条目数
char why[160]; Assets3D_ValidatePath("models/x.glb", why, sizeof(why));
```

清单由 `Content_Load()` 在加载道具 / 规则之后调用 `Assets3D_LoadManifest(modelsPath)` 自动完成（之后 `props.json` 的 `model` 引用会解析为 `PropTypeDef.modelIndex`）；`Content_Unload()` 调 `Assets3D_Unload()` 释放 GPU Model。

### 7.5 当前边界（导入真实素材前须知）

1. **着色器 / 光照**：导入模型现在由 raylib `DrawModelEx` + 模型自带 Material/Shader（默认基础贴图着色器）绘制——**不参与** `world.fs/prop.fs` 的动态点光、法线贴图、冷色主光、曝光色调映射与雾。下一步需要把导入 mesh 的材质换绑到项目的世界着色器（需要切線 / 法线 / 材质参数适配）或写一个 glTF PBR → 我们的光照 uniform 的桥接材质。
2. **碰撞**：不从网格自动生成。道具路线用 `shape/size/solid` 的 AABB / 圆柱近似；如要更贴合雕像 / 不规则家具，可在未来给 `PropTypeDef` 增加多个碰撞盒（`colliders[]`）；raylib 的 `GetRayCollisionMesh` 可用于逐三角精确射线。
3. **静态场景模型实例**：目前只通过 `props.json` + `props[]` 摆放（可非实体作装饰）；尚无独立的关卡 `modelInstances[]`。注册表与 `Assets3D_DrawById` 已可直接复用，未来在 `World_LoadLevel` 增加一个实例数组即可。
4. **动画**：`LoadModel` 可读 glTF 骨骼 / Morph 数据，但本接口只提供静态 `Model`、无 `ModelAnimation` 播放；骨骼蒙皮动画、多材质 PBR 重绑定、LOD / 合批是导入真实角色 / 复杂场景时的后续工作。
5. **测试现状**：`ASSET3D TEST` 验证注册表为空（0 models）、资源根正确、拒绝坏扩展 / 越界 / 绝对路径 / 缺失文件。加载链路曾用临时 12 三角形 OBJ 冒烟通过（`Assets3D: loaded 'selftest' meshes=1 materials=1 triangles=12 bounds=...`），验证后已删除；仓库不附带任何模型或模型授权素材。导入模型时请自行记录来源与许可。

## 8. 碰撞与支撑的底层规则（v2.1，改关卡前先读）

- **地面查询区分两种语义**：
  - `World_GroundY(x,z,maxY,&found)`：只看 `role=floor` 的盒体顶面与楼梯坡面（脚底点）。用于出生点、拾取物落点、道具接地阴影等“找地面”的场景。
  - `World_StandY(x,z,maxY,radius,&found)`：脚底圆范围内的最高支撑面，包括地板、楼梯、**所有 collide 盒体的顶面、实心道具顶面、关闭门的顶面**。用于玩家 / 敌人的移动、贴地与落地。
- **移动 `World_TryStepMove(pos, dx,dz, radius, bodyHeight, stepUp)`**（玩家）/ `World_MoveActor`（敌人，始终贴地）：
  - 用 `radius + 0.02` 的脚底圆求 `gy = StandY(..., pos.y + stepUp)`；
  - 目标高度 `gy` 若比当前脚底低超过 `stepUp + 0.15`（玩家），只水平移动、不降低 `y` → 下一帧竖直物理接管下落（敌人版 allowFall=false 仍会贴着新地面）；
  - 身体碰撞区间 `[gy + 0.04, gy + bodyHeight]`：低于一步高度的东西（自己的脚、低台阶）不挡路；高墙 / 高道具 / 关闭的门才挡。
- **玩家竖直**：在地面时用 `StandY(..., pos.y + step + 0.01, radius + 0.02)` 贴合小落差（≤ `step+0.04`），且**不会在静止时被旁边平台抬高**；支撑消失 / 落差更大 → `onGround=false` 进入重力。空中上升检查 `World_CeilingHit`（底面阻挡），下落时 `StandY(..., pos.y+0.05, radius)` 碰到任何支撑面即落地。跳跃初速 5.3 m/s、重力 15 m/s²（最大跳高约 0.94 m）。
- **道具作为碰撞体**：`solid:true` 的 Prop 是完整三维体：XZ 圆柱 / AABB 侧面挡人挡子弹；顶面参与 StandY（可站立 / 落地）；底面参与 CeilingHit（从下方顶头）；`hp>0` 时被子弹破坏后移除；不可破坏道具（`hp<=0`，如工作台、祭台、火盆）永远阻挡。`solid:false` 道具只有视觉（不挡路、不可站立）。
- **tint 值范围**：`props.json` 的 `tint` 是 0..1（超出夹到 1）；`materials{}` 的 `tint` 允许略大于 1 做暖色提亮（shader 里是 float 乘数）。v2.1 修过 `PropTypeDef.tint > 1` 未夹取导致 `unsigned char` 溢出成亮蓝色的 bug——请遵守此约定。
- **回归**：`STEP TEST dais`（矮台往返）、`STEP TEST stairs full`（石阶到高台全程往返）、`PROP TEST`（工作台顶面可站立 0.86 m、火盆挡人挡子弹且不可一步迈上）、`LEDGE TEST`（走出工作台边缘不被卡住、应下落）。改动 `World_StandY / TryStepAxisEx / World_MoveActor / Player_Update` 竖直段后务必重跑 `tools/run_autoshot.ps1`。

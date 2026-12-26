# 黑曜堡 · OBSIDIAN KEEP —— 开发与交接文档

> ⚠️ **历史文档（v1：字符地图 + 烘焙光照时代）**
> 2026-12 的 v2.0 重构已把地图改为数据驱动 3D 关卡（`resources/levels/obsidian_keep.json`），
> 并加入动态门、真实高度 / 楼梯 / 高台、实时光照与法线贴图；武器 / 敌人 / 拾取物 / 道具原型 /
> 掉落 / 规则 / 文案迁入内容包。本文中涉及 `castle.map`、`g_map`、`World_LoadMap`、
> `World_OpenArea`、`World_BlockedAt`、烘焙顶点色光照、`g_weaponDefs[3]` 静态表、`s_defs[3]`、
> `level.c` 硬编码布置等描述**均已过时**。当前架构请看 **`resources/DEVELOPMENT_GUIDE_v2.md`**
> 与 **`resources/CONTENT_GUIDE.md`**；以下内容仅作为 v1 的历史交接记录保留。

> 适用范围：只覆盖 **`src/`（全部游戏代码）与 `resources/`（全部运行时素材与文档）**。
> raylib 模板/构建相关文件（`Makefile`、`FPS.make`、`raylib.make`、`build-*.bat`、`build/`、`obj/`、`bin/`、`src/resource_dir.h`、`src/application.rc` 等）保持模板原样、只读，不在本文档讨论范围内。
>
> 配套文档：`README.md`（玩家向介绍与素材许可汇总）、`resources/DEVELOPMENT_NOTES.md`（逐轮改动记录）、`resources/textures/SOURCES.md`、`resources/audio/SOURCES.md` 等。
> 源码内的每个文件顶部与每个函数前都写有详细注释，本文档与其互为索引。

---

## 1. 项目概览

- **类型**：复古第一人称射击（FPS），C99 + raylib 6.2，纯单线程主循环，无外部游戏框架。
- **玩法**：玩家从南侧「黑曜前庭」出发，推开木门进入中央「古堡大厅」；在大厅西南高台、西翼「军械库」、东翼「沉钟礼拜堂」祭坛取得三枚**黑曜圣印**；沿大厅北侧石阶而上，用圣印升起**铁闸**，穿过铁闸踏入最北端的「黑曜圣所」传送门即通关。
- **武器**：手枪（初始）、霰弹枪（礼拜堂）、冲锋枪（军械库）。三把枪各有独立弹匣 / 备弹 / 后坐力 / 装填节奏 / 第一人称视图。
- **敌人**：守卫、精锐守卫、审判官（BOSS），共 14 名；具备听觉警觉、视线判定、BFS 距离场寻路、点射与受击硬直。
- **可破坏物**：木箱（40HP，木）、油桶（32HP，金属）、教堂长椅（70HP，木）；打碎后喷出对应材质碎片 / 烟尘并掉落补给（掉落表见 §6.3）。
- **额外系统**：隐藏的本地开发者（作弊）面板（O→K→V 打开，含 5 个开关 + 2 个补满动作）；自动截图 / 交互回归脚本（`-DAUTOSHOT`）。
- **画面风格**：3D 场景先渲染到 640×400 低分辨率目标，再由 `post.fs` 放大到 1280×800 并叠加暗角 / 扫描线 / 受击 / 低血 / 枪口闪；世界用实拍 PBR 贴图（ambientCG CC0 等）+ 顶点色烘焙光照；角色 / 道具 / 武器为像素风 billboard / 贴图；UI 使用 Dark Dwellers 像素套件 + Fusion Pixel 12px 中文字体。

---

## 2. 目录与资源地图

### 2.1 `src/`（约 7000 行，含注释）

| 文件 | 职责一句话 | 全局状态 |
|---|---|---|
| `game.h` | 唯一公共头文件：常量、枚举、全部结构体、全局 extern、全部函数原型 | — |
| `main.c` | 入口：窗口 / 音频初始化 → `Assets_Load` → `Render_Init` → `Game_Init` → 帧循环 | `g_screenshotDir` |
| `game.c` | 状态机、菜单、标题 / 帮助 / 暂停 / 阵亡 / 胜利覆盖层、目标文案、计分展示 | `g_game` |
| `player.c` | 玩家移动 / 视角 / 武器 / 开火命中 / 拾取 / 交互 / 相机 / 第一人称武器与准星反馈 | `g_player`、`g_weaponDefs` |
| `enemy.c` | 敌人属性表、AI 状态机、BFS 寻路、射线命中、受击 / 死亡、动画帧 | `g_enemies`、`g_enemyCount` |
| `world.c` | 字符地图、碰撞、射线、门 / 铁闸开启、烘焙光照、世界静态网格、道具碰撞 / 破坏 / 绘制、区域名 | `g_map`、`g_doorOpen`、`g_doorFloor` |
| `level.c` | 整关布置：火把 / 额外光源 / 道具 / 拾取物 / 敌人；道具掉落表 | `g_torches`、`g_extraLightCount`、`g_props`、`g_propCount` 等 |
| `fx.c` | 粒子 / 曳光 / 弹孔 / 血花 / 屏幕消息 / 拾取物（更新与绘制） | `g_particles`、`g_tracers`、`g_messages`、`g_pickups`、`g_impacts`、`g_gore` |
| `render.c` | 一帧渲染：选相机 → 3D 场景到低分辨率目标 → 后处理放大 → 武器 → HUD → 准星层；UI 九宫格 / 三段拉伸工具 | `g_spriteViewYaw` |
| `assets.c` | 全部贴图 / 字体 / 音效 / 着色器 / 共享 billboard 网格 / 渲染目标的加载与卸载、音效播放 | 全部 `g_tex*`、`g_sfx`、`g_*Shader`、`g_target` 等 |
| `dev.c` | 开发者面板：秘钥序列、导航、选项效果、会话状态 | `g_dev`、`g_devUI` |
| `hud.c` | 字体句柄获取 / 释放（共用 assets 的 Fusion Pixel 图集） | — |
| `autoshot.c` | 仅 `-DAUTOSHOT` 编译：自动走关截图 + 4 组交互回归日志 | — |
| `qa_final.c` / `qa_harness.c` / `qa_isolated.c` | 历史 QA 脚本留下的空占位文件（自动生成的构建列表仍引用它们，删掉会导致构建失败） | — |
| `resource_dir.h` / `application.rc` | raylib-quickstart 模板自带（资源目录查找、exe 图标与版本信息），非游戏逻辑 | — |

### 2.2 `resources/`

| 路径 | 内容 |
|---|---|
| `maps/castle.map` | 40×36 字符地图（唯一关卡数据） |
| `textures/*.png` | 21 张世界贴图（21 个 `WorldTexId`），来源与许可见 `textures/SOURCES.md` |
| `shaders/` | `world.vs/fs`（世界）、`prop.vs/fs`（道具）、`sprite.vs/fs`（billboard）、`post.vs/fs`（后处理） |
| `audio/*.wav` + `ambience_dungeon.ogg` + `music_organ.wav` | 全部音效与两条音乐流，逐文件来源见 `audio/SOURCES.md` |
| `sprites/` | 敌人图集、武器第一人称帧、拾取物、特效（弹孔 / 血花 / 烟雾 / 枪口星）、喷溅、图标、准星、旗帜、传送门、火把 / 火焰等 |
| `ui/dd/` | Dark Dwellers 像素 UI 套件（9-slice 面板、四态按钮、横幅、进度条）及 `SOURCES.md` |
| `ui/weapon_*.png`、`ui/icons_src/` | HUD 武器图标及原始素材 |
| `weapon/` | 武器与特效素材源、适配工具、许可（Freedoom / Kenney 等） |
| `sky/sky_pano.png` | 天空全景贴图 |
| `fonts/` | Fusion Pixel 12px 字体、许可文本、`ui_glyphs.txt`（传给 `LoadFontEx` 的字符清单） |
| `dev_archive/`、`wabbit_alpha.png` | 历史遗留文件，当前代码未引用，可忽略 |
| `DEVELOPMENT_NOTES.md`、`textures/SOURCES.md`、`audio/SOURCES.md` 等 | 逐轮改动说明与素材许可 |

---

## 3. 架构总览

### 3.1 设计思路

1. **极简的"全局状态 + 函数"架构**：所有模块共享 `game.h` 里的全局变量（`g_game`、`g_player`、`g_enemies`…），用固定容量的静态数组做对象池，不做动态内存管理（仅世界网格构建时 `realloc` 顶点缓冲）。没有 ECS、没有回调注册，读代码时顺着函数名和 `g_*` 即可追踪整条链路。
2. **逻辑与渲染严格分离**：`game.c` 管流程、`player.c` 管玩家规则、`enemy.c` 管敌兵、`world.c` 管地图 / 空间查询、`level.c` 管布置数据、`fx.c` 管短命效果；`render.c` 只负责"把当前状态画出来"，不修改游戏状态（`Render_Frame` 会读取并初始化投影，但不推进逻辑）。
3. **一个模拟入口，一个绘制入口**：所有玩法更新从 `Game_Update(dt)` 进入；所有画面从 `Render_Frame()` + `Game_DrawOverlay()` 输出。测试 harness 因此可以不经过键鼠，直接驱动 `Game_Update` 里的各函数。
4. **数据驱动**：武器数值在 `g_weaponDefs[3]`、敌人数值在 `enemy.c` 的 `s_defs[3]`、关卡布置在 `level.c`、地图在 `castle.map`；改数值 / 改布局通常只需要动这几处。
5. **坐标统一**：地图格 ↔ 世界坐标只用一个 `CELL = 2.2f`；所有物件用「中心 XZ + 底部 Y」定位；没有重力物理模拟（除玩家 / 粒子的简单竖直运动），所有摆件都手工放在支撑面高度上，杜绝悬空。

### 3.2 模块依赖（谁调用谁）

```
                 main.c
                   │  Assets_Load / Render_Init / Game_Init
                   ▼
   ┌──────────── game.c（状态机 / 菜单 / 覆盖层）────────────┐
   │  Game_Update ──► dev.c      (Dev_UpdateInput)           │
   │        │        └► Game_SetState / Game_StartNew 回调   │
   │        ├──────► player.c    Player_Update               │
   │        │           ├─► world.c  World_BlockedAt / MoveActor / RaycastEx / OpenArea
   │        │           ├─► enemy.c  Enemy_Raycast / Enemy_AlertNoise
   │        │           ├─► fx.c     FX_* / Pickup（经 FireWeapon / ResolveFiring）
   │        │           └─► assets.c Assets_PlaySfx(Pitch)
   │        ├──────► world.c    World_PruneProps
   │        ├──────► enemy.c    Enemy_UpdateAll ──► world.c (HasLOS / MoveActor / NavBlocked)
   │        │                                   └─► fx.c   (FX_*, Pickup_DropLoot)
   │        │                                   └─► player.c (Player_Damage)
   │        ├──────► fx.c       FX_Update / Pickup_UpdateAll ──► player.c (CanPickup / Pickup)
   │        └──────► Level_ReloadLayoutAndSpawn (Game_StartNew / Game_Init)
   │                      └─► world.c(LoadMap/RebuildNav/RebuildVisuals)、level.c、player.c、fx.c、enemy.c
   ▼
 render.c  Render_Frame ──► world.c(DrawBatches/DrawProps/ZoneName)
                │        ──► player.c(GetCamera/DrawViewModel/DrawShotFeedback/DrawHitmarker)
                │        ──► enemy.c(GetFrame/GetTexture)
                │        ──► fx.c(DrawTracers/DrawImpacts/DrawParticles/DrawMessages/Pickup_DrawAll)
                │        ──► assets.c(全部贴图与着色器句柄)
                └─► game.c(Game_ObjectiveText/FormatTime) / game.c 覆盖层在 Render 之后
```

### 3.3 每帧调用链（正常游玩）

```
main()
 └─ Game_Update(dt)
      ├─ g_game.time += dt; stateTime += dt
      ├─ Dev_UpdateInput(state, dt)             ← 秘钥 / 面板导航
      ├─ 更新音乐流与音量
      ├─ if (g_devUI.open) { 显示光标; return; }  ← 面板打开时冻结模拟
      └─ switch (state)
           STATE_PLAYING:
             ├─ Esc → Game_SetState(STATE_PAUSED)
             ├─ playTime += dt
             ├─ hitStop > 0 ? simDt = dt * 0.06 : simDt = dt   ← 顿帧
             ├─ Player_Update(simDt)
             │    ├─ UpdateWeapon（切枪 / 装填 / 上膛）
             │    ├─ 视角、移动、跳跃、脚步
             │    ├─ 切枪输入、自动 / 手动装填
             │    ├─ UpdateInteraction（E 键开门 / 铁闸）
             │    ├─ 开火判定 → FireWeapon → N × ResolveFiring
             │    └─ 胜利判定（圣所传送门）
             ├─ World_PruneProps(simDt)           ← 清理破碎道具 + 重建寻路
             ├─ Enemy_UpdateAll(simDt)
             ├─ FX_Update(simDt)
             ├─ Pickup_UpdateAll(simDt)
             └─ g_player.dead → Game_SetState(STATE_DEAD)
 ├─ Render_Frame()
 │    ├─ 选相机 → 设置雾 / sprite uniform
 │    ├─ BeginTextureMode(g_target)  640×400
 │    │    DrawSky → World_DrawBatches → World_DrawProps → DrawLevelSprites
 │    │    → DrawEnemies → Pickup_DrawAll → FX_DrawImpacts → FX_DrawTracers → FX_DrawParticles
 │    ├─ post.fs 放大到 1280×800（暗角 / 扫描线 / 受击 / 低血 / 枪口闪）
 │    ├─ Player_DrawViewModel()（若 PLAYING / PAUSED 且面板未开）
 │    ├─ DrawHud()（仅 PLAYING）
 │    └─ Render_DrawViewModelLayer()（准星 / 命中 / 连击反馈）
 └─ Game_DrawOverlay()
      ├─ 面板打开 → 遮罩 + DrawDevOverlay
      └─ 标题 / 帮助 / 暂停 / 阵亡 / 胜利覆盖层 + Dev 提示条
```

### 3.4 状态机

```
             ┌──────────── 开始游戏 ────────────┐
   [TITLE] ──┤ 操作说明 → [HELP]（返回）          ▼
      ▲      └ 退出 → quitRequested        [PLAYING] ──Esc──► [PAUSED]
      │                                      │  ▲                 │
      │                                      │  └──继续 / Esc─────┤
      │                                      ▼                    ├─重开 → Game_StartNew → PLAYING
      │   ┌──────────── Player 进入传送门 → [VICTORY] ──再来一局───┘
      │   │                    │ 返回标题 / 退出
      │   └─ g_player.dead → [DEAD] ──重开 / 返回标题 / 退出
      └──────────────────────────────────────┘
   [HELP] 可从 TITLE / PAUSED 进入，用 s_helpReturn 记录来源并返回。
```

`Game_SetState()` 会清零 `stateTime` / `menuIndex`，切换鼠标光标（只有 `PLAYING` 隐藏并锁定光标），必要时收起开发者面板，首次进入 `VICTORY` 播一次胜利音效。

---

## 4. 关键约定（新开发者必读）

### 4.1 坐标与单位

- **格子**：`CELL = 2.2m`，墙高 `WALL_HEIGHT = 4.4m`（所以墙面恰好是 1:2 竖幅，门 / 窗贴图为 512×1024）。
- **地图方向**：`x` 向东增大（0..39），`y` 向南增大（0..35）。地图北 = `y` 小 = 世界 `-Z`。
- **玩家朝向 `yaw`**：`0` = 面向北（-Z），正 = 顺时针转向东（+X）。`pitch` 向上为正（弧度）。
- **格子 ↔ 世界**：格 `(cx,cy)` 覆盖世界 `[cx*CELL,(cx+1)*CELL) × [cy*CELL,(cy+1)*CELL)`；格中心 = `(cx+0.5)*CELL`。
  `level.c` 里所有摆件的 `cx,cz` 是格坐标（如 `16.5` 正好是格 `(16,16)` 的中心，落在 4 格交界处），`AllocProp` 的 `y` 是**米制底部高度**（落地为 0，叠放时等于下方物件高度）。
- **玩家位置 `g_player.pos`** 是脚底中心；相机 = `pos.y + eyeOffset(1.65 / 下蹲 1.12) + 摆动 - landKick`。
- **敌人 / 道具** 的 `pos` 同理：脚底 / 底面中心。

### 4.2 地图字符表（`resources/maps/castle.map`，必须 40 列 × 36 行）

| 类别 | 字符 | 含义 | 贴图（WorldTexId） | 备注 |
|---|---|---|---|---|
| 地板 | `.` | 鹅卵石 | `TEX_FLOOR_COBBLE` | **唯一**判定为露天（不生成天花板）的格子 |
| 地板 | `,` | 大厅石板 | `TEX_FLOOR_FLAG` | 大厅 / 走廊 / 有顶室内 |
| 地板 | `_` | 木地板 | `TEX_FLOOR_WOOD` | 前庭 / 军械库；天花板为木顶 |
| 地板 | `w` | 深色木地板 | `TEX_FLOOR_WOOD_DARK` | 同上，木顶 |
| 地板 | `;` | 礼拜堂石砖 | `TEX_FLOOR_TILE` | — |
| 地板 | `:` | 圣所铺地 | `TEX_FLOOR_CRYPT` | — |
| 地板 | `r` | 红地毯 | `TEX_FLOOR_CARPET` | 脚步走地毯组，音量 ×0.78 |
| 地板 | `=` | 石阶 | `TEX_FLOOR_STEP` | 圣所石阶专用（新增字符） |
| 墙 | `#` | 普通石砖墙 | `TEX_WALL_STONE` | 默认外墙 / 大厅墙 |
| 墙 | `H` | 粗石墙 | `TEX_WALL_STONE_ROUGH` | 前庭 / 礼拜堂 |
| 墙 | `B` | 红砖墙 | `TEX_WALL_BRICK` | 军械库 |
| 墙 | `C` | 深色墙 | `TEX_WALL_DARK` | 石阶夹墙 / 圣所外墙 |
| 墙 | `K` | 黑曜岩墙 | `TEX_WALL_CURSED` | 圣所内墙 |
| 墙 | `W` | 彩窗 | `TEX_WALL_WINDOW` | 礼拜堂北墙两扇 |
| 门 | `D` | 木门 | `TEX_DOOR_WOOD` | E 推开；打开后原地变地板字符并 `g_doorOpen=true` |
| 闸 | `X` | 铁闸 | `TEX_DOOR_GATE` | 需 `sigils>=3` 或 `g_dev.allSigils` |
| 密墙 | `S` | 密墙 | `TEX_WALL_SECRET` | 旧地图功能，**当前地图未使用**；代码仍兼容 |

- 门 / 闸 / 密墙打开时 `World_OpenArea` 对连通同类格做 flood fill，一并改为 `g_doorFloor[x][y]`（读图时按相邻地板自动挑选：优先室内材质，其次 `,`/`.`，默认 `_`）。
- **新增地板 / 墙体字符**需要同步：`World_IsFloorChar` 或 `World_IsWallChar`、`World_FloorTexChar` / `World_CeilTexForFloor` 或 `WallTexChar`、`ChooseDoorFloor`（若是门类）、`WorldTexId` 枚举、`assets.c` 的 `worldPaths[]`、`textures/SOURCES.md`。

### 4.3 当前关卡布局（见 `castle.map`）

```
y0..7    黑曜圣所（x15..24，K 墙 : 地，北端传送门在 (20, 1.12) 格附近）
y8..10   圣所石阶（x19..20，= 地，C 夹墙）
y11      铁闸 X 在 (19,11)(20,11)
y12..23  古堡大厅（圆厅，x13..26 的 , 石板 + 中央 6×6 r 红毯）
            西南高台 (15.5,22.5) → 第 3 枚圣印
            (10,17)(10,18) 木门 → 西走廊 → 军械库 (x3..9,y14..22)
            (30,17)(30,18) 木门 → 东走廊 → 沉钟礼拜堂 (x31..37,y13..23)
y24      南木门 D (19,24)(20,24)
y25..28  前庭走廊 (x19..20)
y29..34  黑曜前庭（出生房 x16..23，出生点 (19.5, 32.2) 格）
```

- 区域名（`World_ZoneName`）与 HUD 目标文案（`Game_ObjectiveText`）硬编码了坐标：**改地图后务必同步这两处**，以及 `autoshot.c` 里的测试站位、`render.c` 里旗帜 / 传送门的坐标、`player.c` 的胜利判定点 `(20.0, 1.95)` 格。
- 传送门贴图在 `(20.0, 1.12)` 格；胜利判定点在 `(20.0, 1.95)` 格、半径 1.05m（站在传送门里即可触发）。

### 4.4 时间、顿帧与暂停

- `main.c` 把 `dt` 夹在 `[0, 0.05]` 秒。
- `g_game.hitStop`（击杀 0.05s、爆头击杀 0.07s、爆头命中 0.028s）> 0 时，`Game_Update` 把 `simDt` 缩为 `dt*0.06` 并倒计时，制造击中的"停顿感"；`FX_Update` / `Enemy_UpdateAll` 等都接收 `simDt`。
- 暂停只是切到 `STATE_PAUSED`，`STATE_PLAYING` 分支不再执行；开发者面板打开时直接 `return`（连菜单输入都不处理）。

### 4.5 初始化与全局生命周期

1. `main()`：`InitWindow` → `InitAudioDevice` → `SetupPaths()`（切工作目录到 `resources/`，解析截图目录）→ `Assets_Load()`（全部素材）→ `Render_Init()` → `Game_Init()`。
2. `Game_Init()`：`Dev_ResetSession()` → 随机种子 → `PlayMusicStream` 两条音乐 → `Level_ReloadLayoutAndSpawn()`（预载关卡）→ `Game_SetState(STATE_TITLE)`。
3. `Game_StartNew()`（每次开始 / 重开）：`Impacts_Reset` → `Level_ReloadLayoutAndSpawn()`（内部会 `World_LoadMap`、布置、重建网格、`Player_ResetForLevel`、清零本局统计）→ `Game_SetState(STATE_PLAYING)`。
4. 退出：`Assets_Unload()` → `Render_Shutdown()` → 关音频 / 窗口。

---

## 5. 函数索引（按文件，共约 200 个函数）

> 「调用方」列为主要调用点；"内部"表示仅本文件使用。所有函数在源码中都有对应的详细注释块。

### 5.1 `src/main.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `SetupPaths` | 调用模板 `SearchAndSetResourceDir("resources")` 切换工作目录；解析并创建 `screenshots/` 绝对路径存入 `g_screenshotDir` | `main` |
| `main` | 初始化窗口 / 音频 / 帧率，加载资源，按 `DEV_CAPTURE` / `AUTOSHOT` 条件分流，否则跑帧循环（`Game_Update` → `Render_Frame` → `Game_DrawOverlay`）并处理 F12 截图 | 操作系统 |

### 5.2 `src/game.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `Game_FormatTime` | 秒 → `"mm:ss"` | `DrawHud`、`FillStats`、`DrawPauseOverlay` |
| `Game_SetState` | 统一状态切换：重置 `stateTime`/`menuIndex`、切换光标、收起面板、播胜利音 | `Game_Init`/`Game_StartNew`、`Game_Update`、`Player_Update`(胜利)、`dev.c` |
| `Game_StartNew` | 开始 / 重开一局：清弹孔与顿帧、按需清 `cheatOrTest`、重载整关、切到 `PLAYING` | `Game_Update` 各菜单、测试脚本 |
| `Game_ObjectiveText` | 依进度返回 HUD 目标文案（见 §6.5） | `DrawHud`（render.c） |
| `ColA` | 颜色加 alpha | 内部（菜单 / 面板绘制） |
| `MenuRect` | 计算菜单项矩形（供命中测试与绘制共用） | `MenuInput`、`DrawMenuList` |
| `MenuInput` | 通用菜单输入（键盘循环选择、鼠标悬停 / 点击、Enter/空格确认），返回选中索引或 -1 | `Game_Update` 各状态分支 |
| `DrawMenuList` | 绘制菜单按钮（选中 = btn_a 悬停帧，否则 btn_c） | 各覆盖层 |
| `DrawCentered` | 居中带投影文字 | 内部 |
| `DrawKeyHint` | 底部键位提示 | 内部 |
| `DrawRibbon` | 三段拉伸横幅（端盖 24px） | 标题 / 胜利覆盖层 |
| `DrawStatsPanel` | 9-slice 面板绘制统计行（标签 + 右对齐数值 + 分隔线） | 阵亡 / 胜利覆盖层 |
| `FillStats` | 组装结算统计（用时 / 击杀 / 命中率 / 承伤 / 得分） | 阵亡 / 胜利覆盖层 |
| `DrawDevOverlay` | 绘制开发者面板（开关 / 标签 / 提示）与底部操作提示条 | `Game_DrawOverlay` |
| `DrawTitleOverlay` | 标题界面（标题、横幅、菜单、版本行） | `Game_DrawOverlay` |
| `DrawHelpOverlay` | 操作说明页（9 行键位表 + 提示） | `Game_DrawOverlay` |
| `DrawPauseOverlay` | 暂停界面（状态摘要 + 5 项菜单） | `Game_DrawOverlay` |
| `DrawDeadOverlay` | 阵亡结算页（0.45s 淡入 + 统计 + 3 项菜单） | `Game_DrawOverlay` |
| `DrawVictoryOverlay` | 通关结算页（0.9s 淡入 + 统计 + 3 项菜单） | `Game_DrawOverlay` |
| `Game_DrawOverlay` | 覆盖层总入口：面板优先，否则按状态画对应覆盖层 + Dev 提示条 | `main` 主循环、`autoshot` |
| `Game_Init` | 启动初始化（清 Dev 会话、设种子、播音乐、预载关卡、进标题） | `main`、测试 harness |
| `Game_Update` | 每帧逻辑总入口（计时、Dev 输入、音乐、面板冻结、状态分发、PLAYING 五系统更新、顿帧） | `main` 主循环、测试 harness |

### 5.3 `src/player.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `RandF` / `ClampF` | 随机浮点 / 浮点夹取（内部工具） | 内部 |
| `Player_CurrentWeapon` | 返回当前武器槽位 | 工具 / 预留 |
| `Player_ResetForLevel` | 新开局重置玩家（出生点、100 血、手枪 12/48…）；对 `g_dev.unlockedWeapons[]` 的槽位直接发放武器 + 满弹 | `Level_ReloadLayoutAndSpawn` |
| `Player_AddShake` | 叠加镜头震动（上限 1.6） | `ResolveFiring`、`FireWeapon`、`Player_Interact` |
| `Player_Damage` | 受伤：无敌忽略、护甲吸收 50%、扣血、受伤反馈、阵亡置 `dead` | `EnemyFireShot`、测试 |
| `Player_CanPickup` | 拾取前判定（血量 / 护甲上限、已拥有武器、弹药上限、圣印数；无敌时放宽满血拾取） | `Pickup_UpdateAll`、`Player_Pickup` |
| `Player_RequestWeapon` | 请求切枪（记录 `switchTarget` / 触发收枪 / 取消收枪 / 取消装填） | `Player_Update`（按键 / 滚轮）、`EquipWeapon` |
| `EquipWeapon` | 拾取新武器后的自动切枪（转调 `Player_RequestWeapon`） | `Player_Pickup` |
| `Player_Pickup` | 执行拾取效果（补给 / 弹药 / 新武器 / 圣印）并提示、播声音 | `Pickup_UpdateAll`、测试 |
| `StartReload` | 开始装填（校验状态与备弹 / 无限弹药） | `Player_Update`、`Dev_TestReload` |
| `Dev_TestReload` / `Player_TestFire` | 测试钩子：直接触发装填 / 开火 | QA / capture harness |
| `ResolveFiring` | 解算单颗弹丸：敌人命中（伤害 / 爆头倍率 / 霰弹距离衰减 / 一击必杀 / 击杀反馈 / 血雾）/ 道具（`World_DamageProp`）/ 墙面（火花弹孔烟尘）/ 曳光 | `FireWeapon` |
| `FireWeapon` | 开一枪：扣弹、冷却、后坐力、音效（含脚下材质冲击声）、惊醒敌人、枪口烟、逐弹丸散布与结算、命中 / 连击统计 | `Player_Update`、`Player_TestFire` |
| `UpdateInteraction` | 视线 1.95m 探测门 / 铁闸 / 密墙，写 `interactKind/interactPrompt/interactCx,Cy`；E 键触发 `Player_Interact` | `Player_Update` |
| `Player_Interact` | 执行交互：开门 / 开铁闸 / 锁定提示 / 密墙，播声音、消息、落尘、震动 | `UpdateInteraction`、测试脚本 |
| `Player_ProbeInteraction` | 不按 E 只刷新探测结果 | `autoshot` / capture |
| `UpdateWeapon` | 切枪两段动画、装填计时与逐发 / 整匣补弹、霰弹枪上膛音效 | `Player_Update` |
| `Player_CurrentInteractPrompt` | 返回当前交互提示串 | `render.c` HUD |
| `StepSoundAt` | 按脚下地板字符选择脚步音效组（木 / 地毯 / 石） | `Player_Update` |
| `Player_Update` | 玩家每帧总入口（见文件头 9 步流程） | `Game_Update`（PLAYING） |
| `Player_GetCamera` | 构造带后坐力 / 抖动 / 摆动 / FOV 冲击的第一人称相机 | `Render_Frame`、`FireWeapon`、`DrawHud` 等 |
| `DrawViewFrame` | 按底边中心锚点绘制武器帧 | `Player_DrawViewModel` |
| `Player_DrawViewModel` | 第一人称武器帧选择与姿态叠加（摇摆 / 惯性 / 后坐 / 收放枪 / 装填 / 枪口火光） | `Render_Frame` |
| `Player_DrawHitmarker` | 命中 / 爆头 / 击杀 X 标记 | `Render_Frame` |
| `Player_DrawShotFeedback` | 准星（随散布张合）、爆头徽标、连击、击杀 / 爆头文字标签 | `Render_DrawViewModelLayer` |

### 5.4 `src/enemy.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `s_defs[3]`（数据） | 三种敌人属性表（HP / 速度 / 体型 / 射程 / 伤害 / 连发 / 冷却 / 散布 / 音量 / 得分） | 全文件 |
| `RandF` / `ClampF` / `WrapAngle` / `YawTo` / `TurnToward` | 数学工具（朝向约定 0=北） | 内部 |
| `Enemy_ResetAll` | 清空敌人池 | `Level_ReloadLayoutAndSpawn`、`Level_ResetDynamic` |
| `Enemy_Spawn` | 在格坐标生成敌人，按类型填属性、随机相位 / 冷却 | `level.c SpawnAllEntities`、测试 |
| `Enemy_GetBoss` | 查找存活的审判官 | 测试 / 预留 |
| `Enemy_GetTexture` | 按类型返回精灵图集 | `DrawEnemies` |
| `Enemy_GetFrame` | 由朝向（相对相机 yaw）、状态、行走帧推导图集行列（8 列 × 7 行） | `DrawEnemies` |
| `Enemy_RebuildField` | 以目标为中心做 BFS 步数距离场（[y][x]，不可达 -1） | `Enemy_UpdateAll`（每帧）、测试 |
| `Enemy_Raycast` | 射线 vs 敌人竖直圆柱，输出距离 / 是否爆头 / 命中点 | `ResolveFiring`、测试 |
| `PlayAlertSound` | 警觉音（0.16s 全局节流，按距离衰减；审判官专属音） | `Enemy_UpdateAll`、`Enemy_TakeDamage` |
| `RayHitsPlayer` | 敌人子弹 vs 玩家竖直圆柱（蹲 1.38m / 站 1.82m） | `EnemyFireShot` |
| `EnemyFireShot` | 敌人开一枪：三角分布散布、墙 / 玩家命中判定、`Player_Damage`、曳光 / 火花 / 弹孔 / 枪声 / 火光计时 | `Enemy_UpdateAll`（ATTACK 分支） |
| `Enemy_TakeDamage` | 敌人受伤：扣血、闪白、惊醒、死亡处理（计分 / 音效 / 掉落 / BOSS 消息）、受击硬直判定 | `ResolveFiring`、测试 |
| `Enemy_AlertNoise` | 半径内 IDLE 敌人被枪声惊动 → CHASE | `FireWeapon`、`Player_Update`（冲刺脚步）、测试 |
| `Enemy_UpdateAll` | 每帧 AI 总更新（建场 → 计时 → 状态机 → 移动 / 分离 / 绕障 → 行走帧） | `Game_Update`、`autoshot ShotSim`、QA |

### 5.5 `src/world.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `World_InBounds` | 格子越界判断 | 全文件及各模块 |
| `World_Cell` | 取格字符（越界 `#`） | 全文件及 `player.c`、`level.c` 等 |
| `World_IsFloorChar` / `World_IsWallChar` | 字符分类 | 全文件 |
| `World_IsOutdoorCell` | 仅 `.` 为露天 | 全文件、`player.c` |
| `World_CellBlocks` | 当前格是否阻挡（非地板） | 全文件 |
| `World_NavBlocked` | 寻路阻挡（`s_navBlocked`） | `enemy.c`（BFS / 移动） |
| `World_FloorTexChar` / `World_CeilTexForFloor` / `WallTexChar` | 字符 → 贴图编号 | `AddFloorCell` / `AddWallFace` |
| `ChooseDoorFloor` | 门打开后应变成的地板字符 | `World_LoadMap` |
| `World_LoadMap` | 载入 40×36 地图、初始化 `g_doorOpen/g_doorFloor`、重建寻路 | `Level_ReloadLayoutAndSpawn` |
| `World_RebuildNav` | 重算寻路阻挡表（墙 + 实心道具外扩 0.22m） | `World_LoadMap`、`World_OpenArea`、`World_PruneProps`、`Level_ReloadLayoutAndSpawn` |
| `World_BlockedAt` | 圆 vs 墙格 / 道具碰撞检测 | `Player_Update`、`World_MoveActor`、`Pickup_SpawnWorld` |
| `World_MoveActor` | 分轴滑动移动 | `Enemy_UpdateAll`、`autoshot` |
| `World_PointIndoor` | 世界点是否室内（当前无外部调用，预留） | — |
| `World_OpenArea` | flood fill 打开连通门 / 闸 / 密墙，重建寻路与网格 | `Player_Interact`、`autoshot`、capture |
| `RaycastProps` | 射线 vs 道具（圆 / AABB） | `RaycastWallsEx` |
| `RaycastGridWalls` | 2D DDA 逐格找墙 | `RaycastWallsEx` |
| `RaycastWallsEx` | 墙 + 道具统一射线（输出是否命中道具与道具下标） | `World_RaycastWalls`、`World_RaycastEx` |
| `World_RaycastWalls` | 只看墙 / 道具阻挡距离 | `World_HasLOS` |
| `World_RaycastEx` | 完整 3D 射线（墙 / 道具 / 地板 / 天花板，输出法线与道具下标） | `ResolveFiring` |
| `World_Raycast` | 兼容包装（不输出道具下标） | `EnemyFireShot`、`UpdateInteraction` |
| `World_DamageProp` | 道具受伤 / 破坏（抖动、叠放下落、碎片烟尘、音效、调用掉落） | `ResolveFiring`、capture |
| `World_PruneProps` | 每帧移除 `hp==0` 道具、衰减抖动、按需重建寻路 | `Game_Update` |
| `World_HasLOS` | 两点通视检测（墙 + 实心道具） | `Enemy_UpdateAll` |
| `Clamp01` | [0,1] 夹取（内部） | `World_LightAt` |
| `World_LightAt` | 静态烘焙光照：环境光 + 火把 / 火盆 + 额外光源平方衰减叠加 | `AddFloorCell`、`AddWallFace`、`World_DrawProps` |
| `GetBatch` / `PushQuad` | 按贴图取批次 / 追加四边形 | 内部 |
| `AddFloorCell` | 生成地板与（室内）天花板四边形 | `World_RebuildVisuals` |
| `AddWallFace` | 生成墙面四边形（带分段 UV 与顶点光照） | `World_RebuildVisuals` |
| `FreeBatches` / `UploadBatch` | 释放旧批次 / 上传批次三角网格 | `World_RebuildVisuals` |
| `World_RebuildVisuals` | 重建整张地图静态网格（并首次初始化材质、油桶网格） | `World_OpenArea`、`Level_ReloadLayoutAndSpawn` |
| `World_DrawBatches` | 绘制静态世界 | `Render_Frame` |
| `World_DrawProps` | 绘制道具（prop.fs、光照 tint、受击抖动） | `Render_Frame` |
| `World_ZoneName` | 世界坐标 → 中文区域名 | `DrawHud` |

### 5.6 `src/level.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `Level_CellX` / `Level_CellZ` / `Level_CellPos` | 格坐标 → 世界坐标换算 | 内部 / 工具 |
| `AddTorch` | 登记光源 + 火把精灵 | `AddWallTorch`、`AddBrazier` |
| `AddWallTorch` | 壁灯包装 | `AddTorchOnWall` |
| `AddTorchOnWall` | 把壁灯挂在格 `(fcx,fcz)` 指定墙侧（前 0.07 格） | `BuildLevelGeometry` |
| `AllocProp` | 分配道具并填默认（solid、hp=-1） | `AddProp`/`AddCrate`/`AddBarrel`/`AddBench`/`AddBrazierBase` |
| `AddBrazierBase` / `AddBrazier` | 火盆石座 / 火盆光源 + 底座 | `BuildLevelGeometry` |
| `AddExtraLight` | 额外无实体光源（彩窗月光、传送门辉光） | `BuildLevelGeometry` |
| `AddProp` / `AddPillar` | 固定布景 / 方柱 | `BuildLevelGeometry` |
| `AddCrate` / `AddBarrel` / `AddBench` | 可破坏木箱 40HP / 油桶 32HP / 长椅 70HP | `BuildLevelGeometry` |
| `BuildLevelGeometry` | 摆放全关光源与道具（按区域） | `Level_ReloadLayoutAndSpawn` |
| `SpawnAllEntities` | 摆放固定拾取物（19 件）与敌人（14 名） | `Level_ReloadLayoutAndSpawn` |
| `Level_OnPropDestroyed` | 道具破坏掉落表（木箱 / 油桶 / 长椅） | `World_DamageProp` |
| `Level_ResetDynamic` | 清空火把 / 光源 / 道具计数 + FX / 拾取物 / 敌人（当前未外部调用，保留入口） | — |
| `Level_ReloadLayoutAndSpawn` | 整关装载总流程（种子 → 读图 → 布置 → 重生 → 重建网格 → 清统计） | `Game_Init`、`Game_StartNew` |
| `Level_PickupTexPath` | 拾取物贴图路径表（与 assets.c 内表等价，工具用） | — |

### 5.7 `src/fx.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `Impacts_Reset` | 清空弹孔与血花池 | `Game_StartNew` |
| `DrawImpactFacet` | 旧版 3D 弹孔碎片辅助（**未使用**，可删） | — |
| `FX_UpdateMarks` | 弹孔寿命推进 | `FX_Update` |
| `FX_SpawnImpact(pos,normal,wood,metal)` | 添加弹孔贴花（池满覆盖最旧） | `ResolveFiring`、`EnemyFireShot` |
| `FX_SpawnImpactSmoke` | 命中短促烟尘 | `ResolveFiring` |
| `FX_SpawnGore` | 血肉粒子喷溅 | `ResolveFiring`、`Enemy_TakeDamage`（死亡血雾用 `FX_SpawnBlood`） |
| `FX_SpawnGoreSplat` | 带贴图的大血花 billboard ×3 | `ResolveFiring` |
| `RandF` | 随机浮点（内部） | 内部 |
| `FX_Reset` | 清空粒子 / 曳光 / 消息 / 血花 | `Level_ReloadLayoutAndSpawn`、`Level_ResetDynamic` |
| `AllocParticle` | 取空闲粒子槽（满了返回 NULL） | 内部各 Spawn |
| `FX_SpawnBlood` | 血雾粒子 | `ResolveFiring`、`Enemy_TakeDamage`、`EnemyFireShot` |
| `FX_SpawnSparks` | 加色火花（金属 / 命中 / 破坏） | `ResolveFiring`、`EnemyFireShot`、`FX_SpawnDebris` |
| `FX_SpawnDust` | 烟尘团 | `World_DamageProp`、`Player_Interact` |
| `FX_SpawnDebris` | 碎片（木 / 金属 / 石），金属附火花 | `World_DamageProp`、`ResolveFiring` |
| `FX_SpawnMuzzleSmoke` | 枪口硝烟 | `FireWeapon` |
| `FX_AddTracer` | 添加曳光（池满环形覆盖） | `ResolveFiring`、`EnemyFireShot` |
| `FX_Message` | 推送顶部消息（最多 5 条） | `Player_Pickup`、`Player_Interact`、`Game` 等 |
| `FX_Update` | 每帧推进粒子 / 曳光 / 血花 / 消息 / 火把余烬 | `Game_Update` |
| `FX_DrawTracers` | 加色绘制曳光 | `Render_Frame` |
| `FX_DrawImpacts` | 绘制弹孔贴花 | `Render_Frame` |
| `FX_DrawParticles` | 投影并绘制血花贴图与粒子（火花拖尾 / 烟雾贴图 / 像素块） | `Render_Frame` |
| `FX_DrawMessages` | HUD 层绘制屏幕消息 | `DrawHud` |
| `Pickups_Reset` | 清空拾取物池 | `Level_ReloadLayoutAndSpawn`、`Level_ResetDynamic` |
| `Pickup_Spawn` | 按格坐标生成固定拾取物 | `level.c SpawnAllEntities`、测试 |
| `Pickup_SpawnWorld` | 按世界坐标生成掉落（自动离墙 0.6m） | `Level_OnPropDestroyed`、`Pickup_DropLoot`、测试 |
| `Pickup_DropLoot` | 按敌人类型掉落 | `Enemy_TakeDamage` |
| `Pickup_UpdateAll` | 每帧拾取检测（半径 1.15m / 圣印 1.45m、存活 0.2s 后可拾） | `Game_Update`、QA |
| `Pickup_DrawAll` | 绘制拾取物 billboard（bob / 圣印脉动） | `Render_Frame` |

### 5.8 `src/render.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `Game_IsPlaying` | 状态 == `STATE_PLAYING` | 预留 |
| `BuildSkyMesh` | 生成 36 段天空筒 | `Render_Init` |
| `Render_Init` / `Render_Shutdown` | 初始化天空网格与材质 / 释放 | `main` |
| `DrawSky` | 绘制天空筒（临时关雾、关背面剔除） | `Render_Frame` |
| `DrawBillboardCut` | 面向相机的 billboard 绘制（uvRect / tint / alphaCut） | 内部及 `Render_DrawBillboard` |
| `Render_DrawBillboard` | 对外 billboard 接口（cut 0.45） | `Pickup_DrawAll`（fx.c） |
| `DrawLevelSprites` | 旗帜、传送门、火把托架与火焰动画 | `Render_Frame` |
| `DrawEnemies` | 敌人按远→近排序绘制（图集帧、闪白、枪口火光） | `Render_Frame` |
| `UI_DrawNineSlice` | 九宫格面板拉伸 | `DrawHud`、`game.c` 各覆盖层 |
| `UI_DrawThreeSlice` | 水平三段拉伸（按钮 / 横幅） | `DrawMenuList`、`DrawRibbon` |
| `DrawTextAligned` | 带投影对齐文字（0 左 / 1 中 / 2 右） | `DrawHud`、`DrawReloadBar` |
| `DrawReloadBar` | 装填进度条 | `DrawHud` |
| `DrawHud` | 游戏中 HUD（状态板 / 区域 / 击杀计时 / 目标 / 提示 / Dev 标记 / 消息） | `Render_Frame` |
| `TitleCamera` / `TitleCameraForFx` | 标题环绕机位 / 供 FX 取相机 | `Render_Frame`、`FX_DrawImpacts` |
| `Render_Frame` | 整帧渲染总入口（见 §7） | `main`、`autoshot` |
| `Render_DrawViewModelLayer` | HUD 之上绘制准星 / 命中反馈 | `Render_Frame` |

### 5.9 `src/assets.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `LoadTexPoint` / `LoadTexSmooth` | 点采样 / mipmap 双线性贴图加载（缺失告警） | 内部 |
| `LoadSfxFile` | 加载 `audio/<name>` 音效 | 内部 |
| `Utf8Next` | UTF-8 解码（解析 glyph 表） | `BuildGlyphList` |
| `BuildGlyphList` | 组装传给 `LoadFontEx` 的码点表（ASCII + `ui_glyphs.txt` + 保底标点） | `Assets_Load` |
| `LoadUiFont` | 载入 Fusion Pixel 并设点采样 | `Assets_Load` |
| `Assets_InitMeshes` | 建立共享 billboard 四边形与材质 | `Assets_Load` |
| `Assets_Load` / `Assets_Unload` | 全部资源载入 / 释放 | `main` |
| `Assets_SetCursorVisible` | 切换鼠标光标 | `Game_SetState` |
| `Assets_PlaySfx` / `Assets_PlaySfxPitch` | 固定音高 / 可变音高播放音效 | 全项目 |

### 5.10 `src/dev.c`、`src/hud.c`、`src/autoshot.c`

| 函数 | 职责 | 调用方 |
|---|---|---|
| `Dev_Options` / `Dev_IsToggleOn` / `Dev_ToggleLabel` / `Dev_IsActionEnabled` / `Dev_PanelHint` | 面板绘制所需的只读查询（由 `DrawDevOverlay` 调用） | `game.c` |
| `Notice` | 面板顶部操作反馈（2.8s） | `Dev_Select` |
| `Dev_ResetSession` | 清空整个开发者会话 | `Game_Init`、QA |
| `OpenPanel` / `ClosePanel` | 打开（记录来源状态 / 暂停）/ 关闭（恢复状态、锁存扳机） | `Dev_UpdateInput`、`Dev_Select` |
| `GrantAllWeapons` | 解锁三把武器（满弹），写 `unlockedWeapons[]` | `Dev_Select` |
| `Dev_Select` | 执行第 index 项（开关 / 补满 / 关闭） | `PanelInput`、测试 |
| `PanelInput` | 面板内 W/S 导航 + Enter/V 确认 + Esc 关闭 | `Dev_UpdateInput` |
| `Dev_UpdateInput` | 每帧开发者输入：面板导航或 O→K→V 秘钥序列 | `Game_Update` |
| `Game_GetUiFont` / `Game_ReleaseUiFonts` | 字体句柄获取 / 释放钩子（`Player_DrawShotFeedback` 等使用） | 全项目 / `Assets_Unload` |
| `ShotRender` / `ShotPlace` / `ShotSim` / `AutoShot_Run` | 自动截图（14 张）+ 交互回归（南门、军械库门、礼拜堂门、铁闸） | `main`（`-DAUTOSHOT`） |

---

## 6. 玩法系统与数值设计

### 6.1 武器（`player.c` 顶部 `g_weaponDefs`）

| 槽位 | 武器 | 弹匣 / 备弹上限 | 弹丸 | 单发伤害 | 散布 | 射击间隔 | 装填 | 自动 | 射程 | 爆头倍率 | 获取 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | 手枪 | 12 / 96（初始 48） | 1 | 22 | 1.3° | 0.33s | 1.05s | 否 | 44m | ×2.6 | 初始 |
| 1 | 霰弹枪 | 6 / 36（拾取至少 16） | 8 | 11 | 5.2° | 0.80s | 1.60s | 否 | 20m | ×1.7 | 礼拜堂 (34.5,15.5) |
| 2 | 冲锋枪 | 32 / 160（拾取至少 64） | 1 | 13 | 2.7° | 0.085s | 1.45s | 是 | 36m | ×2.0 | 军械库 (4.5,19.5) |

- **霰弹距离衰减**：单颗弹丸伤害 × `clamp(1.05 - 0.55*(距离/射程), 0.40, 1.0)`。
- **后坐力**：每发写入 `kickVelPitch += recoilPitch*17`（度→弧度）、`kickVelYaw += ±recoilYaw*9.5`，由 `Player_Update` 中的欠阻尼弹簧回正（刚度 130、阻尼 15）。
- **开火条件**：未收枪 / 已举稳（`equipPhase >= 1`）/ 未装填 / `fireCooldown <= 0` / 扳机未锁存。
- **切枪**：`holstering`（0.115s 放下）→ 到 0 时换 `weapon = switchTarget` → `equipPhase` 以 0.155s 举起；期间再按别的槽位会改 `switchTarget`（最后请求获胜）。
- **装填音节奏**：手枪 / 霰弹枪在进度 46% 播一次 `SFX_RELOAD`；冲锋枪在 27%–84% 间每 0.088s 播一次；霰弹枪开火与装填完成后由 `pumpTimer` 触发两次 `SFX_SHELL`（上膛 + 推回）。
- **脚步**（按脚下格字符）：`_`/`w` → `step_wood1..4`；`r` → `step_carpet1..4`（音量 ×0.78）；其余 → `step_stone1..4`。节拍 timer 0.48s / 速度缩放；蹲 0.22、走 0.42、冲刺 0.56；音高 ±7%；冲刺每步 `Enemy_AlertNoise(6.5m)`；跳跃 / 落地各播一次较低音高的脚步声。

### 6.2 敌人（`enemy.c` `s_defs`）

| 类型 | 名称 | HP | 速度 | 体型 | 攻击距离 | 发现距离 | 伤害 | 点射冷却 | 瞄准 | 点射间隔 | 连发 | 散布 | 得分 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| GUARD | 守卫 | 48 | 2.25 | 1.00 | 15m | 15.5m | 7 | 1.55s | 0.42s | 0.30s | 2 | 4.2° | 100 |
| ELITE | 精锐守卫 | 84 | 2.65 | 1.08 | 19m | 18m | 11 | 1.30s | 0.36s | 0.20s | 3 | 3.2° | 250 |
| INQUISITOR | 审判官 | 380 | 2.15 | 1.72 | 23m | 22m | 15 | 1.10s | 0.48s | 0.15s | 5 | 3.4° | 1000 |

- 敌人子弹命中玩家后，距离 > 22m 伤害 ×0.72；受击硬直会打断点射；爆头判定为命中高度 > 身高 80%（`Enemy_Raycast`）。
- 玩家打敌人：普通伤害乘武器 `headMult`；`g_dev.oneShot` 时伤害直接 99999（仍记录爆头）。
- 敌人构成：大厅 4 守卫 + 1 精锐；军械库 2 守卫；礼拜堂 2 精锐 + 2 守卫；圣所 1 审判官 + 2 精锐（共 14）。

### 6.3 拾取物与掉落

| 拾取物 | 效果 | 备注 |
|---|---|---|
| `PICKUP_HEALTH_S` | 生命 +15 | 满血不可拾（无敌状态例外） |
| `PICKUP_HEALTH_L` | 生命 +40 | 同上 |
| `PICKUP_ARMOR` | 护甲 +30 | 护甲满不可拾（无敌例外） |
| `PICKUP_AMMO_BULLETS` | 手枪备弹 +18 | 达 `maxReserve` 不可拾 |
| `PICKUP_AMMO_SHELLS` | 霰弹 +8 | 需已拥有霰弹枪 |
| `PICKUP_AMMO_SMG` | 冲锋枪弹 +40 | 需已拥有冲锋枪 |
| `PICKUP_WEAPON_SHOTGUN` | 获得霰弹枪：满弹匣 + 备弹至少 16，自动切枪 | 已拥有则不可拾（`CanPickup` 返回 false） |
| `PICKUP_WEAPON_SMG` | 获得冲锋枪：满弹匣 + 备弹至少 64，自动切枪 | 同上 |
| `PICKUP_SIGIL` | 圣印 +1（3 枚开铁闸） | `g_dev.allSigils` 时不可拾 |

**道具掉落表**（`Level_OnPropDestroyed`，r = rand()%100）：

| 道具 | 掉落 |
|---|---|
| 木箱 `LOOT_CRATE` | r<28 手枪弹；<46 绷带；<62（已有霰弹枪? 霰弹 : 手枪弹）；<78（已有冲锋枪? SMG 弹 : 绷带）；<91 护甲；否则治疗药剂 |
| 油桶 `LOOT_BARREL` | r<42 手枪弹；<72 绷带；否则护甲 |
| 长椅 `LOOT_BENCH` | r<55 护甲；否则治疗药剂 |

**敌人掉落**（`Pickup_DropLoot`）：守卫 36% 掉 1 件（子弹 / 绷带 / 霰弹 / 护甲）；精锐 68% 掉 1 件（护甲 / 大治疗 / SMG 弹 / 霰弹）；审判官必掉 3 件（大治疗 + 护甲 + SMG 弹）。

**地图固定刷新点**（`SpawnAllEntities`）：大厅 圣印(15.5,22.5,台高0.9)、子弹(18.5,15.5)、绷带(24.5,17.5)、霰弹(19.5,22.5)；军械库 冲锋枪(4.5,19.5)、SMG 弹(3.5,20.5)、护甲(3.5,15.5)、绷带(8.5,14.5)、子弹(8.5,19.5)、圣印(4.5,21.5,台高0.9)；礼拜堂 霰弹枪(34.5,15.5)、圣印(34.5,13.9,祭坛高1.15)、霰弹(33.5,22.5)、绷带(31.5,21.5)、护甲(36.5,14.5)、大治疗(37.5,22.5)；圣所 大治疗(19.5,2.5)、护甲(20.5,6.5)、SMG 弹(16.5,1.5)。共 19 件。

### 6.4 伤害、护甲与反馈

- 玩家 100 生命，护甲最多吸收 50% 伤害（先扣护甲）；受伤触发 `hurtFlash`、`shake`、受伤音效。
- 命中反馈链路：`ResolveFiring` → `ShotFeedback`（`hit/killed/head/hitStrength/recoil/aimSpread/combo/...`）与 `Player.hitMarker/headMarker/headshotLock/hitAge` → `Player_DrawShotFeedback` / `Player_DrawHitmarker` / `post.fs` 与 `Player_Update` 中逐帧衰减。
- 顿帧：击杀 0.05s / 爆头击杀 0.07s / 爆头命中 0.028s；震屏：击杀 0.24 / 爆头击杀 0.34；`hitStop` 由 `Game_Update` 统一换算 `simDt`。

### 6.5 通关流程与目标文案

`Game_ObjectiveText()` 按顺序判定：铁闸开 → 「穿过铁闸，踏入黑曜圣所」；南门未开 → 「推开前庭北面的木门…」；3 圣印 → 「沿大厅北侧石阶而上，开启铁闸」；`g_dev.allSigils` → 万能圣印提示；`g_dev.unlocked` → 自由探索提示；否则「搜集黑曜圣印（x/3）…」。进入圣所 (20.0, 1.95) 格 1.05m 内 → `STATE_VICTORY`。

### 6.6 计分与统计

- `g_game.kills` / `score` 在 `Enemy_TakeDamage` 击杀时累加；`shotsFired` 在 `FireWeapon` 每次开火 +1（霰弹一次开火只算 1）；`shotsHit` 在该次开火至少一颗弹丸命中时 +1；`damageTaken` 在 `Player_Damage` 累加；`playTime` 只在 `STATE_PLAYING` 累加。
- 使用过任何开发者操作会置 `g_game.cheatOrTest = true`（`Game_StartNew` 时若本会话未用过 `g_dev.used` 则清除），结算 / 暂停页会显示"开发者模式"标注。

---

## 7. 渲染管线

### 7.1 两个分辨率与目标

- 窗口：`1280×800`；3D 渲染目标 `g_target`：`640×400`（`RenderTexture2D`，点采样）。
- `Render_Frame` 在 `BeginTextureMode(g_target)` 里画全部 3D 与粒子，然后 `BeginShaderMode(g_postShader)` 用 `DrawTexturePro` 铺满窗口（`Rectangle` 高度取负以翻转 Y）。

### 7.2 绘制顺序（低分辨率目标内）

1. `ClearBackground({9,8,22})` → `BeginMode3D(s_cam)`。
2. `DrawSky`（天空筒，围绕相机 XZ）。
3. `World_DrawBatches`（静态墙 / 地 / 顶 / 门 / 窗，按贴图批次）。
4. `World_DrawProps`（箱 / 桶 / 柱 / 长椅等，`prop.fs`）。
5. `DrawLevelSprites`（旗帜 → 传送门 → 火把托架 + 火焰）。
6. `DrawEnemies`（远→近，枪口火光加色）。
7. `Pickup_DrawAll`（billboard）。
8. `FX_DrawImpacts`（`DrawBillboardPro` 弹孔，参与深度测试）。
9. `EndMode3D` → 再 `BeginMode3D` → `FX_DrawTracers`（加色线）→ `EndMode3D`。
10. `FX_DrawParticles`（在 640×400 目标内用 2D 投影画血花贴图与粒子）。

### 7.3 后处理与 2D 层

- `post.fs` 输入：`time`、`damageFlash`、`lowHealth`、`muzzle`（见 `Render_Frame`；注意命中 / 击杀的 `dmg/low` 覆盖发生在 `SetShaderValue` 之后，目前只有 `muzzle` 被真正上传，属于遗留顺序问题）。
- 之后在窗口坐标绘制：`Player_DrawViewModel`（PLAYING/PAUSED 且面板未开且 `equipPhase > 0.015`）→ `DrawHud`（仅 PLAYING）→ `Render_DrawViewModelLayer`（准星 / 命中反馈）。
- 覆盖层（标题 / 暂停 / 结算 / 帮助 / 开发者面板）在 `main` 中由 `Game_DrawOverlay` 最后绘制。

### 7.4 着色器 uniform 速查

| 着色器 | 文件 | uniform | 说明 |
|---|---|---|---|
| world | `world.vs/fs` | `fogColor` `fogStart` `fogEnd` `fogDensity` `tint` | 顶点色（`World_LightAt` 烘焙）提供光照；`tint` 为全局乘色（道具绘制时临时改） |
| prop | `prop.vs/fs` | 同上 + `propSize` `localMap` | 按局部坐标三向投影平铺，再乘 `tint`（= 光照 × 道具基色）与雾 |
| sprite | `sprite.vs/fs` | 同上 + `uvRect` `alphaCut` | billboard 精灵：图集子矩形 + alpha 镂空 |
| post | `post.vs/fs` | `time` `damageFlash` `lowHealth` `muzzle` | 低分辨率放大 + 屏幕效果 |

**绘制 billboard**：共享 `g_quadMesh`（1×1，原点在底边中心，正面 +Z），矩阵 = `Scale(w,h,1) × RotateY(面向相机) × Translate(pos)`，因此 `pos` 是贴图底边中心。`g_spriteViewYaw` 每帧由 `Render_Frame` 从相机方向算出，供 `Enemy_GetFrame` 选择 8 方向列。

---

## 8. 音频系统

- `SfxId`（`game.h`）与 `assets.c` 中的 `g_sfx[id] = LoadSfxFile(...)` 一一对应；所有音频均为现成素材（逐文件来源 / 作者 / 许可 / 裁剪区间见 `audio/SOURCES.md`）。
- 播放接口：`Assets_PlaySfx(id, vol)`（音高归 1）；`Assets_PlaySfxPitch(id, vol, pitch)`（0.5–2.0 音高，脚步 / 破碎 / 受击随机音高）。同一 `Sound` 不能叠播，循环脚步用 4 个变体降低重复感。
- 脚下材质相关：`StepSoundAt` 选脚步组；`FireWeapon` 按脚下是木 / 石选 `SFX_IMPACT_WOOD/STONE` 叠加环境枪声。
- 两条 `Music` 流（`g_musicAmbient`、`g_musicOrgan`）在 `Game_Init` 中启动循环，`Game_Update` 每帧更新并在暂停时把音量压到 45%。

---

## 9. 关卡与内容编辑指南

### 9.1 改地图布局

1. 编辑 `resources/maps/castle.map`（必须 40 行、每行 40 列；字符表见 §4.2）。
2. 跑连通性检查（BFS 所有地板格从出生点可达）。
3. 同步：`world.c` 的 `World_ZoneName`（区域名范围）、`game.c` 的 `Game_ObjectiveText`（`g_doorOpen[...]` 坐标）、`player.c` 的胜利判定坐标、`render.c` 的旗帜 / 传送门坐标、`level.c` 的出生点与摆设 / 刷新点（`SpawnAllEntities`）、`autoshot.c` 的测试站位。
4. 开门 / 铁闸位置变了的话，搜索 `g_doorOpen[` 的所有下标（`game.c`、`autoshot.c`、测试）。

### 9.2 加 / 改道具与可破坏物

- 固定布景用 `AddProp(cx, cz, y, sx, sy, sz, tex, round, tint)`；可破坏物用 `AddCrate / AddBarrel / AddBench`（或照抄其模式写新的 `Add*`，设置 `hp/maxHp/mat/loot`）。
- 堆叠：上层 `y` = 下层高度（如木箱 `0` 与 `1.05`）。若想让叠放物在被破坏后"落下"，保持其 XZ 对齐（`World_DamageProp` 用 ±(size/2+0.2) 与 `y` 容差 0.22m 判定支撑关系）。
- 新增掉落表：在 `level.c` 顶部 `enum { LOOT_* }` 加编号，在 `Level_OnPropDestroyed` 写分支。
- **注意**：`MAX_PROPS` 96、`MAX_TORCHES` 56、`MAX_PICKUPS` 72、`MAX_ENEMIES` 40，超出会被静默丢弃。

### 9.3 加敌人 / 刷新点

- `Enemy_Spawn(ENEMY_*, cx, cz, yawDeg)`；在 `SpawnAllEntities` 里添加即可，`g_game.totalEnemies` 自动等于生成数量。
- 敌人属性在 `enemy.c` 的 `s_defs[3]`；新增敌人类型需要同步 `EnemyType`、精灵图集与 `Enemy_GetFrame` 的行列布局、`Enemy_GetTexture`。

### 9.4 改武器数值 / 新增武器

- 只调数值：改 `player.c` 顶部 `g_weaponDefs[]`。
- 新增槽位需同步：`WeaponDef` 表、`Player` 中的 `owned/mag/reserve`（当前固定 3 槽）、`SfxId` + `assets.c` 音效与 `world.c`/`player.c` 的切枪音高数组、`g_texView*`、HUD `g_texWeaponUI` 与 `DrawHud` 布局、`PickupKind` 与 `Pickup_SpawnWorld` 贴图表、`Player_ResetForLevel`、`g_dev.unlockedWeapons[3]`、以及 `ui_glyphs.txt`。

### 9.5 改 UI 文案 / 新增汉字

- 修改 `src/` 里的中文字符串后，必须把新出现的字符加入 `resources/fonts/ui_glyphs.txt`（每行/连续存放皆可，读取时按 UTF-8 逐码点解析；ASCII 已自动包含）。否则该字会显示为缺字方框。
- 可用脚本收集 `src/*.c` 字符串字面量中的非 ASCII 字符后并入该文件（注意：注释中的汉字无需加入，但加入了也只是多占字体图集槽位；上限 1024 个码点）。

---

## 10. 开发者模式（`dev.c`）

- **入口**：标题 / 游玩 / 暂停界面 1.6 秒内依次按 `O → K → V`（关闭面板用 Esc / Backspace / 选择"返回游戏"）。
- **选项**：`生命不减`（`g_dev.invulnerable`，`Player_Damage` 直接忽略；同时放宽满血 / 满甲拾取）、`无限弹药`（开火不扣弹、装填不耗备弹、空备弹可装填）、`一击必杀`（伤害改 99999，保留爆头判定）、`万能圣印`（开铁闸不需要 3 圣印；并屏蔽圣印拾取）、`解锁全部武器`（`GrantAllWeapons`：三把武器 + 满弹 + 置 `g_dev.unlockedWeapons[0..2]`）、`补满生命与护甲`、`补满全部弹药`。
- **持久性语义（重要）**：
  - `g_dev` 仅存在于本次进程内存，重启游戏清空；`Game_StartNew` **不重置**开关 —— 会话内重开会保留所有开关与"开发者解锁的武器"。
  - `g_dev.unlockedWeapons[]` 只应由 `GrantAllWeapons` 写入；`Player_ResetForLevel` 在开局时对 `unlockedWeapons[i]` 为真的槽位直接给予 `owned + 满弹`。普通拾取 **不得** 写 `unlockedWeapons`（否则重开会变"幽灵武器"：0 弹药且弹药拾取被 `owned` 条件拦截）。
  - `g_dev.used` / `g_game.cheatOrTest` 标记用过作弊（结算页标注、不记正常战绩）。
- 面板绘制在 `game.c` 的 `DrawDevOverlay`；HUD 上的开发者标记在 `render.c` 的 `DrawHud`。

---

## 11. 资源管线与素材许可

- 所有素材均为现成免费资源，只做裁剪 / 缩放 / 转码 / 调色 / 堆叠，**无程序化绘制**：
  - 世界贴图：ambientCG CC0 1K-JPG（墙 / 地 / 顶 / 箱 / 桶）+ OpenGameArt 彩窗（shoehorn, CC0）+ 两张实拍古门（leeornet、saroman，**CC-BY 3.0**）→ 见 `textures/SOURCES.md`。
  - 音效：OpenGameArt 若干 CC0 包为主，石质脚步为 CC-BY 3.0（已署名 swuing / ceberation / congusbongus）→ 见 `audio/SOURCES.md`。
  - UI / 图标 / 特效 / 字体：Dark Dwellers GUI（CC0）、Tiny gun icons（CC0）、Bullet Decal / Muzzle Flash / Blood splat（CC0）、Kenney（CC0）、Fusion Pixel Font（SIL OFL 1.1）等 → 见 README 表格与各 `SOURCES.md`。
  - 武器第一人称帧改编自 Freedoom（BSD-3-Clause）。
- **修改许可相关文件时**：新增 / 替换素材必须同步更新 `SOURCES.md`、README 素材表和 `DEVELOPMENT_NOTES.md`。
- 字体：`BuildGlyphList` 读取 `fonts/ui_glyphs.txt`；`Assets_Load` 只调用一次 `LoadFontEx`，四个 `Font` 句柄共享同一图集，`Assets_Unload` 只 `UnloadFont(g_fontHud)` 一次。

---

## 12. 测试与验证

### 12.1 构建

- 正式构建：`mingw32-make config=release_x64` → `bin/Release/FPS.exe`（构建文件为模板提供，不在本次改动范围）。
- 测试构建直接复用 `gcc` 编译 `src/*.c`（排除 `main.c` / `autoshot.c`）并链接外部 harness；`-DAUTOSHOT` 时改为编译 `src/*.c` 连同 `autoshot.c`。

### 12.2 逻辑回归（外部 harness，不在版本库）

- 历史 harness 位于项目外的临时目录（如 `qa_dev.c`），初始化 `InitWindow` → `Assets_Load` → `Render_Init` → `Game_Init` → `Game_StartNew`，然后直接调用函数、用 `step(n)` 手动推进（每步调用 `Player_Update / Enemy_UpdateAll / FX_Update / Pickup_UpdateAll`）。
- 当前共 **34 项断言**：切枪各种场景（收枪 / 取消 / 最后请求获胜 / 未拥有拒绝 / 切枪取消装填 / 空弹匣自动装填）、开发者各开关（无敌、无限弹药、一击必杀、万能圣印、解锁武器满弹、补满）、重开保留开关、**开发者解锁武器重开仍满弹 + 弹药可拾**、**无敌满血可捡绷带**、**正常流程重开武器与拾取点复位**。
- 改动涉及切枪 / 拾取 / 开发者逻辑时应补对应断言。

### 12.3 自动截图与交互回归（`-DAUTOSHOT src/*.c` → `AutoShot_Run`）

- 输出 14 张 `screenshots/shot_XX_*.png` 与 5 条 `INTERACT TEST` 日志：
  - 南木门 `(19,24)(20,24)`：`prompt="按 E 推开木门" kind=1` → 按 E → `doorOpened=1 walkable=1 movedThrough=1 prompt=""`；
  - 军械库门 `(10,17)(10,18)`：`opened=1`；
  - 礼拜堂门 `(30,17)(30,18)`：`opened=1`；
  - 铁闸 `(19,11)(20,11)`：`lockedKind=2 staysShut=1 unlockedKind=3 opened=1`。
- 另有外部 `-DDEV_CAPTURE` 截图脚本（临时目录 `capture.c`）：覆盖新地图各区域、三把枪待机 / 开火 / 命中、木箱 / 油桶 / 长椅破坏与掉落、SMG 拾取、叠放木箱落地等画面，并断言 `PICKUP` / `BREAK` 日志。

### 12.4 提交前自查

1. 改过中文界面文案 → 更新 `ui_glyphs.txt`。
2. 改过地图 / 门 / 楼梯坐标 → 同步 §4.3 列表中的硬编码坐标与 `autoshot.c`。
3. 改过 `Prop` / `Pickup` / `PickupKind` / `SfxId` / `WorldTexId` → 同步 `assets.c` 表与 `SOURCES.md`。
4. 跑逻辑回归（应为 0 fail）与 `autoshot`（5 条日志全部符合预期）。
5. 释放检查：`Assets_Unload` 里不要重复卸载共享资源（字体四句柄一份图集；`g_texViewB[0..1]` 与 `g_texView` 同纹理；`g_quadMat` 不 `UnloadMaterial`）。

---

## 13. 已知限制与技术债（接手时心里有数）

1. **后处理命中反馈未上传**：`Render_Frame` 中 `dmg/low` 的命中 / 击杀覆盖写在 `SetShaderValue` 之后，实际未生效（仅 `muzzle` 被重新上传）。如需启用"击杀闪白 / 命中微亮"，把 `SetShaderValue(g_postDamage/g_postLowHealth)` 调到覆盖逻辑之后。
2. **`FX.c` 的 `DrawImpactFacet` 未使用**：早期 3D 三角弹孔遗留，可安全删除。
3. **静态局部/全局状态**：`enemy.c` 的 `s_alertCooldown`、`FX.c` 的 `emberAcc`、`Player_Update` 的 `s_pumpChambered`、`MenuInput` 的 `lastMouse`、`autoshot` 的 `s_tracerNext` 等为函数内静态变量，重开一局不会重置（影响极小；若做完整 reset 需留意）。
4. **对象池满时静默失败**：`AllocParticle` / `Pickup_Spawn` / `Enemy_Spawn` / `AllocProp` / `AddTorch` 等满了直接丢弃，不报错；调参数时注意上限。
5. **`World_PointIndoor`、`Player_CurrentWeapon`、`Game_IsPlaying`、`Level_ResetDynamic`、`Level_PickupTexPath`、`Render_DrawViewModelInHud`** 等接口当前无活跃调用方，属于保留 / 兼容入口。
6. **`S` 密墙**：新地图未使用，但 `UpdateInteraction` / `Player_Interact` / `World_OpenArea` 仍保留完整流程。
7. **`g_dev.unlockedWeapons[]` 语义**：见 §10；不要在普通拾取路径写入它。
8. **字体图集上限 1024 码点**：`BuildGlyphList` 的 `out` 容量为 1024；若 `ui_glyphs.txt` 异常膨胀（例如把全部注释汉字也收集进去），可能超限导致尾部字符缺失。只收集界面文案用字即可。
9. **硬编码坐标**：`render.c` 旗帜 / 传送门、`player.c` 胜利点、`world.c` `World_ZoneName`、`game.c` `Game_ObjectiveText` 与 `autoshot.c` 站位均与新地图绑定，改图必须同步。

---

## 14. 交接清单

- [ ] `src/` 每个文件顶部有模块总览，每个函数前有职责 / 调用方注释（已完成，可继续补充细节）。
- [ ] 阅读顺序建议：`game.h` → `main.c` → `game.c` → `player.c` → `world.c` → `enemy.c` → `level.c` → `fx.c` → `render.c` → `assets.c` → `dev.c` → `autoshot.c`。
- [ ] 想快速改数值：`player.c` 的 `g_weaponDefs`、`enemy.c` 的 `s_defs`、`level.c` 的 `BuildLevelGeometry/SpawnAllEntities`。
- [ ] 想快速定位画面问题：`render.c` `Render_Frame` + 各 `shaders/*.fs`；世界几何问题看 `world.c` 的 `AddWallFace/AddFloorCell`。
- [ ] 资源来源与许可：`resources/textures/SOURCES.md`、`resources/audio/SOURCES.md`、`resources/ui/*/SOURCES.md`、`resources/weapon/...`、`resources/DEVELOPMENT_NOTES.md`。
- [ ] 提交前跑：release 构建 + 逻辑回归 34 项 + `autoshot` 5 条交互日志 + 必要截图目检。

---

*本文档随代码演进维护；改动架构、状态机、函数签名、地图格式、素材来源或许可时，请同步更新对应章节与源码注释。*

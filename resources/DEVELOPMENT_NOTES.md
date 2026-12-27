# 黑曜堡 · 开发交付说明

本项目只改动 `src/` 与 `resources/`，根目录构建文件（`Makefile`、`FPS.make`、`raylib.make`、`build-*.bat`、`.gitignore` 等）保持原样。原地图、敌人 AI、爆头倍率、计分与所有伤害公式保留。所有第三方素材均为现成免费资源，只做裁剪、最近邻缩放、透明通道整理或 9-slice 拉伸，**不做任何程序化绘制**。

---

## v2.0 重构（2026-12，当前最新）：数据驱动 3D 关卡 + 引擎 / 内容包分离

> 下文的“当前最新”“本轮”等表述均为 v1 时期记录；v2 的当前架构请看 `DEVELOPMENT_GUIDE_v2.md` 与 `CONTENT_GUIDE.md`。

### 1. 地图：字符网格 → 结构化 3D 关卡

- 新增 `resources/levels/obsidian_keep.json`（v2 关卡，单位米）：`brushes[]` 盒体 / 参数化楼梯、`doors[]`、`lights[]`、`props[]`、`pickups[]`、`enemies[]`、`zones[]`、`landmarks[]`、`atmosphere{}`、`spawn{}`。
- `tools/import_castle_v1.py` 从旧 `castle.map` + 旧 `level.c` 做了一次迁移（旧输入快照在 `tools/legacy/`），并顺手升级了空间设计：分房间层高（大厅 7.4 m、礼拜堂 6.2 m、军械库 / 前厅 4.6 m、走廊 4.0 m）、大厅木梁、礼拜堂 / 军械库横梁、大厅 0.22 m 红毯石台、12 级石阶从铁闸下升到 **+2.8 m 圣所高台**（平台之上净高 6.4 m）。之后 JSON 成为唯一数据源，生成器只作迁移溯源。
- `src/world.c` 重写：不再有 `g_map / g_doorOpen / g_doorFloor / World_LoadMap / World_OpenArea / World_BlockedAt / World_LightAt / World_Cell*`。改为 `Brush/Door/LevelMaterial` 运行时模型；真实 Y 轴地面查询 `World_GroundY`（地板顶面 + 楼梯连续坡面）、身体区间碰撞 `World_BlockedAt3D`、分轴台阶移动 `World_TryStepMove`（≤0.36 m）/ 空中移动 `World_AirMove` / 敌人贴地 `World_MoveActor`；`World_RaycastFull`（盒体 / 楼梯坡面 / 关闭的门 / 道具，真实法线）。
- 动态门：木门两叶（同一 `leafMesh`）绕门轴 `RotateY(±θ)` 打开，铁闸 `slabMesh` 上升 4 m；`World_OpenDoor / World_UpdateDoors / World_DoorIsOpen / World_DoorIsClosed / World_FindDoor`。关闭时通过 `doors[].navCells[]` 阻断寻路格；门楣盒体与门洞地面盒体在 JSON 中补齐。
- 寻路：`World_RebuildNav` 改为从几何反推 40×36 格（`GroundY → BlockedAt3D → navCells`）；BFS 与敌人 AI 接口不变。
- `level.c` 改为只做实例化与通用掉落表解释（`Level_DropLootTable`）；`Player_ResetForLevel` 使用 JSON `spawn` + `rules.startLoadout`；玩家可在真实楼梯 / 矮台上行走，`enemies` 自动贴合高台高度（BOSS 2.80 m）；`Pickup_Spawn` 世界坐标、`Pickup_UpdateAll` 增加高度差 ≤1.6 m、`Pickup_SpawnWorld` 保留高台高度。

### 2. 渲染：烘焙顶点色 → 法线贴图 + 实时动态光照

- `world.vs/fs`、`prop.vs/fs` 重写：顶点 / 片元世界空间法线、切线；运行时法线贴图（`assets.c MakeNormalMap` 由 21 张 1K 漫反射亮度场生成，环绕边界避免平铺接缝）；动态点光数组（最多 64 盏，当前 48 盏；窗口化平方衰减、Lambert + Blinn-Phong 高光与粗糙度 / 金属度）；冷色方向主光 + 半球环境光；自发光彩窗；`1-exp(-c*exposure)` 色调映射；线性深度雾。
- 静态世界网格由 `BuilderBox / BuilderStairs` 生成带 `normals + tangents` 的 `Mesh`（共 22 个材质批次、约 4700 顶点）；门叶 / 闸板独立网格。`World_SetupShader` 按 `shader.id` 缓存 uniform 位置；`World_DrawGroundShadows` 新增径向渐变 alpha 接地阴影（`shadow.vs/fs`）；火盆新增石碗造型道具、火焰加大。
- `render.c`：删除旧 world / prop uniform 全局句柄；每帧对两个 shader 调 `World_SetupShader`；3D 阶段顺序：天空 → 静态世界 → 门 → 接地阴影 → 道具 → 旗帜 / 火焰 / 敌人 / 拾取物 / 贴花；`DrawSky` 临时 `fogDensity=0`。`TitleCamera` 与 `autoshot` 的 `ShotPlace` 自动按脚下地面取 y。

### 3. 引擎 / 内容包分离（用户要求：设定不要深度嵌入运行时）

- 新增 `resources/game.json` 内容清单 + `resources/defs/{weapons,enemies,pickups,props,loot,rules}.json` + `resources/locale/zh-CN.json`；新增 `src/content.c`（加载器、id 解析、`Loc_Get/Loc_Fmt`、`Content_ObjectiveText`）与 `src/json.c/.h`（零依赖只读 JSON DOM 解析器）；`FPS.make` 新增 `content.o / json.o`。
- 删除 `player.c` 的 `g_weaponDefs[3]` 静态表；`Player` 的 `owned/mag/reserve/weaponHistory`、`DevMode.unlockedWeapons` 扩成 `MAX_WEAPONS(8)`，数字键 1–8、滚轮、HUD 图标 / 名称 / 视图模型锚点 / 枪口 / 后坐位移 / 准星参数 / 音效 / 伤害等全部由 `weapons.json` 驱动（`viewProfile` 选择内置的 pistol/shotgun/smg 动作档案）。
- `enemy.c` 删除 `s_defs[3]` 与 `ENEMY_*` 固定下标特判；`g_enemyDefs[8]` 来自 `enemies.json`（属性、8×7 图集、音效、`boss / painSound / stagger / tint / muzzleColor / lootTable / deathMessageKey`）。`Enemy_GetTexture` 返回原型贴图；`Pickup_DropLoot` 走通用掉落表。
- 拾取物：删除 `PickupKind` 固定枚举与 `switch`；`PickupTypeDef`（`health / armor / ammo / weapon / sigil` 五种效果）由 `pickups.json` 定义并加载自己的贴图；`Player_CanPickup / Player_Pickup / Pickup_DrawAll` 通用化；拾取提示用 locale。
- 道具：删除 `LoadProps` 里按 crate/barrel/bench 分支；`PropTypeDef`（`props.json`）+ 关卡实例 `type`；`Prop.loot` → `lootTable`；`Level_OnPropDestroyed` 的硬编码概率表改为 `Level_DropLootTable` 解释 `loot.json`（权重、必掉、`ifOwnedWeapon` 条件、offset）。新增 `brazier_bowl` 原型与大厅矮台。
- 规则 / 目标：`rules.json` 的 `relicRequired / gateRequiresRelics / startLoadout / startWeapon / objectives[] / allRelicsMessageKey`；`Game_ObjectiveText` 改为 `Content_ObjectiveText()`；铁闸提示 / 锁定消息 / 集齐播报 / 死亡消息均走 locale 与 `g_rules`。
- 文案／UI：`game.c / dev.c / render.c / player.c` 的界面与提示字符串全部迁入 `locale/zh-CN.json`（`Loc_Get` / `Loc_Fmt`）；剩余中文仅为 content/world 的兜底默认值。`tools/update_glyphs.py` 从 C 字面量与 JSON 文案值收集用字刷新 `fonts/ui_glyphs.txt`（约 380 个字形，无缺字警告——注意不要扫描注释 / `comment` 字段，否则会膨胀到 1053 超过 1024 上限）。
- 文档：新增 `resources/CONTENT_GUIDE.md`、`resources/DEVELOPMENT_GUIDE_v2.md`；重写 `README.md`；旧 `DEVELOPMENT_GUIDE.md` 顶部标注为 v1 历史文档；`DEVELOPMENT_GUIDE_v2.md` §7 记录本次踩坑清单。

### 4. 验证

- `mingw32-make config=release_x64 FPS` 通过。
- `tools/run_autoshot.ps1`：15 张截图刷新，交互断言（front_door / armory_door / chapel_door / gate）、`HEIGHT TEST`（坡面中段 2.04 m、平台 2.80 m、BOSS 在台上）全部通过；日志无 `WARNING / ERROR`。
- `docs/screenshots/` 保存当前 README 展示图（大厅 / 石阶 / 礼拜堂 / 圣所）。

---

## v2.1 修复轮（2026-12）：底层碰撞 / 台阶边缘 / 道具顶面 / 3D 资产导入接口

> （已被下面的 v2.2 接续，保留作历史记录。）以下改动针对引擎底层通用机制，不是对某个场景资源的单独补丁。

### 1. 台阶 / 矮台边缘卡顿（必须跳一下）—— 根因与修复

- **根因**：v2.0 的 `TryStepAxis` 只对**脚底中心点**做 `GroundY`，而身体碰撞是对半径 0.30 m 的圆柱做：
  上矮台时，圆心还没进入平台，脚底圆已碰到平台侧面 → 侧面被当成墙挡住；
  下矮台时，圆心刚离开平台，`GroundY` 就掉回地面，而脚底圆仍压着平台侧面 → 再次被挡。
  2.8 m 高台顶端上/下也有同类边界；2D 平台逻辑与 3D 身体碰撞不一致。
- **修复**：新增 `World_StandY(x,z,maxY,radius,&found)` 脚底圆（footprint）支撑查询——地板、楼梯连续坡面、所有 collide 盒体顶面、实心道具顶面、关闭的门顶面都算；`TryStepAxisEx` 用 `radius+0.02` 的脚底圆取 `gy`，上台阶在脚底圆刚碰到边缘时就迈上；下小落差在脚底圆完全离开平台前一直保持平台高度，不会让平台侧面挡路；落差 > `stepUp+0.15`（玩家）时只水平移动、保持 `y`，交由竖直物理下落（`World_MoveActor` 的敌人版仍贴地）。玩家静止时不会因为碰撞圆碰到旁边平台而被自动抬升（竖直贴合只在 `gy <= pos.y+0.012` 时生效）。
- **验证**：`STEP TEST dais`（World_TryStepMove 直上 8 m、直下 8 m，不跳；`upY=0.235, downY=0.000, upOk=1, downOk=1`）；`STEP TEST stairs full`（从铁闸门槛到平台 12 m 再原路返回 14 m，共 260 步；`topY=2.800, peakY=2.800, backY=0.000, upOk=1, downOk=1`）。

### 2. 实心道具顶面 / 跳跃碰撞

- **根因**：`GroundY` 只认 `role=floor`，实心道具（工作台、长椅、祭台、木箱）只在水平面被当成阻挡；跳上去后没有“顶部支撑”，竖直落地逻辑直接穿透到地面，于是沉进模型内部；上升时也没有底面碰撞。
- **修复**：`World_StandY` 纳入实心道具顶面（并含圆柱 / 盒体 footprint）；`World_CeilingHit(x,z,radius,oldHead,newHead,&bottom)` 补上升顶头；玩家 `Player_Update` 的在地面贴合 / 空中上升 / 下落落地全部改用 `World_StandY`。走出高道具（如 0.86 m 工作台）不再被边缘挡住：水平移出后保持高度，`onGround` 判定落差 > 0.40 m 转为下落。
- **验证**：`PROP TEST` 工作台 `benchTop=0.86`、火盆 `brazierBlocks=1 brazierRay=1 brazierNotSteppable=1`；`LEDGE TEST` 从 0.86 m 台面走出 24 步全部成功且保持 y=0.86、下方地面 0.00 → `wouldFall=1`。

### 3. 大厅火盆浮空感 / 没有碰撞

- **根因**：① `brazier_base` / `brazier_bowl` 是 `solid:false` 装饰道具，不挡人 / 子弹，也没有寻路阻挡；② 视觉部件在背光面偏暗，火盆基座像浮在火光下面；③ v2.0 的 `TintFromJson`/`LoadProps` 对 archetype tint 没夹到 0..1，尝试提亮到 1.12 时直接 `(unsigned char)(1.12*255)` 溢出成蓝色（29,12,250）——这也是一个通用颜色转换 bug。
- **修复**：`brazier_base` 原型改为 `solid:true`，实例碰撞 / 视觉高度延伸到 1.25 m（`0.84*scale` 直径圆柱），可挡人挡子弹、顶面可站立（但 >0.42 不可一步迈上）、进入寻路、接地阴影正常；新增暖色 `brazier_stone` 材质（`floor_step` 贴图 + emissive 0.10 + 材料 tint 1.25/1.08/0.92）并让火盆座 / 碗 tint 在 0..1 内；`LoadPropTypes` 与 `LoadProps` 都夹取 tint，杜绝再次溢出。壁挂火把仍为装饰性贴墙精灵。
- **验证**：`PROP TEST` 的 `brazierBlocks/brazierRay/brazierNotSteppable` 全为 1；新增 `shot_16_hall_brazier.png` 火盆近景（金色石材、落在地面、带接地阴影）。

### 4. 3D 模型资产导入接口（本轮只建接口，不导入模型）

- 新增 `src/assets3d.h` / `src/assets3d.c` 与 `resources/defs/models.json`（`models:{}` 为空），`resources/game.json` 增加 `"models": "defs/models.json"`；`FPS.make` 增加 `assets3d.o`。
- API：`Assets3D_LoadManifest / Unload / Count / Find / FindIndex / At / ValidatePath / Load / Draw / DrawById / ResourceRoot / SupportedFormats`。
- 基于 `resource_dir.h`：`assets3d.c` include 它并在 cwd 不是 resources 时兜底 `SearchAndSetResourceDir("resources")`；所有路径相对 resources 根并做规范化安全校验（绝对路径 / 盘符 / `..` / `.` / 空段 / 控制字符 / 冒号 / 扩展名白名单 / 文件存在），失败给出原因。
- 支持 raylib 6.5 `LoadModel` 的 `.glb / .gltf / .obj / .iqm / .m3d / .vox`；懒加载 / `preload:true` 可预热；计算缩放 + pivot 后的包围盒；`DrawModelEx` 绘制时把 pivot 对齐到摆放点；`Content_Unload` 释放模型。**未附带任何模型文件**。
- 接入点：`PropTypeDef` 增加 `modelId / modelIndex / modelYawDeg / modelScale`；`props.json` 原型写 `"model":"<id>"` 时 `World_DrawProps` 用 `Assets3D_DrawById` 替换内置方块 / 圆柱（失败回退），碰撞仍走已修复的通用道具三维碰撞 / 顶面支撑。
- 验证：`ASSET3D TEST`（注册表 0、资源根正确、扩展名 / 目录穿越 / 绝对路径 / 缺失文件 / 未知 id 全部被拒）；临时写入 12 三角形 OBJ + `preload:true` 实测 `Assets3D: loaded 'selftest' meshes=1 materials=1 triangles=12 bounds=(-0.50..0.50, 0.00..1.00, -0.50..0.50)` 后删除，恢复空注册表。
- 文档：`CONTENT_GUIDE.md` 新增 §7（接口 / 格式 / schema / 用法 / 边界）与 §8（碰撞支撑底层规则）；`DEVELOPMENT_GUIDE_v2.md`、`README.md` 同步。

---

## v2.2 修复轮（2026-12）：火盆 / 油桶悬空 & 传送门固定朝向

> 用户截图反馈：所有火盆、油桶都是浮空的（猜测是摆放 z 轴高度没注意），最后的圣所通关门不应该面朝玩家、要固定。两个问题都不在关卡摆放数据里。以下 `pos.y` 均指高度轴。

### 1. 火盆 / 油桶悬空半个身高 —— 圆柱网格 pivot 用错（渲染层 bug）

- **现象**：火盆的石头底座 / 火盆碗、大厅与军械库的黑色油桶都整体悬在地面之上；火盆正下方还露出一小条暗红色方块。
- **不是摆放错**：`props[].pos` 的约定一直是「中心 XZ + 底面 Y」，45 个道具实例的 `pos.y` 逐一对过支撑面（地板 / 矮台 / 高台 / 台面）都是对的，碰撞、射线、站立面、接地阴影也都按这个底面工作，所以物理测试（STEP / PROP / LEDGE）此前一直全绿。红条也不是新道具，而是火盆火焰贴图最底部的暗红尾焰：火苗 billboard 的底边压进碗口下方，本来应被石碗挡住；底座被画高后尾焰就露在了下面。
- **根因**：`World_DrawProps` 对所有基本体统一用 `MatrixTranslate(..., p->pos.y + p->size.y * 0.5f, ...)` 把网格「居中」。`GenMeshCube` 确实以原点为中心（局部 y ∈ [-0.5, 0.5]），但这份随附 raylib（6.5.0）的 `GenMeshCylinder` 由 `par_shapes` 的圆柱生成，**底面在 y=0、顶面在 y=height**（局部 y ∈ [0, 1]，并不居中，`capBottom` 也没有被下移）。于是所有 `round` 道具（`shape=cylinder`：5 个油桶、8 个火盆底座、8 个火盆碗，共 21 个）都被整体画高了 `0.5 × size.y`：油桶 +0.475 m，火盆底座最高 +0.627 m，火盆碗 +0.19 m。v2.1 §3 当年只修了碰撞 / 颜色 / 阴影，“浮空感”的真正原因没有找到，本条更正。
- **修复**（`src/world.c`）：新增 `EnsurePropMeshes()` 懒加载 `s_cubeMesh` / `s_barrelMesh` 后用 `GetMeshBoundingBox` 记录各自真实局部包围盒；`PropMeshYOffset(round, sizeY)` 返回 `-min.y * sizeY`（立方体 -(-0.5)*h = +0.5h，圆柱 -0*h = 0）；`World_DrawProps` 改为 `ty = p->pos.y + PropMeshYOffset(p->round, p->size.y)`。不再对任何基本体的局部原点做假设。方块类道具平移量与原先相同（木箱 / 长椅 / 石台 / 石柱 / 祭坛 / 工作台视觉不变）；油桶 / 火盆整体落回地面，火焰 billboard 参数未改，尾焰自然被碗挡住，只露出碗口以上的火苗。
- **防回归**：导出 `World_PropVisualYRange(p, &minY, &maxY)`（绘制用的同一套包围盒 + 平移），`autoshot.c` 新增 `GROUND TEST: props=45 round=21 hovered=0 worstGap=0.0000`：全部 45 个内置基本体道具「实际绘制底面 == pos.y、顶面 == pos.y + size.y」，修复前 `worstGap=0.627`。新增截图 `shot_16_hall_brazier.png`（火盆贴地、火苗从碗口升起，替代原先仍悬空的图）与 `shot_18_grounded_barrel.png`（大厅西北角油桶贴地 + 接触阴影 + 背景火盆）。

### 2. 圣所传送门：从每帧转向相机的 billboard 改为固定墙挂面片

- **根因**：`render.c → DrawLevelSprites` 对 `landmarks[]` 的 portal 调用 `DrawBillboardCut`，该函数每帧用 `atan2(cam.x-pos.x, cam.z-pos.z)` 让四边形绕 Y 轴转向相机——传送门是一幅贴图，于是永远“正脸”对着玩家，侧着走也不会出现透视收缩。
- **修复**：把 `DrawBillboardCut` 拆成底层 `DrawSpriteQuad(..., yawRad)`（`yawRad` 直接决定朝向，与相机无关）+ billboard 薄包装；新增 `Render_LandmarkYawRad(l, camPos)`：portal 返回关卡数据 `landmarks[].yawDeg`（度→弧度，0 = 面向 +Z），banner 仍返回面向相机的 yaw。portal 的两层贴图（主体 + 加色辉光）都改用 `DrawSpriteQuad`，保留尺寸脉动 / 颜色脉动。`LandmarkDef` 新增 `yawDeg` 字段，`LoadZonesAndLandmarks` 读取 JSON 的 `"yawDeg"`（缺省 0）。
- **贴到墙上**：portal 锚点 z 从 `2.464` 改为 `2.21`（圣所北墙 brush 内表面 z=2.20 + 1 cm，避免 z-fighting）；`trigger` 胜利判定 `(44.0, 2.8, 4.29)` / 半径 1.05 与 y 坐标 `2.83` 均不变。旗帜（banner）仍是 billboard，壁挂火把托架 / 敌人 / 拾取物 / 火焰不变。
- **数据同步**：`resources/levels/obsidian_keep.json` 与生成器 `tools/import_castle_v1.py` 同步改（portal 增加 `"yawDeg": 0.0`、z 改 2.21），重跑生成器不会丢；重新生成后核对 JSON diff 只有这两处。
- **防回归**：`PORTAL TEST: fixed=1 yawA=0.000 yawB=0.000 yawDeg=0.0 bannerStillBillboard=1 pos=(44.00,2.83,2.21) wallZ=2.20`——从两个相隔很远的相机位置调用绘制用的 `Render_LandmarkYawRad`，portal 的朝向必须相同且等于 `yawDeg`，banner 必须随相机改变。新增截图 `shot_17_portal_fixed.png`（站在圣所内偏离中轴 42° 看传送门：拱门贴墙、有真实透视收缩）。

### 3. 回归与文档

- `tools/run_autoshot.ps1`：compile_exit=0、run_exit=0；日志无 WARNING / ERROR；旧断言（INTERACT / HEIGHT / STEP / PROP / LEDGE / ASSET3D）全部保持通过，新增 GROUND / PORTAL 全部通过。截图节点从 16 张增加到 18 张。
- `README.md` 新增 v2.2 段（含 `docs/screenshots/portal_fixed.png`、`barrel.png`）并刷新 hall / chapel / shrine / stairs / brazier 展示图；`DEVELOPMENT_GUIDE_v2.md` 增 §4.7 场景精灵，补踩坑 18–20 与 v2.2 回归说明；`CONTENT_GUIDE.md` 写明 `landmarks[].yawDeg` 语义与「`props[].pos.y` 是底面高度，圆柱 pivot 由引擎处理」。
- 未新增贴图 / 模型 / 依赖；未改 `props[]` 数据。

---

## v2.3 手感轮（2026-12）：更快移动 / 更高武器伤害 / 分武器开火画面抖动

> 用户反馈：“角色走得太慢，没有 Doom 的爽感；把角色的 x、y 速度参数调高一点；武器伤害调高；开枪时加入画面抖动，抖动程度霰弹 > 冲锋枪 > 手枪；增强打击感。”只动手感数值与相机表现，不改地图 / 敌人 / 掉落 / 关卡逻辑。所有可调数值都在资源包里。

### 1. 移动：X/Z 水平速度与 Y 起跳速度上调，并全部数据化

- 之前 `Player_Update` 里硬编码：步速 `crouch ? 2.1 : (sprint ? 5.6 : 3.5)`、起跳 `vy = 5.3`、重力 `15.0`、加速度 `onGround ? 16 : 4.5`、脚步节拍基准 `3.5`。
- 现在 `ContentRules` 增加 `walkSpeed / sprintSpeed / crouchSpeed / jumpVelocity / gravity / groundAccel / airAccel`，由 `content.c LoadRules` 读取 `resources/defs/rules.json → movement{}`（缺项 / 非正数回落到默认值），`Player_Update` 只读 `g_rules.*`。
- 数值：步行 **3.5 → 4.8 m/s**、冲刺 **5.6 → 7.6 m/s**、蹲行 **2.1 → 2.8 m/s**（X/Z 水平）；起跳初速度 **5.3 → 6.2 m/s**（Y 竖直，跳跃高度 `v²/(2g)` 约 0.94 → 1.28 m）；地面加速 16 → 18、空中加速 4.5 → 6.0；重力保持 15.0。冲刺仍只在向前 + 在地面 + 未蹲时生效；冲刺惊动半径 6.5 m、蹲行静步等规则不变。
- 脚步节拍 `stepTimer -= dt * hs / walkSpeed`（原 `/3.5`）：以步行速度为基准，提速后频率保持原来的相对节奏，不会成倍加快。
- 注意（未改）：`PLAYER_EYE` 1.65 / 碰撞半径 0.30 / 步高 0.36 等仍是 `game.h` 常量；本次仅移动速度 / 起跳进了内容包。

### 2. 武器伤害上调（`resources/defs/weapons.json → damage`）

| 武器 | 旧单颗伤害 | 新单颗伤害 | 满命中单发总伤（旧 → 新） | 说明 |
|---|---|---|---|---|
| 手枪 pistol | 22.0 | **32.0** | 22 → 32 | 爆头 ×2.6：57.2 → 83.2（守卫 48 HP 仍一枪头） |
| 冲锋枪 smg | 13.0 | **18.0** | 13 → 18 | 守卫 4 发 → 3 发，精锐 7 发 → 5 发 |
| 霰弹枪 shotgun | 11.0 | **16.0** | 8 颗 × 11 = 88 → 8 颗 × 16 = **128** | 仍有距离衰减 `clamp(1.05-0.55*d/range, .40, 1)`；爆头 ×1.7 |

按躯干伤害粗算（不含衰减 / 爆头）：守卫 48 HP 手枪 3 枪 → 2 枪；精锐 84 HP 手枪 4 枪 → 3 枪、冲锋枪 7 发 → 5 发；审判官 380 HP 手枪 18 枪 → 12 枪。`ResolveFiring` 对敌人和可破坏道具都使用 `d->damage`，所以木箱 / 油桶 / 长椅也同步变脆。未改敌人 HP / 伤害、弹药量、掉落与 `headMult`。（以上守卫 / 精锐 / 审判官是 **v2.3 当时的旧敌人**；v2.4 起已换成 6 种僵尸，见下。）

### 3. 开火画面抖动：开火专用层 + 霰弹 > 冲锋枪 > 手枪

- 之前 `weapons.json → shake` 走通用 `Player_AddShake()`，和受伤 / 击杀 / 铁闸抖动共用一个 `p->shake`（`exp(-4.2dt)` 衰减，yaw/pitch 系数 0.045/0.040），值也偏小：手枪 0.34、冲锋枪 0.12、霰弹 1.15——冲锋枪还小于手枪。
- 现在新增 `Player.fireShake`（0..2.0）：`FireWeapon` 每枪 `fireShake = clamp(fireShake + d->shake, 0, 2)`，`Player_Update` 里 `fireShake *= exp(-8dt)` 衰减（<0.002 归零）；`Player_AddShake` 的通用 `shake` 继续只服务受伤（`Player_Damage`）、击杀（`ResolveFiring`）与开铁闸（`Player_Interact`）。两者独立累加，不会互相清掉。
- 相机拆分：`BuildPlayerCamera(bool withFireShake)` 为内核；`Player_GetCamera()`（展示；`render.c` 整帧与 `fx.c` 粒子朝向）带开火抖动；新增 `Player_GetAimCamera()`（`FireWeapon` 的枪口 / 射线起点与方向）不带开火抖动。这样画面在震、弹道不因抖动随机偏移；后坐力 `kickPitch / kickYaw` 两套相机都含，压枪效果不变。
- 开火抖动映射（`t = g_game.time`，`fs = fireShake`，作用于展示相机）：
  - yaw 加 `(sin(154t+0.7)*0.62 + sin(231t+2.1)*0.38) * fs * 0.055` rad
  - pitch 加 `(sin(181t+1.3)*0.60 + sin(263t+0.2)*0.40) * fs * 0.045` rad
  - roll 加 `sin(203t+0.4) * fs * 0.020` rad
  - 相机 X 加 `sin(167t+0.9) * fs * 0.010` m，相机 Y 加 `sin(191t+0.2) * fs * 0.014` m
  频率 14–42 Hz，比受伤抖动（29–67 rad/s≈4.6–10.7 Hz）高一个频段，读感是“震”而不是“晃”。
- `weapons.json → shake` 新值：手枪 **0.40**、冲锋枪 **0.44**、霰弹 **1.35**（旧 0.34 / 0.12 / 1.15）。`fireShake` 是累加的：冲锋枪 0.085s 连发时稳态峰值 `a/(1-exp(-8*0.085)) ≈ 0.88`（按 0.44 计算约 0.892），持续的高频晃动；霰弹 1.35 是单发最重的一记。实测单发峰值偏转角（12 个采样点，展示相对瞄准）：手枪 **1.16°**、冲锋枪 **1.28°**、霰弹 **3.95°**；连发时冲锋枪约 2.6° 峰值持续晃动。因此观感强度 **霰弹 > 冲锋枪 > 手枪**。`shot.shakeAmount = d->shake` 仍保留，仅作本次开火冲量记录。

### 4. 验证与文档

- 新增 `FEEL TEST`（`autoshot.c` G 段）：`walk=4.80 sprint=7.60 crouch=2.80 jump=6.20 | damage pistol/smg/shotgun=32.0/18.0/16.0x8 | shotShake pistol=0.40 smg=0.44(steady 0.89) shotgun=1.35 | kickDeg=1.16/1.28/3.95 | order=1 aimPure=1 tuned=1`。做法：保存 `g_player` → 依次设武器 / 弹匣 / 清零抖动 / 抬枪口朝天花板 → 调真实 `Player_TestFire()`（`FireWeapon` 全流程）→ 读回冲量；在 12 个时间点比较展示相机与瞄准相机 target 得峰值偏转角；再把 `fireShake` 临时置 0 比较瞄准相机完全相同；最后恢复 `g_player`。`Player_TestFire` 之前没有头文件声明（仅 player.c 内定义），本轮在 `game.h` 补了原型。
- `tools/run_autoshot.ps1` 的筛选加入 `FEEL TEST`；全部旧断言（INTERACT / HEIGHT / STEP / PROP / LEDGE / ASSET3D / GROUND / PORTAL）保持通过；日志 0 WARNING / ERROR。
- 文档：`README.md` 新增 v2.3 段与测试日志；`CONTENT_GUIDE.md` weapons 的 `shake` / `damage` 语义与 rules 的 `movement{}` 字段表；`DEVELOPMENT_GUIDE_v2.md` 新增 §4.8、§6 FEEL 回归与踩坑 21–22、§8 已知限制；本文件。

---

## v2.4 敌人 3D 化（2026-12，当前最新）：3D 蒙皮僵尸 / 三种攻击 / 酸液弹

> 用户确认素材方向：“肯定要僵尸”——选择 [vinish.dev Zombie 系列](https://vinish.dev/free-3d-models/zombies)（写实 PS2 风、状态动画最全）。本轮把 8×7 像素图集敌人整体替换为 3D 蒙皮僵尸，总数由 14 增至 18、原型由 3 增至 6；素材调研包已在 `c522040`（`enemy_assets_review/`），本轮为正式接入。

### 1. 素材与许可（CC BY 4.0，新增署名）

- 采用 5 个 GLB：`walker`（Zombie Walker）、`rotten`（Rotten Zombie）、`runner`（Zombie Runner）、`bloated`（Bloated Zombie）、`brute`（Zombie Brute）；放在 `resources/models/enemies/`（walker.glb、rotten.glb、runner.glb、bloated.glb、brute.glb）。BOSS `abomination` 复用 `brute.glb`（scale 1.65、tint 偏红）。`zombie-runner/brute/bloated/rotten` 是调研阶段之后新下载的原始文件；运行时只保留重编码后的 PNG 版（`resources/models/enemies/*.glb`），原始下载源 URL 见 `SOURCES.md`。
- 每个 GLB：66 根骨、内嵌 8 条动画（`Idle 4.0s / Walk 1.9s / Run 0.72s / Attack 1.4s / Bite 1.7s / Hit 0.9s / Death 3.0s / Scream 2.6s`，60fps 重采样）、贴图内嵌；面数：walker 83,292 / rotten 59,721 / runner 85,780 / bloated 78,382 / brute 64,708。
- **许可**：vinish.dev 免费 3D 模型为 **CC BY 4.0**，必须署名。署名行逐模型写在 **`resources/models/enemies/SOURCES.md`**（`"Zombie Walker" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0` 等）；README 素材表 & 致谢已同步。
- **JPEG → PNG**：原 GLB 是内嵌 JPEG 贴图；本仓库 raylib 构建 `SUPPORT_FILEFORMAT_JPG 0`，直接加载会 `IMAGE: Data format not supported` 且模型无贴图。用 `enemy_assets_review/tools/glb_jpeg_to_png.py` 把每张内嵌 JPEG 解码存 PNG 并重写 `images/bufferViews/buffers`（几何 / UV / 骨骼 / 权重 / 动画完全不动），生成本目录 5 个 PNG 版 GLB（3.6–5.6 MB / 个）。原始 JPEG GLB 保留在 `enemy_assets_review/vinish/` 供溯源。
- 调研时验证过但未采用：KayKit（CC0，Q 版，和暗黑写实不搭）、Lowbit PSX 恐怖角色（CC0，仅 idle/walk/attack）、Quaternius（无贴图 / 蒙皮炸开 / 需 Blender）等，详见 `enemy_assets_review/REPORT.md`。

### 2. 新模块 `src/enemy3d.c`（模型 / 动画 / 绘制）

- 资产表 `s_assets[]`：同一 GLB 路径只加载一次（brute 与 abomination 共享）；`LoadModel` + `LoadModelAnimations`；`GetModelBoundingBox` 取高度；`Enemy3D_LoadAll` 把 `modelIndex`、`clipIdle/Move/Attack/Hit/Death`、`durIdle/...`（`(keyframeCount-1)/60`）写回 `EnemyDef`。`Enemy3D_UnloadAll` 在 `Content_Unload` 释放。
- `Enemy3D_DrawAll`（`Render_Frame` 3D 阶段，`DrawLevelSprites()` 之后、酸液弹 / 拾取物之前）：按 `Enemy.state / moving / actionTime` 选 clip；**每个敌人画之前立刻** `UpdateModelAnimation(asset->model, anim, seconds*60)`（raylib 6.5 是 CPU 蒙皮，写回共享 Model 顶点缓冲）；`DrawModelEx(model, pos, {0,1,0}, 180° - facingYaw, scale, tint)`（vinish 模型朝 +Z；`facingYaw` 0 = -Z）。受击 `hurtFlash` 把 G/B 压暗 55% 做红闪。死亡后继续用 Death 最后一帧画尸体。
- raylib 6.5 动画结构是 `keyframeCount / keyframePoses`（没有旧版 `frameCount / fps`）；`UpdateModelAnimation` 的 `Model` 按值传但内部指针指向共享缓冲。细节见 `DEVELOPMENT_GUIDE_v2.md §4.9`。

### 3. `enemy.c`：状态机重写（去图集、去点射、去硬编码）

- 删除 `Enemy_GetFrame / Enemy_GetTexture`、旧 `DrawEnemies` billboard 循环、`EnemyDef.tex / burst / aimTime / shotInterval / spreadDeg / muzzleColor / shotPitch` 等；`Enemy` 删除 `aimTimer / burstLeft / shotInterval / spreadDeg / burstCount / muzzleTimer / painTimer / walkFrame / frameRow / frameCol / frameTimer`，新增 `actionTime / attackHitDone / moving`。
- 状态机仍 6 个状态：IDLE → CHASE → ATTACK → (cooldown) CHASE；受击 PAIN；死亡 DYING（Death clip，`durDeath` = 3.0s）→ DEAD（尸体定格）。`EST_ATTACK` 按 `actionTime`：前摇转身 → 到 `hitTime` 调 `Enemy_AttackHit` 一次（`attackHitDone`）→ 到 `durAttack/attackAnimSpeed` 回 CHASE + `fireCooldown=cooldown+rand`。`lungeSpeed>0`（runner 5.2）时前摇向玩家前冲。`EST_CHASE`：`hasLOS && dist ≤ attackRange*0.92` 原地等冷却（`moving=false` → idle clip），否则沿用 BFS 距离场 / 软分离 / 侧移；`moving = moved > 0.0004`。
- **三种通用攻击（`EnemyAttackType`，数据字段 `attackType`）**：
  - `melee`（walker / rotten / runner）：`hitTime` 判定正面 ±80°（点积≥0.15）、水平距离 ≤ `attackRange+0.35`、LOS → `Player_Damage(damage)` + 血花；runner 用 Bite clip + 前冲。
  - `slam`（brute / abomination）：落点 = 面前 `slamRadius*0.35`；半径 `slamRadius+0.25`、`|Δy|<2.0`、LOS 内 `Player_Damage`，并 `FX_SpawnDust` 两簇扬尘；前摇长，可走位躲。
  - `spit`（bloated）：`SpawnBile` 生成 `EnemyProjectile`（最多 32，生命 6s）：从胸口前发射，朝玩家胸口 + 0.45×玩家速度×飞行时间提前量、±2° 散布；每帧 `UpdateEnemyProjectiles` 用线段 vs `World_RaycastFull` / `RayHitsPlayer(R=0.40, 蹲1.38/站1.82)` 取最近命中；命中 / 落地 `SplashBile`：水平半径 `splashRadius+0.25` 且 `|Δy|≤2.4` 的玩家受伤（<0.6m 全额，否则 65%），绿色尘雾；飞行时每 0.035s 撒一粒 `FX_SpawnDust` 拖尾；`Enemy_DrawProjectiles` 三层 `DrawSphereEx`（暗绿壳 / 亮绿 / 淡黄高光）。
- `Enemy_TakeDamage`：IDLE 被打→CHASE；hp≤0→DYING（`actionTime=0`、`kills++`、`score += def->score`、掉落 / 血雾 / 死亡音 / boss 文案）；否则按 `head || dmg ≥ staggerThreshold || rand%100 < staggerChance` 进入 PAIN（`actionTime=0`、`stateTimer=head?staggerHead:staggerNormal`、`attackHitDone=true` 使本次攻击不结算、`fireCooldown=max(...,0.18)`、受击音）。
- `Enemy_Raycast` 不变（圆柱 `radius+0.06`、高 `height`、y>80% 身高算爆头）；`ResolveFiring` 不变（手枪 32 / 冲锋枪 18 / 霰弹 16×8 仍有效）。

### 4. 数据 / 关卡 / 文案

- `resources/defs/enemies.json` 全新 6 个原型（旧 guard/elite/inquisitor 删除）：
  | id | 名称 | 模型 | 攻击 | HP / 移速 / 伤害 / 冷却 |
  |---|---|---|---|---|
  | walker | 游荡行尸 | walker.glb | melee（Attack，hitTime 0.62）| 70 / 1.9 / 11 / 1.5s |
  | rotten | 腐烂行尸 | rotten.glb | melee（Attack，0.60，1.05×）| 46 / 1.65 / 8 / 1.35s |
  | runner | 疾行尸 | runner.glb | melee + 前冲 5.2（Bite，0.42，1.45×）| 42 / 4.6 / 8 / 0.95s |
  | bloated | 喷吐尸 | bloated.glb | **spit**（12.5 m/s，溅射 1.9m，射程 13m）| 95 / 1.15 / 12 / 2.6s |
  | brute | 腐肉暴徒 | brute.glb | **slam**（半径 3.0m）| 260 / 1.45 / 24 / 2.1s |
  | abomination | 腐潮暴君（BOSS）| brute.glb ×1.65 | **slam**（半径 4.3m，hitTime .66）| 680 / 2.0 / 32 / 1.8s |
  每个原型带 `radius/height`（碰撞）、`model`、`anims{idle,move,attack,hit,death}`、`hitTime/attackAnimSpeed/hitAnimSpeed/moveAnimSpeed/lungeSpeed/slamRadius/projectileSpeed/splashRadius`、`staggerThreshold/staggerChance/stagger`、`sounds{alert,alertPitch?,attack?,attackPitch?,attackVol?,deathPitch?,pain}`、`lootTable` 等；`abomination` 另有 `boss:true`、`deathMessageKey`。
- `resources/defs/loot.json`：`drops_guard/elite/inquisitor` → `drops_walker / drops_rotten / drops_runner / drops_bloated / drops_brute / drops_abomination`（掉率见文件；boss 仍必掉 health_l + armor + ammo_smg）。
- `resources/levels/obsidian_keep.json` 的 `enemies[]`：18 个出生点（大厅 6 / 军械库 3 / 礼拜堂 5 / 圣所高台 4 含 BOSS）。生成器 `tools/import_castle_v1.py` 旧的 `ENEMY_MAP` 正则改为手写 `ZOMBIE_SPAWNS`（同步）。**踩坑**：chapel 的 bloated 起初放在 (84.04,42.9)，`ZOMBIE TEST` 报 `blocked=1 badY=1`（礼拜堂地板 x∈[68.2,83.6]，该点在墙外）；改到 (81.51,43.01) 后通过。
- 文案：`locale/zh-CN.json → msg.boss_down` 由「审判官倒下了！」改为「腐潮暴君倒下了！」；`python tools/update_glyphs.py` 后 `ui_glyphs.txt` 281→287 个非 ASCII 字形。
- `FPS.make` 加 `enemy3d.o`（GENERATED / OBJECTS / 规则三处）；`premake` 通配符自动收录。

### 5. 验证与文档

- `tools/run_autoshot.ps1`：compile_exit=0、run_exit=0、日志 0 WARNING / ERROR；旧断言（INTERACT / HEIGHT / STEP / PROP / LEDGE / ASSET3D / GROUND / PORTAL / FEEL）全部保持通过。新增：
  - `ZOMBIE TEST: types=6 spawns=18 models=5 melee=3 slam=2 spit=1 boss=1 clipsOk=1 blocked=0 badY=0 ok=1`
  - `ZOMBIE MELEE TEST: hit=1 t=0.65 dmg=11 whiff=1 ok=1`；`ZOMBIE SLAM TEST: hit=1 t=0.75 dmg=24 dodge=1 ok=1`；`ZOMBIE SPIT TEST: proj=1 max=1 spawnT=0.65 hit=1 hitT=1.22 dmg=12.0 ok=1`；`ZOMBIE STATE TEST: pain=1 recover=1 dying=1 killCounted=1 deadHold=1 ok=1`；`ZOMBIE SHOOT TEST: hpBefore=70 hpAfter=38 damageApplied=32 hit=1`。
  - 这些是真实 `Game_StartNew → Enemy_Spawn → Enemy_UpdateAll(1/60)` 行为测试（不是只查配置）：walker 命中 11 并会挥空；brute AOE 24 可侧移躲；bloated 8m 外 0.65s 吐弹、1.22s 命中 12；受击硬直→恢复→击杀→3.0s Death→DEAD；真实 `Player_TestFire` 手枪命中扣 32。测试放在全部截图之后，不影响展示画面。
  - 截图 18→20：新增 `shot_19_zombie_horde.png`（大厅 3D 尸群实拍）、`shot_20_bile_spit.png`（喷吐尸酸液弹飞行中）；`shot_09` 机位从 z=14.08 后撤到 z=16.5，避免 3.4m 的 BOSS 糊满屏幕；`shot_03/04/06/07/09` 旧图里的 2D 守卫全部变成 3D 僵尸；`shot_13` 胜利击杀数改为 `totalEnemies=18`、分数 5200。
  - 性能：本机 raylib CPU 蒙皮实测 walker 1 只 ≈1.15ms / 4 只 ≈2.08ms / 8 只 ≈4.09ms / 12 只 ≈5.73ms（update）；18 只全开 + 真实 `Render_Frame` 120 帧带 VSync 实测平均 16.75ms/帧（60fps）。暂不需要减面。
- 文档：README v2.4 段（含 3D 僵尸截图 / 玩法 / 素材与许可表新增 vinish.dev CC BY 4.0 行 / 致谢）；`CONTENT_GUIDE.md` enemies.json 全节重写 + 加敌人流程；`DEVELOPMENT_GUIDE_v2.md` 模块表、§4.9、§5 EnemyDef、§6 20 张截图与 v2.4 回归、§7 坑 23–28、§8 限制；本文件。`docs/screenshots/*` 用新 autoshot 输出刷新（hall/chapel/shrine/stairs/brazier/barrel/portal_fixed + 新增 horde/bile）。
- 未做（边界）：敌人模型不接收世界动态火光的逐像素照明、不做雾；`Scream` clip 未用；无动画混合 / root motion；slam 为 2D 平面 AOE（跳起躲不掉）；所有敌人都是三种攻击的通用组合（没有召唤 / 冲锋撞 / 自爆等新机制）。

---

## 代码注释与交接文档（当前最新）

- `src/` 下全部游戏源码（`game.h`、`main.c`、`game.c`、`player.c`、`enemy.c`、`world.c`、`level.c`、`fx.c`、`render.c`、`assets.c`、`dev.c`、`hud.c`、`autoshot.c` 及 3 个 QA 占位桩）补齐中文注释：每个文件顶部有模块总览 / 数据流 / 调用关系；每个函数前有职责、参数、输出与调用方说明；关键结构体字段与非显然逻辑均有行内说明。只加注释，不改任何行为（release 构建、34 项逻辑回归与 5 条交互回归均通过）。
- 新增 **`resources/DEVELOPMENT_GUIDE.md`**：开发与交接总文档（仅覆盖 `src/` 与 `resources/`），包含目录地图、架构与模块依赖、每帧调用链、状态机图、坐标 / 地图字符约定、全部约 200 个函数的职责与调用方索引、武器 / 敌人 / 掉落数值表、渲染管线与 shader uniform、音频、关卡编辑指南、开发者模式语义、测试方法、已知技术债与交接清单。
- raylib 模板与构建文件未改动；`resource_dir.h`、`application.rc` 保持模板原样。

---

## 修复轮：门贴图与开发者模式拾取

### 1. 门不再像墙（`resources/textures/door_wood.png`、`door_gate.png`）

- **原因**：上一轮把门贴图换成了 ambientCG 的素木板 / 金属板（Planks037A / MetalPlates006，上下堆叠两次），丢掉了门框、合页、门把、门缝等轮廓，远看就是一堵木墙 / 铁皮墙，按 E 后整面「墙」凭空消失。另外方形贴图上下堆叠两次在 2 段墙高里会显示两扇缩扁的门。
- **修复**：改用 OpenGameArt 两张现成实拍古门照片（均为 CC-BY 3.0，已在 `resources/textures/SOURCES.md` 与 README 署名）：
  - `door_wood.png` ← leeornet [Weathered Wood Door](https://opengameart.org/content/weathered-wood-door)（原图 512×1024，恰好 1:2，对应 2.2 m × 4.4 m 门格）；
  - `door_gate.png` ← saroman [Medieval Wooden Door](https://opengameart.org/content/medieval-wooden-door)（裁切整扇带铁箍的石门板后缩放为 512×1024，压暗并略偏冷色）。
- 相邻两格 `D` 现在拼成对开古门，铁闸 `X` 为带铁箍的厚重巨门；`AddWallFace` 的 `fit` UV 逻辑未改，仅替换贴图。

### 2. 开发者模式拾取修复（`src/player.c`）

- **原因**：
  - `g_dev.unlockedWeapons[]` 被「解锁全部武器」置真后跨新开局保留，但 `Player_ResetForLevel` 每局把 `owned[1..2]` 清回 false。重开后能按 2 / 3 切出霰弹枪 / 冲锋枪（`Player_RequestWeapon` 放行），却 `mag = reserve = 0`；而 `Player_CanPickup(PICKUP_AMMO_*)` 要求 `owned[]` 为真，于是「新武器没有弹药也捡不了弹药」；地面武器拾取又在 `Player_Pickup` 里因 `unlockedWeapons` 直接 `break` 并返回 true，拾取物凭空消失。
  - 正常游玩中 `Player_Pickup` 也会把 `unlockedWeapons[]` 置真（把「本局拿到过」错当「开发者解锁」），导致捡过冲锋枪 / 霰弹枪后重开同样出现幽灵武器并挡住弹药拾取。
  - `Player_CanPickup` 对生命 / 护甲要求 `< 99.5`，开着「生命不减」时玩家始终满血满甲，木箱 / 油桶 / 长椅掉出的绷带、药剂、锁子甲永远捡不起来。
- **修复**：
  - `Player_ResetForLevel`：若 `g_dev.unlockedWeapons[i]` 为真，开局直接给予 `owned[i]=true`、满弹匣与满备弹；
  - `Player_Pickup` 的武器分支去掉对 `unlockedWeapons` 的判断与写入，正常拾取只更新 `owned / mag / reserve`；
  - `Player_CanPickup` 的 `PICKUP_HEALTH_S / HEALTH_L / ARMOR` 在 `g_dev.invulnerable` 下不再因满血 / 满甲拒收（拾取后数值仍封顶 100，掉落物可正常清掉）。
- **回归**：`qa_dev.c`（临时 harness）新增 8 项断言（开发者解锁武器重开仍满弹、SMG 弹药可拾、生命不减下满血能捡绷带、正常流程重开武器与拾取点复位），共 34 项全部 PASS；`capture` 新增 `cap_gate.png` / `cap_door_side.png` 确认门外观。

---

## 上一轮：写实材质、新地图、可破坏物与全套新音效

### 1. 地图重做（`resources/maps/castle.map`、`src/level.c`、`src/world.c`）

- 按草图重排为 40×36 新布局，BFS 校验 418 个可行走格全部连通、无孤岛：
  - **黑曜前庭**（南侧出生房，x16..23 / y29..34，木地板 `_`，`H` 厚石板墙、`W` 木顶）→ 2 格宽走廊（x19..20 / y25..28）→ 南木门 `D` @ (19,24)(20,24)。
  - **古堡大厅**（中央圆厅，约 12×12 格石板地 `,`，中心红毯 `r` 6×6）：4 根石柱、4 座火盆、8 面壁灯、南/西/东三处出口，北侧为通往石阶的 2 格开口；西南高台放第 3 枚圣印。
  - **军械库**（西翼 x3..9 / y14..22，木地板，`B` 红砖墙）经 2 格走廊（y17..18，x11..16）与西木门 `D` @ (10,17)(10,18) 相连。
  - **沉钟礼拜堂**（东翼 x31..37 / y13..23，石砖 `;`，`H` 墙）经走廊（x23..29）与东木门 `D` @ (30,17)(30,18) 相连；北墙两扇彩窗 `W` @ (33,12)(35,12)。
  - **圣所石阶**（大厅正北，x19..20 / y8..10 新增地板字符 `=` → `TEX_FLOOR_STEP`，`C` 灰砖夹墙）+ 铁闸 `X` @ (19,11)(20,11)。
  - **黑曜圣所**（最北 x15..24 / y1..7，深色岩石 `K`，2 火盆、2 暗岩柱、壁灯）。
- 修复大量悬浮 / 隔空构件：`AllocProp` 统一以「格单位 XZ + 米制底部 Y」定位，所有摆件、火把、拾取物、敌人都落在对应的地板格中心；壁灯改为 `AddTorchOnWall` 按墙侧贴在墙面前 0.07 格；叠放木箱改为 `y=0` 与 `y=1.05` 两层贴合。
- `World_IsOutdoorCell` 现在只把 `.` 视为露天，其余格（含新 `,` 大厅地面）都会生成天花板；`World_ZoneName` 按新区域重写（黑曜前庭 / 前庭走廊 / 古堡大厅 / 军械库 / 沉钟礼拜堂 / 圣所石阶 / 黑曜圣所）。
- 胜利点移到圣所传送门 (20.0, 1.95) 格；HUD 目标文案顺序改为：推开前庭木门 → 搜齐三枚圣印 → 沿大厅北侧石阶升起铁闸 → 踏入圣所。
- 敌人 14 名：大厅 4 守卫 + 1 精锐；军械库 2 守卫；礼拜堂 2 精锐 + 2 守卫；圣所审判官 + 2 精锐。

### 2. 写实材质（`resources/textures/`，ambientCG CC0 + OGA 彩窗）

- 21 张世界贴图中 18 张替换为 ambientCG CC0 真实照片级材质（缩放至 512，木箱 / 油桶 256），另 3 张来自 OpenGameArt（`window_gothic.png` 彩窗与两张实拍古门，门贴图见上节修复轮）；逐项来源见 `resources/textures/SOURCES.md`；新增 `floor_step.png`（PavingStones046）供石阶使用。
- `assets.c` 对世界贴图改用 `LoadTexSmooth`（mipmap + 双线性）并设置 `TEXTURE_WRAP_REPEAT`。
- 新增道具着色器 `resources/shaders/prop.vs` / `prop.fs`：箱体类道具按局部坐标做面投影平铺（每 1.1 m 一个纹理周期），圆柱（油桶）沿用网格 UV，避免高柱、长椅、祭坛把一张贴图拉糊；`world.c` 新增 `s_propMat[TEX_COUNT]`，`render.c` 同步雾参数。
- 光照中性化：室内环境光 `0.165/0.168/0.245 → 0.205/0.208/0.285`，火把颜色去饱和（`warm` / `warmHall` / `warmCursed`），军械库与圣所提高火把 / 火盆强度与半径，东西走廊补 4 盏壁灯。

### 3. 物体破坏与掉落（`src/game.h`、`src/world.c`、`src/level.c`、`src/fx.c`、`src/player.c`）

- `Prop` 增加 `hp / maxHp / mat / loot / shake`：`hp > 0` 可破坏，`hp == 0` 已销毁，`hp < 0` 不可破坏。`World_RaycastEx(..., &propIdx)` 会把最近命中的道具索引带回开火逻辑。
- 可破坏物：木箱 40 HP（`PROP_MAT_WOOD`）、油桶 32 HP（`PROP_MAT_METAL`）、教堂长椅 70 HP（`PROP_MAT_WOOD`），共 18 件；`World_DamageProp` 扣血并触发受击抖动 `shake`，归零时标记销毁、生成 `FX_SpawnDebris`（木 / 金属 / 石三套碎片配色，金属附火花）与 `FX_SpawnDust`，按类型播放 `SFX_CRATE_BREAK` / `SFX_BARREL_BREAK`。
- 叠放支撑：底层物件被打碎时，上方贴合支撑的物件自动落到同一地面高度，不再悬空。
- 掉落：`Level_OnPropDestroyed` 调 `Pickup_SpawnWorld` 在物件位置生成补给（木箱：子弹 / 绷带 / 霰弹 / 冲锋枪弹 / 护甲 / 治疗药剂；油桶：子弹 / 绷带 / 护甲；长椅：护甲 / 治疗药剂），并自动避开墙体。
- `World_PruneProps` 每帧压缩已销毁道具并重建寻路；`World_RebuildNav`、`World_BlockedAt`、`RaycastProps`、`World_DrawProps` 都跳过已销毁道具。

### 4. 冲锋枪刷新点修复

- 新地图军械库西侧 (4.5, 19.5) 放置 `PICKUP_WEAPON_SMG`，旁边 (3.5, 20.5) 配 `PICKUP_AMMO_SMG`；实测走入即可拾取并自动切枪（`owned[2]=1, mag=32, reserve=64`）。

### 5. 全套新音效（`resources/audio/`，OpenGameArt CC0 为主）

- 枪声：`pistol.wav`（tabasco cz.wav）、`shotgun.wav`（shotty.wav）、`smg.wav`（sks.wav）、`enemy_shot.wav`（bart ak47.ogg），全部按起音 / 衰减区间截取并归一化。
- 脚步：删除旧 `step1..4.wav`，按材质拆为三组各 4 个变体 —— `step_stone1..4`（石）、`step_wood1..4`（木）、`step_carpet1..4`（地毯）。`player.c` 新增 `StepSoundAt` 按脚下格字符选择：`_`/`w` → 木，`r` → 地毯（音量 ×0.78），其余 → 石；行走 / 冲刺 / 下蹲 / 跳跃 / 落地音量分别 0.42 / 0.56 / 0.22 / 0.42 / 0.55，并带 ±7% 随机音高。
- 敌人：`enemy_alert / enemy_pain / enemy_death / inquisitor_alert`（ogrebane 怪物音效包），`player_hurt`（thebardofblasphemy 男声痛呼）。
- 交互与破坏：新增 `SFX_CRATE_BREAK`（bfh1_wood_breaking_03）与 `SFX_BARREL_BREAK`（bfh1_metal_hit_02）；`door_open / gate_open / secret_open / reload / shell / fire_stone / fire_wood / fire_kill / hitmarker / dry_fire / switch / ui_move / ui_select / pickup_*` 全部换为新素材。
- 逐文件来源、作者、许可与截取时间段见 `resources/audio/SOURCES.md`；其中石质脚步为 CC-BY 3.0，已在同文件与 README 中署名 swuing、ceberation 与打包者 congusbongus。
- 开火时的「墙材质冲击声」改为按玩家脚下格判断木 / 石；`autoshot.c`、截图脚本按新地图坐标重写，`ui_glyphs.txt` 按新文案重新生成（295 字）。

---

## 上一轮：准星、霰弹枪视图、像素风 UI 与字体

### 1. 准星消失修复（`src/player.c` · `Player_DrawShotFeedback`）

- **根因**：旧代码把四段准星线段的坐标直接以 `(0, 0)` 为原点计算（如 `Vector2 a = { i < 2 ? -gap - arm : gap, ... }`），漏加了屏幕中心 `(cx, cy)`，于是准星被画到了屏幕左上角/画面外。霰弹枪的 `gap` 更大，偏移更远，所以看起来“完全没有准星”。
- **修复**：改为方向向量 `kDirX/kDirY` 乘以 `gap` / `gap + arm` 后统一加上 `(cx, cy)`，并在四向刻度之外补上中心点，三把武器都能看到完整准星：
  - 间隙 `gap`：霰弹 11 px（开火散布会继续外扩）、手枪 6 px、冲锋枪 7 px；
  - 臂长 `arm`：霰弹 9 px、手枪 7 px、冲锋枪 6 px；线宽 2.2 px，带 1 px 深色描边 `{5,6,16,215}`；
  - 霰弹用暖金色 `{255,236,196,240}` 区分，手枪/冲锋枪用象牙白 `{242,246,236,232}`；
  - 命中时仍由同一函数绘制 X 形命中标记与击杀标记。

### 2. 霰弹枪第一人称视图（`resources/sprites/view_shotgun*.png`）

- 旧图 `shtga0/shtgb0` 是竖起 / 升降机角度，看起来“枪口朝上”，与第一人称视角不符。
- 改用 Freedoom 的**超级霰弹枪**双管正面帧：待机 `sht2a0.png`（78×56）→ 7× 最近邻放大为 546×392，开火 `sht2b0.png`（90×56）→ 630×392；锚点居中偏下（`kAnchorX[1]=648`、`kAnchorY[1]=826`），枪口偏移与闪光尺寸同步调整（`kMuzzleIdleY[1]=-346`、`kMuzzleFireY[1]=-356`、`kFlashSize[1]=330`）。
- 冲锋枪 `chgga0/chggb0` 放大倍数改为 6×；`pisga0/pisgb0` 保持 6×。生成脚本 `resources/weapon/tools/prepare_assets.py` 同步更新，未使用的旧源帧已删除。

### 3. 像素风 UI（OpenGameArt · Tiny RPG - Dark Dwellers GUI，CC0）

- 新增 10 张像素 UI 贴图（`resources/ui/dd/`，来源与切片边距见同目录 `SOURCES.md`）：9-slice 面板 `panel_a/c/e`、四态按钮条 `btn_a/c/d/e`（每态 96×24）、标题横幅 `header_c/e`、进度条 `bar_a`。
- `src/render.c` 新增两个通用绘制函数：
  - `UI_DrawNineSlice(tex, dst, srcMargin, scale, tint)`：四角原像素不拉伸，四边平铺、中心填充，用于面板；
  - `UI_DrawThreeSlice(tex, src, capL, capR, dst, scale, tint)`：左右端帽保持原样、中段平铺，用于按钮条与横幅。
- 统一调色板（从素材采样）：`kUiDeep{17,19,67}`、`kUiIndigo{51,35,112}`、`kUiLight{107,105,155}`、`kUiGold{244,161,58}`、`kUiPaper{250,236,204}`、`kUiMuted{196,190,228}`、`kUiGreen{150,226,190}`，配合 `ColA(c, alpha)` 控透明度。
- 改造范围：
  - HUD：底部 690..800 深靛蓝底 + 9-slice 面板 + 顶部金色 2px 线；生命/护甲/弹药数值 48px、标签 24px；武器缩略图槽 112×56；低血量脉冲变色；开发者模式下弹药旁用「不限」两字代替旧 `∞`（字体无该字形）。
  - 区域名左侧金色竖条、目标条深靛蓝底 + 金边、交互提示直角框（锁定暗红 / 普通金色）、装填进度条改为金条。
  - 标题 / 帮助 / 暂停 / 阵亡 / 胜利 / 开发者面板全部重排为像素面板 + 按钮条 + 横幅；菜单项用 `btn_a` 第 2 格（高亮橙）或 `btn_c` 第 1 格（常态靛蓝）做 3-slice。
  - 浮动消息、连击与击杀提示字号统一为 24 / 36 / 48 等整数倍。

### 4. 像素字体（Fusion Pixel Font，SIL OFL 1.1）

- 移除旧圆润字体 `ZCOOLKuaiLe-Regular.ttf`、`ZCOOLXiaoWei-Regular.ttf` 及其许可文件，以及尝试过的 Ark Pixel。
- 采用 **Fusion Pixel Font 12px proportional zh_hans**（`resources/fonts/fusion-pixel-12px-proportional-zh_hans.ttf`，TakWolf，SIL OFL 1.1），许可文本 `OFL-FusionPixel.txt` 与 `licenses-fusion/` 的子字体许可一并保留。
- 以 12px 基号加载，`TEXTURE_FILTER_POINT` 采样，`g_fontHud/g_fontBig/g_fontHeading/g_fontTitle` 共用同一图集（`UnloadFont` 只调一次），绘制尺寸全部取 12 的整数倍（24 / 36 / 48 / 60 / 72 / 84 / 96），保持像素锐利。
- `resources/fonts/ui_glyphs.txt` 按 `src/*.c`、`src/*.h` 中出现的非 ASCII 字符重新生成（281 字）。字体加载日志显示 379/380 字形命中，唯一缺失字形为已不再使用的 `∞`。
- HUD 武器图标不再截取 Freedoom 整帧，改用 **Tiny gun icons (16x16)**（congusbongus，CC0，`resources/ui/icons_src/`）：`desert_hawk/seven-seven/mg5000` 镜像后 4× 最近邻放大，居中放入 112×56 画布，脚本仍为 `resources/weapon/tools/prepare_assets.py`。

---

## 一、开发者（作弊）模式

**开启方式**：在标题界面、游戏中或暂停界面，1.6 秒内依次按 `O → K → V` 三次独立按键。游戏中开启会先进入暂停并弹出面板。仅 `STATE_TITLE` 与 `STATE_PLAYING`（转 `STATE_PAUSED`）响应，帮助 / 阵亡 / 通关界面不响应。

| 面板选项 | 行为 |
|---|---|
| 生命不减 | `Player_Damage` 直接忽略敌方伤害 |
| 无限弹药 | 开火不扣弹匣，装填不扣备弹，空弹匣装填瞬间补满；关闭立即恢复真实扣除 |
| 一击必杀 | 任何命中（含 BOSS）伤害提升到 99999 |
| 万能圣印 | 无需真实拾取三枚圣印即可开启铁闸 |
| 解锁全部武器 | 三把枪入库并给满弹匣与备弹 |
| 补满生命与护甲 | 生命、护甲回满 |
| 补满全部弹药 | 现有武器弹匣与备弹补满 |
| 返回游戏 | 回到原状态（游戏中开启的回到暂停，再按 `Esc` 继续） |

- 面板操作：`W / S` 或方向键选择，`Enter` 或 `V` 确认，`Esc` 关闭；打开时模拟冻结，关闭时刷新扳机锁避免误开火。
- 跨重开保留：`Dev_ResetSession()` 只在 `Game_Init()` 调用；重新开始不清开关，退出程序才重置。
- 战绩标记：用过作弊后 `g_game.cheatOrTest = true`，HUD 顶部显示「开发者 · 生命不减 · 无限弹药…」，弹药旁显示「不限」，阵亡 / 胜利界面底部标注「本局使用开发者模式，非正常通关」。纯本地内存状态，无存档、网络或后台。
- 代码位置：`src/dev.c`、`src/game.c`（`DrawDevOverlay`、`Game_DrawOverlay`）、`src/render.c`（状态条）、`src/player.c`（判定）。

## 二、武器美术（上一轮）

上一轮用 Python 程序化绘制的 PBR 武器贴图 / 法线已全部删除，本轮继续只使用现成素材：

| 游戏内贴图 | 来源 | 处理方式 |
|---|---|---|
| `sprites/view_pistol(_fire).png` | Freedoom `pisga0` / `pisgb0` | 6× 最近邻放大 |
| `sprites/view_shotgun(_fire).png` | Freedoom `sht2a0` / `sht2b0` | 7× 最近邻放大（546×392 / 630×392） |
| `sprites/view_smg(_b).png` | Freedoom `chgga0` / `chggb0` | 6× 最近邻放大，两帧交替模拟连发 |
| `ui/weapon_*.png` | Tiny gun icons 16×16 | 镜像 + 4× 放大，居中放入 112×56 |
| `sprites/decal_bullet_hole.png` | OpenGameArt musdasch `bullet_hole.png` | 512→256 缩放 |
| `sprites/fx_blood_splat.png` | OpenGameArt TobiasM `blood_splat.png` | 256×256 |
| `sprites/fx_muzzle_star.png` | OpenGameArt leftshoe18 `muzzleFlash0.png` | 取第 2 格星形，亮度转 alpha |
| `sprites/fx_smoke.png` | Kenney Particle Pack `smoke_05.png` | 128×128 |

- 生成脚本：`python resources/weapon/tools/prepare_assets.py`；源文件在 `resources/weapon/freedoom_src/`、`resources/weapon/fx_src/`、`resources/ui/icons_src/`，均为原样下载。
- `src/assets.c` 以 nearest 过滤加载像素视图；`Player_DrawViewModel` 按武器槽取锚点、枪口偏移与闪光尺寸；视图模型在后处理之后、HUD 之前绘制。

## 三、切枪 bug 修复（上一轮）

- **根因**：旧 `EquipWeapon` 把 `switchTimer` 设为 0.36 秒且永不递减，而开火/切枪要求 `switchTimer ≤ 0.05`，导致切枪几乎无法触发。
- **方案**：三阶段状态机 —— 收枪 `holstering`（约 0.115s）→ 切换 `p->weapon` → 举枪（约 0.155s）；收枪中再次请求以最后一次为准；按当前槽可取消；未持有直接忽略。
- 切枪取消进行中的装填且不补弹；切到空弹匣会在举枪完成后自动装填；滚轮循环切枪；`triggerLatched` 防止举枪完成瞬间误开火。

## 四、射击手感与特效（上一轮）

- 命中顿帧（击杀爆头 0.07s / 普通 0.05s，爆头命中 +0.028s）；后坐力、FOV / 滚转冲击、震屏。
- 枪口火球、2D 加色、多层烟雾，霰弹枪叠加 6 角星形闪光；`post.fs` 枪口提亮按武器区分。
- 血花精灵（`GoreSprite`）+ 血雾粒子；弹孔改为 `DrawBillboardPro` 旋转贴花并参与深度测试。

## 五、第三方素材与许可

| 来源 | 实际用途 | 许可 |
|---|---|---|
| [ambientCG](https://ambientcg.com) 1K-JPG 材质 15 套（生成 18 张贴图） | 世界墙面 / 地板 / 天花板 / 箱 / 桶（见 `resources/textures/SOURCES.md`） | CC0 |
| [Weathered Wood Door](https://opengameart.org/content/weathered-wood-door)（leeornet） | 木门 `door_wood.png` | **CC-BY 3.0**（署名见 `resources/textures/SOURCES.md`） |
| [Medieval Wooden Door](https://opengameart.org/content/medieval-wooden-door)（saroman） | 铁闸巨门 `door_gate.png` | **CC-BY 3.0**（署名见 `resources/textures/SOURCES.md`） |
| [Gothic Window Tileset](https://opengameart.org/content/gothic-window-tileset)（shoehorn） | 礼拜堂彩窗 `window_gothic.png` | CC0 |
| [Gunshot Sounds](https://opengameart.org/content/gunshot-sounds)（tabasco） | 手枪 / 霰弹枪 / 冲锋枪枪声 | CC0 |
| [The Free Firearm Sound Library](https://opengameart.org/content/the-free-firearm-sound-library)（bart） | 敌人步枪声 | CC0 |
| [100 CC0 SFX #2](https://opengameart.org/content/100-cc0-sfx-2)（rubberduck） | 木地板脚步、铁闸 / 锁、命中、拾取、界面切换等 | CC0 |
| [75 CC0 breaking / falling / hit SFX](https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx)（rubberduck） | 木箱 / 油桶破碎、撞击材质声 | CC0 |
| [Monster Sound Effects Pack](https://opengameart.org/content/monster-sound-effects-pack)（ogrebane） | 敌人警觉 / 受击 / 死亡 / 审判官低吼 | CC0 |
| [Grunts of male death and pain](https://opengameart.org/content/grunts-male-death-and-pain)（thebardofblasphemy） | 玩家受伤声 | CC0 |
| [Gun reload sounds](https://opengameart.org/content/gun-reload-sounds)（springyspringo） | 装填 / 上膛 | CC0 |
| [Door Lock Sounds](https://opengameart.org/content/door-lock-sounds)（cough-e） | 木门开启 | CC0 |
| [Footsteps Leather, Cloth, Armor](https://opengameart.org/content/footsteps-leather-cloth-armor)（haeldb） | 红地毯脚步 `step_carpet1..4` | OGA-BY 3.0 / CC0 双许可 |
| [Footsteps on different surfaces](https://opengameart.org/content/footsteps-on-different-surfaces)（congusbongus；swuing、ceberation） | 石质脚步 `step_stone1..4` | CC-BY 3.0（署名见 `resources/audio/SOURCES.md`） |
| [Freedoom](https://github.com/freedoom/freedoom) `pisga0/pisgb0/sht2a0/sht2b0/chgga0/chggb0` | 第一人称武器视图（待机 / 开火） | BSD-3-Clause（`resources/weapon/freedoom_src/COPYING.md`） |
| [Tiny RPG - Dark Dwellers GUI](https://opengameart.org/content/tiny-rpg-dark-dwellers-gui)（tiopalada） | 像素面板 / 按钮 / 横幅 / 进度条 | CC0（`resources/ui/dd/SOURCES.md`） |
| [Tiny gun icons (16x16)](https://opengameart.org/content/tiny-gun-icons-16x16)（congusbongus） | HUD 武器图标 | CC0（`resources/ui/icons_src/SOURCES.md`） |
| [Bullet Decal](https://opengameart.org/content/bullet-decal)（musdasch） | 弹孔贴花 | CC0 |
| [Muzzle Flash particle sheet](https://opengameart.org/content/muzzle-flash-particle-sheet)（leftshoe18） | 枪口星形闪光 | CC0 |
| [Blood splat](https://opengameart.org/content/blood-splat)（TobiasM） | 血花贴图 | CC0 |
| [Kenney Particle Pack](https://kenney.nl/assets/particle-pack) | 枪口烟 / 尘土烟雾 | CC0（`resources/weapon/fx_src/kenney/LICENSE.txt`） |
| [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)（TakWolf） | 界面 / HUD 字体 | SIL OFL 1.1（`resources/fonts/OFL-FusionPixel.txt`、`licenses-fusion/`） |
| 原项目素材（墙面、敌人、音频等） | 场景与音效 | 见根目录 `CREDITS.md` |

## 六、构建与验证

- 正式构建：`mingw32-make config=release_x64` → `bin/Release/FPS.exe`。
- 逻辑回归（项目外临时 harness）：切枪各场景、dev 各开关、解锁与补满、一击必杀、重开保留开关、开发者解锁武器重开满弹、捡过武器重开复位、生命不减可拾取掉落，共 34 项，全部 PASS。
- 交互回归（`-DAUTOSHOT`，新地图坐标）：南木门提示「按 E 推开木门」→ 两格可通行；军械库门 (10,17) 开；礼拜堂门 (30,17) 开；铁闸未集齐圣印保持关闭，集齐后打开；全部通过。
- 破坏与拾取验证（临时 capture harness）：木箱 / 油桶 / 长椅均可击碎并触发碎片与掉落；叠放木箱底层击碎后上层落地（`floating_above_ground` 只剩另外两组未动木箱堆）；军械库冲锋枪可直接拾取并切换。
- 截图回归：`-DDEV_CAPTURE` 覆盖新地图各区域（前庭、走廊、大厅四向、军械库、礼拜堂、石阶、圣所、破坏前后）、三把武器待机 / 开火 / 命中、标题 / 帮助 / 暂停 / 阵亡 / 胜利、开发者面板与 HUD 标记等画面；`-DAUTOSHOT` 走完全新关卡流程与 5 项交互回归。

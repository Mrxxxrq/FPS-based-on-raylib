# 黑曜堡 · OBSIDIAN KEEP

一个用 **C99 + raylib** 写的复古第一人称射击游戏：世界先渲染到 640×400 的低分辨率画布，再经 Bayer 抖动、扫描线、暗角与胶片颗粒后处理放大到 1280×800。玩法节奏向早期 3D 时代靠拢——找钥匙、清房间、捡枪、爆头、闯过铁闸踏入圣所。

> **v2.0 · 数据驱动关卡 + 引擎 / 内容包分离**
> 地图不再是写死的 40×36 字符网格：`resources/levels/obsidian_keep.json` 用米制盒体与参数化楼梯描述真实 3D 空间；武器、敌人、拾取物、道具原型、掉落表、规则与全部界面文案都在 `resources/` 中，运行时由 `src/content.c` 加载。引擎只保留通用机制，改内容不用重编译。

![古堡大厅（v2：抬高的木梁天花板、四根石柱、红毯矮台）](docs/screenshots/hall.png)
![圣所石阶（v2：真实上升的 12 级台阶，通向 +2.8 m 的黑曜圣所）](docs/screenshots/stairs.png)
![沉钟礼拜堂（v2：6.2 m 高拱顶、自发光彩窗冷光、可破坏长椅）](docs/screenshots/chapel.png)

## v2 核心变化

### 1. 地图：从 2.5D 字符网格到结构化 3D 关卡

| v1 | v2 |
|---|---|
| `resources/maps/castle.map`：40×36 字符，一格 2.2 m | `resources/levels/obsidian_keep.json`：米制 `brushes[]`（任意尺寸盒体 + 参数化楼梯） |
| 所有墙 / 地板通高 4.4 m | 分房间层高：大厅 7.4 m、礼拜堂 6.2 m、圣所平台顶面之上 6.4 m、军械库 / 前厅 4.6 m、走廊 4.0 m |
| 只有 y = 0 一层地面 | 真正的高差：12 级石阶（碰撞是连续坡面，镜头平滑抬升）→ **圣所高台 +2.8 m**；大厅中央新增 0.22 m 石台 + 0.015 m 红毯台面；殿堂木梁、礼拜堂 / 军械库横梁 |
| 门是格子字符，按 E 瞬间变地板 | 动态门实体：木门是两扇绕门轴旋转的门板（106° 缓动），铁闸整体上升 4 m；打开时立即更新碰撞与寻路 |
| 光源烘焙进顶点色 | 48 盏实时光源（37 壁灯 + 8 火盆 + 2 彩窗冷光 + 1 传送门辉光），逐像素衰减 + 火苗闪烁，无硬编码位置 |

可编辑的核心内容：

- `brushes[]`：`{"role":"floor|solid|ceiling|trim","type":"box|stairs","min":[x,y,z],"max":[x,y,z],"material":"…","collide":true}`；楼梯写 `steps` 与 `highSide`（`north/south/east/west` 哪边高）。
- `doors[]`：`id/label/kind/min/max/material/swing|rise/navCells`。
- `lights[]`：`style: sconce | brazier | fill` + `pos/color/radius/intensity/scale/flicker`（sconce / brazier 的 `pos` 是托架或火盆底端锚点，光源中心由引擎按 `scale` 推导）。
- `materials{}`：贴图 + `roughness / metalness / normalStrength / uvMeters / emissive / tint / uvFit`。
- `props[] / pickups[] / enemies[]`：只写 `type/kind` + 世界坐标 + 可选 `size`（参考内容包里的原型）。
- `zones[]`：HUD 区域名；`landmarks[]`：旗帜（billboard）与传送门（固定朝向墙挂面片，`yawDeg` 指定朝向，含胜利触发点与半径）；`atmosphere{}`：环境光、冷色主光、雾、曝光。
- `spawn{}`：玩家出生点与朝向。

详见 [resources/CONTENT_GUIDE.md](resources/CONTENT_GUIDE.md)。旧字符地图与迁移脚本保留在 `tools/legacy/`，`python tools/import_castle_v1.py` 可重现初版迁移（之后 JSON 是唯一数据源，请直接改 JSON）。

### 2. 渲染：raylib Mesh / Material / Shader 的完整 3D 用法

- 静态世界按材质合并为带 **切线（tangents）** 的 `Mesh`，逐材质 `Material`（albedo + normal 两个 sampler）绘制。
- **运行时法线贴图**：启动时由每张漫反射贴图的亮度场（3×3 模糊 + 中心差分）生成切线空间法线贴图（循环边界避免平铺接缝），`world.fs` 用逐顶点切线做 TBN 法线映射。
- **动态点光**：`World_SetupShader` 每帧把最多 64 盏光源的位置 / 半径 / 颜色×强度打包成 `vec4` 数组传给 `world.fs` 与 `prop.fs`；窗口化平方衰减、Lambert 漫反射、Blinn-Phong 高光（粗糙度→高光指数、金属度→F0）。
- **冷色方向主光 + 半球环境光**：给火把照不到的背光面塑形，避免纯平。
- **自发光彩窗**：`wall_window` 材质 `uvFit` 整幅贴图 + emissive 1.15，配合两盏冷蓝补光。
- **接地软阴影**：道具与角色脚下的径向渐变 alpha 面片（`shadow.vs/fs`）。
- **曝光色调映射**：`1 - exp(-color * exposure)`（曝光值来自关卡 `atmosphere.exposure`）。
- 道具（木箱、油桶、石柱、长椅、火盆座…）继续共享单位立方体 / 圆柱网格，`prop.fs` 三向投影 UV + 同一套实时光照 + 法线映射。
- 保留原有的 640×400 低分辨率 + `post.fs`（抖动 / 扫描线 / 暗角 / 受伤 / 低血 / 枪口闪光）复古输出管线；像素风 UI 与中文字体不变。

渲染一帧的顺序：`Render_Frame` → `World_SetupShader(world/prop)` → 3D 目标：`DrawSky` → `World_DrawBatches` → `World_DrawDoors` → `World_DrawGroundShadows` → `World_DrawProps` → 场景精灵（旗帜 / 传送门 / 火焰）→ **`Enemy3D_DrawAll`（3D 蒙皮僵尸）→ `Enemy_DrawProjectiles`（酸液弹）** → 拾取物 / 贴花 → `post.fs` → 第一人称武器 → HUD。

### 3. 引擎与内容包分离

`resources/game.json` 是内容包入口清单；`src/content.c` 是唯一的“内容加载器”。引擎只认识格式和通用机制，不认识具体武器名、敌人名或数值。

```
resources/game.json                 入口清单
 ├─ levels/obsidian_keep.json       关卡几何 / 门 / 光源 / 摆放 / 区域 / 地标 / 大气
 ├─ defs/weapons.json               武器：名称、弹匣、伤害、散布、后坐力、爆头倍率、开火音效、持枪贴图与锚点、准星参数…
 ├─ defs/enemies.json               敌人原型：生命、速度、碰撞、3D 模型路径、5 条状态动画 clip 名、攻击类型（melee/slam/spit）与参数、音效、boss 特性、掉落表…
 ├─ defs/pickups.json               拾取物：治疗 / 护甲 / 弹药 / 武器 / 遗物计数效果、贴图、浮动脉冲、提示与音效…
 ├─ defs/props.json                 道具原型：形状、材质、尺寸、色调、耐久、受击材质、掉落表…
 ├─ defs/loot.json                  加权掉落表（支持 ifOwnedWeapon 条件与 offset）
 ├─ defs/rules.json                 开局生命/护甲/装备、遗物需求、铁闸需求、目标提示规则
 ├─ defs/models.json               3D 模型资产注册表（接口已就绪；当前 models 为空）
 └─ locale/zh-CN.json               菜单 / HUD / 帮助 / 提示 / 结算 / 开发者面板全部文案模板
```

- **武器**按数组顺序映射到槽位；`viewProfile` 选择引擎内置的持枪动作档案（`pistol` / `shotgun` / `smg`），贴图、锚点、枪口偏移、后坐位移、准星参数逐把配置。数字键 1–8 与滚轮切换按 `weaponCount` 工作。
- **敌人**按 `enemies.json` 顺序成为原型下标；v2.4 起是 3D 蒙皮僵尸（`models/enemies/*.glb`，来源 / CC BY 4.0 署名见 `models/enemies/SOURCES.md`），`boss / painSound / stagger* / tint / attackType / model / anims / hitTime / slamRadius / projectileSpeed / deathMessageKey` 等全是通用字段，没有任何按名字的特判。
- **拾取物**的 `effect` 是五种通用效果（`health / armor / ammo / weapon / sigil`），提示模板与颜色在原型里；引擎的拾取规则解释器不写死具体物品。
- **道具**的关卡实例只引用 `defs/props.json` 的 `type`；`lootTable` 引用 `defs/loot.json` 的表名。
- **规则**：`rules.json` 的 `relicRequired / gateRequiresRelics / startLoadout / startWeapon / objectives[]` 驱动开局、铁闸解锁、目标条（`Game_ObjectiveText` 现在只是 `Content_ObjectiveText` 的薄包装）。
- **UI 文案**全部迁入 `locale/zh-CN.json`（模板支持 `{name}` 占位符，`Loc_Fmt` 替换）；`tools/update_glyphs.py` 会从 C 字符串字面量与 JSON 文案值中收集用字，刷新 `resources/fonts/ui_glyphs.txt`（当前约 380 个字形，无缺字警告）。
- 世界贴图（`g_texWorld[]` / `g_texNormal[]`）仍由 `assets.c` 按引擎材质槽位加载，关卡 `materials{}` 通过贴图名引用；引擎共享着色器、字体、音效与粒子贴图属于引擎资产层。

## v2.1：底层碰撞修复 & 3D 模型导入接口

- **边缘卡顿（底层修复，不是关卡补丁）**：新增脚底圆柱范围（footprint-aware）的支撑查询 `World_StandY`：地板、楼梯连续坡面、**所有实心盒体顶面、实心道具顶面**都算支撑。`World_TryStepMove` 用脚底圆而不是脚底点检测边缘：
  - 上矮台 / 台阶：脚底圆一碰到平台边缘，平台顶面就成为候选（≤ `stepUp` 自动迈上）；
  - 下矮台 / 台阶：脚底圆完全离开平台前一直保持平台高度，不会被平台侧面挡住；
  - 走下较高的道具（木箱 / 长椅）时不被边缘卡住，而是水平移出、保持高度并由重力接管下落（`LEDGE TEST: movedAll=1 wouldFall=1`）。
- **跳跃 / 道具碰撞**：`World_StandY` 把实心道具顶部纳入落脚面 → 跳上军械库工作台（`benchTop=0.86`）等实心道具能正常站住，不再沉入模型内部；`World_CeilingHit` 补上头部上升时的底面（顶头）碰撞。实心道具 / 盒体 / 门的侧面、顶面、底面现在使用同一套通用查询。
- **火盆不再是可穿过的布景**：`brazier_base` 原型改为 solid，碰撞体延伸到火盆碗口（约 1.25 m），可挡人、挡子弹、进入寻路；新增暖色 `brazier_stone` 材质并修正了 `tint > 1` 写入 `unsigned char` 时溢出成蓝色的底层颜色 bug，火盆现在有接地阴影。**注意：v2.1 时火盆 / 油桶的“悬空”尚未修好——那是圆柱网格 pivot 用错导致的渲染问题，见下面的 v2.2。** 壁挂火把仍是装饰性的贴墙精灵（不参与碰撞）。
- **3D 模型资产导入接口（道具用静态模型；当前 `models.json` 为空）**：新增 [src/assets3d.h](src/assets3d.h) / [src/assets3d.c](src/assets3d.c) 与 [resources/defs/models.json](resources/defs/models.json)。基于 `resource_dir.h` 的 `resources/` 根目录约定做路径归一化与安全校验（拒绝绝对路径、盘符、`..`、不支持扩展名、缺失文件），支持 raylib 6.5 可读的 **`.glb / .gltf / .obj / .iqm / .m3d / .vox`**（推荐自包含贴图的 `.glb`；FBX / DAE / STL 先转换）。`Assets3D_LoadManifest / ValidatePath / Load / Draw` 负责注册表、懒加载、包围盒与绘制；在 `props.json` 给原型写 `"model": "<id>"` 即可用导入模型替换道具外观，碰撞仍由通用道具 `solid/shape/size` 负责（失败自动回退到内置方块 / 圆柱）。接口边界见 [CONTENT_GUIDE.md](resources/CONTENT_GUIDE.md)：导入模型暂由 raylib 自带材质绘制，接入世界实时光照与网格级碰撞是导入真实素材时的下一步。**v2.4 的僵尸敌人模型不走这个注册表**（它们带骨骼动画，由 `enemy3d.c` 通过 `enemies.json → model` 直接加载，见 v2.4 段）。

![大厅火盆近景（v2.1：实心石材火盆落地、带接地阴影，可挡人挡子弹）](docs/screenshots/brazier.png)

## v2.2：悬空道具修复 & 圣所传送门改为固定朝向

截图反馈：所有火盆、油桶都是“浮空”的，最后的通关门永远正脸对着玩家。两个根因都不在地图摆放数据里，而在渲染层：

- **圆柱道具悬空半个身高（网格 pivot 的锅，不是摆放高度错了）**：道具逻辑一直规定 `props[].pos.y` 是**底面高度**（碰撞、射线、站立面、接地阴影都用它）。但 `World_DrawProps` 之前对所有基本体统一用 `pos.y + size.y*0.5` 把网格“居中”——`GenMeshCube` 确实以原点为中心（局部 y ∈ [-0.5, 0.5]），而当前 raylib 的 `GenMeshCylinder` **底面就在 y=0**（局部 y ∈ [0, 1]，并不居中）。于是全部 21 个圆柱类道具（油桶、火盆底座、火盆碗）被画高了 0.5×高度；火盆火焰贴图底部那一小段暗红尾焰刚好从抬高的底座下露出来，也就是截图里火盆下方的“红条”。修复：`EnsurePropMeshes` 生成网格后用 `GetMeshBoundingBox` 记录真实局部包围盒，`PropMeshYOffset` 按 `-min.y * size.y` 求 Y 平移量，不再对任何网格的 pivot 做假设；方块类道具（木箱 / 长椅 / 石台 / 石柱）结果不变，油桶 / 火盆回到地面。`World_PropVisualYRange` 给出“实际绘制出来的”上下边界，新增回归 `GROUND TEST: props=45 round=21 hovered=0 worstGap=0.0000`（修复前最大悬空 0.627 m = 最高火盆底座的半个身高）。
- **传送门从 billboard 改为固定墙挂面片**：`landmarks[].kind=portal` 之前走 `DrawBillboardCut`，每帧绕 Y 轴转向相机，走到哪它都“正脸”贴过来。现在 portal 用新增的 `DrawSpriteQuad` 按 `landmarks[].yawDeg` 固定朝向绘制（0 = 面向 +Z，即玩家上台阶后走来的方向），并把锚点从 `z=2.464` 收到 `z=2.21`（圣所北墙内表面 2.20 + 1 cm），让拱门真正贴在墙上，只保留尺寸脉动与加色辉光；旗帜 `kind=banner` 仍是面向相机的布片。新增回归 `PORTAL TEST: fixed=1 yawA=0.000 yawB=0.000 yawDeg=0.0 bannerStillBillboard=1 pos=(44.00,2.83,2.21) wallZ=2.20`。`tools/import_castle_v1.py` 生成器与关卡 JSON 已同步修改，重跑生成器不会丢。

![圣所传送门（v2.2：固定在北墙上的拱门，从侧面看有真实透视收缩，不再追着相机转）](docs/screenshots/portal_fixed.png)
![大厅西北角油桶与火盆（v2.2：圆柱道具贴地、接触阴影对齐；火苗从碗口升起）](docs/screenshots/barrel.png)

## v2.3：更快的移动、更高的伤害 & 分武器开火画面抖动

反馈是“角色走得太慢，没有 Doom 的爽感；伤害低；开枪要有画面抖动，霰弹 > 冲锋枪 > 手枪”。这一轮只动手感，不动地图 / 敌人 / 掉落；数值全部在内容包里：

- **移动（`rules.json → movement{}`，v2.3 起数据驱动，原先硬编码在 `player.c`）**：水平（X/Z）步行 **3.5 → 4.8 m/s**、冲刺 **5.6 → 7.6 m/s**、蹲行 **2.1 → 2.8 m/s**；竖直（Y）起跳初速度 **5.3 → 6.2 m/s**（跳跃高度约 0.94 → 1.28 m）；地面加速 16 → 18、空中加速 4.5 → 6.0（起步、停步、空中转向更跟手）；重力保持 15.0。脚步节拍改为以 `walkSpeed` 为基准，走快了脚步声不会成倍抽风；冲刺**仍然**会惊动 6.5 m 内的敌人，蹲行仍是静步。
- **武器伤害上调（单颗弹丸）**：手枪 **22 → 32**、冲锋枪 **13 → 18**、霰弹 **11 → 16**（8 颗弹丸满命中 88 → 128，仍按距离衰减到 40%）。按躯干伤害粗算（v2.3 时还是旧守卫 / 精锐 / 审判官）：守卫 48 HP 手枪 3 枪 → 2 枪（爆头仍 1 枪）、冲锋枪 4 → 3 枪；精锐 84 HP 手枪 4 → 3 枪；审判官 380 HP 手枪 18 → 12 枪。打木箱 / 油桶 / 长椅也同步变快。
- **开火画面抖动（v2.3 新增开火专用层）**：`Player.fireShake` 每枪注入 `weapons.json → shake`，以 `exp(-8·dt)` 快速衰减，与受伤 / 击杀 / 铁闸的通用 `shake` 分开累计、互不覆盖。展示相机 `Player_GetCamera` 把它映射成三轴高频转动（yaw 0.055 / pitch 0.045 / roll 0.020 rad 每单位）+ 相机 X/Y 小幅位移（0.010 / 0.014 m 每单位）；瞄准射线改用 `Player_GetAimCamera`（不含开火抖动），所以**画面在震、弹道不随机**。调参：手枪 **0.40**、冲锋枪 **0.44**、霰弹 **1.35**（原先 0.34 / 0.12 / 1.15，且混在通用抖动里），配合 8/s 的指数衰减：单发峰值镜头偏转约 **1.16° / 1.28° / 3.95°**；冲锋枪以 0.085 s 间隔连发时冲量叠到稳态约 **0.89**（持续约 2.6° 峰值的高频晃动）。因此实际抖动强度 **霰弹 > 冲锋枪（持续连发）> 手枪**。想更猛 / 更克制直接改 `weapons.json` 的 `shake` 或 `rules.json → movement{}`，无需重编译。
- **回归**：`FEEL TEST: walk=4.80 sprint=7.60 crouch=2.80 jump=6.20 | damage pistol/smg/shotgun=32.0/18.0/16.0x8 | shotShake pistol=0.40 smg=0.44(steady 0.89) shotgun=1.35 | kickDeg=1.16/1.28/3.95 | order=1 aimPure=1 tuned=1`。测试通过真实 `Player_TestFire → FireWeapon` 开三枪读回 `fireShake`，并分别比较展示相机与瞄准相机：三把武器的画面都有抖动、且瞄准相机完全不受开火抖动影响、抖动顺序正确。

## v2.4：3D 蒙皮僵尸、六种敌人与三种攻击

素材方向选定“僵尸”后，敌人从 **8 方向 × 7 行像素图集 billboard** 整体换成 **3D 蒙皮僵尸**：模型来自 [vinish.dev Free Zombie 3D Models](https://vinish.dev/free-3d-models/zombies)（**CC BY 4.0**，署名见 [resources/models/enemies/SOURCES.md](resources/models/enemies/SOURCES.md)），共 5 个 GLB、6 个原型、18 个出生点。旧的 `enemy_guard.png` / `enemy_elite.png` 图集与 `Enemy_GetFrame` 选帧、以及全部“看守 / 精锐 / 审判官点射”代码已删除。

| 原型（`enemies.json`） | 名称 | 模型 | 打法 | HP / 移速 / 伤害 / 冷却 |
|---|---|---|---|---|
| `walker` | 游荡行尸 | walker.glb | **近战挥击**（Attack，0.62s 结算，距离 1.9m） | 70 / 1.9 / 11 / 1.5s |
| `rotten` | 腐烂行尸 | rotten.glb | 快速近战杂兵（Attack，0.60s） | 46 / 1.65 / 8 / 1.35s |
| `runner` | 疾行尸 | runner.glb | **疾行撕咬**（Bite + 5.2 m/s 前冲，0.42s 结算） | 42 / 4.6 / 8 / 0.95s |
| `bloated` | 喷吐尸 | bloated.glb | **远程喷吐酸液弹**（13m 射程，12.5 m/s，命中 / 落地溅射 1.9m） | 95 / 1.15 / 12 / 2.6s |
| `brute` | 腐肉暴徒 | brute.glb | **砸地 AOE**（半径 3.0m，前摇 0.72s，可走位躲） | 260 / 1.45 / 24 / 2.1s |
| `abomination` | 腐潮暴君（BOSS） | brute.glb ×1.65（3.42m 高） | **大范围砸地**（半径 4.3m） | 680 / 2.0 / 32 / 1.8s |

出生点分布：古堡大厅 6、军械库 3、沉钟礼拜堂 5、圣所高台 4（含 BOSS），总数 **14 → 18**。

- **每只僵尸是一套 66 根骨、6–9 万三角面、内嵌 PNG 贴图与 8 条动画的 GLB**：`Idle 4.0s / Walk 1.9s / Run 0.72s / Attack 1.4s / Bite 1.7s / Hit 0.9s / Death 3.0s / Scream 2.6s`。`enemies.json` 里用 `anims{idle,move,attack,hit,death}` 绑定 5 条状态动画；`model` 指向 `resources/models/enemies/*.glb`。`Scream` 暂保留未用。
- **状态动画不再写死在图集里**：IDLE → `idle` 循环；CHASE 移动 → `move` 循环（走路 / 奔跑按原型指定），原地等冷却 → `idle`；ATTACK → `attack`（runner 为 `Bite`）；受击硬直 PAIN → `hit`（Hit clip 0.9s，受击时长由 `stagger{normal,head}` 决定；爆头必触发、单发 ≥ `staggerThreshold` 必触发，否则按 `staggerChance%` 概率）；死亡 DYING → `death` 3 秒倒地，随后 DEAD 定格尸体的最后一帧（尸体留在地上）。受击还会把模型 G/B 压暗做红闪。
- **三种通用攻击**（`attackType`，全部数据驱动，不按敌人名字写分支）：`melee` 在 `hitTime` 判定面前 ±80°、距离 ≤ `attackRange+0.35m`、通视的玩家；`slam` 在面前 `slamRadius×0.35m` 落点造成 `slamRadius+0.25m` 范围伤害并扬尘；`spit` 生成酸液弹（`EnemyProjectile`，最多 32 枚，带 0.45×玩家速度提前量、±2° 散布；每帧对场景做线段射线 + 对玩家竖直圆柱求交，撞墙 / 撞人 / 落地后在命中点按 `splashRadius` 溅射：近心全额、边缘 65%；飞行时绿色粒子拖尾、三层球体渲染）。`staggerThreshold / staggerChance / lungeSpeed / slamRadius / projectileSpeed / splashRadius / attackAnimSpeed / moveAnimSpeed / hitAnimSpeed / hitTime` 都是 `enemies.json` 字段，改数值不重编译。
- **实现**：新增 [src/enemy3d.c](src/enemy3d.c)（模型 / 动画加载、按状态选 clip、逐敌人 `UpdateModelAnimation` 蒙皮 + `DrawModelEx`），`enemy.c` 重写为上述状态机 + 酸液弹；`render.c` 删掉旧 `DrawEnemies` 精灵循环。raylib 6.5 的动画按 60fps 重采样（`frame = 秒×60`）、`UpdateModelAnimation` 是 CPU 蒙皮：本机实测 18 只全开的真实渲染循环平均 **16.75 ms/帧（带 VSync，稳定 60fps）**。
- **模型贴图**：原 GLB 内嵌 JPEG，而随附 raylib 构建默认关闭 JPG 解码；已用 `enemy_assets_review/tools/glb_jpeg_to_png.py` 把 5 个 GLB 的内嵌贴图无损转为 PNG（几何 / 骨骼 / 权重 / 动画不动），生成 `resources/models/enemies/*.glb`。原始 JPEG 版本与调研报告保留在 [enemy_assets_review](enemy_assets_review/REPORT.md)。
- **回归**：`ZOMBIE TEST` / `ZOMBIE MELEE TEST` / `ZOMBIE SLAM TEST` / `ZOMBIE SPIT TEST` / `ZOMBIE STATE TEST` / `ZOMBIE SHOOT TEST` 全部通过（日志见下）。新增两张实机截图：`shot_19_zombie_horde.png`（大厅尸群）与 `shot_20_bile_spit.png`（酸液弹飞行中）；`shot_09` 后撤机位以容纳 3.4m 的 BOSS。
- **许可**：vinish.dev 的免费模型是 **CC BY 4.0**（可商用 / 可改 / 可分发，需署名）；README「素材与许可」与 `resources/models/enemies/SOURCES.md` 已加入逐模型署名行，`msg.boss_down` 文案改为「腐潮暴君倒下了！」（并刷新了字体字形表）。

![古堡大厅的 3D 僵尸群（walker / rotten / runner / brute / bloated 正在逼近）](docs/screenshots/horde.png)
![喷吐尸正在吐出酸液弹（绿色球体 + 拖尾尘雾）](docs/screenshots/bile.png)

## 玩法一览

- **目标**：夜闯黑曜堡。从黑曜前庭沿走廊推开木门进入圆厅，在军械库、沉钟礼拜堂、大厅高台各取得一枚 **黑曜圣印**，再到大厅北侧沿石阶而上、在石阶顶按 `E` 升起铁闸，穿过铁闸踏上高台踏入「黑曜圣所」的传送门即通关。HUD 底部目标条随进度提示下一步。
- **敌人**：v2.4 起是 **6 种 3D 蒙皮僵尸共 18 只**：游荡行尸 / 腐烂行尸（近战挥击）、疾行尸（高速前冲撕咬）、喷吐尸（远程酸液弹，命中 / 落地溅射 1.9m）、腐肉暴徒（3m 砸地 AOE）、腐潮暴君（BOSS，4.3m 大范围砸地、3.42m 高）。全带 Idle / 移动 / 攻击 / **受击 Hit** / 倒地 Death 状态动画；会听枪声警觉、按 BFS 距离场寻路、有视线才起手，受击会硬直（爆头 / 重击必触发）、被打断的攻击不结算；爆头有额外伤害倍率。高台僵尸会沿楼梯追击。素材来自 vinish.dev（CC BY 4.0）。
- **武器**：手枪（开局自带）、霰弹枪（礼拜堂祭坛前）、冲锋枪（军械库西侧枪架）；各自拥有独立弹匣 / 备弹、后坐力、装填时间与第一人称视图模型。
- **可破坏场景**：木箱（40 HP）、油桶（32 HP）、教堂长椅（70 HP）被子弹击中会震颤，打碎后溅出对应材质的碎片并在地上掉落补给；叠放的木箱底层被打碎时上层会落到地面。掉落表在 `defs/loot.json`。
- **真实高差**：大厅中央是 0.22 m 矮台（石台 + 红毯）；穿过铁闸后是 12 级石阶通向 +2.8 m 的圣所高台；玩家可迈上 ≤0.36 m 的台阶，跳跃时按重力落地；敌人沿同一套地面查询行走。
- **反馈**：命中顿帧、屏幕震动、FOV / 滚转冲击、枪口火球与星形闪光、旋转弹孔贴花（贴合真实法线）、血花 / 血雾、连击与爆头提示。
- **音效**：按脚下材质（石 / 木 / 地毯）区分脚步；枪声、僵尸低吼 / 受击 / 死亡 / 喷吐（复用了既有怪物音效并调低音高）、铁闸与木门均有独立音效。
- **状态**：标题 → 游戏 → 暂停 / 帮助 / 阵亡 / 胜利；按击杀、命中率、用时与承伤结算得分。

### 操作

| 动作 | 按键 |
|---|---|
| 移动 | `W` `A` `S` `D` |
| 视角 | 鼠标 / 方向键 |
| 开火 | 鼠标左键 |
| 装填 | `R` |
| 切换武器 | `1`–`8`（当前内容为 手枪 / 霰弹枪 / 冲锋枪）· 滚轮 |
| 下蹲 / 跳跃 | `Ctrl` 或 `C` / `空格` |
| 冲刺 | `Shift` |
| 互动 | `E`（开木门 · 开铁闸；靠近准星对准后按） |
| 暂停 | `Esc` |
| 截图 | `F12` → `screenshots/obsidian_keep_XX.png` |

### 开发者（测试）模式

在标题 / 游戏 / 暂停界面 1.6 秒内依次按 `O → K → V` 打开开发者面板：生命不减、无限弹药、一击必杀、万能圣印、解锁全部武器、补满生命与护甲、补满全部弹药、返回游戏。开关仅在本次进程内保留，用过作弊的对局不计正常战绩。面板文案也在 `locale/zh-CN.json`。

## 构建

需要 MinGW-w64 GCC（推荐 [w64devkit](https://github.com/skeeto/w64devkit/releases)）或 Visual Studio，以及模板附带的 raylib 源码（`build/external/raylib-master`，当前宏版本 6.5.0）。

**MinGW-w64**

```bash
mingw32-make config=release_x64 FPS
# 产物：bin/Release/FPS.exe
```

`FPS.make` 已手工补入新增的 `src/json.c`、`src/content.c`、`src/assets3d.c` 与 `src/enemy3d.c` 的对象规则；`build/premake5.lua` 用通配符 `../src/**.c`，若用 premake 重新生成工程也会自动包含它们。

**重新生成工程文件（Visual Studio / 可选）**

```bat
build-MinGW-W64.bat        :: premake5 gmake && mingw32-make clean（随后再构建）
build-VisualStudio2022.bat :: 生成 build/ 下 .sln
```

运行时 `SearchAndSetResourceDir("resources")` 会把工作目录切进 `resources/`，所以请从仓库根目录或 `bin/Release/` 启动，并保持 `resources/` 目录完整。

## 自动回归与截图验收

`src/autoshot.c` 仅在 `-DAUTOSHOT` 构建时链接：它走完整流程并截 20 张图到 `screenshots/shot_*.png`（含大厅 3D 尸群 `shot_19_zombie_horde.png`、酸液弹飞行中的 `shot_20_bile_spit.png`，以及火盆 / 传送门 / 油桶近景 `shot_16..18`），同时把断言写入日志。仓库带一个开发者脚本：

```powershell
powershell -File tools/run_autoshot.ps1
```

它用 MinGW gcc 编译 `bin/Release/FPS_autoshot.exe`（链接已有的 `bin/Release/raylib.lib`，需先完成上面的 release 构建），运行并把日志写到 `screenshots/autoshot_v2.log`。当前最后一次运行的断言全部通过：

```
INTERACT TEST: prompt="按 E 推开木门" kind=1 door=front_door
INTERACT TEST: after E doorOpened=1 walkable=1 movedThrough=1 prompt=""
INTERACT TEST armory door: door=1 opened=1
INTERACT TEST chapel door: door=2 opened=1
INTERACT TEST gate: lockedKind=2 staysShut=1 unlockedKind=3 opened=1
HEIGHT TEST: hallY=0.00 rampPos=(42.90,2.04,19.40) onRamp=1 rampFree=1 plateauY=2.80 plateauFound=1 bossOnPlateau=1
STEP TEST dais: upY=0.235 downY=0.000 endZ=47.00 upOk=1 downOk=1
STEP TEST stairs full: topY=2.800 topZ=13.60 peakY=2.800 backY=0.000 backZ=27.60 upOk=1 downOk=1
PROP TEST: benchFound=1 benchTop=0.86 brazierBlocks=1 brazierRay=1 brazierNotSteppable=1
LEDGE TEST: offBenchX=16.70 keptY=0.86 floorBelow=0.00 movedAll=1 wouldFall=1
ASSET3D TEST: registered=0 rootOk=1 extRejected=1 traversalRejected=1 absoluteRejected=1 missingRejected=1 unknownRejected=1 formats=glb, gltf, obj, iqm, m3d, vox
GROUND TEST: props=45 round=21 hovered=0 worstGap=0.0000
PORTAL TEST: fixed=1 yawA=0.000 yawB=0.000 yawDeg=0.0 bannerStillBillboard=1 pos=(44.00,2.83,2.21) wallZ=2.20
FEEL TEST: walk=4.80 sprint=7.60 crouch=2.80 jump=6.20 | damage pistol/smg/shotgun=32.0/18.0/16.0x8 | shotShake pistol=0.40 smg=0.44(steady 0.89) shotgun=1.35 | kickDeg=1.16/1.28/3.95 | order=1 aimPure=1 tuned=1
ZOMBIE TEST: types=6 spawns=18 models=5 melee=3 slam=2 spit=1 boss=1 clipsOk=1 blocked=0 badY=0 ok=1
ZOMBIE MELEE TEST: hit=1 t=0.65 dmg=11 whiff=1 ok=1
ZOMBIE SLAM TEST: hit=1 t=0.75 dmg=24 dodge=1 ok=1
ZOMBIE SPIT TEST: proj=1 max=1 spawnT=0.65 hit=1 hitT=1.22 dmg=12.0 ok=1
ZOMBIE STATE TEST: pain=1 recover=1 dying=1 killCounted=1 deadHold=1 ok=1
ZOMBIE SHOOT TEST: hpBefore=70 hpAfter=38 damageApplied=32 hit=1
```

`HEIGHT TEST` 用 `World_MoveActor` 把探针从大厅沿楼梯走到坡面中段，验证地面高度连续上升到 2.04 m、坡面无阻挡、圣所平台顶面 2.80 m、BOSS 出生在平台上。`STEP TEST dais / stairs full` 改用玩家真实的 `World_TryStepMove` 全程直上直下（不跳）——矮台上下各 80 步、石阶到高台往返 260 步全部成功且终点高度正确。`PROP TEST / LEDGE TEST` 验证实心道具顶部可站立、火盆挡人挡子弹、走出工作台边缘不会被卡住而会下落。`ASSET3D TEST` 验证模型注册表为空、资源根正确、路径校验拒绝扩展名 / 越界 / 绝对路径 / 缺失文件；接口加载链路另用临时 OBJ 做过一次冒烟（日志 `Assets3D: loaded 'selftest' meshes=1 materials=1 triangles=12`），测试后已删除，仓库不附带模型。`GROUND TEST` 遍历全部 45 个道具，用与绘制时相同的网格包围盒核对“实际绘制底面 == 逻辑脚底 `pos.y`”（21 个圆柱道具在内，悬空数为 0）；`PORTAL TEST` 从两个相隔很远的相机位置询问传送门的绘制朝向，必须保持相同且等于 `yawDeg`，同时确认旗帜仍然是朝向相机的 billboard。`FEEL TEST` 检查 rules.json 的移动速度 / 起跳速度确实比上一版高、三把武器伤害确实上调、开火抖动冲量 `霰弹 > 冲锋枪 > 手枪` 且冲锋枪连发稳态值介于两者之间；最后验证三把武器开火后展示相机都真的发生偏转（`kickDeg`），而瞄准相机去掉开火抖动前后完全一致（`aimPure=1`）。

v2.4 的僵尸回归全部是**真实行为**测试（放在全部截图之后，用 `Game_StartNew → Enemy_Spawn → Enemy_UpdateAll(1/60)` 步进，不依赖截图肉眼判断）：`ZOMBIE TEST` 校验 6 个原型 / 5 个 GLB / 5 条状态 clip 全部解析成功、18 个出生点都不卡墙且落在正确地面；`ZOMBIE MELEE TEST` 里 walker 在 1.6m 前 0.65s 命中 11 伤害，前摇期间退到 9.5m 外则挥空；`ZOMBIE SLAM TEST` 里 brute 造成 24 伤害，0.2s 时侧移 6m 可躲开；`ZOMBIE SPIT TEST` 里 bloated 0.65s 吐出酸液弹、飞行 0.57s 后命中 12 伤害；`ZOMBIE STATE TEST` 验证受击硬直（Hit clip / PAIN）→ 恢复 → 击杀计数 → Death 3.0s → 尸体定格；`ZOMBIE SHOOT TEST` 用真实 `Player_TestFire` 手枪命中 5m 外僵尸胸部扣 32。另在开发时用 18 只全开的真实渲染循环实测 120 帧平均 16.75 ms/帧（带 VSync，60fps）。

## 目录结构

```
FPS/
├─ src/                        C99 引擎源码（约 1 万行）
│  ├─ main.c                   入口：窗口 / 资源定位 / 主循环
│  ├─ game.h                   共享类型、引擎上限、内容包结构体、模块原型
│  ├─ content.c                内容包加载器（manifest → 武器/敌人/拾取/道具/掉落/规则/文案）
│  ├─ assets3d.c / assets3d.h  3D 模型资产导入接口（models.json 注册 / 路径校验 / 懒加载 / 绘制）
│  ├─ json.c / json.h          零依赖只读 JSON DOM 解析器
│  ├─ world.c                  v2 世界：几何 / 碰撞与高度 / 射线 / 动态门 / 寻路 / 光照 / 网格 / 阴影 / 道具
│  ├─ level.c                  关卡实例化（道具、拾取物、敌人）与加权掉落表解释器
│  ├─ assets.c                 世界贴图与法线贴图生成、字体、音效、着色器、后处理
│  ├─ player.c                 移动 / 武器状态机 / 拾取 / 交互 / 视图模型 / 准星反馈
│  ├─ enemy.c                  v2.4 敌人 AI：状态机 / BFS / 三种攻击结算（melee/slam/spit）/ 酸液弹
│  ├─ enemy3d.c                3D 僵尸模型 + 骨骼动画：加载 / 按状态选 clip / 蒙皮 / 绘制
│  ├─ fx.c                     粒子、曳光、弹孔、血花、消息、拾取物
│  ├─ render.c                 渲染管线：3D 场景 → 后处理 → HUD
│  ├─ game.c                   状态机、菜单与覆盖层（文案来自 locale）
│  ├─ dev.c                    开发者面板
│  ├─ hud.c                    字体辅助
│  ├─ autoshot.c               仅 -DAUTOSHOT：自动截图与回归
│  └─ qa_*.c                   预生成 makefile 的空占位文件（历史遗留）
├─ resources/                  运行时资源（内容包 + 引擎素材）
│  ├─ game.json                内容包入口清单
│  ├─ levels/obsidian_keep.json  v2 关卡（唯一关卡数据源）
│  ├─ defs/                    weapons / enemies / pickups / props / loot / rules / models
│  ├─ locale/zh-CN.json        界面与提示文案
│  ├─ shaders/                 world / prop / sprite / post / shadow 着色器
│  ├─ textures/ sprites/ ui/ sky/ fonts/ audio/ weapon/  美术与声音素材（见各 SOURCES.md）
│  ├─ models/enemies/          5 个 3D 僵尸 GLB（vinish.dev，CC BY 4.0）+ SOURCES.md 署名
│  ├─ CONTENT_GUIDE.md         内容格式、引擎边界与扩展指南
│  ├─ DEVELOPMENT_GUIDE_v2.md  v2 架构、调用链、关键算法、踩坑与扩展方向
│  ├─ DEVELOPMENT_GUIDE.md     v1 历史交接文档（已标注过时）
│  └─ DEVELOPMENT_NOTES.md     各轮开发说明
├─ tools/
│  ├─ import_castle_v1.py      一次性迁移脚本（旧字符地图 + 旧 level.c → v2 JSON）
│  ├─ legacy/                  迁移时的旧输入快照（castle_v1.map / level_v1.c）
│  ├─ update_glyphs.py         从 C 字面量与 JSON 文案刷新 fonts/ui_glyphs.txt
│  └─ run_autoshot.ps1         构建并运行截图回归
├─ docs/screenshots/           README 展示图（autoshot 当前输出）
├─ enemy_assets_review/        v2.4 敌人素材调研存档（候选模型 / 实机预览 / REPORT.md / 工具）
├─ screenshots/                本地 F12 与回归输出（未纳入版本库）
├─ build/ bin/ obj/            premake 工程、raylib 源码与编译产物
└─ Makefile / FPS.make / raylib.make / build-*.bat
```

## 素材与许可

全部素材均来自现成免费资源（CC0 为主，个别为 CC-BY 3.0 / CC BY 4.0 / OGA-BY / BSD-3-Clause / SIL OFL），只做裁剪、缩放、转码、透明通道整理或 9-slice 拉伸（运行时由亮度场推导的法线贴图是已有 1K 漫反射贴图的派生数据）。**v2.4 新增的 5 个 3D 僵尸模型来自 vinish.dev，许可为 CC BY 4.0，必须署名**——逐模型署名行、来源 URL 与修改说明见 [resources/models/enemies/SOURCES.md](resources/models/enemies/SOURCES.md)（仅将内嵌 JPEG 贴图无损重编码为 PNG，几何 / 骨骼 / 权重 / 动画未改）。

| 来源 | 用途 | 许可 |
|---|---|---|
| [ambientCG](https://ambientcg.com) 1K-JPG 材质（Bricks108A、Bricks068、Bricks094、Bricks061、Rock030、Planks037A、MetalPlates006、PavingStones046/047/050/125A/128、WoodFloor041/043、Carpet013） | 墙面、地板、石阶、天花板、木箱、油桶、长椅等世界材质（`resources/textures/`，逐项对应见 `resources/textures/SOURCES.md`） | CC0 |
| [Weathered Wood Door](https://opengameart.org/content/weathered-wood-door)（leeornet） | 木门 `door_wood.png`（实拍古木门，缩放转 PNG） | **CC-BY 3.0**（署名见 `resources/textures/SOURCES.md`） |
| [Medieval Wooden Door](https://opengameart.org/content/medieval-wooden-door)（saroman） | 铁闸巨门 `door_gate.png`（实拍铁箍木门，裁切缩放并压暗） | **CC-BY 3.0**（署名见 `resources/textures/SOURCES.md`） |
| [Gothic Window Tileset](https://opengameart.org/content/gothic-window-tileset)（shoehorn） | 礼拜堂北墙彩窗 `window_gothic.png` | CC0 |
| [Free Zombie 3D Models](https://vinish.dev/free-3d-models/zombies)（vinish.dev） | 5 个 3D 蒙皮僵尸 `walker / rotten / runner / bloated / brute`（`resources/models/enemies/`，BOSS 复用 brute）；内嵌贴图 JPEG→PNG 重编码 | **CC BY 4.0** — 逐模型署名见 `resources/models/enemies/SOURCES.md` |
| [Gunshot Sounds](https://opengameart.org/content/gunshot-sounds)（tabasco） | 手枪 / 霰弹枪 / 冲锋枪枪声 | CC0 |
| [The Free Firearm Sound Library](https://opengameart.org/content/the-free-firearm-sound-library)（bart） | 敌人步枪声 | CC0 |
| [100 CC0 SFX #2](https://opengameart.org/content/100-cc0-sfx-2)（rubberduck） | 木地板脚步、开门 / 铁闸、命中、拾取、切枪等界面音效 | CC0 |
| [75 CC0 breaking / falling / hit SFX](https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx)（rubberduck） | 木箱 / 油桶破碎、子弹打墙材质声 | CC0 |
| [Monster Sound Effects Pack](https://opengameart.org/content/monster-sound-effects-pack)（ogrebane） | 僵尸低吼（警觉）/ 受击 / 死亡 / 暴君咆哮（沿用原敌人音效；`attackPitch` / `alertPitch` / `deathPitch` 在 `enemies.json` 逐原型调音高） | CC0 |
| [Grunts of male death and pain](https://opengameart.org/content/grunts-male-death-and-pain)（thebardofblasphemy） | 玩家受伤声 | CC0 |
| [Gun reload sounds](https://opengameart.org/content/gun-reload-sounds)（springyspringo） | 装填 / 霰弹枪上膛 | CC0 |
| [Door Lock Sounds](https://opengameart.org/content/door-lock-sounds)（cough-e） | 木门开启 | CC0 |
| [Footsteps Leather, Cloth, Armor](https://opengameart.org/content/footsteps-leather-cloth-armor)（haeldb） | 红地毯脚步 `step_carpet1..4` | OGA-BY 3.0 / CC0 双许可 |
| [Footsteps on different surfaces](https://opengameart.org/content/footsteps-on-different-surfaces)（congusbongus；音频源于 freesound 的 swuing 与 ceberation） | 石质脚步 `step_stone1..4` | **CC-BY 3.0**（署名见 `resources/audio/SOURCES.md`） |
| [Freedoom](https://github.com/freedoom/freedoom) 武器精灵 `pisga0/pisgb0/sht2a0/sht2b0/chgga0/chggb0` | 第一人称视图模型（手枪、双管霰弹枪、冲锋枪及开火帧） | BSD-3-Clause |
| [Tiny RPG - Dark Dwellers GUI](https://opengameart.org/content/tiny-rpg-dark-dwellers-gui)（tiopalada） | 像素风 9-slice 面板、四态按钮、标题横幅、进度条（`resources/ui/dd/`） | CC0 |
| [Tiny gun icons (16x16)](https://opengameart.org/content/tiny-gun-icons-16x16)（congusbongus） | HUD 武器图标（`resources/ui/icons_src/`） | CC0 |
| [Bullet Decal](https://opengameart.org/content/bullet-decal)（musdasch） | 弹孔贴花 | CC0 |
| [Muzzle Flash particle sheet](https://opengameart.org/content/muzzle-flash-particle-sheet)（leftshoe18） | 枪口星形闪光 | CC0 |
| [Blood splat](https://opengameart.org/content/blood-splat)（TobiasM） | 血花精灵贴图 | CC0 |
| [Kenney Particle Pack](https://kenney.nl/assets/particle-pack) | 枪口烟 / 尘土烟雾 | CC0 |
| [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)（缝合像素字体 12px 比例版，TakWolf） | 界面与 HUD 字体（中文 + 拉丁全字集，`resources/fonts/`） | SIL OFL 1.1 |
| 原项目素材（部分氛围与界面音效、天空等） | 场景与音效（未改动部分） | 见 `resources/DEVELOPMENT_NOTES.md` |

逐项映射、加工方式与完整署名见 `resources/textures/SOURCES.md`、`resources/audio/SOURCES.md`、`resources/weapon/fx_src/SOURCES.md`、`resources/weapon/freedoom_src/COPYING.md`、`resources/ui/dd/SOURCES.md`、`resources/ui/icons_src/SOURCES.md` 与 `resources/DEVELOPMENT_NOTES.md`。

## 致谢

- [raylib](https://github.com/raysan5/raylib) — 简单好用的游戏编程库（Mesh / Material / Shader / rlgl）
- [raylib-quickstart](https://github.com/raylib-extras/raylib-quickstart) — 项目模板与 `resource_dir.h`
- [ambientCG](https://ambientcg.com) — CC0 写实材质库
- [vinish.dev](https://vinish.dev/free-3d-models/) — 3D 僵尸模型（CC BY 4.0；署名行见 `resources/models/enemies/SOURCES.md`）
- [Freedoom](https://freedoom.github.io/) — 开源 Doom 风格素材
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) — 中文像素字体
- OpenGameArt 与 Kenney 的素材作者们（tiopalada、congusbongus、musdasch、leftshoe18、TobiasM、tabasco、bart、rubberduck、ogrebane、thebardofblasphemy、springyspringo、cough-e、haeldb、swuing、ceberation、shoehorn 等）

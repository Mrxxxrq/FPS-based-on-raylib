# 黑曜堡 · OBSIDIAN KEEP —— v2 架构与交接指南

> 适用于 2026-12 v2.0 重构之后。内容格式的完整说明见 `resources/CONTENT_GUIDE.md`；
> 本文件讲引擎侧结构、每帧调用链、关键算法与测试方式。
> 旧的 `resources/DEVELOPMENT_GUIDE.md` 是 v1（字符地图 + 烘焙光照时代）的交接文档，许多接口已被 v2 移除或重写，仅作历史参考。

## 1. v2 一句话总结

**世界 = JSON 描述的盒体 + 参数化楼梯 → 程序化带切线网格 / 真实高度碰撞 / 实时点光与法线贴图 / 动态门 / 接地阴影。**
**游戏设定（武器、敌人、拾取物、道具原型、掉落、规则、文案）从 `resources/game.json` 加载，引擎不写死内容。**

## 2. 模块地图（src/）

| 文件 | 职责（v2） | 关键全局 |
|---|---|---|
| `game.h` | 公共头：引擎上限、拾取物 / 敌人 / 武器 / 道具原型结构体、关卡 Brush/Door/Atmosphere 等结构、模块原型 | — |
| `main.c` | 窗口 → `Assets_Load`（内部先 `Content_Load`）→ `Render_Init` → `Game_Init` → 帧循环（`Game_Update` / `Render_Frame` / `Game_DrawOverlay`）；`-DAUTOSHOT` 时改走 `AutoShot_Run` | `g_screenshotDir` |
| `content.c` | 内容包加载（manifest → locale → weapons → pickups → loot → enemies → props → rules）；id 查找；`Loc_Get/Loc_Fmt`；`Content_ObjectiveText` | `g_weaponDefs[]`、`g_enemyDefs[]`、`g_pickupTypes[]`、`g_propTypes[]`、`g_lootTables[]`、`g_rules` |
| `json.c/.h` | 只读 JSON DOM 解析器（对象 / 数组 / 字符串 / 数字 / bool / null；`Json_Get/At/KeyAt/ValAt/Num/Str/Bool/NumArray/ReadFile`） | — |
| `world.c` | `World_LoadLevel`（解析关卡）；几何碰撞与高度（`World_GroundY` / `World_TryStepMove` / `World_AirMove` / `World_BlockedAt3D`）；射线（`World_RaycastFull`）；动态门；寻路 `World_RebuildNav`；Mesh 构建与材质；门 / 道具 / 阴影绘制；光照 uniform `World_SetupShader`；区域名与数据访问器；道具破坏 | `g_props[]`、`g_torches[]`、`g_worldLights[]` |
| `level.c` | 重开一局：`World_LoadLevel("levels/obsidian_keep.json")` → 实例化道具 → `World_RebuildNav` → 生成拾取物 / 敌人 → `Player_ResetForLevel`；加权掉落表 `Level_DropLootTable` | `g_props`、`g_propCount` |
| `assets.c` | 21 张世界贴图 + **运行时法线贴图**（`MakeNormalMap`）、天空、字体、音效、着色器（world/prop/sprite/post/shadow）、共享 billboard 网格、低分辨率目标；`Content_Load("game.json")` 与 `SetWindowTitle` | `g_texWorld[]`、`g_texNormal[]`、`g_*Shader`、`g_target` |
| `player.c` | 玩家移动（地面 `World_TryStepMove` / 空中 `World_AirMove` / 竖直贴地与落地）、武器状态机（`Player_RequestWeapon` / `UpdateWeapon` / `FireWeapon` / `ResolveFiring`）、视图模型、拾取、门交互、准星反馈 | `g_player` |
| `enemy.c` | 原型驱动的敌人 AI：IDLE/CHASE/ATTACK/PAIN/DYING/DEAD、BFS 距离场（`Enemy_RebuildField`，复用 `World_NavBlocked`）、视线 / 点射 / 硬直、图集选帧；身体高度随 `pos.y` | `g_enemies[]`、`g_enemyCount` |
| `fx.c` | 粒子、曳光、弹孔、血花、消息；拾取物（`Pickup_Spawn` 世界坐标、`Pickup_SpawnWorld` 贴地 + 防卡、`Pickup_DrawAll` 原型驱动） | `g_pickups[]`、`g_particles[]`、`g_messages[]` |
| `render.c` | 相机选择、`World_SetupShader` ×2、3D 阶段（天空 → 静态世界 → 门 → 接地阴影 → 道具 → 精灵火焰 / 敌人 / 拾取物 / 贴花 → 曳光）、`post.fs`、第一人称武器、HUD、准星层 | `g_spriteViewYaw` |
| `game.c` | 状态机、输入、菜单 / 覆盖层（文案经 `Loc_Get`）、目标条委托 `Content_ObjectiveText`、统计、`World_UpdateDoors(dt)` 每帧推进 | `g_game` |
| `dev.c` | 开发者面板（选项文案来自 locale；武器循环按 `g_weaponCount`；补满用 `g_rules.maxHealth/maxArmor`） | `g_dev`、`g_devUI` |
| `hud.c` | 字体辅助 | — |
| `autoshot.c` | 仅 `-DAUTOSHOT`：15 张截图 + 交互断言（4 扇门）+ 高度回归 | — |
| `qa_*.c` | 空占位，保持预生成 FPS.make 的对象列表可构建 | — |

`content.c` 与 `json.c` 是新文件；`FPS.make` 已手工加入 `content.o` / `json.o` 的规则。`build/premake5.lua` 使用通配符，premake 重新生成时会自动包含。

## 3. 每帧数据流

```
Game_Update(dt)                       [game.c]
  World_UpdateDoors(dt)               门 progress 0→1
  STATE_PLAYING:
    Player_Update(simDt)              移动/物理/视角/武器/交互/拾取 → 逐轴 World_TryStepMove 或 World_AirMove
    World_PruneProps(simDt)           销毁后的道具压缩 → 可能 World_RebuildNav
    Enemy_UpdateAll(simDt)            BFS(World_NavBlocked) + 移动 World_MoveActor + 视线 World_HasLOS
    FX_Update / Pickup_UpdateAll

Render_Frame()                        [render.c]
  选相机（标题环绕 / 玩家 / 阵亡贴地）
  World_SetupShader(g_worldShader/&propShader, &cam, time)   雾 / 环境光 / 冷色主光 / 曝光 / 最多 64 盏灯的数组
  BeginTextureMode(g_target 640×400) → BeginMode3D
    DrawSky (world shader, 临时 fogDensity=0)
    World_DrawBatches           每个材质一个 Mesh；SetMaterialUniforms(matIdx)
    World_DrawDoors             木门两扇叶：RotateY(±angle) ∘ Translate(hinge)；铁闸 Translate(0, e*rise, 0)
    World_DrawGroundShadows     alpha 混合、关深度写入的径向渐变面片（道具 + 敌人）
    World_DrawProps             共享单位 cube / cylinder；prop.fs 三向投影 + 法线 + 同一套实时光照
    DrawLevelSprites (landmarks 旗帜/传送门 + torches 火焰) / DrawEnemies / Pickup_DrawAll / FX 贴花
  EndMode3D / EndTextureMode
  post.fs 放大 + 扫描线 / 暗角 / 受伤 / 低血 / 枪口闪光
  Player_DrawViewModel → HUD → 准星与命中反馈
```

## 4. 世界 v2 关键算法

### 4.1 数据模型
- `Brush { kind(BOX/STAIRS), role(SOLID/FLOOR/CEILING/TRIM), min, max, material, collide, steps, highSide, group }`；`role=floor` 才参与地面高度；`collide=false`（trim）不参与射线 / 移动。
- `Door { id,label,kind, mn,mx, material, swing, rise, speed, progress, opening, opened, navCells[], leafMesh, slabMesh }`；`DoorBlocks = !opening && !opened`。
- `LevelMaterial { name, tex, roughness, metalness, normalStrength, uvMeters, emissive, uvFit, tint[3] }`；GPU 侧 `MatGpu { world Material, prop Material, Mesh }` 每个材质一套。
- `WorldLight { pos, color, radius, intensity, flicker, seed, current }`；`Torch { pos, scale, brazier, seed }` 只驱动火焰精灵。
- 关卡数据访问器：`World_SpawnPos/Yaw`、`World_PropDefCount/At`、`World_PickupDefCount/At`、`World_EnemySpawnCount/At`、`World_LandmarkCount/At`、`World_Atmosphere`、`World_ZoneName`、`World_Door*`、`World_FindDoor`。

### 4.2 高度与移动（全部 Y 轴感知）
- `World_GroundY(x,z,maxY,&found)`：遍历 `role=floor` 的盒体（候选 `max.y`）与楼梯（候选连续坡面 `StairSurfaceY`），取 ≤ `maxY` 的最高者。
- 玩家在地面：`World_TryStepMove(&pos, dx,dz, radius, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT)`（分轴；新脚下高度 `gy=GroundY(nx,nz,pos.y+stepUp)`；挡住身体 = `BlockedAt3D(nx,nz,radius, gy+0.04, gy+bodyHeight)`；允许一步迈上 ≤0.36 m；每帧贴地，走过坡面时 y 平滑变化；不允许直接跨下 >0.91 m 的落差）。
- 玩家在空中：`World_AirMove` 只做身体区间阻挡；`Player_Update` 的竖直段：在地面时贴合脚下（否则 `onGround=false` 开始下落）；空中 `vy -= 15*dt`，当 `vy<=0 && ny<=gy` 落地（landKick + 落地声）。跳跃初速 5.3 m/s，最大跳高约 0.94 m。
- 敌人：`World_MoveActor`（= `TryStepMove`，身高 1.86、可上 0.42 m 台阶）；`Enemy_Spawn` 会按脚下地面吸附 `pos.y`，所以圣所 BOSS 出生在 2.80 m。
- 圆柱 vs AABB：`CylinderHitsBox`（最近点距离 < radius 且竖直区间重叠）；圆道具用径向距离。
- `World_RebuildNav`：40×36 格心处 `GroundY → BlockedAt3D(0.30, gy+0.36, gy+1.80)`（含关闭的门与实心道具）；再按每扇关闭门的 `navCells[]` 标记阻断格。BFS、`World_InBounds`、`World_NavBlocked` 仍沿用 `CELL=2.2` 的格子。

### 4.3 射线
- `World_RaycastFull(o,d,maxDist,&WorldHit{hit,dist,normal,wall,propIndex,doorIndex})`：对所有 `collide` 盒体做 slab 求交（真实面法线）；`RayStairs` 用楼梯坡面平面方程 + 边界 / 高度约束；关闭的门用盒体；实心道具用 AABB（`RayBox`）或圆柱解析（法线 = 径向）。返回最近命中。
- 包装：`World_RaycastEx`（旧签名，outProp=命中道具下标）、`World_Raycast`、`World_RaycastWalls`、`World_HasLOS`。`Player.UpdateInteraction` 直接用 `World_RaycastFull` 的 `doorIndex` 判定门 / 铁闸，不再采样格子字符。

### 4.4 门动画
- `World_OpenDoor(idx)` 只置 `opening=true, progress=0` 并重建寻路（立即不挡路）；`World_UpdateDoors(dt)` 推进 `progress += dt / openSeconds`；`World_DoorIsOpen` 在开始打开后即真。
- 绘制：`e = smoothstep(progress)`；木门（两片相同 `leafMesh`：局部 x=厚度、z=叶宽、原点在门轴底端）：
  - 门洞沿 X（`dx>=dz`，门平面法向 Z）：A 轴 (mn.x, cz)，角度 `π/2 - θ`；B 轴 (mx.x, cz)，角度 `-π/2 + θ`。
  - 门洞沿 Z：A 轴 (cz, mn.z)，角度 `θ`；B 轴 (cz, mx.z)，角度 `π - θ`。`θ = 1.86·e·swing`。
  - 铁闸：`slabMesh` 在世界坐标构建，绘制时 `Translate(0, e*rise, 0)`，升入门楣盒体后被深度遮住。
- 关卡里门是老门洞位置的薄板（0.26–0.28 m），老格子上方由墙楣盒体 + 门洞地面补齐（生成器 `lintel_*` / `threshold_*`）。

### 4.5 静态网格与材质
- `Builder`：`WorldVertex { pos, normal, uv, tangent }`；`BuilderQuad` 写入两个三角形并按 `e1=p1-p0`、`cross(n,T)·e2` 计算切线 `w`；`BuilderBox` 写 6 个面（顺序保证正面朝外 CCW）；`BuilderStairs` 把楼梯拆成 `steps` 个实心踏步盒；`BuilderToMesh` 上传 `vertices/normals/texcoords/tangents`（**无 indices**）到 GPU。
- UV：`uvFit` 材质每个面 0..1（彩窗 / 门 / 叶）；其余用世界投影（地面/顶：x,z；±Z 墙：x,-y；±X 墙：z,-y）并除以 `uvMeters`，世界坐标连续 → 相邻盒体纹理无缝。
- 材质 GPU 资源在 `BuildWorldGpu()` 建立：`InitMaterialGpu(i)` 为每材质创建 world 与 prop 两个 `Material`（默认材质改 `g_worldShader` / `g_propShader`；diffuse = `g_texWorld[tex]`；normal = `g_texNormal[tex]`）。`FreeWorldGpu` 只 `UnloadMesh` 并 `free(material.maps)`，**不能调用 `UnloadMaterial`**（会误卸 assets 拥有的贴图）。
- 动态门网格在 `BuildDoorMeshes` 建立；道具绘制共享懒加载的 `s_cubeMesh` / `s_barrelMesh`（`GenMeshCube` / `GenMeshCylinder`；注意当前 raylib 的 GenMesh 已自动上传，不能再调 `UploadMesh`）。

### 4.6 实时着色器与 uniform
- 公共 uniform（`world.fs` 与 `prop.fs` 同名）：`tint(vec4)`、`matParams(vec4: roughness, metalness, normalStrength, emissive)`、`fogColor/fogStart/fogEnd/fogDensity`、`ambientSky/ambientGround`、`keyDir/keyColor`、`cameraPos`、`exposure`、`lightCount(int)`、`lightPosRadius[64](vec4)`、`lightColor[64](vec4)`。
- `World_SetupShader(sh, cam, time)`：上传以上全部 + 选灯（≤64 全选；>64 取距相机最近）+ 火苗闪烁 `current = intensity*(1+flicker*(0.55 sin(11.3t+φ)+0.45 sin(6.7t+1.7φ)))` + 打包数组（`SetShaderValueV(..., VEC4, count)`；location 名用 `lightPosRadius` 并用 `[0]` 回退查找）。
- uniform 位置缓存 `UniformCache s_uc[]`（按 shader.id；`ULoc(sh,name)`，同一套给 `USetFloat/Int/Vec3/Vec4` 与数组）。
- `world.fs`：`albedo=texture0*colDiffuse*tint`；法线贴图 `texture2` 用顶点切线 / 副切线 TBN 扰动（`T=normalize(vTangent - N*dot(N,T)); B=cross(N,T)*w`）；环境光半球 `mix(ambientGround, ambientSky, .5+.5N.y)` + 冷色方向主光（漫反射 + 高光）+ 点光循环（`win=clamp(1-d/r,0,1); att=win²; radiance=lightColor*att*3.6; diffuse=albedo*(1-metal)*radiance*ndl; spec=F0*radiance*pow(max(dot(N,H),0),shininess)*mix(1.6,.12,rough)*2.4`）+ `emissive*albedo`；`color = 1-exp(-color*exposure)`；线性深度雾 `fragDepth=clip.w`。
- `prop.fs`：盒体三向投影 UV（`(fragLocalPos+.5)*propSize`，按主法线轴选平面，÷1.1）；同一套光照；盒体法线用按主法线选择的轴对齐 T/B 帧；圆柱（油桶）用网格自带 UV 且跳过法线贴图。
- `prop.vs`：`fragWorldPos=matModel*pos`、`fragWorldNormal=normalize(mat3(matNormal)*normal)`、`fragLocalPos/Normal` 传片段；model / normal matrix 由 `DrawMesh` 按 `matModel` / `matNormal` 自动上传。
- `assets.c MakeNormalMap(path)`：载入漫反射 `Image` → 灰度 → 环绕边界 3×3 高斯模糊 → 中心差分 `dx,dy` → `normal=normalize(-dx*5, -dy*5, 1)` → 编码 RGB → `LoadTextureFromImage + GenTextureMipmaps + BILINEAR + REPEAT`。`g_texNormal[TEX_COUNT]` 与 `g_texWorld[]` 一同加载 / 卸载。
- `shadow.vs/fs`：XZ 平面单位 quad（顶点 ±1，UV 0..1），`finalColor=vec4(0,0,0, smoothstep radial * strength)`；`World_DrawGroundShadows` 用 `BeginBlendMode(BLEND_ALPHA)` + `rlDisableDepthMask()` 绘制，结束后恢复 `rlEnableDepthMask()` + `EndBlendMode()`。只为贴地（`GroundY` ≈ 自身底部）的实心 / 火盆座道具与存活敌人绘制。

## 5. 内容层关键实现

- `Content_Load(manifest)` 读取 `resources/game.json` 的各路径；为武器 / 敌人 / 拾取物加载贴图（`LoadPointTexture`）；解析时把 id 解析为下标（weaponIndex、lootTable、thenPickup…）。`Json_Free` 后所有字符串都已拷贝进定长字段。
- `WeaponDef`（`g_weaponDefs[MAX_WEAPONS]`）：`id/nameCN/nameEN`、弹道与换弹参数、`sound(SfxId)`、`viewProfile(0/1/2)`、`texIdle/texFire/texFireB/texUI`、`anchor/muzzle*/flashSize`、`muzzleTime/muzzlePower/shake/viewKick/fovKick/noiseRadius/fireVolume/impactVolume/comboTime`、`kick* / reloadDrop`、`gunOffset[]`、`reticle*`。`viewProfile` 是引擎的视图模型行为档案（pistol/shotgun/smg 的换弹姿态与泵动 / 连发帧）；数值与贴图仍逐把来自 JSON。
- `Player` 的 `owned/mag/reserve/weaponHistory[MAX_WEAPONS]`、`DevMode.unlockedWeapons[MAX_WEAPONS]`；`Player_ResetForLevel` 遍历 `g_rules.startLoadout[]`；数字键 / 滚轮 / `Player_RequestWeapon` 用 `g_weaponCount`。
- `PickupTypeDef`：`effect` 枚举 `PICKUP_EFFECT_HEALTH/ARMOR/AMMO/WEAPON/SIGIL`；`Player_CanPickup` 与 `Player_Pickup` 只按效果类型和 `weaponIndex` 工作；提示用 `Loc_Fmt(messageKey,...)`。`Pickup_SpawnWorld` 贴地 + 0.6m 四向避障；`Pickup_UpdateAll` 用原型 `radius`，并检查高度差 ≤1.6 m。
- `EnemyDef`：`g_enemyDefs[MAX_ENEMY_TYPES]`；`Enemy_Spawn` 填运行时 `Enemy`；`Enemy_GetTexture(type)` 返回原型 `tex`；AI 的 `boss` / `painSound` / `alertPitch` / `shotPitch` / `deathPitch` / `stagger*` / `tint` / `muzzleColor` / `deathMessageKey` 全来自原型；死亡调用 `Pickup_DropLoot(e->pos, type)` → `Level_DropLootTable(def->lootTable, pos)`。
- `PropTypeDef`：`g_propTypes[]`，关卡加载时把 `materialName` 解析为当前关卡的材质下标；`LoadProps` 从原型复制 `size`（可被关卡覆盖）、`solid/round`、`tint`、`hp`、`damageClass`、`lootTable` 到 `PropDef`；`InstantiateProps` 复制进 `g_props[]`。
- `LootTable/LootEntry`：`Level_DropLootTable` 先按 `weight` 和抽一项，再遍历 `always`（weight≤0）与选中项；`conditional` 条目按 `g_player.owned[ifOwnedWeapon]` 选 `then/else`；`offset` 加到掉落点。道具破坏 `Level_OnPropDestroyed` 与敌人掉落 `Pickup_DropLoot` 共用它。
- `ContentRules g_rules` + `ObjectiveRule s_objectives[]`：`Content_ObjectiveText()` 依 `doorOpen → doorClosed → relicsAtLeast → dev flags → text` 判定；`game.h` 的 `Game_ObjectiveText` 直接返回它。`gateRequiresRelics` 用于 `UpdateInteraction` 与交互消息；`allRelicsMessageKey` 是集齐遗物的播报文案。
- locale：`Loc_Get(key)` 线性查 `s_locKeys/Vals`；`Loc_Fmt(key, "name", val, …, NULL)` 复制到 8 个轮转 1024 字节缓冲并替换 `{token}`；`Loc_Get` 缺失时返回 key 本身便于发现漏配。

## 6. 构建 / 运行 / 回归

```powershell
mingw32-make config=release_x64 FPS        # Release 游戏 → bin/Release/FPS.exe
powershell -File tools/run_autoshot.ps1    # 编译 bin/Release/FPS_autoshot.exe 并运行 → screenshots/shot_*.png, screenshots/autoshot_v2.log
python tools/update_glyphs.py              # 修改文案后刷新 resources/fonts/ui_glyphs.txt
python tools/import_castle_v1.py           # 仅迁移溯源：从 tools/legacy/* 重建初版 obsidian_keep.json（会覆盖手改的关卡！）
```

`tools/run_autoshot.ps1` 直接调用 `gcc -O2 -std=c17 -DAUTOSHOT -DPLATFORM_DESKTOP -DGRAPHICS_API_OPENGL_33 -D_WIN32 -Isrc -Ibuild/external/raylib-master/src src/*.c bin/Release/raylib.lib -lwinmm -lgdi32 -lopengl32 -o bin/Release/FPS_autoshot.exe`。它依赖已构建好的 `bin/Release/raylib.lib`。

自动截图节点（15 张）：01 标题 / 02 出生 / 03 大厅战斗（矮台）/ 04 大厅侧视 / 05 霰弹枪火光 / 06 军械库 / 07 礼拜堂 / 08 圣所石阶（玩家站在阶底，HUD 显示「圣所石阶」）/ 09 圣所高台（`ShotPlace` 自动落到 2.80 m，BOSS 在台上）/ 10 暂停 / 11 帮助 / 12 阵亡 / 13 胜利 / 14 木门交互提示 / 15 木门半开（推进 32 帧门动画）。`shot_08` 前调用 `World_OpenDoor(World_FindDoor("gate"))` 并推进 150 帧升闸。
交互回归：front_door / armory_door / chapel_door / gate 的提示 kind 与 `World_DoorIsOpen` / `World_DoorIsClosed`；`World_MoveActor` 穿门测试；gate 用 `sigils=0`（kind 2 锁定、保持关闭）→ `sigils=3`（kind 3 可开）验证。
`HEIGHT TEST`：探针从 `(42.9, 0, 25.6)` 向北走 62×0.1 m → 期望 `(42.90, 2.04, 19.40)`（坡面中段，`onRamp=1, rampFree=1`），平台 `World_GroundY(42.9, 14.08, 20)=2.80`，BOSS 在 2.8 m。

## 7. 本次 v2 的关键坑（后人勿踩）

1. **`World_SetupShader` 必须对 world 与 prop 两个 shader 都调用**；`prop.fs` 若拿不到灯光数组 / `lightCount` 会整块变黑。调试时先分别输出 `albedoRGB`、`ambient` 判断问题在贴图、uniform 还是光照循环。
2. `SetShaderValueV` 的数组 count 是**元素个数**（vec4 的个数），不是 float 个数；传入 `nc` 即可。
3. `DrawMesh` 自动上传 `matModel = transform × 当前变换栈`，并上传 `matNormal = transpose(inverse(matModel))`；静态世界用 `MatrixIdentity()`，门叶用 `RotateY(angle) × Translate(hinge)`（raylib 行向量约定：左乘先生效）。
4. 每帧 `World_SetupShader` 的 `tint` 是白色；`World_DrawBatches` / `World_DrawDoors` / `World_DrawProps` 每次 `SetMaterialUniforms` 写 `tint + matParams`；`prop` 的 tint 还要乘 `p->tint`。
5. 不要对 world / prop 的 `Material` 调 `UnloadMaterial`——它会卸载共享的 `g_texWorld` / `g_texNormal`。`FreeWorldGpu` 只 `UnloadMesh` 并 `free(maps)`。
6. `GenMeshCube / GenMeshCylinder` 在当前 raylib 已经上传 GPU；再 `UploadMesh` 会报 “Trying to re-load an already loaded mesh”。
7. 关闭门的寻路阻断：卡片几何在门洞边界上，格心未必落在薄板内，所以必须在门的 `navCells[]` 里显式列出关闭时被阻断的寻路格（前门 `[[19,24],[20,24]]`、军械库 `[[10,17],[10,18]]`、礼拜堂 `[[30,17],[30,18]]`、铁闸 `[[19,11],[20,11]]`）。
8. 圣所高台上的火把 / 火盆 / 拾取物 / 敌人 / 道具在生成器里都加了 `+2.8 m`；手改 JSON 时务必同时改 `pos.y`（`World_GroundY` 只会为拾取物 / 敌人做向上吸附）。高台上的普通掉落会自动贴到高台地面（`Pickup_SpawnWorld` 保留了 `pos.y` 提示）。
9. 引擎里仍有 `g_rules.relicRequired` 与 `rules.json → objectives[ifRelicsAtLeast]` 两处 3；改遗物数量时两者都要改（内容一致性由内容作者负责）。
10. 生成器 `tools/import_castle_v1.py` 会重新写出整个 `obsidian_keep.json`；迁移完成后请直接手改 JSON，不要再跑生成器（或先把手改同步进生成器）。旧 `resources/maps/castle.map` 已不再被代码读取，运行时不依赖它。
11. `Font` 码点预算：`BuildGlyphList` 上限 1024（含 ASCII）。`tools/update_glyphs.py` 只扫描 C 字符串字面量与 JSON 值，当前约 380 个字形（281 个非 ASCII + ASCII 95 个）；**不要把 `comment` 字段 / 注释里的汉字也加进去**，旧做法在 v2 一度膨胀到 1053 导致 1021/1024 缺字警告。
12. 本地测试截图里若出现旧 `shot_03_courtyard.png` 等名字，是历史残留（`screenshots/` 被 gitignore）；`tools/run_autoshot.ps1` 只会覆盖当前 15 个文件名，必要时手动清理。

## 8. 已知限制 / 可继续做的方向

- **几何类型**：只有 AABB 盒体与四方向参数化楼梯；没有任意多边形、曲面、自由斜面；多楼层重叠可以画但寻路（单层 40×36 格）与地面 / 碰撞能处理任意 Y（地面查询），敌人 BFS 不区分楼层高度，只适用于当前“楼梯相连”的布局。
- **光照**：无阴影贴图 / 无全局光照；窗口光没有真实体积光柱；冷色主光是无方向衰减的“天窗 / 月光”效果。下一步可在 rlgl 层加 shadow-map FBO + depth 纹理（`rlLoadFramebuffer / rlLoadTextureDepth / rlFramebufferAttach` 可用），或做 SSAO。
- **拾取物 / 道具**：效果类型为 5 种固定枚举；新增效果（例如钥匙、爆炸桶、临时增益）需要扩展 `PickupEffect` 与 `Player_Pickup` 的通用分支，再在 JSON 中引用。
- **敌人动画**：图集固定 8×7 选帧规则（8 方向 × 状态行）；换皮可，换动画布局需要改 `Enemy_GetFrame`。
- **武器视图模型**：`viewProfile` 是三种内置档案；新武器可换数值 / 贴图 / 锚点 / 枪口 / 准星，但全新动作（如充能、双持）需要新的档案分支。
- **UI 布局**：坐标 / 配色仍是 `render.c` / `game.c` 的引擎绘制代码，文案已经全部在 locale；若要做完全可换皮 UI，应把布局 / 配色也做成主题 JSON。
- `README` 的截图展示图来自当前 autoshot 输出副本；改动画面后重新挑选覆盖 `docs/screenshots/`。

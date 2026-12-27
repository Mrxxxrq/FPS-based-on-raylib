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
| `content.c` | 内容包加载（manifest → locale → weapons → pickups → loot → enemies → props → rules → models 注册表）；id 查找；`Loc_Get/Loc_Fmt`；`Content_ObjectiveText` | `g_weaponDefs[]`、`g_enemyDefs[]`、`g_pickupTypes[]`、`g_propTypes[]`、`g_lootTables[]`、`g_rules` |
| `assets3d.c/.h` | 3D 模型资产导入接口：`Assets3D_LoadManifest` 解析 `defs/models.json`；`Assets3D_ValidatePath`（resource_dir.h 资源根 + 路径安全 + 格式白名单）；`Assets3D_Load` 懒加载 raylib Model + bounds；`Assets3D_DrawById` 按 pivot / yaw / scale 绘制；`Assets3D_Unload` | `s_models[64]`、`s_root` |
| `json.c/.h` | 只读 JSON DOM 解析器（对象 / 数组 / 字符串 / 数字 / bool / null；`Json_Get/At/KeyAt/ValAt/Num/Str/Bool/NumArray/ReadFile`） | — |
| `world.c` | `World_LoadLevel`（解析关卡）；几何碰撞与高度（`World_GroundY` 地面点查询 / `World_StandY` 脚底圆支撑查询 / `World_CeilingHit` / `World_TryStepMove` / `World_AirMove` / `World_BlockedAt3D`）；射线（`World_RaycastFull`）；动态门；寻路 `World_RebuildNav`；Mesh 构建与材质；门 / 道具 / 阴影绘制；光照 uniform `World_SetupShader`；区域名与数据访问器；道具破坏 | `g_props[]`、`g_torches[]`、`g_worldLights[]` |
| `level.c` | 重开一局：`World_LoadLevel("levels/obsidian_keep.json")` → 实例化道具 → `World_RebuildNav` → 生成拾取物 / 敌人 → `Player_ResetForLevel`；加权掉落表 `Level_DropLootTable` | `g_props`、`g_propCount` |
| `assets.c` | 21 张世界贴图 + **运行时法线贴图**（`MakeNormalMap`）、天空、字体、音效、着色器（world/prop/sprite/post/shadow）、共享 billboard 网格、低分辨率目标；`Content_Load("game.json")` 与 `SetWindowTitle` | `g_texWorld[]`、`g_texNormal[]`、`g_*Shader`、`g_target` |
| `player.c` | 玩家移动（地面 `World_TryStepMove` / 空中 `World_AirMove` / 竖直贴地与落地；速度 / 起跳 / 加速度读 `g_rules` 的 `movement{}`）、武器状态机（`Player_RequestWeapon` / `UpdateWeapon` / `FireWeapon` / `ResolveFiring`）、开火镜头抖动 `fireShake`、视图模型、拾取、门交互、准星反馈 | `g_player` |
| `enemy.c` | 原型驱动的敌人 AI：IDLE/CHASE/ATTACK/PAIN/DYING/DEAD、BFS 距离场（`Enemy_RebuildField`，复用 `World_NavBlocked`）、视线、三种通用攻击结算（`melee / slam / spit`）、受击硬直 / 死亡过渡、酸液弹（`EnemyProjectile[]`，线段 vs 世界 / 玩家）；不再负责绘制 | `g_enemies[]`、`g_enemyCount`、`s_projectiles[]` |
| `enemy3d.c` | v2.4 3D 僵尸外观：`Enemy3D_LoadAll`（`LoadModel` + `LoadModelAnimations`，按 `anims` 名解析 5 条 clip 与时长）、`Enemy3D_DrawAll`（按 `state / moving / actionTime` 选 clip，逐敌人 `UpdateModelAnimation` 蒙皮 + `DrawModelEx` 旋转朝向）、`UnloadAll` | `s_assets[]`（模型 / 动画 / 高度；同路径共享，5 个 GLB 服务 6 个原型） |
| `fx.c` | 粒子、曳光、弹孔、血花、消息；拾取物（`Pickup_Spawn` 世界坐标、`Pickup_SpawnWorld` 贴地 + 防卡、`Pickup_DrawAll` 原型驱动） | `g_pickups[]`、`g_particles[]`、`g_messages[]` |
| `render.c` | 相机选择、`World_SetupShader` ×2、3D 阶段（天空 → 静态世界 → 门 → 接地阴影 → 道具 → 场景精灵 → `Enemy3D_DrawAll` 3D 僵尸 → `Enemy_DrawProjectiles` 酸液弹 → 拾取物 / 贴花 → 曳光）、`post.fs`、第一人称武器、HUD、准星层；旧 `DrawEnemies` 精灵循环已删除 | `g_spriteViewYaw` |
| `game.c` | 状态机、输入、菜单 / 覆盖层（文案经 `Loc_Get`）、目标条委托 `Content_ObjectiveText`、统计、`World_UpdateDoors(dt)` 每帧推进 | `g_game` |
| `dev.c` | 开发者面板（选项文案来自 locale；武器循环按 `g_weaponCount`；补满用 `g_rules.maxHealth/maxArmor`） | `g_dev`、`g_devUI` |
| `hud.c` | 字体辅助 | — |
| `autoshot.c` | 仅 `-DAUTOSHOT`：20 张截图 + 交互断言（4 扇门）+ 高度 / 碰撞 / 资产接口 / 绘制 / 手感 / 僵尸战斗回归（GROUND、PORTAL、FEEL、ZOMBIE 等） | — |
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

### 4.2 高度、支撑与移动（全部 Y 轴感知，v2.1 footprint 版）

- **两个查询，语义不同**：
  - `World_GroundY(x,z,maxY,&found)`：脚底**点**；只看 `role=floor` 盒体顶面与楼梯坡面。用于出生点、拾取物落点 / 掉落贴地、道具接地阴影、旧接口。不要用它做角色移动。
  - `World_StandY(x,z,maxY,radius,&found)`：脚底**圆**（footprint）；地板 / 楼梯坡面 / 所有 `collide` 盒体顶面 / 实心道具顶面 / 关闭的门顶面都是候选支撑。用于玩家 / 敌人的移动、贴地与落地。盒体用最近点距离 ≤ radius；楼梯用圆心夹到楼梯包围盒后的表面高度（圆心在坡面内时就是中心处连续高度）。
- **玩家地面移动**：`World_TryStepMove(&pos, dx,dz, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT)` → 内部分 `MoveBody(..., allowFall=true)`：
  1. 每轴 `gy = World_StandY(nx,nz, pos.y+stepUp+0.001, radius+0.02)`（支撑圆比碰撞圆大 0.02m，保证支撑先于碰撞脱离）；
  2. `drop = pos.y - gy`；若 `drop > stepUp + 0.15` → 只移动 x/z、不改 y（下一帧竖直物理接管下落）；否则 `pos.y = gy`（上台阶 / 下小落差）；
  3. 身体阻挡：`World_BlockedAt3D(nx,nz,radius, gy+0.04, gy+bodyHeight)`。因为区间从新支撑面上方 4cm 起算，矮台阶 / 平台顶面（== gy）不会挡自己；高墙 / 高道具 / 关闭的门才会挡。
  - 从 v2.0 的“中心点 GroundY + 平台侧面当墙挡”改为 footprint 后：上矮台脚底圆刚擦边就迈上；下矮台脚底圆完全离开平台前始终有支撑，平台侧面不再挡路（修掉必须跳一下的卡顿）。
- **玩家空中移动**：`World_AirMove` 只用身体区间阻挡（不改 y）。
- **玩家竖直**（`Player_Update`）：
  - 在地面：`gy = StandY(x,z, pos.y+step+0.01, radius+0.02)`；仅当 `gy <= pos.y + 0.012` 才贴合（**静止时不会被旁边平台自动抬高**；上台阶只由 TryStepMove 完成）；`pos.y-gy ≤ step+0.04` 贴合小落差，否则 / 无支撑 → `onGround=false` 进入下落；
  - 空中：`vy -= 15*dt`；上升时 `World_CeilingHit(x,z,radius, oldHead=pos.y+PLAYER_BODY_HEIGHT, newHead=ny+PLAYER_BODY_HEIGHT,&ceilY)` 撞到任何盒体 / 实心道具底面就停住上升（`vy=0`、夹到 ceilY-bodyHeight）；下落时 `gy = StandY(x,z, pos.y+0.05, radius)`，`vy<=0 && ny<=gy` 即落地（landKick + 落地声 + onGround）。跳跃初速 5.3 m/s，最大跳高约 0.94 m。
  - 走出 0.86m 工作台：TryStepMove 让 x/z 离开、y 保持 0.86；竖直段 StandY 返回下方地面 0，落差 0.86>0.40 → onGround=false → 重力下落。`LEDGE TEST` 覆盖。
- **敌人**：`World_MoveActor` = `MoveBody(..., 1.86, 0.42, allowFall=false)`：没有重力模拟，始终贴合查到的支撑（楼梯 / 矮台 / 道具顶）；`Enemy_Spawn` 仍用 `World_GroundY`（脚底点，地面）吸附出生高度（圣所 BOSS 2.80m）。
- **实体碰撞**：`World_BlockedAt3D` 遍历 collide 盒体、关闭门、实心道具（盒 / 圆柱，`PropOverlapCylinder`）。v2.1 起实心道具也是完整三维体：侧面挡、顶面可站立（StandY）、底面可顶头（CeilingHit）、hp>0 时破坏后移除。
- **道具类型**：`PropTypeDef` 的 `solid/shape/size` 决定碰撞；`brazier_base` 已 solid（含碗口高度 1.12*scale），工作台 / 祭台 / 石柱 / 木箱 / 油桶 / 长椅全部实心。`solid:false` 道具不碰撞不支撑（只有视觉）。
- **寻路**：`World_RebuildNav` 不变：40×36 格心 `GroundY → BlockedAt3D(0.30, gy+0.36, gy+1.80)` + 关闭门的 `navCells[]`；现在实心火盆也会挡格子。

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
- 动态门网格在 `BuildDoorMeshes` 建立；道具绘制共享懒加载的 `s_cubeMesh` / `s_barrelMesh`（`GenMeshCube` / `GenMeshCylinder`；注意当前 raylib 的 GenMesh 已自动上传，不能再调 `UploadMesh`）。两个基本体的 pivot **不一致**：立方体居中（局部 y ∈ [-0.5, 0.5]），圆柱底面在 y=0（局部 y ∈ [0, 1]）。`EnsurePropMeshes` 用 `GetMeshBoundingBox` 记录真实包围盒，`PropMeshYOffset` 返回 `-min.y * size.y`，`World_DrawProps` 用 `ty = p->pos.y + PropMeshYOffset(...)` 平移，保证网格最低点永远落在逻辑底面 `pos.y` 上。`World_PropVisualYRange` 暴露这套结果给回归测试。

### 4.6 实时着色器与 uniform
- 公共 uniform（`world.fs` 与 `prop.fs` 同名）：`tint(vec4)`、`matParams(vec4: roughness, metalness, normalStrength, emissive)`、`fogColor/fogStart/fogEnd/fogDensity`、`ambientSky/ambientGround`、`keyDir/keyColor`、`cameraPos`、`exposure`、`lightCount(int)`、`lightPosRadius[64](vec4)`、`lightColor[64](vec4)`。
- `World_SetupShader(sh, cam, time)`：上传以上全部 + 选灯（≤64 全选；>64 取距相机最近）+ 火苗闪烁 `current = intensity*(1+flicker*(0.55 sin(11.3t+φ)+0.45 sin(6.7t+1.7φ)))` + 打包数组（`SetShaderValueV(..., VEC4, count)`；location 名用 `lightPosRadius` 并用 `[0]` 回退查找）。
- uniform 位置缓存 `UniformCache s_uc[]`（按 shader.id；`ULoc(sh,name)`，同一套给 `USetFloat/Int/Vec3/Vec4` 与数组）。
- `world.fs`：`albedo=texture0*colDiffuse*tint`；法线贴图 `texture2` 用顶点切线 / 副切线 TBN 扰动（`T=normalize(vTangent - N*dot(N,T)); B=cross(N,T)*w`）；环境光半球 `mix(ambientGround, ambientSky, .5+.5N.y)` + 冷色方向主光（漫反射 + 高光）+ 点光循环（`win=clamp(1-d/r,0,1); att=win²; radiance=lightColor*att*3.6; diffuse=albedo*(1-metal)*radiance*ndl; spec=F0*radiance*pow(max(dot(N,H),0),shininess)*mix(1.6,.12,rough)*2.4`）+ `emissive*albedo`；`color = 1-exp(-color*exposure)`；线性深度雾 `fragDepth=clip.w`。
- `prop.fs`：盒体三向投影 UV（`(fragLocalPos+.5)*propSize`，按主法线轴选平面，÷1.1）；同一套光照；盒体法线用按主法线选择的轴对齐 T/B 帧；圆柱（油桶）用网格自带 UV 且跳过法线贴图。
- `prop.vs`：`fragWorldPos=matModel*pos`、`fragWorldNormal=normalize(mat3(matNormal)*normal)`、`fragLocalPos/Normal` 传片段；model / normal matrix 由 `DrawMesh` 按 `matModel` / `matNormal` 自动上传。
- `assets.c MakeNormalMap(path)`：载入漫反射 `Image` → 灰度 → 环绕边界 3×3 高斯模糊 → 中心差分 `dx,dy` → `normal=normalize(-dx*5, -dy*5, 1)` → 编码 RGB → `LoadTextureFromImage + GenTextureMipmaps + BILINEAR + REPEAT`。`g_texNormal[TEX_COUNT]` 与 `g_texWorld[]` 一同加载 / 卸载。
- `shadow.vs/fs`：XZ 平面单位 quad（顶点 ±1，UV 0..1），`finalColor=vec4(0,0,0, smoothstep radial * strength)`；`World_DrawGroundShadows` 用 `BeginBlendMode(BLEND_ALPHA)` + `rlDisableDepthMask()` 绘制，结束后恢复 `rlEnableDepthMask()` + `EndBlendMode()`。只为贴地（`GroundY` ≈ 自身底部）的实心 / 火盆座道具与存活敌人绘制。

### 4.7 场景精灵：billboard 与固定朝向面片（v2.2）

- 共享 `g_quadMesh` 是 XY 平面、底边中心在原点的单位四边形（正面朝 +Z）。`DrawSpriteQuad(tex, uv, pos, w, h, tint, cut, yawRad)` 是底层绘制：`Scale(w,h,1) × RotateY(yawRad) × Translate(pos)`，`yawRad` 直接决定四边形朝向，**与相机无关**。`DrawBillboardCut` 只是把 `yawRad` 设为 `atan2(cam.x-pos.x, cam.z-pos.z)` 的薄包装（敌人 / 拾取物 / 火把 / 旗帜 / 火焰继续用它）。
- `DrawLevelSprites` 里地标分两种：`kind=banner` → `DrawBillboardCut`（始终面向相机）；`kind=portal` → `DrawSpriteQuad(..., Render_LandmarkYawRad(l, cam))`。`Render_LandmarkYawRad` 对 portal 返回关卡数据 `landmarks[].yawDeg * DEG2RAD`（0 = 面向 +Z），对 banner 返回 billboard yaw；绘制与 `PORTAL TEST` 共用它。圣所传送门锚点 `(44.00, 2.83, 2.21)`，北墙内表面 z=2.20，即贴墙外 1 cm；`trigger` 仍在 `(44, 2.8, 4.29)`、半径 1.05，与面片位置解耦。
- 火盆火焰仍是 billboard：锚点 `pos.y + 1.15*scale`，`fy = lightY - fh*0.55` 把底边压进碗口以下，这样火焰底部（暗红尾焰）被石碗挡住，只露出碗口以上的火苗。v2.2 之前碗和底座被画高半个身高，尾焰就从下方露出来成了“红条”；碗 / 底座落地后自然消失，无需改火焰参数。

### 4.8 玩家手感：移动速度与开火镜头抖动（v2.3）

- **移动数据化**：`ContentRules` 新增 `walkSpeed / sprintSpeed / crouchSpeed / jumpVelocity / gravity / groundAccel / airAccel`，`LoadRules` 从 `rules.json → movement{}` 读取（缺省 / 非正数回落 4.8 / 7.6 / 2.8 / 6.2 / 15 / 18 / 6）。`Player_Update` 里：`speed = crouch ? crouchSpeed : (sprint ? sprintSpeed : walkSpeed)`；`accel = onGround ? groundAccel : airAccel`；起跳 `vy = jumpVelocity`；空中 `vy -= gravity*dt`；脚步计时 `stepTimer -= dt*hs/walkSpeed`（以步行速度归一，提速不加速抽风）；bob 相位仍 `dt*hs*1.9`。跳跃高度 `v²/(2g)`：旧 5.3 → 0.936 m，新 6.2 → 1.281 m。
- **开火抖动状态**：`Player.fireShake`（0..2.0）与通用 `Player.shake`（受伤 / 击杀 / 铁闸，`Player_AddShake`）分开。`FireWeapon` 每枪 `fireShake = clamp(fireShake + d->shake, 0, 2)`（`d->shake` 即 `weapons.json → shake`）；`Player_Update` 每帧 `fireShake *= exp(-8dt)`，<0.002 归零；死亡分支也衰减。当前 `shake`：手枪 0.40、冲锋枪 0.44、霰弹 1.35。冲锋枪在 0.085 s 间隔下稳态峰值 `≈ a/(1-exp(-8*0.085)) = 0.89`，所以实际观感 霰弹（1.35 单发）> 冲锋枪（0.89 持续）> 手枪（0.40 单发）。
- **相机应用**：`Player_GetCamera()` = `BuildPlayerCamera(true)`，供 `render.c` 展示与 `fx.c` 粒子朝向；`Player_GetAimCamera()` = `BuildPlayerCamera(false)`，供 `FireWeapon` 算射线起点 / 方向。`BuildPlayerCamera` 在原有 bob / landKick / 受伤抖动 / kickPitch / kickYaw / roll / fovKick 之上，当 `withFireShake && fireShake>0` 时叠加：
  - yaw `(sin(154t+.7)*.62 + sin(231t+2.1)*.38) * fs * 0.055`、pitch `(sin(181t+1.3)*.60 + sin(263t+.2)*.40) * fs * 0.045`、roll `sin(203t+.4) * fs * 0.020`（rad；零均值高频，14–42 Hz）；
  - 相机位置 X `sin(167t+.9)*fs*0.010`、Y `sin(191t+.2)*fs*0.014`（米）。
  开火抖动**不能**进入 `Player_GetAimCamera()`：否则冲锋枪连发时子弹方向会被抖动随机带偏；后坐力（`kickPitch/kickYaw`）两套相机都有，所以压枪照旧。
- **伤害**：`weapons.json → damage` 是单颗弹丸伤害：手枪 32、冲锋枪 18、霰弹 16×8=128（霰弹仍乘 `clamp(1.05-0.55*d/range, .40, 1)` 的距离衰减；爆头乘 `headMult`）。`ResolveFiring` 中 `Enemy_TakeDamage(e, dmg, ...)` 与 `World_DamageProp(propIdx, d->damage, ...)` 都吃新值，无需改代码分支。
- **回归**：`FEEL TEST` 见 `autoshot.c` 的 G) 段：读 `g_rules` / `g_weaponDefs` 断言速度与伤害上调；保存 `g_player` → 依次用 `Player_TestFire()` 真实走三把武器的 `FireWeapon` → 读回 `shot.shakeAmount` / `fireShake`；在 12 个时间采样点比较 `Player_GetCamera` 与 `Player_GetAimCamera` 的 target，得到 `kickDeg`（峰值偏转）并断言三者都 >0、顺序正确；再把 `fireShake` 临时清零比较 `Player_GetAimCamera` 完全一致（`aimPure`）。测试后恢复 `g_player`。

### 4.9 敌人：3D 蒙皮僵尸与三种攻击（v2.4）

- **资产**：`resources/models/enemies/{walker,rotten,runner,bloated,brute}.glb` —— vinish.dev 的 Zombie 系列，**CC BY 4.0**，完整署名 / 修改说明见 [models/enemies/SOURCES.md](models/enemies/SOURCES.md)。每个 GLB 是 66 根骨蒙皮网格（58k–86k 三角面、PNG 贴图内嵌、8 条动画内嵌：`Idle / Walk / Run / Attack / Bite / Hit / Death / Scream`）。`abomination` 复用 `brute.glb`（游戏内 ×1.65）。旧的 `assets/enemy_guard.png` / `enemy_elite.png` 8×7 图集不再使用，`Enemy_GetFrame / Enemy_GetTexture / DrawEnemies` 已删除；敌人模型**不走** `assets3d.c` 的 `models.json` 注册表（那是道具静态模型用的）。
- **加载**：`Content_Load` 末尾 `Enemy3D_LoadAll()` 遍历 `g_enemyDefs[]`：`LoadModel(modelPath)` + `LoadModelAnimations`；同一路径只加载一次（`FindAssetByPath`，`brute` 与 `abomination` 共享）；按 `anims{idle,move,attack,hit,death}` 的名字在动画里找下标写回 `EnemyDef.clip*`，时长 = `(keyframeCount-1)/60`（raylib 6.5 把 glTF 按 60fps 重采样，结构体字段叫 `keyframeCount/keyframePoses`）；缺失 clip 会 `LOG_WARNING` 并退回 idle，整条模型坏掉只 `LOG_ERROR` 不崩。`radius / height` 缺省时用模型包围盒 × scale 补；`Content_Unload → Enemy3D_UnloadAll()`（`UnloadModelAnimations` + `UnloadModel`）。
- **绘制**：`Render_Frame` 的 3D 阶段在 `DrawLevelSprites()` 之后调用 `Enemy3D_DrawAll()`、`Enemy_DrawProjectiles()`（旧 `DrawEnemies()` 的调用位置）。`Enemy3D_DrawAll` 对每个 active 敌人按 `state / moving / actionTime` 选 clip 与时间，`UpdateModelAnimation(asset->model, anim, seconds*60)`（CPU 蒙皮，写回共享 Model 的顶点缓冲 → **必须每个敌人画之前立刻更新它自己的姿态**），`DrawModelEx(model, e->pos, {0,1,0}, 180 - facingYaw*RAD2DEG, scale, tint)`。模型原始朝 +Z；`facingYaw` 0 = -Z，所以用 `180° - yaw` 旋转。`hurtFlash` 把 tint 的 G/B 压暗 55% 模拟红闪；`EnemyDef.tint` 乘在模型上。死亡（DYING/DEAD）仍绘制；不做远→近排序（3D 深度测试负责遮挡）。
- **clip 选择**（`Enemy3D_ClipForEnemy`）：`EST_IDLE` → `clipIdle` 循环（`animTime + idleYawOffset`）；`EST_CHASE` 且 `e->moving` → `clipMove` 循环（`animTime*moveAnimSpeed`），否则 idle；`EST_ATTACK` → `clipAttack`，时间 `actionTime*attackAnimSpeed`（夹到 clip 末尾）；`EST_PAIN` → `clipHit`，时间 `actionTime*hitAnimSpeed`；`EST_DYING` → `clipDeath`，时间 `actionTime`；`EST_DEAD` → `clipDeath` 最后一帧定格。`actionTime` 只在 ATTACK / PAIN / DYING 中累计（进入这些状态时归 0）；`animTime` 是存活累计时间。
- **AI 改造**（`enemy.c`）：`Enemy` 去掉 `aimTimer / burstLeft / shotInterval / spreadDeg / burstCount / muzzleTimer / painTimer / walkFrame / frameRow / frameCol / frameTimer`，新增 `actionTime / attackHitDone / moving`。`EST_ATTACK`：前摇期间按 `wantYaw` 转身（hitTime×0.85 前 7 rad/s，之后 1.2 rad/s 不再追），`lungeSpeed>0` 且 `actionTime<hitTime` 且 dist>1.05 时沿朝向 `World_MoveActor` 前冲（步长 ≤ dist−0.9）；`actionTime ≥ hitTime && !attackHitDone` → `Enemy_AttackHit` 一次并置 `attackHitDone`；`actionTime ≥ durAttack/attackAnimSpeed` → CHASE + `fireCooldown = cooldown + rand(0..0.35)`。`EST_CHASE`：`hasLOS && dist ≤ attackRange*0.92` 时原地等冷却（`moving=false`→idle clip），冷却到就进 ATTACK；否则沿用原 BFS 距离场移动 / 软分离 / 卡住侧移，`moving = moved > 0.0004`。`EST_PAIN` 用 `stateTimer` 倒计时回 CHASE。死亡过渡改为 `actionTime ≥ def->durDeath`（Vinish 的 Death clip 3.0s）才置 `EST_DEAD`。
- **三种攻击**（`Enemy_AttackHit`）：`ENEMY_ATTACK_MELEE` 检查 `!dead && los && 水平距离≤attackRange+0.35 && 朝向点积≥0.15` → `Player_Damage(damage)` + 血花；`ENEMY_ATTACK_SLAM`：落点 `pos + fwd*slamRadius*0.35`，`水平距离≤slamRadius+0.25 && |Δy|<2.0 && los` → `Player_Damage`，并 `FX_SpawnDust` 两簇扬尘；`ENEMY_ATTACK_SPIT` → `SpawnBile`。`sounds.attack` 存在时在结算瞬间 `Assets_PlaySfxPitch(attackVol, attackPitch*rand(0.95..1.05))`。
- **酸液弹**（`EnemyProjectile s_projectiles[32]`，`enemy.c`）：`SpawnBile` 起点 = 敌人胸口前 0.8*radius，目标 = 玩家胸口 + `0.45 * 玩家速度 * (dist/projectileSpeed)` 提前量，yaw ±2° / pitch ±1.2° 散布；速度 `projectileSpeed`，寿命 6s，`radius 0.16`，`splashRadius`，伤害 = 敌人 `damage`。`UpdateEnemyProjectiles`（`Enemy_UpdateAll` 末尾，dt>0 才跑）：旧位置→新位置为线段，`World_RaycastFull` 求最近场景命中，`RayHitsPlayer`（半径 0.40，高 1.38/1.82）求玩家命中，取更近者 → `SplashBile`：离命中点水平距离 ≤ splashRadius+0.25 且 |Δy|≤2.4 的玩家受伤（<0.6m 全额，否则 65%），绿色尘雾；无命中就移动并每 0.035s 在尾部 `FX_SpawnDust` 一粒；`Enemy_DrawProjectiles` 用三层 `DrawSphereEx` 画暗绿外壳 / 亮绿 / 淡黄高光。`Enemy_ResetAll` 会清空投射物。
- **玩家打敌人**：`Enemy_Raycast` 不变（竖直圆柱 radius+0.06、高 height；命中 y > pos.y+0.8*height 记爆头），`ResolveFiring` 伤害 / 击杀 / 爆头倍率 / 顿帧不变。`Enemy_TakeDamage`：IDLE 被打→CHASE；hp≤0→DYING（`actionTime=0`，`kills++`，`score += def->score`，掉落、血雾、死亡音、boss 文案）；否则按 `head || dmg≥staggerThreshold || rand%100<staggerChance` 进 PAIN（`actionTime=0`，`stateTimer=head?staggerHead:staggerNormal`，`attackHitDone=true` 让被打断的攻击不结算，`fireCooldown=max(...,0.18)`）。
- **性能**：raylib 6.5 的 `UpdateModelAnimation` 是 CPU 蒙皮 + 每帧上传顶点。本机实测 walker（83k 面）：1 只 ≈1.15 ms、4 只 ≈2.08 ms、8 只 ≈4.09 ms、12 只 ≈5.73 ms（update 部分，640×400 离屏无 VSync）；autoshot 里 18 只全开 + 真实 `Render_Frame` 120 帧实测平均 **16.75 ms/帧**（带 `FLAG_VSYNC_HINT`，即稳定 60fps）。若以后堆到 30+ 只或低端机掉帧，可先做可见性 / 距离剔除或离线减面。

## 5. 内容层关键实现

- `Content_Load(manifest)` 读取 `resources/game.json` 的各路径；为武器 / 拾取物加载贴图（`LoadPointTexture`）；解析时把 id 解析为下标（weaponIndex、lootTable、thenPickup…）。`Json_Free` 后所有字符串都已拷贝进定长字段。v2.4 起敌人不再用 `sheet` 贴图：`LoadEnemyDefs` 读 `model` / `anims` / `attackType` 等，末尾 `Enemy3D_LoadAll()` 统一加载 3D 模型 / 动画。
- `WeaponDef`（`g_weaponDefs[MAX_WEAPONS]`）：`id/nameCN/nameEN`、弹道与换弹参数、`sound(SfxId)`、`viewProfile(0/1/2)`、`texIdle/texFire/texFireB/texUI`、`anchor/muzzle*/flashSize`、`muzzleTime/muzzlePower/shake/viewKick/fovKick/noiseRadius/fireVolume/impactVolume/comboTime`、`kick* / reloadDrop`、`gunOffset[]`、`reticle*`。`viewProfile` 是引擎的视图模型行为档案（pistol/shotgun/smg 的换弹姿态与泵动 / 连发帧）；数值与贴图仍逐把来自 JSON。
- `Player` 的 `owned/mag/reserve/weaponHistory[MAX_WEAPONS]`、`DevMode.unlockedWeapons[MAX_WEAPONS]`；`Player_ResetForLevel` 遍历 `g_rules.startLoadout[]`；数字键 / 滚轮 / `Player_RequestWeapon` 用 `g_weaponCount`。
- `PickupTypeDef`：`effect` 枚举 `PICKUP_EFFECT_HEALTH/ARMOR/AMMO/WEAPON/SIGIL`；`Player_CanPickup` 与 `Player_Pickup` 只按效果类型和 `weaponIndex` 工作；提示用 `Loc_Fmt(messageKey,...)`。`Pickup_SpawnWorld` 贴地 + 0.6m 四向避障；`Pickup_UpdateAll` 用原型 `radius`，并检查高度差 ≤1.6 m。
- `EnemyDef`（v2.4）：`g_enemyDefs[MAX_ENEMY_TYPES]`；`LoadEnemyDefs` 读数值 + 模型路径 / clip 名 / 攻击参数；`Enemy3D_LoadAll` 回填 `modelIndex / clip* / dur*`。`Enemy_Spawn` 填运行时 `Enemy`（`radius / height / scale / speed / hp / damage / attackRange / fireCooldown` 等）；原型字段 `boss / painSound / alertPitch / deathPitch / attackSfx / attackPitch / attackVol / stagger* / staggerThreshold / staggerChance / tint / deathMessageKey / deathMessageColor / lootTable` 全来自 JSON。死亡调用 `Pickup_DropLoot(e->pos, type)` → `Level_DropLootTable(def->lootTable, pos)`。旧的 `Enemy_GetTexture` / `Enemy_GetFrame` / `tex` / `muzzleColor` / 点射字段已删除。
- `PropTypeDef`：`g_propTypes[]`，关卡加载时把 `materialName` 解析为当前关卡的材质下标；`LoadProps` 从原型复制 `size`（可被关卡覆盖）、`solid/round`、`tint`、`hp`、`damageClass`、`lootTable` 到 `PropDef`；`InstantiateProps` 复制进 `g_props[]`。
- `LootTable/LootEntry`：`Level_DropLootTable` 先按 `weight` 和抽一项，再遍历 `always`（weight≤0）与选中项；`conditional` 条目按 `g_player.owned[ifOwnedWeapon]` 选 `then/else`；`offset` 加到掉落点。道具破坏 `Level_OnPropDestroyed` 与敌人掉落 `Pickup_DropLoot` 共用它。
- `ContentRules g_rules` + `ObjectiveRule s_objectives[]`：`Content_ObjectiveText()` 依 `doorOpen → doorClosed → relicsAtLeast → dev flags → text` 判定；`game.h` 的 `Game_ObjectiveText` 直接返回它。`gateRequiresRelics` 用于 `UpdateInteraction` 与交互消息；`allRelicsMessageKey` 是集齐遗物的播报文案。v2.3 起 `g_rules` 还带 `walkSpeed / sprintSpeed / crouchSpeed / jumpVelocity / gravity / groundAccel / airAccel`（来自 `rules.json → movement{}`，见 §4.8）。
- locale：`Loc_Get(key)` 线性查 `s_locKeys/Vals`；`Loc_Fmt(key, "name", val, …, NULL)` 复制到 8 个轮转 1024 字节缓冲并替换 `{token}`；`Loc_Get` 缺失时返回 key 本身便于发现漏配。

### 5.1 3D 模型资产导入接口（assets3d，v2.1 新增）

- 资源：`resources/defs/models.json` 的 `models{ id: { file, scale?, pivot?, preload? } }`；`game.json → "models"` 指向它。当前 `models` 为空（未导入任何道具模型）。**注意**：v2.4 的敌人 3D 模型不走这个注册表——它们由 `EnemyDef.model` 直接指定，`enemy3d.c` 自己 `LoadModel` / `LoadModelAnimations` 并支持骨骼动画（`assets3d.c` 只处理静态道具外观）。
- 加载：`Content_Load` 末尾（GL 上下文已就绪）调用 `Assets3D_LoadManifest(modelsPath)`；解析每条、做格式与路径校验，失败条目保留 `error` 并 WARNING，不拖垮游戏；`preload:true` 的会立即 `LoadModel`，其余第一次 `Assets3D_Load/DrawById` 时懒加载。`Content_Unload` → `Assets3D_Unload()` 释放全部已加载 Model。
- 路径：`assets3d.c` include `resource_dir.h`；若 cwd 不是 resources（没有 game.json & defs/）则兜底 `SearchAndSetResourceDir("resources")`；`s_root` 记录绝对路径。`NormalizeAssetPath` 拒绝空路径 / 控制字符 / 冒号 / 绝对路径 / 盘符 / `.`/`..`/空段 / 缺扩展名 / 不支持格式（白名单 glb,gltf,obj,iqm,m3d,vox）；`Assets3D_ValidatePath` 还要求 `s_root/file` 存在。
- 加载成功：`Model m=LoadModel(file)`；要求 `m.meshCount>0 && m.meshes`；`GetModelBoundingBox(m)` 后按 `importScale` & `pivot` 存储 `bounds`（`bounds = (bb - pivot)*scale`）；日志 `Assets3D: loaded '<id>' meshes=… materials=… triangles=… bounds=…`。
- 绘制：`Assets3D_DrawById(index, position, yawDeg, scale, tint)`：`s=importScale*scale`；摆放位置补偿 `position + R_y(yaw) * (-pivot*s)`；`DrawModelEx(model,pos,{0,1,0},yawDeg,{s,s,s},tint)`。导入模型目前使用 raylib 自带材质 / shader，**不接入本项目 world/prop 动态光照**（见 CONTENT_GUIDE §7.5）。
- 道具接入：`PropTypeDef { modelId, modelIndex, modelYawDeg, modelScale }`；`props.json` 原型写 `"model":"<id>"`。`World_DrawProps` 若 `p->type` 的原型 `modelIndex>=0` 则先尝试 `Assets3D_DrawById(...)`，成功就跳过内置方块 / 圆柱；失败（或找不到 id）记录警告并自动回退内置外观。碰撞 / 支撑 / 射线仍由道具原型的 shape/solid/size 负责。`Prop.type` 字段即原型下标（v2.1 加入）。
- 自检：`autoshot` 的 `ASSET3D TEST`，检查注册表为空、`Assets3D_ResourceRoot()` 非空、坏扩展 / `..` / 盘符绝对路径 / 缺失文件 / 未知 id 全被拒。
- 注意：raylib 6.5 `LoadModel` 支持 OBJ / IQM / glTF+GLB / VOX / M3D，不支持 FBX / DAE / STL；GLTF 外部 `.bin`/贴图要一起放在 resources 下；建议 GLB。`importScale` 不能 ≤0（回落到 1）。

## 6. 构建 / 运行 / 回归

```powershell
mingw32-make config=release_x64 FPS        # Release 游戏 → bin/Release/FPS.exe
powershell -File tools/run_autoshot.ps1    # 编译 bin/Release/FPS_autoshot.exe 并运行 → screenshots/shot_*.png, screenshots/autoshot_v2.log
python tools/update_glyphs.py              # 修改文案后刷新 resources/fonts/ui_glyphs.txt
python tools/import_castle_v1.py           # 仅迁移溯源：从 tools/legacy/* 重建初版 obsidian_keep.json（会覆盖手改的关卡！）
```

`tools/run_autoshot.ps1` 直接调用 `gcc -O2 -std=c17 -DAUTOSHOT -DPLATFORM_DESKTOP -DGRAPHICS_API_OPENGL_33 -D_WIN32 -Isrc -Ibuild/external/raylib-master/src src/*.c bin/Release/raylib.lib -lwinmm -lgdi32 -lopengl32 -o bin/Release/FPS_autoshot.exe`。它依赖已构建好的 `bin/Release/raylib.lib`。

自动截图节点（20 张）：01 标题 / 02 出生 / 03 大厅战斗（矮台；v2.4 起是 3D 僵尸群）/ 04 大厅侧视 / 05 霰弹枪火光 / 06 军械库 / 07 礼拜堂 / 08 圣所石阶（玩家站在阶底，HUD 显示「圣所石阶」）/ 09 圣所高台（`ShotPlace` 自动落到 2.80 m，3.4 m 的 BOSS 腐潮暴君 + 尸群在台上；v2.4 把机位后撤到 z=16.5 让构图可读）/ 10 暂停 / 11 帮助 / 12 阵亡 / 13 胜利（击杀数 = `g_game.totalEnemies` = 18）/ 14 木门交互提示 / 15 木门半开（推进 32 帧门动画）/ 16 大厅火盆近景 / 17 圣所传送门 42° 偏心视角 / 18 大厅西北角油桶近景 / **19 古堡大厅僵尸群（真实 AI 跑 36 帧后的 horde 镜头）** / **20 喷吐尸酸液弹飞行中（摆拍：bloated 在 z=34、玩家在 z=42，跑到第 53 帧时弹药在途中）**。`shot_08` 前调用 `World_OpenDoor(World_FindDoor("gate"))` 并推进 150 帧升闸。`ShotPlace(cx, cz, yawDeg, pitchDeg)` 的相机前向是 `(sin(yaw), 0, -cos(yaw))`（yaw=0 朝北 / -Z，yaw 为正向右 / +X 转）。
交互回归：front_door / armory_door / chapel_door / gate 的提示 kind 与 `World_DoorIsOpen` / `World_DoorIsClosed`；`World_MoveActor` 穿门测试；gate 用 `sigils=0`（kind 2 锁定、保持关闭）→ `sigils=3`（kind 3 可开）验证。
`HEIGHT TEST`：探针从 `(42.9, 0, 25.6)` 向北走 62×0.1 m → 期望 `(42.90, 2.04, 19.40)`（坡面中段，`onRamp=1, rampFree=1`），平台 `World_GroundY(42.9, 14.08, 20)=2.80`，BOSS 在 2.8 m。
v2.1 追加回归（全部通过）：
- `STEP TEST dais`：`World_TryStepMove`（玩家参数）从 `(44,0,47)` 向北 80×0.1 m 到矮台上（y=0.235），再向南 80 步回地面（y=0）；`upOk=1 downOk=1 endZ=47.00`。
- `STEP TEST stairs full`：同法从门槛 `(42.9,0,25.6)` 向北 120 步到平台（`topY=2.800, topZ=13.60, peakY=2.800`），再向南 140 步回大厅（`backY=0.000, backZ=27.60`）；`upOk=1 downOk=1`。
- `PROP TEST`：`benchFound=1 benchTop=0.86`（`StandY` 命中实心工作台顶面）；`brazierBlocks=1 brazierRay=1 brazierNotSteppable=1`（实心火盆挡人 / 挡子弹、不能一步迈上）。
- `LEDGE TEST`：从 0.86m 工作台顶用 `World_TryStepMove` 走 24×0.1 m 离开（`movedAll=1`、`keptY=0.86`、`floorBelow=0.00`、`wouldFall=1`）。
- `ASSET3D TEST`：`registered=0 rootOk=1 extRejected=1 traversalRejected=1 absoluteRejected=1 missingRejected=1 unknownRejected=1 formats=glb, gltf, obj, iqm, m3d, vox`。另用临时 `_selftest.obj`（12 三角形立方体）设 `preload:true` 实测加载成功（`meshes=1 materials=1 triangles=12 bounds=(-0.50..0.50, 0.00..1.00, -0.50..0.50)`），随后删除该模型并恢复空注册表。
v2.2 追加回归（全部通过）：
- `GROUND TEST`：`props=45 round=21 hovered=0 worstGap=0.0000`。遍历全部道具，用 `World_PropVisualYRange`（与 `World_DrawProps` 同一套网格包围盒 + 平移量）核对实际绘制底面 == `p->pos.y`、顶面 == `pos.y + size.y`；`round=21` 即 5 个油桶 + 8 个火盆底座 + 8 个火盆碗。修复前 `worstGap=0.627`（最高火盆底座 1.254 m 的半个身高）。
- `PORTAL TEST`：`fixed=1 yawA=0.000 yawB=0.000 yawDeg=0.0 bannerStillBillboard=1 pos=(44.00,2.83,2.21) wallZ=2.20`。从两个相隔很远的相机位置调用绘制用的 `Render_LandmarkYawRad`：传送门朝向必须相同且等于 `yawDeg`，旗帜（billboard）必须随相机改变。
v2.3 追加回归（全部通过）：
- `FEEL TEST`：`walk=4.80 sprint=7.60 crouch=2.80 jump=6.20 | damage pistol/smg/shotgun=32.0/18.0/16.0x8 | shotShake pistol=0.40 smg=0.44(steady 0.89) shotgun=1.35 | kickDeg=1.16/1.28/3.95 | order=1 aimPure=1 tuned=1`。真实调用 `Player_TestFire` 三把武器各一枪；`kickDeg` 是 12 个时间采样点里 `Player_GetCamera` 相对 `Player_GetAimCamera` 的最大偏转角（度），证明三把武器的画面都在抖、顺序为霰弹 > 冲锋枪 > 手枪；`aimPure=1` 证明瞄准相机在 `fireShake` 清零前后完全一致。`tuned=1` 汇总速度 / 伤害 / 抖动顺序 / 画面偏转 / 弹道纯净五项断言。
v2.4 追加回归（全部通过）：
- `ZOMBIE TEST`：`types=6 spawns=18 models=5 melee=3 slam=2 spit=1 boss=1 clipsOk=1 blocked=0 badY=0 ok=1`。6 个原型全部绑定到模型、5 条 clip（idle/move/attack/hit/death）都解析到正时长；18 个出生点逐个用 `World_BlockedAt3D`（脚底半径 0.8r）和 `World_GroundY` 检查不卡墙、不悬空。`melee=3` 是 walker/rotten/runner，`slam=2` 是 brute/abomination，`spit=1` 是 bloated。
- `ZOMBIE MELEE TEST`：`hit=1 t=0.65 dmg=11 whiff=1 ok=1`（walker 在 1.6m 前起手，0.65s 命中 11 伤害；前摇 0.2s 时玩家移到 9.5m 外则挥空）。`ZOMBIE SLAM TEST`：`hit=1 t=0.75 dmg=24 dodge=1 ok=1`（brute 2.4m 前起手，0.75s 时 24 伤害；0.2s 时侧移 6m 可躲开）。`ZOMBIE SPIT TEST`：`proj=1 max=1 spawnT=0.65 hit=1 hitT=1.22 dmg=12.0 ok=1`（bloated 8m 外于 0.65s 生成酸液弹，飞行 0.57s 后命中 12 伤害）。以上均用真实 `Enemy_Spawn → Enemy_UpdateAll` 循环，在 (44,40) 矮台上以 1/60s 步进。
- `ZOMBIE STATE TEST`：`pain=1 recover=1 dying=1 killCounted=1 deadHold=1 ok=1`（25 伤害触发 walker 硬直并回到 CHASE；击杀后立即 DYING + kills+1，Death clip 播完（3.0s）后转 DEAD 定格）。`ZOMBIE SHOOT TEST`：`hpBefore=70 hpAfter=38 damageApplied=32 hit=1`（真实 `Player_TestFire` 手枪命中 5m 外僵尸胸部扣 32）。另测过 18 只全开、真实 `Render_Frame` 120 帧的平均帧耗 16.75 ms（带 VSync）。
- 截图相关：`shot_09` 机位后撤；`shot_19` / `shot_20` 是 v2.4 新增 3D 僵尸展示图；旧 `shot_03/04/06/07/09` 现在都出现 3D 僵尸（详见 docs/screenshots）。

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
11. `Font` 码点预算：`BuildGlyphList` 上限 1024（含 ASCII）。`tools/update_glyphs.py` 只扫描 C 字符串字面量与 JSON 值，当前 287 个非 ASCII 字形 + ASCII；**不要把 `comment` 字段 / 注释里的汉字也加进去**，旧做法在 v2 一度膨胀到 1053 导致 1021/1024 缺字警告。v2.4 改 `msg.boss_down` 文案后已重跑 `update_glyphs.py`（281→287 个非 ASCII）。
12. 本地测试截图里若出现旧 `shot_03_courtyard.png` 等名字，是历史残留（`screenshots/` 被 gitignore）；`tools/run_autoshot.ps1` 只覆盖当前 20 个文件名，必要时手动清理。
13. **脚底支撑必须用脚底圆（`World_StandY`），不要退回脚底点 `World_GroundY`**：点查询会导致“上台被侧面挡、下台被旧平台侧面挡、静止时被旁边平台弹起”等 v2.0 的老问题。`StandY` 的 radius 传 `碰撞半径+0.02`（支撑先于碰撞脱开）。`World_GroundY` 只用于找地面（出生 / 掉落 / 阴影）。
14. `World_StandY` 会把**所有 collide 盒体顶面**当支撑（含天花板顶面），所以测试或逻辑里如果想查“所在楼层的支撑”，`maxY` 要传脚底 + 步高（或跳跃高度），不能随手传 5.0 这样的大值（会选到 4.95 的天花板顶面——`PROP TEST` 起初就踩了这个坑，改成 1.2 后得到正确 benchTop=0.86）。
15. 道具 `tint` 规范是 0..1；`LoadPropTypes` / `LoadProps` 已夹取。想提亮材质请用 `materials{}.tint`（float 可 >1）或 `emissive`，不要给 `props.json` 的 tint 写 >1：v2.1 曾因 `unsigned char` 转换未夹取而把火盆渲染成亮蓝紫色。
16. `Prop.type` 是 v2.1 才补上的运行时字段（原型下标）；新代码判断道具原型请使用它（或 `g_propTypes[p->type]`），不要按 material / size 猜种类。
17. `assets3d` 的路径都是相对 resources 根；`LoadModel` 需要 GL 上下文，`Assets3D_LoadManifest` 只能在 `InitWindow` 之后（当前在 `Content_Load` 内，已满足）。`Assets3D_Unload` 必须在 `CloseWindow` 前调用（`Content_Unload` 链已做）。
18. **`GenMeshCylinder` 的底面在 y=0，不是居中**（`GenMeshCube` 才居中）。不要给所有道具统一按 `pos.y + size.y*0.5` 平移：v2.1 的油桶 / 火盆因此整体悬空半个身高（`0.5*size.y`），火苗贴图的暗红底部从下方露出像“红条”。道具绘制一律走 `EnsurePropMeshes` + `PropMeshYOffset`（按 `GetMeshBoundingBox` 的 `min.y` 求平移），不要手写 pivot 常量。
19. 传送门是墙上的拱门，不是 billboard：不要用 `DrawBillboardCut`。应使用 `DrawSpriteQuad` + `Render_LandmarkYawRad`（portal 返回 `landmarks[].yawDeg`，banner 返回面向相机的 yaw）。`landmarks[]` 的 `yawDeg` 语义：法线 = `(sin(yaw), 0, cos(yaw))`，0 = +Z、90 = +X、180 = -Z、-90 = -X；只有正面可见。锚点贴墙外 0.01 m（圣所北墙 z=2.20 → 2.21），`trigger` 不动。
20. 在 `autoshot.c` 里用 `ShotPlace` 排新镜头前先算朝向：相机前向 = `(sin(yaw), 0, -cos(yaw))`（`Player_GetCamera` 的 target 也是 `pos + (sin(yaw), sin(pitch), -cos(yaw))*`）。v2.2 排 `shot_17` / `shot_18` 时曾把 yaw 符号写反，结果镜头对着墙角和一只巨近的火盆。
21. **开火抖动不能加进瞄准相机**：`FireWeapon` 用相机位置 / 朝向算枪口与弹道。v2.3 把相机拆成 `Player_GetCamera()`（展示，含 `fireShake`）与 `Player_GetAimCamera()`（瞄准，不含）；如果以后有人把 `FireWeapon` 改回 `Player_GetCamera()`，冲锋枪连发会被画面抖动随机带偏弹道，`FEEL TEST` 的 `aimPure` 会变 0。`fx.c` 的粒子朝向仍用 `Player_GetCamera()`。
22. 开火抖动的观看强度不只看 `weapons.json → shake` 单发值：它是累加型状态（`fireShake += shake`，`exp(-8dt)` 衰减），冲锋枪 0.085 s 连发会叠到稳态 `a/(1-exp(-8*fireDelay)) ≈ 0.89`。调参时别把冲锋枪的 `shake` 直接跟霰弹单发值比大小；`FEEL TEST` 同时检查了单发值和稳态值（`steady`）。另外 `raylib TraceLog` 单行上限约 255 字符，自动测试日志必须写紧凑，否则 `tuned=1` 会被截掉。
23. **raylib 6.5 的动画 API 不是旧版 `frameCount / fps`**：`ModelAnimation { name[32], boneCount, keyframeCount, keyframePoses }`；glTF 动画按 `GLTF_FRAMERATE=60` 重采样成固定帧表，所以 `frame = 秒 × 60`，clip 时长 = `(keyframeCount-1)/60`。`UpdateModelAnimation(model, anim, frame)` 的 `model` 是**按值**传入，但 `mesh.vertices` / `boneMatrices` 是指针 —— 顶点缓冲的改动会写回共享的 `Model`。因此同一原型画多个敌人时，必须**每个敌人画之前立刻** `UpdateModelAnimation` 它自己的 clip / 时间；不能先全部更新最后一个，或依赖上一帧的蒙皮结果。
24. **敌人模型 GLB 的内嵌贴图是 JPEG，而本仓库的 raylib 默认 `SUPPORT_FILEFORMAT_JPG 0`** → 直接 `LoadModel` 会打印 `WARNING: IMAGE: Data format not supported / Failed to load image data` 并显示无贴图（颜色来自模型默认值）。本仓库已把 5 个 GLB 用 `enemy_assets_review/tools/glb_jpeg_to_png.py` 重编码为内嵌 PNG（几何 / 骨骼 / 动画逐字节保持）。以后从 vinish.dev 新增模型也要转 PNG，或重编 raylib 开 JPG。
25. **3D 模型朝向**：vinish 僵尸原始朝 +Z；`Enemy.facingYaw` 约定 0 = -Z、正值朝 +X。旋转角 = `180° - facingYaw*RAD2DEG`（`DrawModelEx` 绕 Y）。模型高约 1.7–2.1 m、脚底 y=0、单位米；`abomination` 用 `scale=1.65`（视觉）并单独写 `radius=0.90 / height=3.42`（碰撞，不被 scale 自动乘）。`Enemy_Raycast` 用 `radius+0.06` 的圆柱 + 80% 身高判爆头；不要把模型的 arm-span（Idle 时包围盒 x 宽 1.8–2.4 m）误当碰撞半径。
26. **生成器里的敌人列表现在是手写的 `ZOMBIE_SPAWNS`**（`tools/import_castle_v1.py` 约 509 行起）；旧 `Enemy_Spawn(ENEMY_GUARD…)` 正则已弃用。新增 / 移动出生点请同时改生成器与 JSON（或按上面第 10 条只改 JSON，但别再随便跑生成器）。改完跑 `ZOMBIE TEST` 的 `blocked / badY`（曾发现 chapel 的 bloated 放在 (84.04,42.9) 已在墙外：礼拜堂地板 x 只到 83.6；改到 (81.51,43.01) 后通过）。出生点校验用的是 `World_BlockedAt3D(pos, radius*0.8, y+0.15..y+height*0.55)` 与 `World_GroundY`。
27. **`Enemy_UpdateAll` 的 `dt` 顺序**：进入 ATTACK / PAIN 的当帧 `actionTime` 从 0 起，下一帧才开始累加；`Enemy_AttackHit` 在 `actionTime ≥ hitTime` 的当帧只结算一次（`attackHitDone`），之后在 `actionTime ≥ durAttack/attackAnimSpeed` 回 CHASE。受击 / 死亡时必须重置 `actionTime`（并在受击时置 `attackHitDone=true`），否则会立刻结算一次幽灵攻击或播放上一状态的动画尾帧。`EST_DYING` 的持续时长用 `def->durDeath`（3.0s），不再是旧版的 0.62s；`EST_DEAD` 的 `actionTime` 被夹在 `durDeath`，所以 Death 末帧定格。
28. **酸液弹的提前量 / 碰撞**：`SpawnBile` 的预测目标是 `player.pos + 玩家速度 × (dist/speed) × 0.45`；玩家不动时直击 8m 目标约 `hitTime + 0.57s` 到达。`RayHitsPlayer` 用半径 0.40 的竖直圆柱（蹲 1.38 / 站 1.82）；`UpdateEnemyProjectiles` 用「旧位置→新位置」线段分别对世界（`World_RaycastFull`）与玩家求交，取更近者，因此 12.5m/s 的弹丸不会穿墙 / 穿过玩家。`World_RaycastFull` 返回的 `WorldHit.hit` 才是有效标志（它把命中距离写在返回值里）。`Enemy_ResetAll` 必须同时 `memset` 投射物，否则重开关卡时残留弹丸会立刻打到新开局的玩家。

## 8. 已知限制 / 可继续做的方向

- **几何类型**：世界静态几何仍只有 AABB 盒体与四方向参数化楼梯；没有任意多边形、曲面、自由斜面；多楼层重叠可以画但寻路（单层 40×36 格），敌人 BFS 不区分楼层高度，只适用于当前“楼梯相连”的布局。**导入的 3D 模型**已可通过 `assets3d` 作为道具外观使用（碰撞 / 支撑用道具原型近似），但尚未接入世界动态光照与网格级碰撞（详见 CONTENT_GUIDE §7.5）。
- **光照**：无阴影贴图 / 无全局光照；窗口光没有真实体积光柱；冷色主光是无方向衰减的“天窗 / 月光”效果。下一步可在 rlgl 层加 shadow-map FBO + depth 纹理（`rlLoadFramebuffer / rlLoadTextureDepth / rlFramebufferAttach` 可用），或做 SSAO。
- **拾取物 / 道具**：效果类型为 5 种固定枚举；新增效果（例如钥匙、爆炸桶、临时增益）需要扩展 `PickupEffect` 与 `Player_Pickup` 的通用分支，再在 JSON 中引用。
- **敌人动画**：v2.4 起是 3D 蒙皮模型 + 共享的 5 个 GLB；所有原型复用同一套「按状态选 clip」的规则（没有上下半身分层、没有动画混合 / root motion；变换由 AI 移动 `pos` 驱动，clip 是原地动画）。模型只接受默认 unlit 材质 + `tint`，**不接收世界动态火光的逐像素照明，也不做雾化**；在暗处比墙面亮属于已知观感差异。攻击前摇期间只转身不位移（除 `lungeSpeed`），所以速度快的玩家可以绕背让近战挥空；暴徒 / 暴君的砸地是按落点半径判定的 2D AOE（`|Δy|<2.0`），跳起也不能躲。`Scream` clip 暂未用于任何状态（保留给后续「惊醒 / 狂暴」机制）。所有敌人都是「近战挥击 / 砸地 / 酸液弹」三种通用攻击参数化，没有真正的飞行 / 召唤 / 远程物理箭矢。
- **武器视图模型**：`viewProfile` 是三种内置档案；新武器可换数值 / 贴图 / 锚点 / 枪口 / 准星，但全新动作（如充能、双持）需要新的档案分支。
- **UI 布局**：坐标 / 配色仍是 `render.c` / `game.c` 的引擎绘制代码，文案已经全部在 locale；若要做完全可换皮 UI，应把布局 / 配色也做成主题 JSON。
- `README` 的截图展示图来自当前 autoshot 输出副本；改动画面后重新挑选覆盖 `docs/screenshots/`。
- **场景装饰仍是混合方案**：旗帜 / 壁挂火把托架 / 火焰 / 拾取物是 billboard 精灵（始终面向相机）；传送门是固定朝向面片；**v2.4 起敌人是 3D 蒙皮模型**（不再是 billboard）。道具外观仍是内置方块 / 圆柱（或 `assets3d` 导入模型），没有任意形状的静态道具网格。
- **手感没有难度档位**：v2.3 的速度 / 伤害 / 开火抖动都是单一数值（`rules.json → movement{}` 与 `weapons.json → shake / damage`），没有“简单 / 普通 / 困难”预设，也没有可调灵敏度设置；想换手感直接改这两个 JSON。开火抖动是程序化正弦叠加而非贴图 / 相机动画曲线，没有做可访问性开关（如“减少镜头晃动”）。

/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 关卡布置（src/level.c）
 * =============================================================================
 *
 *  本文件是整张关卡"摆在哪里、摆什么"的唯一数据源，配合 resources/maps/castle.map：
 *    · BuildLevelGeometry()   光源（火把 / 火盆 / 额外补光）与固定道具（柱 / 台 / 祭坛 /
 *                             木箱 / 油桶 / 长椅 / 工作台）的摆放，所有坐标以「格」为单位；
 *    · SpawnAllEntities()     拾取物（圣印 / 武器 / 弹药 / 补给）与 14 名敌人的出生点；
 *    · Level_OnPropDestroyed() 可破坏道具的掉落表（木箱 / 油桶 / 长椅）。
 *
 *  坐标系：
 *    这里所有 Add 系列 / Pickup_Spawn / Enemy_Spawn 的 cx、cz 都是"格坐标"（1 格 = 2.2m），
 *    而 AllocProp 的 y 已经是以米为单位的"底部高度"：落地物体 y = 0，
 *    叠在别的物体上时 y = 下方物体高度（如木箱叠放 0 与 1.05）。
 *    物件的 pos.xz = (cx*CELL, cz*CELL) 位于该格坐标点上（例如 16.5 表示格 (16,16) 的中心），
 *    因此所有布置都天然贴地、贴墙、不悬空。AddTorchOnWall 则把壁灯放在指定格
 *    某面墙前 0.07 格（避免精灵插进墙里）。
 *
 *  地图布局（40×36，北 = y 小）：
 *    黑曜圣所(北, y1..7) ─ 石阶(19..20, y8..10) ─ 铁闸 X(19..20,y11) ─ 圆厅古堡大厅(x13..26,y12..23)
 *       ├─ 西走廊(y17..18) ─ 木门 D(10,17..18) ─ 军械库(x3..9,y14..22)   [冲锋枪、圣印]
 *       ├─ 东走廊(y17..18) ─ 木门 D(30,17..18) ─ 沉钟礼拜堂(x31..37,y13..23) [霰弹枪、圣印]
 *       ├─ 大厅西南高台 (15.5,22.5)                                       [圣印]
 *       └─ 南木门 D(19..20,24) ─ 前庭走廊(x19..20,y25..28) ─ 出生房黑曜前庭(x16..23,y29..34)
 *
 *  敌人构成：大厅 4 守卫 + 1 精锐；军械库 2 守卫；礼拜堂 2 精锐 + 2 守卫；
 *            圣所 1 审判官(BOSS) + 2 精锐；共 14 名（g_game.totalEnemies）。
 *  圣印位置：礼拜堂祭坛台上 (34.5,13.9,y=1.15)、军械库西北台 (4.5,21.5,y=0.9)、
 *            大厅西南高台 (15.5,22.5,y=0.9)。
 *  武器位置：冲锋枪 + SMG 弹在军械库 (4.5,19.5) / (3.5,20.5)；霰弹枪在礼拜堂 (34.5,15.5)。
 *
 *  调用关系：
 *    Game_Init → Level_ReloadLayoutAndSpawn
 *    Game_StartNew → Level_ReloadLayoutAndSpawn（重开一局：整关重新载入并重置统计）
 *    World_DamageProp → Level_OnPropDestroyed（打碎道具时掉落）
 *    FX_Update / Render_Frame / Enemy_UpdateAll 读取 g_torches[] / g_extraLights[] /
 *    g_props[] 做光照、粒子、碰撞与绘制。
 *  维护提示：改动摆设时只需改 BuildLevelGeometry / SpawnAllEntities；若移动了门或房间，
 *  记得同步 world.c 的 World_ZoneName() 与 game.c 的 Game_ObjectiveText()。
 * =============================================================================
 */
#include "game.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

Torch g_torches[MAX_TORCHES];
int g_torchCount = 0;
StaticLight g_extraLights[MAX_EXTRA_LIGHTS];
int g_extraLightCount = 0;
Prop g_props[MAX_PROPS];
int g_propCount = 0;

/* Loot table ids stored in Prop.loot (see Level_OnPropDestroyed). */
enum { LOOT_NONE = 0, LOOT_CRATE = 1, LOOT_BENCH = 2, LOOT_BARREL = 3 };

/* Wall side of a floor cell that touches a wall (used to hang sconces). */
enum { SIDE_N = 0, SIDE_S, SIDE_W, SIDE_E };

/* 格子坐标 → 世界坐标（简单换算，三函数供 level 内部与外部取整/定位复用） */
float Level_CellX(float cx) { return cx * CELL; }
float Level_CellZ(float cz) { return cz * CELL; }
Vector3 Level_CellPos(float cx, float cz) { return (Vector3){ cx * CELL, 0.0f, cz * CELL }; }

/*
 * AddTorch —— 登记一个光源 + 对应的火把/火盆精灵（写入 g_torches[]）。
 * 参数：cx,cz 格坐标；y 火把底端高度（米）；scale 大小；brazier 落地火盆；
 *       intensity / radius / col 供 World_LightAt 烘焙用的光照参数。
 * 光照中心位置 light.pos 比精灵底端略高（壁灯 +0.95*scale，火盆 +1.15*scale）。
 * 调用者：AddWallTorch / AddBrazier（火盆时）。
 */
static void AddTorch(float cx, float cz, float y, float scale, bool brazier, float intensity, float radius, Color col)
{
    if (g_torchCount >= MAX_TORCHES) return;
    Torch *t = &g_torches[g_torchCount++];
    memset(t, 0, sizeof(*t));
    t->pos = (Vector3){ cx * CELL, y, cz * CELL };
    t->scale = scale;
    t->brazier = brazier;
    t->seed = (float)(g_torchCount * 1.73f);
    t->light.color = col;
    t->light.intensity = intensity;
    t->light.radius = radius;
    t->light.pos = (Vector3){ t->pos.x, brazier ? y + 1.15f * scale : y + 0.95f * scale, t->pos.z };
}

/* AddWallTorch —— AddTorch 的壁灯包装（brazier = false）。由 AddTorchOnWall 调用 */
static void AddWallTorch(float cx, float cz, float y, float scale, float intensity, float radius, Color col)
{
    AddTorch(cx, cz, y, scale, false, intensity, radius, col);
}

/* Hang a sconce on the wall touching floor cell (fcx, fcz) on the given side.
 * The sprite sits a few centimetres in front of the wall face so it never
 * clips into the masonry. */
/*
 * AddTorchOnWall —— 把壁挂火把挂在地板格 (fcx,fcz) 的指定墙侧（SIDE_N/S/W/E）。
 * 计算：格中心 = (fcx+0.5, fcz+0.5)，再向该侧偏移到距墙 0.07 格处：
 *       北墙 cz = fcz+0.07，南墙 cz = fcz+0.93，西墙 cx = fcx+0.07，东墙 cx = fcx+0.93。
 * 这样精灵贴墙但不穿模。调用者：BuildLevelGeometry 中所有壁灯。
 */
static void AddTorchOnWall(int fcx, int fcz, int side, float y, float scale, float intensity, float radius, Color col)
{
    float cx = fcx + 0.5f, cz = fcz + 0.5f;
    if (side == SIDE_N) cz = fcz + 0.07f;
    else if (side == SIDE_S) cz = fcz + 0.93f;
    else if (side == SIDE_W) cx = fcx + 0.07f;
    else cx = fcx + 0.93f;
    AddWallTorch(cx, cz, y, scale, intensity, radius, col);
}

/*
 * AllocProp —— 在 g_props[] 分配一个道具并填默认值（solid=true，hp/maxHp=-1 不可破坏）。
 * 参数：cx,cz 格坐标（内部乘 CELL）；y 底部高度（米）；sx,sy,sz 实际尺寸（米）；
 *       tex 贴图编号（WorldTexId）；round 是否圆柱（油桶）；tint 基色。
 * 返回：Prop 指针（池满返回 NULL）。
 * 调用者：AddProp / AddCrate / AddBarrel / AddBench / AddBrazierBase。
 */
static Prop *AllocProp(float cx, float cz, float y, float sx, float sy, float sz, int tex, bool round, Color tint)
{
    if (g_propCount >= MAX_PROPS) return NULL;
    Prop *p = &g_props[g_propCount++];
    memset(p, 0, sizeof(*p));
    p->pos = (Vector3){ cx * CELL, y, cz * CELL };   /* cx/cz in cell units, y = bottom height in metres */
    p->size = (Vector3){ sx, sy, sz };
    p->tex = tex;
    p->solid = true;
    p->round = round;
    p->tint = tint;
    p->hp = -1.0f;          /* indestructible by default */
    p->maxHp = -1.0f;
    p->mat = PROP_MAT_STONE;
    p->loot = LOOT_NONE;
    return p;
}

/*
 * AddBrazierBase —— 火盆的石质底座（不可碰撞的装饰圆柱，solid = false）：用桶形网格
 * 和石阶贴图缩放而成；真正的火焰由 AddBrazier 里的 Torch（brazier=true）绘制。
 */
static void AddBrazierBase(float cx, float cz, float scale)
{
    /* Non-solid carved stone bowl that carries the brazier flame. */
    Prop *p = AllocProp(cx, cz, 0.0f, 0.84f * scale, 0.96f * scale, 0.84f * scale,
                        TEX_FLOOR_STEP, true, (Color){ 178, 172, 168, 255 });
    if (p) p->solid = false;
}

/* AddBrazier —— 落地火盆：登记一个 brazier=true 的 Torch（底端 y = 0.05m）+ 石质底座 */
static void AddBrazier(float cx, float cz, float scale, float intensity, float radius, Color col)
{
    AddTorch(cx, cz, 0.05f, scale, true, intensity, radius, col);
    AddBrazierBase(cx, cz, scale);
}

/*
 * AddExtraLight —— 添加一个没有实体精灵的额外静态光源（g_extraLights[]）。
 * 用途：礼拜堂彩窗透入的冷色月光、圣所传送门的蓝光、门后区域的补光。
 * 参数：cx,cz 格坐标；y 高度（米）；col / radius / intensity 同 StaticLight。
 */
static void AddExtraLight(float cx, float cz, float y, Color col, float radius, float intensity)
{
    if (g_extraLightCount >= MAX_EXTRA_LIGHTS) return;
    StaticLight *l = &g_extraLights[g_extraLightCount++];
    l->pos = (Vector3){ cx * CELL, y, cz * CELL };
    l->color = col; l->radius = radius; l->intensity = intensity;
}

/* AddProp —— AllocProp 的简写（不可破坏的固定布景：台子、工作台、祭坛等） */
static void AddProp(float cx, float cz, float y, float sx, float sy, float sz, int tex, bool round, Color tint)
{
    AllocProp(cx, cz, y, sx, sy, sz, tex, round, tint);
}

/* AddPillar —— 方柱：高 WALL_HEIGHT(4.4m) 的实心方块，阻挡移动与子弹 */
static void AddPillar(float cx, float cz, float size, int tex, Color tint)
{
    AddProp(cx, cz, 0.0f, size, WALL_HEIGHT, size, tex, false, tint);
}

/* Breakable wooden crate: drops supplies when shot apart. */
/*
 * AddCrate —— 可破坏木箱：40 HP，材质木（PROP_MAT_WOOD），掉落表 LOOT_CRATE。
 * 参数 y 为底面高度：叠放时第二只木箱 y = 第一只的 size（如 1.05 / 1.1 / 0.88）。
 * 底层被打碎时 World_DamageProp 会把叠在上面的木箱落到地面。
 */
static void AddCrate(float cx, float cz, float y, float size)
{
    Prop *p = AllocProp(cx, cz, y, size, size, size, TEX_CRATE, false, (Color){ 236, 228, 216, 255 });
    if (p) { p->hp = p->maxHp = 40.0f; p->mat = PROP_MAT_WOOD; p->loot = LOOT_CRATE; }
}

/* Breakable metal drum. */
/* AddBarrel —— 可破坏金属油桶：32 HP，材质金属（PROP_MAT_METAL），掉落表 LOOT_BARREL，圆柱网格 */
static void AddBarrel(float cx, float cz, float diameter, float height)
{
    Prop *p = AllocProp(cx, cz, 0.0f, diameter, height, diameter, TEX_BARREL, true, (Color){ 226, 226, 232, 255 });
    if (p) { p->hp = p->maxHp = 32.0f; p->mat = PROP_MAT_METAL; p->loot = LOOT_BARREL; }
}

/* Breakable wooden bench / pew. */
/* AddBench —— 可破坏木质长椅 / 教堂长椅：70 HP，材质木，掉落表 LOOT_BENCH；用深木地板贴图 */
static void AddBench(float cx, float cz, float sx, float sy, float sz, Color tint)
{
    Prop *p = AllocProp(cx, cz, 0.0f, sx, sy, sz, TEX_FLOOR_WOOD_DARK, false, tint);
    if (p) { p->hp = p->maxHp = 70.0f; p->mat = PROP_MAT_WOOD; p->loot = LOOT_BENCH; }
}

/*
 * BuildLevelGeometry —— 重置并摆放整关的固定内容：光源 + 台子 + 柱 + 可破坏道具。
 * 顺序按地图区域自南向北：前庭 → 前庭走廊 → 古堡大厅 → 东西走廊 → 军械库 → 礼拜堂
 * → 圣所石阶 → 黑曜圣所。调用者：Level_ReloadLayoutAndSpawn()。
 * 注意：每次调用先清零 g_torchCount / g_extraLightCount / g_propCount 重新填充。
 */
static void BuildLevelGeometry(void)
{
    g_torchCount = 0;
    g_extraLightCount = 0;
    g_propCount = 0;

    /* Warm torch light, kept fairly neutral so the stone and wood textures
     * keep their real colours instead of turning everything orange. */
    const Color warm = { 255, 182, 122, 255 };
    const Color warmHall = { 255, 186, 130, 255 };
    const Color warmCursed = { 255, 142, 104, 255 };
    const Color coolGlass = { 132, 162, 255, 255 };
    const Color stoneTint = { 206, 200, 194, 255 };
    const Color darkStoneTint = { 168, 162, 190, 255 };
    const Color woodTint = { 228, 214, 196, 255 };
    const Color pewTint = { 214, 196, 172, 255 };

    /* ======================= Spawn chamber (黑曜前庭) ======================= */
    AddTorchOnWall(17, 29, SIDE_N, 1.95f, 1.0f, 1.05f, 8.2f, warm);
    AddTorchOnWall(22, 29, SIDE_N, 1.95f, 1.0f, 1.05f, 8.2f, warm);
    AddTorchOnWall(16, 31, SIDE_W, 1.95f, 1.0f, 1.05f, 8.0f, warm);
    AddTorchOnWall(23, 31, SIDE_E, 1.95f, 1.0f, 1.05f, 8.0f, warm);
    AddCrate(16.5f, 32.5f, 0.0f, 1.05f);
    AddCrate(16.5f, 32.5f, 1.05f, 0.88f);
    AddCrate(23.5f, 32.5f, 0.0f, 1.05f);
    AddBarrel(23.5f, 29.5f, 0.72f, 0.95f);

    /* ======================= South corridor (前庭走廊) ======================= */
    AddTorchOnWall(19, 26, SIDE_W, 1.92f, 0.92f, 0.92f, 7.2f, warm);
    AddTorchOnWall(20, 27, SIDE_E, 1.92f, 0.92f, 0.92f, 7.2f, warm);

    /* ======================= Great hall (古堡大厅) ======================= */
    /* Four stone pillars around the carpet ring. */
    AddPillar(17.5f, 15.5f, 0.95f, TEX_WALL_DARK, stoneTint);
    AddPillar(22.5f, 15.5f, 0.95f, TEX_WALL_DARK, stoneTint);
    AddPillar(17.5f, 20.5f, 0.95f, TEX_WALL_DARK, stoneTint);
    AddPillar(22.5f, 20.5f, 0.95f, TEX_WALL_DARK, stoneTint);
    /* Braziers on the four diagonals, clear of the gate and door axes. */
    AddBrazier(16.5f, 14.5f, 1.12f, 1.18f, 9.8f, warmHall);
    AddBrazier(23.5f, 14.5f, 1.12f, 1.18f, 9.8f, warmHall);
    AddBrazier(16.5f, 21.5f, 1.12f, 1.18f, 9.8f, warmHall);
    AddBrazier(23.5f, 21.5f, 1.12f, 1.18f, 9.8f, warmHall);
    /* Wall sconces around the round wall. */
    AddTorchOnWall(16, 12, SIDE_N, 1.98f, 1.0f, 1.08f, 9.2f, warmHall);
    AddTorchOnWall(23, 12, SIDE_N, 1.98f, 1.0f, 1.08f, 9.2f, warmHall);
    AddTorchOnWall(14, 15, SIDE_W, 1.95f, 1.0f, 1.05f, 8.6f, warmHall);
    AddTorchOnWall(14, 20, SIDE_W, 1.95f, 1.0f, 1.05f, 8.6f, warmHall);
    AddTorchOnWall(25, 15, SIDE_E, 1.95f, 1.0f, 1.05f, 8.6f, warmHall);
    AddTorchOnWall(25, 20, SIDE_E, 1.95f, 1.0f, 1.05f, 8.6f, warmHall);
    AddTorchOnWall(17, 23, SIDE_S, 1.95f, 1.0f, 1.05f, 8.6f, warmHall);
    AddTorchOnWall(22, 23, SIDE_S, 1.95f, 1.0f, 1.05f, 8.6f, warmHall);
    /* A dais with the third sigil in the south-west of the hall. */
    AddProp(15.5f, 22.5f, 0.0f, 1.0f, 0.9f, 1.0f, TEX_FLOOR_STEP, false, stoneTint);
    /* Clutter. */
    AddCrate(15.5f, 15.5f, 0.0f, 1.05f);
    AddCrate(15.5f, 15.5f, 1.05f, 0.88f);
    AddCrate(24.5f, 19.5f, 0.0f, 1.0f);
    AddBarrel(14.5f, 14.5f, 0.72f, 0.95f);
    AddBarrel(24.5f, 21.5f, 0.72f, 0.95f);

    /* ======================= West corridor (大厅 -> 军械库) ======================= */
    AddTorchOnWall(11, 18, SIDE_S, 1.92f, 0.9f, 0.9f, 6.8f, warm);
    AddTorchOnWall(12, 17, SIDE_N, 1.92f, 0.9f, 0.9f, 6.8f, warm);
    /* ======================= East corridor (大厅 -> 礼拜堂) ======================= */
    AddTorchOnWall(26, 17, SIDE_N, 1.92f, 0.9f, 0.9f, 6.8f, warm);
    AddTorchOnWall(27, 18, SIDE_S, 1.92f, 0.9f, 0.9f, 6.8f, warm);

    /* ======================= West wing: armory (军械库) ======================= */
    AddTorchOnWall(3, 16, SIDE_W, 1.95f, 1.0f, 1.22f, 9.4f, warmHall);
    AddTorchOnWall(3, 20, SIDE_W, 1.95f, 1.0f, 1.22f, 9.4f, warmHall);
    AddTorchOnWall(6, 14, SIDE_N, 1.95f, 1.0f, 1.22f, 9.4f, warmHall);
    AddTorchOnWall(7, 22, SIDE_S, 1.95f, 1.0f, 1.22f, 9.4f, warmHall);
    AddTorchOnWall(9, 15, SIDE_E, 1.95f, 1.0f, 1.22f, 9.2f, warmHall);
    AddTorchOnWall(9, 21, SIDE_E, 1.95f, 1.0f, 1.22f, 9.2f, warmHall);
    /* Gunsmith bench along the south wall. */
    AddProp(6.5f, 22.4f, 0.0f, 2.2f, 0.86f, 0.8f, TEX_FLOOR_WOOD_DARK, false, woodTint);
    /* Plinth that carries the second sigil. */
    AddProp(4.5f, 21.5f, 0.0f, 1.0f, 0.9f, 1.0f, TEX_FLOOR_STEP, false, stoneTint);
    /* Crates and drums that hide the SMG rack. */
    AddCrate(6.5f, 15.5f, 0.0f, 1.1f);
    AddCrate(6.5f, 15.5f, 1.1f, 0.92f);
    AddCrate(8.5f, 15.5f, 0.0f, 1.0f);
    AddBarrel(3.5f, 17.5f, 0.72f, 0.95f);
    AddBarrel(8.5f, 22.4f, 0.72f, 0.95f);
    /* ======================= East wing: bell chapel (沉钟礼拜堂) ======================= */
    AddTorchOnWall(34, 13, SIDE_N, 2.05f, 1.0f, 1.0f, 8.0f, warmHall);
    AddTorchOnWall(31, 19, SIDE_W, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddTorchOnWall(31, 22, SIDE_W, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddTorchOnWall(37, 15, SIDE_E, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddTorchOnWall(37, 19, SIDE_E, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddTorchOnWall(34, 23, SIDE_S, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddBrazier(31.5f, 14.5f, 1.1f, 1.15f, 8.8f, warmHall);
    AddBrazier(37.5f, 14.5f, 1.1f, 1.15f, 8.8f, warmHall);
    /* Stone altar at the north end with the first sigil. */
    AddProp(34.5f, 13.85f, 0.0f, 3.0f, 1.15f, 1.2f, TEX_FLOOR_STEP, false, stoneTint);
    /* Breakable wooden pews flanking the centre aisle. */
    AddBench(32.5f, 16.5f, 0.62f, 0.72f, 2.1f, pewTint);
    AddBench(36.5f, 16.5f, 0.62f, 0.72f, 2.1f, pewTint);
    AddBench(32.5f, 20.5f, 0.62f, 0.72f, 2.1f, pewTint);
    AddBench(36.5f, 20.5f, 0.62f, 0.72f, 2.1f, pewTint);
    /* Cold moonlight through the two stained-glass windows. */
    AddExtraLight(33.5f, 13.3f, 2.7f, coolGlass, 7.6f, 0.52f);
    AddExtraLight(35.5f, 13.3f, 2.7f, coolGlass, 7.6f, 0.52f);

    /* ======================= Stairs to the shrine (圣所石阶) ======================= */
    AddTorchOnWall(19, 8, SIDE_W, 1.92f, 0.95f, 1.0f, 7.2f, warmCursed);
    AddTorchOnWall(19, 10, SIDE_W, 1.92f, 0.95f, 1.0f, 7.2f, warmCursed);
    AddTorchOnWall(20, 9, SIDE_E, 1.92f, 0.95f, 1.0f, 7.2f, warmCursed);

    /* ======================= Obsidian shrine (黑曜圣所) ======================= */
    AddBrazier(17.5f, 2.5f, 1.08f, 1.45f, 9.8f, warmCursed);
    AddBrazier(22.5f, 2.5f, 1.08f, 1.45f, 9.8f, warmCursed);
    AddPillar(16.5f, 3.5f, 0.9f, TEX_WALL_CURSED, darkStoneTint);
    AddPillar(23.5f, 3.5f, 0.9f, TEX_WALL_CURSED, darkStoneTint);
    AddTorchOnWall(15, 3, SIDE_W, 1.95f, 0.95f, 1.0f, 7.4f, warmCursed);
    AddTorchOnWall(24, 3, SIDE_E, 1.95f, 0.95f, 1.0f, 7.4f, warmCursed);
    AddTorchOnWall(17, 7, SIDE_S, 1.95f, 0.95f, 1.0f, 7.4f, warmCursed);
    AddTorchOnWall(22, 7, SIDE_S, 1.95f, 0.95f, 1.0f, 7.4f, warmCursed);
    AddCrate(23.5f, 6.5f, 0.0f, 1.0f);
    /* The portal itself radiates a cold blue glow. */
    AddExtraLight(20.0f, 1.7f, 1.9f, (Color){ 132, 165, 255, 255 }, 9.6f, 1.35f);
}

/*
 * SpawnAllEntities —— 摆放拾取物与敌人（地图初始刷新点）。
 * 拾取物按区域列出：古堡大厅 4 件、军械库 6 件（含冲锋枪与 SMG 弹药）、
 * 礼拜堂 6 件（含霰弹枪）、黑曜圣所 3 件；敌人 14 名（见文件头构成说明）。
 * 圣印的 baseY 分别为祭坛 1.15m、军械库台 0.9m、大厅高台 0.9m。
 * 调用者：Level_ReloadLayoutAndSpawn()。
 */
static void SpawnAllEntities(void)
{
    /* ------- Pickups ------- */
    /* Great hall */
    Pickup_Spawn(PICKUP_SIGIL, 15.5f, 22.5f, 0.9f);
    Pickup_Spawn(PICKUP_AMMO_BULLETS, 18.5f, 15.5f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_S, 24.5f, 17.5f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SHELLS, 19.5f, 22.5f, 0.0f);
    /* Armory (west wing): the SMG rack */
    Pickup_Spawn(PICKUP_WEAPON_SMG, 4.5f, 19.5f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SMG, 3.5f, 20.5f, 0.0f);
    Pickup_Spawn(PICKUP_ARMOR, 3.5f, 15.5f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_S, 8.5f, 14.5f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_BULLETS, 8.5f, 19.5f, 0.0f);
    Pickup_Spawn(PICKUP_SIGIL, 4.5f, 21.5f, 0.9f);
    /* Chapel (east wing): the shotgun and the altar sigil */
    Pickup_Spawn(PICKUP_WEAPON_SHOTGUN, 34.5f, 15.5f, 0.0f);
    Pickup_Spawn(PICKUP_SIGIL, 34.5f, 13.9f, 1.15f);
    Pickup_Spawn(PICKUP_AMMO_SHELLS, 33.5f, 22.5f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_S, 31.5f, 21.5f, 0.0f);
    Pickup_Spawn(PICKUP_ARMOR, 36.5f, 14.5f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_L, 37.5f, 22.5f, 0.0f);
    /* Obsidian shrine (behind the sealed gate) */
    Pickup_Spawn(PICKUP_HEALTH_L, 19.5f, 2.5f, 0.0f);
    Pickup_Spawn(PICKUP_ARMOR, 20.5f, 6.5f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SMG, 16.5f, 1.5f, 0.0f);

    /* ------- Enemies ------- */
    /* Great hall */
    Enemy_Spawn(ENEMY_GUARD, 18.5f, 21.5f, 200.0f);
    Enemy_Spawn(ENEMY_GUARD, 22.5f, 19.5f, 270.0f);
    Enemy_Spawn(ENEMY_GUARD, 19.5f, 16.5f, 90.0f);
    Enemy_Spawn(ENEMY_GUARD, 17.5f, 13.5f, 180.0f);
    Enemy_Spawn(ENEMY_ELITE, 23.5f, 15.5f, 200.0f);
    /* Armory */
    Enemy_Spawn(ENEMY_GUARD, 7.5f, 19.5f, 270.0f);
    Enemy_Spawn(ENEMY_GUARD, 5.5f, 16.5f, 135.0f);
    /* Chapel */
    Enemy_Spawn(ENEMY_ELITE, 33.5f, 16.5f, 170.0f);
    Enemy_Spawn(ENEMY_ELITE, 35.5f, 21.5f, 200.0f);
    Enemy_Spawn(ENEMY_GUARD, 33.5f, 18.5f, 180.0f);
    Enemy_Spawn(ENEMY_GUARD, 35.5f, 22.5f, 240.0f);
    /* Obsidian shrine */
    Enemy_Spawn(ENEMY_INQUISITOR, 19.5f, 4.5f, 180.0f);
    Enemy_Spawn(ENEMY_ELITE, 17.5f, 5.5f, 130.0f);
    Enemy_Spawn(ENEMY_ELITE, 22.5f, 5.5f, 230.0f);
}

/* Called by world.c the instant a breakable prop shatters: drop supplies. */
/*
 * Level_OnPropDestroyed —— 可破坏道具被打碎时的掉落表（由 World_DamageProp 调用）。
 *
 * 参数：p 被打碎的道具（读取 loot / pos）；at 世界中心坐标（当前未用，落点直接用脚底
 *       XZ，让补给落在箱子原位）。掉落点会被 Pickup_SpawnWorld 推离墙体。
 * 掉落规则（r = rand() % 100）：
 *   LOOT_CRATE（木箱）：
 *     r<28 手枪子弹；<46 绷带；<62 已拥有霰弹枪则霰弹否则手枪子弹；
 *     <78 已拥有冲锋枪则 SMG 弹否则绷带；<91 护甲；否则治疗药剂。
 *   LOOT_BARREL（油桶）：r<42 手枪子弹；<72 绷带；否则护甲。
 *   LOOT_BENCH（长椅）：r<55 护甲；否则治疗药剂。
 * 说明：掉落物是否"可拾取"由 Player_CanPickup 决定（例如满血时绷带不可捡，
 *       但 g_dev.invulnerable 下放宽——见 player.c）。
 */
void Level_OnPropDestroyed(const Prop *p, Vector3 at)
{
    (void)at;
    if (!p || p->loot == LOOT_NONE) return;
    int r = rand() % 100;
    Vector3 pos = { p->pos.x, 0.0f, p->pos.z };
    if (p->loot == LOOT_CRATE) {
        if (r < 28) Pickup_SpawnWorld(PICKUP_AMMO_BULLETS, pos);
        else if (r < 46) Pickup_SpawnWorld(PICKUP_HEALTH_S, pos);
        else if (r < 62) Pickup_SpawnWorld(g_player.owned[1] ? PICKUP_AMMO_SHELLS : PICKUP_AMMO_BULLETS, pos);
        else if (r < 78) Pickup_SpawnWorld(g_player.owned[2] ? PICKUP_AMMO_SMG : PICKUP_HEALTH_S, pos);
        else if (r < 91) Pickup_SpawnWorld(PICKUP_ARMOR, pos);
        else Pickup_SpawnWorld(PICKUP_HEALTH_L, pos);
    } else if (p->loot == LOOT_BARREL) {
        if (r < 42) Pickup_SpawnWorld(PICKUP_AMMO_BULLETS, pos);
        else if (r < 72) Pickup_SpawnWorld(PICKUP_HEALTH_S, pos);
        else Pickup_SpawnWorld(PICKUP_ARMOR, pos);
    } else if (p->loot == LOOT_BENCH) {
        Pickup_SpawnWorld(r < 55 ? PICKUP_ARMOR : PICKUP_HEALTH_L, pos);
    }
}

/*
 * Level_ResetDynamic —— 清空所有"随关卡重置"的动态对象与列表：
 * 火把 / 额外光源 / 道具计数清零，FX_Reset、Pickups_Reset、Enemy_ResetAll。
 * 调用者：当前由 Level_ReloadLayoutAndSpawn 内联完成，本函数作为独立复位入口保留
 *         （供外部 harness / 未来"只清动态、不重载地图"的场景使用）。
 */
void Level_ResetDynamic(void)
{
    g_torchCount = 0;
    g_extraLightCount = 0;
    g_propCount = 0;
    FX_Reset();
    Pickups_Reset();
    Enemy_ResetAll();
}

/*
 * Level_ReloadLayoutAndSpawn —— 开始 / 重开一局时的完整关卡装载流程：
 *   1) srand(20261226u) 固定随机种子（掉落与动画相位可复现）；
 *   2) 清空火把 / 光源 / 道具计数，World_LoadMap 读入 maps/castle.map（门的打开状态全部复位）；
 *   3) BuildLevelGeometry() 摆光源与道具；
 *   4) World_RebuildNav() 建寻路阻挡表，FX_Reset / Pickups_Reset / Enemy_ResetAll 清场；
 *   5) SpawnAllEntities() 生成拾取物与敌人；
 *   6) Player_ResetForLevel() 重置玩家（恢复生命 / 位置 / 开发者解锁武器）；
 *   7) World_RebuildVisuals() 生成整张地图的静态网格；
 *   8) 清零本局统计（totalEnemies / kills / score / shots / damageTaken / playTime 等）。
 * 调用者：Game_StartNew()（game.c）。
 */
void Level_ReloadLayoutAndSpawn(void)
{
    srand(20261226u);
    g_torchCount = 0; g_extraLightCount = 0; g_propCount = 0;
    if (!World_LoadMap("maps/castle.map")) {
        TraceLog(LOG_ERROR, "Fatal: map failed to load");
    }
    BuildLevelGeometry();
    World_RebuildNav();
    FX_Reset();
    Pickups_Reset();
    Enemy_ResetAll();
    SpawnAllEntities();
    Player_ResetForLevel();
    World_RebuildVisuals();
    g_game.totalEnemies = g_enemyCount;
    g_game.kills = 0;
    g_game.score = 0;
    g_game.shotsFired = 0;
    g_game.shotsHit = 0;
    g_game.damageTaken = 0.0f;
    g_game.playTime = 0.0f;
    g_game.victorySoundPlayed = false;
    g_game.clearDelay = 0.0f;
}

/*
 * Level_PickupTexPath —— PickupKind → 拾取物贴图相对路径（历史接口，assets.c 里
 * 维护了自己的一份等价表；本函数保留给测试 / 工具使用）。
 */
const char *Level_PickupTexPath(PickupKind kind)
{
    static const char *paths[PICKUP_KIND_COUNT] = {
        "sprites/pickup_health.png",
        "sprites/pickup_health.png",
        "sprites/pickup_armor.png",
        "sprites/pickup_ammo_bullets.png",
        "sprites/pickup_ammo_shells.png",
        "sprites/pickup_ammo_smg.png",
        "sprites/pickup_shotgun.png",
        "sprites/pickup_smg.png",
        "sprites/pickup_sigil.png"
    };
    return paths[kind];
}

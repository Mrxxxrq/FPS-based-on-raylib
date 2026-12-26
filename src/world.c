/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 世界：地图、碰撞、射线、光照与静态网格（src/world.c）
 * =============================================================================
 *
 *  数据模型（全部是固定大小的二维数组，不用动态内存）：
 *    g_map[y][x]        40×36 字符网格，读自 resources/maps/castle.map。
 *                       地板字符：'.' ',' '_' 'w' ';' ':' 'r' '='（World_IsFloorChar）
 *                       墙体字符：'#' 'H' 'B' 'C' 'K' 'W' 'D' 'X' 'S'（World_IsWallChar）
 *                       门类字符：'D' 木门、'X' 铁闸、'S' 密墙；打开后原地改写为地板字符。
 *    g_doorOpen[x][y]   注意 [x][y] 顺序与 g_map 相反：门/铁闸/密墙是否已开。
 *    g_doorFloor[x][y]  该门打开后变成哪种地板（World_LoadMap 时按相邻地板挑选，优先室内材质）。
 *    s_navBlocked[x][y]  敌人寻路用的阻挡表 = 墙/门 + 实心道具（World_RebuildNav 重算）。
 *
 *  坐标约定：
 *    格子 (cx,cy) 占据世界 [cx*CELL, (cx+1)*CELL) × [cy*CELL, (cy+1)*CELL)，CELL = 2.2m，
 *    墙高 WALL_HEIGHT = 4.4m。y 轴向上；地图北 = -Z（y 小），南 = +Z（y 大），
 *    西 = -X（x 小），东 = +X（x 大）。Player yaw=0 面向北。
 *
 *  碰撞：
 *    玩家 / 敌人都是半径约 0.3m 的圆柱，只用 XZ 平面做圆 vs 格子 AABB / 道具 AABB 判定
 *    （World_BlockedAt），World_MoveActor 分轴尝试移动实现沿墙滑动。
 *
 *  射线：
 *    RaycastGridWalls 用 2D DDA 逐格步进找墙（返回距离）；RaycastProps 对道具做
 *    圆柱（油桶）/ AABB（箱、柱、长椅）解析求交；World_RaycastEx 再叠加地板 (y=0)
 *    与室内天花板 (y=WALL_HEIGHT) 两个平面，输出命中点法线 / 是否墙体 / 道具下标。
 *
 *  渲染网格：
 *    World_RebuildVisuals 会把整张地图重新扫描一遍，按贴图把地板 / 天花板 / 每一面
 *    朝向地板的墙面（AddWallFace）合并成 Quad 列表 → 每张贴图一个 Batch → 上传成
 *    一个静态 Mesh。每一格地板是 2m×2m 的贴图周期（UV 0..2），墙面高 4.4m 分 3 段
 *    （门 / 窗 / 铁闸分 2 段，vMax=1，正好 1:2 贴图）。顶点色直接写入 World_LightAt()
 *    的结果，即「烘焙光照」：光源是静态的 火把 / 火盆 / 额外补光，运行时只由
 *    world.fs 与雾、tint 相乘，不再做逐像素光源计算。
 *    开门 / 破坏道具后会重建网格（只重建一次，不逐帧）。
 *
 *  道具（Prop）：
 *    数据在 level.c 的 g_props[] 里定义与摆放；本模块负责它们的碰撞、射线命中、
 *    受击伤害与破坏流程（World_DamageProp → 碎片/烟尘/音效/掉落），以及用
 *    prop.fs（局部坐标投影平铺 + 世界光照 tint）绘制（World_DrawProps）。
 *    每帧 STATE_PLAYING 末尾调用 World_PruneProps 清理 hp==0 的道具并重建寻路。
 *
 *  调用关系总览：
 *    Player_Update / Enemy_UpdateAll → World_BlockedAt / World_MoveActor
 *    Player FireWeapon / Enemy 射击  → World_RaycastEx / World_RaycastWalls / World_HasLOS
 *    Player_Interact                 → World_OpenArea → World_RebuildNav + World_RebuildVisuals
 *    World_DamageProp                → FX_SpawnDebris / FX_SpawnDust / Assets_PlaySfxPitch /
 *                                      Level_OnPropDestroyed → World_PruneProps → World_RebuildNav
 *    Render_Frame                    → World_DrawBatches / World_DrawProps / World_ZoneName
 * =============================================================================
 */
#include "game.h"
#include "rlgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char g_map[MAP_H][MAP_W + 1];
bool g_doorOpen[MAP_W][MAP_H];
char g_doorFloor[MAP_W][MAP_H];
static bool s_navBlocked[MAP_W][MAP_H];

typedef struct Quad {
    Vector3 p[4];
    Vector2 uv[4];
    Color c[4];
} Quad;

typedef struct Batch {
    int tex;
    Quad *q;
    int count;
    int cap;
    Mesh mesh;
    bool hasMesh;
} Batch;

static Batch s_batches[MAX_WORLD_BATCHES];
static int s_batchCount = 0;
static Material s_mat[TEX_COUNT];
static Material s_propMat[TEX_COUNT];
static bool s_matInit = false;
static Mesh s_barrelMesh;
static bool s_barrelInit = false;

/* ------------------------------------------------------------------------- */
/* Map queries                                                               */
/* ------------------------------------------------------------------------- */
/* World_InBounds —— 格子坐标是否在地图 40×36 范围内 */
bool World_InBounds(int cx, int cy)
{
    return cx >= 0 && cy >= 0 && cx < MAP_W && cy < MAP_H;
}

/* World_Cell —— 取格字符；越界一律当作实墙 '#'（便于射线 / 寻路越界即阻挡） */
char World_Cell(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return '#';
    return g_map[cy][cx];
}

/*
 * World_IsFloorChar —— 判断字符是否为可行走地板。
 * 共 8 种：'.' 鹅卵石（唯一露天）、',' 大厅石板、'_' 木地板、'w' 深木地板、
 * ';' 礼拜堂石砖、':' 圣所铺地、'r' 红地毯、'=' 石阶。
 */
bool World_IsFloorChar(char c)
{
    return c == '.' || c == ',' || c == '_' || c == 'w' || c == ';' || c == ':' || c == 'r' || c == '=';
}

/* World_IsWallChar —— 是否为墙体 / 门 / 铁闸 / 窗 / 密墙字符（非地板的实体格） */
bool World_IsWallChar(char c)
{
    return c == '#' || c == 'H' || c == 'B' || c == 'C' || c == 'K' || c == 'W' || c == 'D' || c == 'X' || c == 'S';
}

/*
 * World_IsOutdoorCell —— 该格是否露天（只有 '.' 算露天，不生成天花板、用夜空环境光）。
 * 历史说明：旧地图里 ',' 曾算室外，新地图中 ',' 是带顶的圆厅石板地，故只保留 '.'。
 */
bool World_IsOutdoorCell(int cx, int cy)
{
    char c = World_Cell(cx, cy);
    /* Only '.' is open to the night sky; ',' is the roofed cobbled great hall. */
    return c == '.';
}

/* World_CellBlocks —— 该格当前是否阻挡移动 / 子弹（非地板字符即阻挡；已开的门已改写为地板） */
bool World_CellBlocks(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return true;
    return !World_IsFloorChar(g_map[cy][cx]);
}

/* World_NavBlocked —— 寻路阻挡查询（s_navBlocked 由 World_RebuildNav 生成；越界视为阻挡） */
bool World_NavBlocked(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return true;
    return s_navBlocked[cx][cy];
}

/* World_FloorTexChar —— 地板字符 → 贴图编号（WorldTexId）；未识别字符回退到鹅卵石 */
int World_FloorTexChar(char c)
{
    switch (c) {
        case '.': return TEX_FLOOR_COBBLE;
        case ',': return TEX_FLOOR_FLAG;
        case '_': return TEX_FLOOR_WOOD;
        case 'w': return TEX_FLOOR_WOOD_DARK;
        case ';': return TEX_FLOOR_TILE;
        case ':': return TEX_FLOOR_CRYPT;
        case 'r': return TEX_FLOOR_CARPET;
        case '=': return TEX_FLOOR_STEP;
        default: return TEX_FLOOR_COBBLE;
    }
}

/* World_CeilTexForFloor —— 地板字符 → 天花板贴图：木地板（_ / w）配木顶，其余配石顶 */
int World_CeilTexForFloor(char c)
{
    return (c == '_' || c == 'w') ? TEX_CEIL_WOOD : TEX_CEIL_STONE;
}

/* WallTexChar —— 墙体字符 → 贴图编号（# 石墙 / H 粗石 / B 红砖 / C 深墙 / K 黑曜岩 / W 彩窗 / D 木门 / X 铁闸 / S 密墙） */
static int WallTexChar(char c)
{
    switch (c) {
        case '#': return TEX_WALL_STONE;
        case 'H': return TEX_WALL_STONE_ROUGH;
        case 'B': return TEX_WALL_BRICK;
        case 'C': return TEX_WALL_DARK;
        case 'K': return TEX_WALL_CURSED;
        case 'S': return TEX_WALL_SECRET;
        case 'W': return TEX_WALL_WINDOW;
        case 'D': return TEX_DOOR_WOOD;
        case 'X': return TEX_DOOR_GATE;
        default: return TEX_WALL_STONE;
    }
}

/*
 * ChooseDoorFloor —— 为门格挑选"打开后应变成的地板字符"。
 * 规则：优先继承四邻中最近的室内地板材质（_ w ; : r =），这样门洞与所在房间地面一致
 * 且带天花板；否则继承 ',' 或 '.'（室外 / 大厅）；都没有则默认 '_'。
 * 调用者：World_LoadMap()（一次性写入 g_doorFloor[x][y]）。
 */
static char ChooseDoorFloor(int cx, int cy)
{
    /* Prefer indoor floors so doors inherit a ceiling; otherwise outdoor path. */
    static const int dx[4] = { 0, 1, 0, -1 };
    static const int dz[4] = { -1, 0, 1, 0 };
    for (int i = 0; i < 4; i++) {
        int nx = cx + dx[i], ny = cy + dz[i];
        char c = World_Cell(nx, ny);
        if (c == '_' || c == 'w' || c == ';' || c == ':' || c == 'r' || c == '=') {
            /* doors into the courtyard should use flagstone if both sides are doors */
            return c;
        }
    }
    for (int i = 0; i < 4; i++) {
        int nx = cx + dx[i], ny = cy + dz[i];
        char c = World_Cell(nx, ny);
        if (c == ',' || c == '.') return c;
    }
    return '_';
}

/*
 * World_LoadMap —— 读取字符地图文件并初始化门状态。
 *
 * 解析规则：逐行读入，去掉 \r\n；不足 40 列用 '#' 补齐，超过 40 列截断；必须正好 36 行。
 * 读取成功后遍历所有格：清零 g_doorOpen / g_doorFloor；遇到 'D' 'X' 'S' 时用
 * ChooseDoorFloor 记录打开后的地板字符；最后调用 World_RebuildNav() 建寻路阻挡表。
 * 参数：path 相对 resources/ 的路径（"maps/castle.map"）。
 * 返回：false = 打不开或行数不对（调用方 Level_ReloadLayoutAndSpawn 会记录错误）。
 * 调用者：Level_ReloadLayoutAndSpawn()（每次开始 / 重开一局都会调用）。
 */
bool World_LoadMap(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        TraceLog(LOG_ERROR, "Cannot open map: %s", path);
        return false;
    }
    char line[256];
    int row = 0;
    while (row < MAP_H && fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (len < (size_t)MAP_W) {
            while (len < (size_t)MAP_W) line[len++] = '#';
            line[len] = 0;
        }
        for (int x = 0; x < MAP_W; x++) g_map[row][x] = line[x];
        g_map[row][MAP_W] = 0;
        row++;
    }
    fclose(f);
    if (row != MAP_H) {
        TraceLog(LOG_ERROR, "Map has %d rows, expected %d", row, MAP_H);
        return false;
    }
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            g_doorOpen[x][y] = false;
            g_doorFloor[x][y] = 0;
            char c = g_map[y][x];
            if (c == 'D' || c == 'X' || c == 'S') g_doorFloor[x][y] = ChooseDoorFloor(x, y);
        }
    }
    World_RebuildNav();
    return true;
}

/* ------------------------------------------------------------------------- */
/* Navigation & collision                                                    */
/* ------------------------------------------------------------------------- */
/*
 * World_RebuildNav —— 重算敌人寻路阻挡表 s_navBlocked[x][y]。
 * 规则：墙 / 门 / 铁闸格阻挡；已销毁（hp==0）或非 solid 的道具不阻挡；
 *      实心道具按外扩 0.22m 的圆（round）或 AABB 标记覆盖到的格子中心。
 * 调用者：World_LoadMap、World_OpenArea、World_PruneProps。
 */
void World_RebuildNav(void)
{
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            bool blocked = World_CellBlocks(x, y);
            if (!blocked) {
                float px = (x + 0.5f) * CELL;
                float pz = (y + 0.5f) * CELL;
                for (int i = 0; i < g_propCount && !blocked; i++) {
                    const Prop *p = &g_props[i];
                    if (!p->solid || p->hp == 0.0f) continue;
                    if (p->round) {
                        float rr = p->size.x * 0.5f + 0.22f;
                        float dx = px - p->pos.x, dz = pz - p->pos.z;
                        if (dx * dx + dz * dz < rr * rr) blocked = true;
                    } else {
                        float hx = p->size.x * 0.5f + 0.22f, hz = p->size.z * 0.5f + 0.22f;
                        if (fabsf(px - p->pos.x) < hx && fabsf(pz - p->pos.z) < hz) blocked = true;
                    }
                }
            }
            s_navBlocked[x][y] = blocked;
        }
    }
}

/*
 * World_BlockedAt —— 圆（圆心 x,z，半径 radius）是否与墙格或实心道具相交。
 * 实现：先求圆覆盖的格子范围，对每个阻挡格做"点到 AABB 最近点"距离检测；
 *       再对每个实心道具做同样检测（round 道具按圆-圆距离）。
 * 调用者：Player_Update（水平移动碰撞）、World_MoveActor（敌人与测试用移动）、
 *         Pickup_SpawnWorld（掉落防卡墙，fx.c）。
 */
bool World_BlockedAt(float x, float z, float radius)
{
    int cx0 = (int)floorf((x - radius) / CELL);
    int cx1 = (int)floorf((x + radius) / CELL);
    int cy0 = (int)floorf((z - radius) / CELL);
    int cy1 = (int)floorf((z + radius) / CELL);
    for (int cy = cy0; cy <= cy1; cy++) {
        for (int cx = cx0; cx <= cx1; cx++) {
            if (World_CellBlocks(cx, cy)) {
                float minx = cx * CELL, maxx = (cx + 1) * CELL;
                float minz = cy * CELL, maxz = (cy + 1) * CELL;
                float qx = x < minx ? minx : (x > maxx ? maxx : x);
                float qz = z < minz ? minz : (z > maxz ? maxz : z);
                float dx = x - qx, dz = z - qz;
                if (dx * dx + dz * dz < radius * radius) return true;
            }
        }
    }
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (!p->solid || p->hp == 0.0f) continue;
        if (p->round) {
            float rr = p->size.x * 0.5f + radius;
            float dx = x - p->pos.x, dz = z - p->pos.z;
            if (dx * dx + dz * dz < rr * rr) return true;
        } else {
            float minx = p->pos.x - p->size.x * 0.5f, maxx = p->pos.x + p->size.x * 0.5f;
            float minz = p->pos.z - p->size.z * 0.5f, maxz = p->pos.z + p->size.z * 0.5f;
            float qx = x < minx ? minx : (x > maxx ? maxx : x);
            float qz = z < minz ? minz : (z > maxz ? maxz : z);
            float dx = x - qx, dz = z - qz;
            if (dx * dx + dz * dz < radius * radius) return true;
        }
    }
    return false;
}

/*
 * World_MoveActor —— 分轴移动实现贴墙滑动：先试 X 方向，再试 Z 方向，被挡的轴保持不动。
 * 参数：pos 位置指针（只改 x、z）；dx/dz 本帧位移；radius 碰撞半径。
 * 返回：至少有一个轴成功移动时返回 true。
 * 调用者：Player_Update（水平移动）、Enemy_UpdateAll（追击移动）。
 */
bool World_MoveActor(Vector3 *pos, float dx, float dz, float radius)
{
    bool moved = false;
    if (dx != 0.0f) {
        if (!World_BlockedAt(pos->x + dx, pos->z, radius)) { pos->x += dx; moved = true; }
    }
    if (dz != 0.0f) {
        if (!World_BlockedAt(pos->x, pos->z + dz, radius)) { pos->z += dz; moved = true; }
    }
    return moved;
}

/* World_PointIndoor —— 世界坐标是否位于有顶的室内格（!World_IsOutdoorCell） */
bool World_PointIndoor(float x, float z)
{
    int cx = (int)floorf(x / CELL), cy = (int)floorf(z / CELL);
    return !World_IsOutdoorCell(cx, cy);
}

/* ------------------------------------------------------------------------- */
/* Opening doors / secret walls                                              */
/* ------------------------------------------------------------------------- */
/*
 * World_OpenArea —— 打开与 (cx,cy) 相连的整片同类门结构（门是 2 格宽时一次全开）。
 *
 * 实现：以 (cx,cy) 为起点对相同字符（'D' / 'X' / 'S'）做 4 邻域 flood fill（BFS），
 * 把连通的所有同类格改写成 g_doorFloor[x][y]（默认 '_'），并置 g_doorOpen[x][y]=true；
 * 最后重建寻路与静态网格（World_RebuildNav + World_RebuildVisuals）。
 * 调用者：Player_Interact()（推门 / 开铁闸 / 推密墙）、autoshot / capture 测试脚本。
 */
void World_OpenArea(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return;
    char kind = g_map[cy][cx];
    if (kind != 'D' && kind != 'X' && kind != 'S') return;
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    static bool seen[MAP_W][MAP_H];
    memset(seen, 0, sizeof(seen));
    int head = 0, tail = 0;
    qx[tail] = cx; qy[tail] = cy; tail++;
    seen[cx][cy] = true;
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dz[4] = { 0, 0, 1, -1 };
    while (head < tail) {
        int x = qx[head], y = qy[head]; head++;
        for (int i = 0; i < 4; i++) {
            int nx = x + dx[i], ny = y + dz[i];
            if (!World_InBounds(nx, ny) || seen[nx][ny]) continue;
            if (g_map[ny][nx] == kind) {
                seen[nx][ny] = true;
                qx[tail] = nx; qy[tail] = ny; tail++;
            }
        }
    }
    for (int i = 0; i < tail; i++) {
        int x = qx[i], y = qy[i];
        g_map[y][x] = g_doorFloor[x][y] ? g_doorFloor[x][y] : '_';
        g_doorOpen[x][y] = true;
    }
    World_RebuildNav();
    World_RebuildVisuals();
}

/* ------------------------------------------------------------------------- */
/* Ray casting                                                               */
/* ------------------------------------------------------------------------- */
/* Ray vs. solid props (crates, pillars, pews, barrels...) so that props block
 * bullets and line-of-sight just like walls do.  outIndex receives the prop
 * that was hit (-1 when the ray only ran out to maxDist). */
/*
 * RaycastProps —— 射线 vs 实心道具（木箱 / 油桶 / 石柱 / 长椅 / 祭坛…），返回最近命中距离。
 *
 *   round 道具：把射线投影到 XZ 平面解圆方程，再检查命中高度是否落在 [bottom, bottom+size.y]；
 *   方形道具：3 轴 slab AABB 求交（tmin/tmax 夹逼）。
 * 参数：o 起点、d 单位方向、maxDist 最大距离；outIndex 写出命中的道具下标（无则 -1）。
 * 调用者：RaycastWallsEx（决定子弹 / 视线是否被道具挡住）。
 */
static float RaycastProps(Vector3 o, Vector3 d, float maxDist, int *outIndex)
{
    float best = maxDist;
    int bestIdx = -1;
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (!p->solid || p->hp == 0.0f) continue;
        if (p->round) {
            float r = p->size.x * 0.5f;
            float ox = o.x - p->pos.x, oz = o.z - p->pos.z;
            float a = d.x * d.x + d.z * d.z;
            if (a < 1e-7f) continue;
            float b = 2.0f * (ox * d.x + oz * d.z);
            float c = ox * ox + oz * oz - r * r;
            float disc = b * b - 4.0f * a * c;
            if (disc < 0.0f) continue;
            float s = sqrtf(disc);
            float t = (-b - s) / (2.0f * a);
            if (t < 0.0f) t = (-b + s) / (2.0f * a);
            if (t <= 0.02f || t >= best) continue;
            float y = o.y + d.y * t;
            if (y >= p->pos.y && y <= p->pos.y + p->size.y) { best = t; bestIdx = i; }
        } else {
            float minx = p->pos.x - p->size.x * 0.5f, maxx = p->pos.x + p->size.x * 0.5f;
            float miny = p->pos.y, maxy = p->pos.y + p->size.y;
            float minz = p->pos.z - p->size.z * 0.5f, maxz = p->pos.z + p->size.z * 0.5f;
            float tmin = 0.0f, tmax = best;
            bool ok = true;
            const float oo[3] = { o.x, o.y, o.z };
            const float dd[3] = { d.x, d.y, d.z };
            const float lo[3] = { minx, miny, minz };
            const float hi[3] = { maxx, maxy, maxz };
            for (int a = 0; a < 3 && ok; a++) {
                if (fabsf(dd[a]) < 1e-7f) {
                    if (oo[a] < lo[a] || oo[a] > hi[a]) ok = false;
                } else {
                    float t1 = (lo[a] - oo[a]) / dd[a];
                    float t2 = (hi[a] - oo[a]) / dd[a];
                    if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
                    if (t1 > tmin) tmin = t1;
                    if (t2 < tmax) tmax = t2;
                    if (tmin > tmax) ok = false;
                }
            }
            if (ok && tmin > 0.02f && tmin < best) { best = tmin; bestIdx = i; }
        }
    }
    if (outIndex) *outIndex = bestIdx;
    return best;
}

/*
 * RaycastGridWalls —— 2D DDA（Amanatides & Woo）逐格步进找墙。
 * 返回：从 o 到第一面阻挡墙的距离；起点在墙内返回 0；超出 maxDist 返回 maxDist。
 * 说明：只检测 XZ 平面格子，不区分墙面高度（墙是通高 4.4m）；最多步进 256 格。
 * 调用者：RaycastWallsEx。
 */
static float RaycastGridWalls(Vector3 o, Vector3 d, float maxDist)
{
    int cx = (int)floorf(o.x / CELL), cy = (int)floorf(o.z / CELL);
    if (!World_InBounds(cx, cy) || World_CellBlocks(cx, cy)) return 0.0f;
    int stepX = d.x > 0.0f ? 1 : -1;
    int stepY = d.z > 0.0f ? 1 : -1;
    float tDeltaX = fabsf(d.x) > 1e-7f ? CELL / fabsf(d.x) : 1e30f;
    float tDeltaZ = fabsf(d.z) > 1e-7f ? CELL / fabsf(d.z) : 1e30f;
    float tMaxX, tMaxZ;
    if (fabsf(d.x) > 1e-7f) {
        float boundary = d.x > 0.0f ? (cx + 1) * CELL : cx * CELL;
        tMaxX = (boundary - o.x) / d.x;
    } else tMaxX = 1e30f;
    if (fabsf(d.z) > 1e-7f) {
        float boundary = d.z > 0.0f ? (cy + 1) * CELL : cy * CELL;
        tMaxZ = (boundary - o.z) / d.z;
    } else tMaxZ = 1e30f;

    for (int i = 0; i < 256; i++) {
        float t;
        if (tMaxX < tMaxZ) {
            t = tMaxX; tMaxX += tDeltaX; cx += stepX;
        } else {
            t = tMaxZ; tMaxZ += tDeltaZ; cy += stepY;
        }
        if (t > maxDist) return maxDist;
        if (!World_InBounds(cx, cy)) return t;
        if (World_CellBlocks(cx, cy)) return t;
    }
    return maxDist;
}

/*
 * RaycastWallsEx —— 墙 + 道具的统一射线：先量墙距 tw，再在 [0,tw] 内求道具最近距离 tp，
 * 取更近者。输出 outHit 是否有命中、outProp 是否命中道具、outPropIndex 道具下标。
 * 返回：命中距离（未命中返回 maxDist）。
 * 调用者：World_RaycastWalls（只关心有没有被挡）与 World_RaycastEx。
 */
static float RaycastWallsEx(Vector3 o, Vector3 d, float maxDist, bool *outHit, bool *outProp, int *outPropIndex)
{
    float tw = RaycastGridWalls(o, d, maxDist);
    int pi = -1;
    float tp = RaycastProps(o, d, tw, &pi);
    bool propHit = tp < tw;
    float t = propHit ? tp : tw;
    bool hit = t < maxDist;
    if (outHit) *outHit = hit;
    if (outProp) *outProp = propHit;
    if (outPropIndex) *outPropIndex = propHit ? pi : -1;
    return hit ? t : maxDist;
}

/*
 * World_RaycastWalls —— 只看"墙 / 实心道具"是否挡路（返回距离）。
 * 用途：敌人视线 / 点射判定、World_HasLOS、Player 的交互探测等不需要法线与道具编号的场合。
 */
float World_RaycastWalls(Vector3 o, Vector3 d, float maxDist, bool *outHit)
{
    return RaycastWallsEx(o, d, maxDist, outHit, NULL, NULL);
}

/*
 * World_RaycastEx —— 完整 3D 射线检测（子弹命中判定的核心）。
 *
 * 步骤：
 *   1) RaycastWallsEx 得到墙或道具的最近命中（法线暂设为 -dir）；
 *   2) 若方向向下，再与地板平面 y=0 求交；若方向向上且起点所在格是室内，
 *      再与天花板平面 y=WALL_HEIGHT 求交；取三者中最近者；
 *   3) 只有当最终命中是道具（且没有被更近的地板 / 天花板盖住）时 outProp 才给出下标。
 * 输出：outHit 是否命中；outWall 是否墙体 / 道具（供音效 / 贴花区分）；outNormal 法线；
 *       outProp 道具下标（-1 无）。返回命中距离（未命中返回 maxDist）。
 * 调用者：Player 的 ResolveFiring、Enemy 的射击、World_Raycast。
 */
float World_RaycastEx(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal, int *outProp)
{
    bool wallHit = false, propHit = false;
    int propIdx = -1;
    float best = RaycastWallsEx(origin, dir, maxDist, &wallHit, &propHit, &propIdx);
    bool hit = wallHit;
    bool isWall = wallHit;
    Vector3 n = { 0.0f, 0.0f, 0.0f };
    if (wallHit) n = Vector3Negate(dir);
    if (!wallHit) best = maxDist;

    if (dir.y < -1e-5f) {
        float tf = (0.0f - origin.y) / dir.y;
        if (tf > 0.0f && tf < best) { best = tf; hit = true; isWall = false; n = (Vector3){ 0, 1, 0 }; propHit = false; }
    }
    int ocx = (int)floorf(origin.x / CELL), ocy = (int)floorf(origin.z / CELL);
    if (dir.y > 1e-5f && World_InBounds(ocx, ocy) && World_IsFloorChar(g_map[ocy][ocx]) && !World_IsOutdoorCell(ocx, ocy)) {
        float tc = (WALL_HEIGHT - origin.y) / dir.y;
        if (tc > 0.0f && tc < best) { best = tc; hit = true; isWall = false; n = (Vector3){ 0, -1, 0 }; propHit = false; }
    }
    if (outHit) *outHit = hit;
    if (outWall) *outWall = isWall;
    if (outNormal) *outNormal = n;
    if (outProp) *outProp = (propHit && isWall) ? propIdx : -1;
    return best;
}

/* World_Raycast —— 兼容旧接口：等价于 World_RaycastEx(..., outProp = NULL) */
float World_Raycast(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal)
{
    return World_RaycastEx(origin, dir, maxDist, outHit, outWall, outNormal, NULL);
}

/* ------------------------------------------------------------------------- */
/* Destructible props                                                        */
/* ------------------------------------------------------------------------- */
/*
 * World_DamageProp —— 对道具造成一次伤害并处理破坏。
 *
 * 流程：
 *   1) 下标 / hp 校验（hp <= 0 表示已破坏或不可破坏，直接返回）；
 *   2) 扣血、置 shake = 0.16s 触发绘制抖动；未破则返回；
 *   3) 归零：立即把 hp 置 0（射线 / 碰撞随即忽略它），把叠放在其顶部的道具下落到
 *      自己的支撑高度（避免悬空）；按体积计算碎片数（12..28）；
 *   4) 播放碎片（FX_SpawnDebris，heavy）、烟尘（FX_SpawnDust）与破碎音效
 *      （loot==LOOT_BARREL 用 SFX_BARREL_BREAK，其余用 SFX_CRATE_BREAK，音高随机 ±8%）；
 *   5) 调 Level_OnPropDestroyed 生成掉落补给。
 * 真正的数组压缩延迟到本帧末尾的 World_PruneProps（避免在遍历中改数组）。
 * 调用者：Player 的 ResolveFiring（开火命中，player.c）与 capture 截图脚本。
 * 注意：dmg 是"单次命中伤害"（霰弹每颗弹丸各调一次）。
 */
void World_DamageProp(int idx, float dmg, Vector3 hitPos, Vector3 dir)
{
    if (idx < 0 || idx >= g_propCount) return;
    Prop *p = &g_props[idx];
    if (p->hp <= 0.0f) return;
    p->hp -= dmg;
    p->shake = 0.16f;
    if (p->hp > 0.0f) return;

    /* Shattered: mark dead immediately (bullets/gore continue through it),
     * throw debris and hand the drop to level.c.  Compaction happens in
     * World_PruneProps at the end of the frame. */
    p->hp = 0.0f;
    /* Anything stacked on top of the shattered prop drops straight down onto
     * whatever supported it, so crates never stay hovering in mid-air. */
    for (int i = 0; i < g_propCount; i++) {
        Prop *q = &g_props[i];
        if (q == p || q->hp <= 0.0f) continue;
        if (fabsf(q->pos.x - p->pos.x) > p->size.x * 0.5f + 0.2f) continue;
        if (fabsf(q->pos.z - p->pos.z) > p->size.z * 0.5f + 0.2f) continue;
        if (fabsf(q->pos.y - (p->pos.y + p->size.y)) < 0.22f) q->pos.y = p->pos.y;
    }
    Vector3 centre = { p->pos.x, p->pos.y + p->size.y * 0.5f, p->pos.z };
    bool metal = (p->mat == PROP_MAT_METAL);
    int pieces = 12 + (int)(p->size.x * p->size.y * p->size.z * 12.0f);
    if (pieces > 28) pieces = 28;
    FX_SpawnDebris(hitPos, dir, p->mat, pieces, true);
    FX_SpawnDust(centre, metal ? 6 : 12, metal ? (Color){ 150, 150, 158, 120 } : (Color){ 170, 142, 106, 140 });
    float pitch = 0.92f + 0.16f * ((float)rand() / (float)RAND_MAX);
    Assets_PlaySfxPitch(p->loot == 3 ? SFX_BARREL_BREAK : SFX_CRATE_BREAK, 0.9f, pitch);
    Level_OnPropDestroyed(p, centre);
}

/*
 * World_PruneProps —— 每帧维护道具数组（STATE_PLAYING 中 Player_Update 之后调用）。
 *   - 删除 hp == 0 的已破坏道具（用末尾元素 swap 填补，O(1) 且不保序）；
 *   - 递减所有 prop.shake 计时到 0；
 *   - 只要删过东西就调用 World_RebuildNav() 更新寻路阻挡。
 */
void World_PruneProps(float dt)
{
    bool removed = false;
    for (int i = 0; i < g_propCount; ) {
        if (g_props[i].hp == 0.0f) {
            g_props[i] = g_props[--g_propCount];
            removed = true;
        } else {
            if (g_props[i].shake > 0.0f) {
                g_props[i].shake -= dt;
                if (g_props[i].shake < 0.0f) g_props[i].shake = 0.0f;
            }
            i++;
        }
    }
    if (removed) World_RebuildNav();
}

/*
 * World_HasLOS —— 两点之间是否无遮挡（墙 + 实心道具，不含地板 / 天花板）。
 * 实现：向 b 发射长度为 len-0.05 的 World_RaycastWalls，未命中即通视。
 * 调用者：Enemy_UpdateAll（用于刷新敌人 hasLOS）与 autoshot 测试脚本。
 */
bool World_HasLOS(Vector3 a, Vector3 b)
{
    Vector3 d = Vector3Subtract(b, a);
    float len = Vector3Length(d);
    if (len < 0.05f) return true;
    d.x /= len; d.y /= len; d.z /= len;
    bool hit = false;
    World_RaycastWalls(a, d, len - 0.05f, &hit);
    return !hit;
}

/* ------------------------------------------------------------------------- */
/* Baked lighting                                                            */
/* ------------------------------------------------------------------------- */
/* Clamp01 —— 把浮点夹到 [0,1]（光照累加后防止溢出成色） */
static inline float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/*
 * World_LightAt —— 烘焙光照查询：返回世界点 p 处的最终光照颜色（顶点色 / 道具 tint）。
 *
 * 模型（纯静态、无阴影）：
 *   基础环境光：露天 (0.335,0.385,0.565) 冷夜蓝；室内 (0.205,0.208,0.285) 暗灰蓝。
 *   对每个火把 / 火盆（g_torches[i].light）和额外光源（g_extraLights[]）：
 *     若距离 < radius，按 f = 1 - d/radius，权重 a = f² × intensity 叠加其颜色；
 *     平方衰减让光斑集中，同时保证在 radius 处平滑归零。
 *   最后各通道 Clamp 到 0..1。
 * 调用者：AddFloorCell / AddWallFace（烘焙进网格顶点色）、World_DrawProps（道具 tint）。
 */
Color World_LightAt(Vector3 p, bool outdoor)
{
    /* Cool night ambient for the open sky, dim slate ambient for roofed rooms
     * (everything indoors is meant to be carried by torches and braziers). */
    float r = outdoor ? 0.335f : 0.205f;
    float g = outdoor ? 0.385f : 0.208f;
    float b = outdoor ? 0.565f : 0.285f;

    for (int i = 0; i < g_torchCount; i++) {
        const StaticLight *L = &g_torches[i].light;
        if (L->intensity <= 0.0f) continue;
        float dx = p.x - L->pos.x, dy = p.y - L->pos.y, dz = p.z - L->pos.z;
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= L->radius * L->radius) continue;
        float f = 1.0f - sqrtf(d2) / L->radius;
        float a = f * f * L->intensity;
        r += (L->color.r / 255.0f) * a;
        g += (L->color.g / 255.0f) * a;
        b += (L->color.b / 255.0f) * a;
    }
    for (int i = 0; i < g_extraLightCount; i++) {
        const StaticLight *L = &g_extraLights[i];
        float dx = p.x - L->pos.x, dy = p.y - L->pos.y, dz = p.z - L->pos.z;
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= L->radius * L->radius) continue;
        float f = 1.0f - sqrtf(d2) / L->radius;
        float a = f * f * L->intensity;
        r += (L->color.r / 255.0f) * a;
        g += (L->color.g / 255.0f) * a;
        b += (L->color.b / 255.0f) * a;
    }
    Color c;
    c.r = (unsigned char)(Clamp01(r) * 255.0f);
    c.g = (unsigned char)(Clamp01(g) * 255.0f);
    c.b = (unsigned char)(Clamp01(b) * 255.0f);
    c.a = 255;
    return c;
}

/* ------------------------------------------------------------------------- */
/* World mesh construction                                                   */
/* ------------------------------------------------------------------------- */
/*
 * GetBatch —— 按贴图编号取（或新建）一个合并批次。每个 Batch 对应一张世界贴图的
 * 所有 Quad；达到 MAX_WORLD_BATCHES(32) 返回 NULL（21 张贴图足够用）。
 */
static Batch *GetBatch(int tex)
{
    for (int i = 0; i < s_batchCount; i++) if (s_batches[i].tex == tex) return &s_batches[i];
    if (s_batchCount >= MAX_WORLD_BATCHES) return NULL;
    Batch *b = &s_batches[s_batchCount++];
    memset(b, 0, sizeof(*b));
    b->tex = tex;
    return b;
}

/*
 * PushQuad —— 往批次追加一个四边形（4 顶点：位置 / UV / 顶点色），容量不足时按 2 倍 realloc。
 * 顶点色 c[] 即烘焙光照（World_LightAt 的返回值）。
 */
static void PushQuad(Batch *b, const Vector3 p[4], const Vector2 uv[4], const Color c[4])
{
    if (!b) return;
    if (b->count >= b->cap) {
        int nc = b->cap ? b->cap * 2 : 256;
        Quad *nq = (Quad *)realloc(b->q, sizeof(Quad) * nc);
        if (!nq) return;
        b->q = nq; b->cap = nc;
    }
    Quad *q = &b->q[b->count++];
    for (int i = 0; i < 4; i++) { q->p[i] = p[i]; q->uv[i] = uv[i]; q->c[i] = c[i]; }
}

/*
 * AddFloorCell —— 为地板格 (cx,cy) 生成地面四边形；若在室内且 ceilingToo 为真，
 * 同时生成该格的朝下天花板四边形。
 * UV 约定：地面用 2×2 周期（{0,2}..{2,0}），让 512 贴图每 1.1m 重复一次；
 * 露天格（'.'）不生成天花板；地面绕序保证从上方可见（逆时针），天花板反之。
 * 调用者：World_RebuildVisuals。
 */
static void AddFloorCell(int cx, int cy, char ch, bool ceilingToo)
{
    float x0 = cx * CELL, x1 = (cx + 1) * CELL;
    float z0 = cy * CELL, z1 = (cy + 1) * CELL;
    bool outdoor = World_IsOutdoorCell(cx, cy);
    int ftex = World_FloorTexChar(ch);
    Batch *fb = GetBatch(ftex);
    /* counter-clockwise seen from above so the floor is front-facing */
    Vector3 fp[4] = { {x0,0,z1}, {x1,0,z1}, {x1,0,z0}, {x0,0,z0} };
    Vector2 fuv[4] = { {0,2}, {2,2}, {2,0}, {0,0} };
    Color fc[4]; for (int i = 0; i < 4; i++) fc[i] = World_LightAt(fp[i], outdoor);
    PushQuad(fb, fp, fuv, fc);

    if (!outdoor && ceilingToo) {
        int ctex = World_CeilTexForFloor(ch);
        Batch *cb = GetBatch(ctex);
        /* front-facing seen from below */
        Vector3 cp[4] = { {x0,WALL_HEIGHT,z1}, {x0,WALL_HEIGHT,z0}, {x1,WALL_HEIGHT,z0}, {x1,WALL_HEIGHT,z1} };
        Vector2 cuv[4] = { {0,2}, {0,0}, {2,0}, {2,2} };
        Color cc[4]; for (int i = 0; i < 4; i++) cc[i] = World_LightAt(cp[i], false);
        PushQuad(cb, cp, cuv, cc);
    }
}

/*
 * AddWallFace —— 为墙格 (cx,cy) 在朝向 (dx,dz) 的一面生成墙面几何。
 *
 * 只有邻居格是地板时才生成（被实心墙包住的面永远看不见）；材质由 WallTexChar(ch) 决定。
 * 每个面按高度分 3 段（门 / 彩窗 / 铁闸分 2 段，vMax = 1，贴图按 1:2 整幅铺满墙高；
 * 普通墙 vMax = 2 即半幅图每段，形成 2 个竖向纹理周期）。
 * 绕序：保证正面朝向相邻地板格（玩家站的那一侧）；顶点色取该面 4 角的世界烘焙光照。
 * 调用者：World_RebuildVisuals（对每个非地板格向 4 个方向各尝试一次）。
 */
static void AddWallFace(int cx, int cy, int dx, int dz, char ch)
{
    int ncx = cx + dx, ncy = cy + dz;
    if (!World_InBounds(ncx, ncy)) return;
    char nf = g_map[ncy][ncx];
    if (!World_IsFloorChar(nf)) return;
    bool outdoor = World_IsOutdoorCell(ncx, ncy);
    int tex = WallTexChar(ch);
    Batch *b = GetBatch(tex);
    if (!b) return;

    bool fit = (ch == 'D' || ch == 'X' || ch == 'W');
    float vMax = fit ? 1.0f : 2.0f;
    float x0 = cx * CELL, x1 = (cx + 1) * CELL;
    float z0 = cy * CELL, z1 = (cy + 1) * CELL;
    Vector3 a, bb;
    /* Winding chosen so every face's front points towards the neighbouring
     * floor cell (the direction from which the player sees it). */
    if (dz == -1) { a = (Vector3){ x1, 0, z0 }; bb = (Vector3){ x0, 0, z0 }; }
    else if (dz == 1) { a = (Vector3){ x0, 0, z1 }; bb = (Vector3){ x1, 0, z1 }; }
    else if (dx == -1) { a = (Vector3){ x0, 0, z0 }; bb = (Vector3){ x0, 0, z1 }; }
    else { a = (Vector3){ x1, 0, z1 }; bb = (Vector3){ x1, 0, z0 }; }

    const int segs = fit ? 2 : 3;
    for (int s = 0; s < segs; s++) {
        float t0 = (float)s / segs, t1 = (float)(s + 1) / segs;
        Vector3 p[4];
        p[0] = (Vector3){ a.x, WALL_HEIGHT * t0, a.z };
        p[1] = (Vector3){ bb.x, WALL_HEIGHT * t0, bb.z };
        p[2] = (Vector3){ bb.x, WALL_HEIGHT * t1, bb.z };
        p[3] = (Vector3){ a.x, WALL_HEIGHT * t1, a.z };
        Vector2 uv[4] = { { 0, (1.0f - t0) * vMax }, { 1, (1.0f - t0) * vMax }, { 1, (1.0f - t1) * vMax }, { 0, (1.0f - t1) * vMax } };
        Color c[4];
        for (int i = 0; i < 4; i++) c[i] = World_LightAt(p[i], outdoor);
        PushQuad(b, p, uv, c);
    }
}

/* FreeBatches —— 释放全部批次的 GPU Mesh 与 CPU Quad 缓冲，重置批次计数（重建网格前调用） */
static void FreeBatches(void)
{
    for (int i = 0; i < s_batchCount; i++) {
        if (s_batches[i].hasMesh) UnloadMesh(s_batches[i].mesh);
        free(s_batches[i].q);
        memset(&s_batches[i], 0, sizeof(Batch));
    }
    s_batchCount = 0;
}

/*
 * UploadBatch —— 把 Batch 内的 Quad 列表展开成三角形顶点（每 Quad → 2 三角形 6 顶点），
 * 填充位置 / UV / 顶点色数组后 UploadMesh 成静态 Mesh，供 World_DrawBatches 绘制。
 * 顶点顺序 {0,1,2,0,2,3} 与 PushQuad 的顺时针正面一致。
 */
static void UploadBatch(Batch *b)
{
    if (b->count == 0) return;
    int vc = b->count * 6;
    Mesh mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.vertexCount = vc;
    mesh.triangleCount = b->count * 2;
    mesh.vertices = (float *)MemAlloc(sizeof(float) * 3 * vc);
    mesh.texcoords = (float *)MemAlloc(sizeof(float) * 2 * vc);
    mesh.colors = (unsigned char *)MemAlloc(sizeof(unsigned char) * 4 * vc);
    int vi = 0;
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int qi = 0; qi < b->count; qi++) {
        const Quad *q = &b->q[qi];
        for (int k = 0; k < 6; k++) {
            int c = order[k];
            mesh.vertices[vi * 3 + 0] = q->p[c].x;
            mesh.vertices[vi * 3 + 1] = q->p[c].y;
            mesh.vertices[vi * 3 + 2] = q->p[c].z;
            mesh.texcoords[vi * 2 + 0] = q->uv[c].x;
            mesh.texcoords[vi * 2 + 1] = q->uv[c].y;
            mesh.colors[vi * 4 + 0] = q->c[c].r;
            mesh.colors[vi * 4 + 1] = q->c[c].g;
            mesh.colors[vi * 4 + 2] = q->c[c].b;
            mesh.colors[vi * 4 + 3] = 255;
            vi++;
        }
    }
    UploadMesh(&mesh, false);
    b->mesh = mesh;
    b->hasMesh = true;
}

/*
 * World_RebuildVisuals —— 按当前 g_map 重新生成整个世界静态网格（墙 / 地面 / 天花板 / 门 / 窗）。
 *
 * 步骤：
 *   1) 首次调用时初始化 s_mat[]（world.fs 材质）与 s_propMat[]（prop.fs 材质），
 *      以及油桶用的圆柱网格 s_barrelMesh；
 *   2) FreeBatches() 清掉旧批次；
 *   3) 两重循环扫描 40×36：地板格 → AddFloorCell；其余格 → 四个方向 AddWallFace；
 *   4) 逐批 UploadBatch() 上传到 GPU。
 * 调用者：World_OpenArea()（开门 / 铁闸后）、Level_ReloadLayoutAndSpawn()（开局 / 重开）。
 * 注意：每次调用都会创建新的 Mesh，旧 Mesh 已在 FreeBatches 中 UnloadMesh。
 */
void World_RebuildVisuals(void)
{
    if (!s_matInit) {
        for (int i = 0; i < TEX_COUNT; i++) {
            s_mat[i] = LoadMaterialDefault();
            s_mat[i].shader = g_worldShader;
            s_mat[i].maps[MATERIAL_MAP_DIFFUSE].texture = g_texWorld[i];
            s_mat[i].maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
            s_propMat[i] = LoadMaterialDefault();
            s_propMat[i].shader = g_propShader;
            s_propMat[i].maps[MATERIAL_MAP_DIFFUSE].texture = g_texWorld[i];
            s_propMat[i].maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
        }
        s_matInit = true;
    }
    if (!s_barrelInit) {
        s_barrelMesh = GenMeshCylinder(0.5f, 1.0f, 12);
        UploadMesh(&s_barrelMesh, false);
        s_barrelInit = true;
    }

    FreeBatches();

    for (int cy = 0; cy < MAP_H; cy++) {
        for (int cx = 0; cx < MAP_W; cx++) {
            char ch = g_map[cy][cx];
            if (World_IsFloorChar(ch)) {
                AddFloorCell(cx, cy, ch, true);
            } else {
                AddWallFace(cx, cy, 0, -1, ch);
                AddWallFace(cx, cy, 0, 1, ch);
                AddWallFace(cx, cy, -1, 0, ch);
                AddWallFace(cx, cy, 1, 0, ch);
            }
        }
    }
    for (int i = 0; i < s_batchCount; i++) UploadBatch(&s_batches[i]);
    TraceLog(LOG_INFO, "World meshes rebuilt: %d batches", s_batchCount);
}

/*
 * World_DrawBatches —— 遍历所有批次用对应材质（s_mat[tex]）绘制静态世界网格。
 * 绘制前把 world.fs 的 tint 设为白色（避免道具绘制遗留的 tint 影响）。
 * 调用者：Render_Frame() 的 3D 阶段开头（在天空 / 世界之后、实体之前）。
 */
void World_DrawBatches(void)
{
    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    SetShaderValue(g_worldShader, g_locTint, white, SHADER_UNIFORM_VEC4);
    for (int i = 0; i < s_batchCount; i++) {
        Batch *b = &s_batches[i];
        if (!b->hasMesh) continue;
        DrawMesh(b->mesh, s_mat[b->tex], MatrixIdentity());
    }
}

/*
 * World_DrawProps —— 绘制全部道具（箱 / 桶 / 柱 / 长椅 / 祭坛 / 木台 / 火盆座…）。
 *
 * 每个道具：
 *   - 跳过 hp == 0（已销毁，等待 Prune）；
 *   - 计算受击抖动偏移（shake 期内按 sin(shake*160) 做水平抖动）；
 *   - 用 World_LightAt 求当前光照并乘上 prop.tint 作为 prop.fs 的 tint；
 *   - 方块用共享单位立方体网格，圆柱（油桶）用 s_barrelMesh；
 *   - 通过 prop.fs 的 propSize / localMap uniform，在着色器里按局部坐标三向投影平铺，
 *     保证高柱与宽桌的纹理密度一致（不会把一张贴图拉糊）。
 * 调用者：Render_Frame()（不透明几何阶段）。
 */
void World_DrawProps(void)
{
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (p->hp == 0.0f) continue;
        int tex = p->tex;
        if (tex < 0 || tex >= TEX_COUNT) continue;
        float jit = p->shake > 0.0f ? sinf(p->shake * 160.0f) * p->shake * 0.12f : 0.0f;
        Matrix mat = MatrixMultiply(MatrixScale(p->size.x, p->size.y, p->size.z),
                                    MatrixTranslate(p->pos.x + jit, p->pos.y + p->size.y * 0.5f, p->pos.z - jit * 0.6f));
        bool outdoor = World_IsOutdoorCell((int)floorf(p->pos.x / CELL), (int)floorf(p->pos.z / CELL));
        Color L = World_LightAt((Vector3){ p->pos.x, p->pos.y + p->size.y * 0.45f, p->pos.z }, outdoor);
        float tint[4] = {
            (L.r / 255.0f) * (p->tint.r / 255.0f),
            (L.g / 255.0f) * (p->tint.g / 255.0f),
            (L.b / 255.0f) * (p->tint.b / 255.0f),
            1.0f
        };
        SetShaderValue(g_propShader, g_propLocTint, tint, SHADER_UNIFORM_VEC4);
        float psize[3] = { p->size.x, p->size.y, p->size.z };
        SetShaderValue(g_propShader, g_propLocSize, psize, SHADER_UNIFORM_VEC3);
        float localMap = p->round ? 0.0f : 1.0f;
        SetShaderValue(g_propShader, g_propLocLocal, &localMap, SHADER_UNIFORM_FLOAT);
        Mesh mesh = p->round ? s_barrelMesh : (Mesh){ 0 };
        if (!p->round) {
            /* Unit cube is regenerated once and cached below. */
            static Mesh cube = { 0 };
            static bool cubeInit = false;
            if (!cubeInit) { cube = GenMeshCube(1.0f, 1.0f, 1.0f); UploadMesh(&cube, false); cubeInit = true; }
            DrawMesh(cube, s_propMat[tex], mat);
        } else {
            DrawMesh(mesh, s_propMat[tex], mat);
        }
    }
    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    SetShaderValue(g_propShader, g_propLocTint, white, SHADER_UNIFORM_VEC4);
}

/*
 * World_ZoneName —— 世界坐标 → 中文区域名（HUD 左上角显示 / 截图标注 / 调试）。
 *
 * 判定顺序（自上而下，范围有重叠时先命中者优先）：
 *   y<=7 且 x∈[14,25]            → 黑曜圣所（最北端竞技场）
 *   y∈[8,11] 且 x∈[18,21]        → 圣所石阶
 *   x<=10 且 y∈[12,24]           → 军械库（西翼）
 *   x>=30 且 y∈[11,25]           → 沉钟礼拜堂（东翼）
 *   y>=28                        → 黑曜前庭（南侧出生房）
 *   y∈[24,27] 且 x∈[18,21]       → 前庭走廊
 *   其余                          → 古堡大厅（中央圆形大厅）
 */
const char *World_ZoneName(Vector3 pos)
{
    int x = (int)floorf(pos.x / CELL), y = (int)floorf(pos.z / CELL);

    /* Obsidian shrine: the walled arena in the far north. */
    if (y <= 7 && x >= 14 && x <= 25) return "黑曜圣所";
    /* Stair flight and sealed gate wing. */
    if (y >= 8 && y <= 11 && x >= 18 && x <= 21) return "圣所石阶";
    /* West wing: the armory (SMG). */
    if (x <= 10 && y >= 12 && y <= 24) return "军械库";
    /* East wing: the bell chapel (shotgun). */
    if (x >= 30 && y >= 11 && y <= 25) return "沉钟礼拜堂";
    /* South: spawn chamber and its north-running corridor. */
    if (y >= 28) return "黑曜前庭";
    if (y >= 24 && x >= 18 && x <= 21) return "前庭走廊";
    /* Everything left under the dome is the circular great hall. */
    return "古堡大厅";
}

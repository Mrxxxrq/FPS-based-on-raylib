/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 世界 v2：数据驱动 3D 关卡 / 碰撞 / 射线 / 动态门 /
 *                             实时点光与静态网格（src/world.c）
 * =============================================================================
 *
 *  与 v1（40×36 字符网格 + 统一 4.4 m 墙高 + 顶点烘焙光）不同，v2 的世界完全来自
 *  resources/levels/obsidian_keep.json（由 tools/import_castle_v1.py 迁移生成，
 *  之后 JSON 本身是唯一数据源）：
 *
 *    brushes[]   盒体 / 参数化楼梯。role = floor（可行走面）/ solid（墙、柱）/
 *                ceiling / trim（装饰梁）。单位米，任意长宽高 → 真实层高、抬升平台。
 *    doors[]     薄门扇实体（不再是格子字符）：木门双扇绕门轴旋转打开，铁闸整体
 *                上升；开门时碰撞 / 寻路立即更新，渲染单独绘制。
 *    lights[]    动态点光源（受火把 / 火盆闪烁），不再烘焙。见 World_SetupShader。
 *    materials[] 材质：贴图 + 粗糙度 / 金属度 / 法线强度 / 自发光 / 世界 UV 尺度。
 *    props / pickups / enemies / zones / landmarks  全部数据化（见 level.c）。
 *
 *  坐标：+X 东，+Y 上，+Z 南，单位米。寻路仍用 2.2 m 的 40×36 格子（MAP_W×MAP_H），
 *  由几何反推（World_RebuildNav），只服务于敌人的 BFS，不参与玩家碰撞。
 *
 *  碰撞模型（全部 Y 轴感知）：
 *    · 地面：只认 role=floor 的盒体顶面与楼梯坡面；World_GroundY 取不高于脚底+step
 *      的最高面。
 *    · 身体：圆柱 (x,z,radius) × 竖直区间 [y0,y1] 对 collide 的盒体 / 关闭的门 / 实心
 *      道具求交（World_BlockedAt3D）。
 *    · 移动：玩家在地面用 World_TryStepMove（分轴 + 允许上台阶 + 贴地），空中用
 *      World_AirMove；敌人用 World_MoveActor（同样的贴地滑动）。
 *    · 楼梯：视觉是逐级台阶盒体，碰撞 / 地面高度用连续坡面（StairSurfaceY），
 *      所以上台阶时镜头平滑抬升而不会一卡一卡。
 *
 *  射线：World_RaycastFull 对全部 collide 盒体（slab 求交）、楼梯坡面、关闭的门、
 *  实心道具（圆柱 / AABB）求最近命中并给出真实法线；旧接口是它的薄包装。
 * =============================================================================
 */
#include "game.h"
#include "json.h"
#include "rlgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ------------------------------------------------------------------------- */
/* Internal data                                                             */
/* ------------------------------------------------------------------------- */
typedef struct Door {
    char id[24];
    char label[48];
    int kind;                 /* 0 wood, 1 gate, 2 secret */
    Vector3 mn, mx;           /* closed collider box */
    int material;
    float swing;              /* wood: +1 / -1 side the leaves open towards */
    float rise;               /* gate / secret: metres travelled when open */
    float speed;              /* progress per second (1 / duration) */
    float progress;           /* 0..1 eased in draw */
    bool opening;
    bool opened;
    int navCells[MAX_DOOR_NAV_CELLS][2];
    int navCount;
    Mesh leafMesh;            /* wood double door leaf (local, one mesh reused) */
    bool hasLeaf;
    Mesh slabMesh;            /* gate / secret single slab (world coordinates) */
    bool hasSlab;
} Door;

typedef struct MatGpu {
    bool init;
    Material world;
    Material prop;
    Mesh mesh;
    bool hasMesh;
} MatGpu;

typedef struct WorldVertex {
    Vector3 pos;
    Vector3 normal;
    Vector2 uv;
    Vector4 tangent;
} WorldVertex;

typedef struct Builder {
    WorldVertex *v;
    int count;
    int cap;
} Builder;

static Brush s_brushes[MAX_BRUSHES];
static int s_brushCount = 0;
static LevelMaterial s_materials[MAX_LEVEL_MATERIALS];
static int s_materialCount = 0;
static MatGpu s_gpu[MAX_LEVEL_MATERIALS];
static Door s_doors[MAX_DOORS];
static int s_doorCount = 0;
static ZoneDef s_zones[MAX_ZONES];
static int s_zoneCount = 0;
static LandmarkDef s_landmarks[MAX_LANDMARKS];
static int s_landmarkCount = 0;
static PropDef s_propDefs[MAX_PROP_DEFS];
static int s_propDefCount = 0;
static PickupDef s_pickupDefs[MAX_PICKUP_DEFS];
static int s_pickupDefCount = 0;
static EnemySpawnDef s_enemyDefs[MAX_ENEMY_SPAWNS];
static int s_enemyDefCount = 0;
static Vector3 s_spawnPos = { 0 };
static float s_spawnYaw = 0.0f;
static Atmosphere s_atmo = {
    { 0.19f, 0.21f, 0.30f }, { 0.09f, 0.08f, 0.10f },
    { -0.30f, 0.85f, 0.42f }, { 0.22f, 0.25f, 0.34f },
    { 0.034f, 0.041f, 0.082f }, 9.0f, 54.0f, 0.90f, 1.0f
};
static bool s_levelLoaded = false;

Torch g_torches[MAX_TORCHES];
int g_torchCount = 0;
WorldLight g_worldLights[MAX_WORLD_LIGHTS];
int g_worldLightCount = 0;

static bool s_navBlocked[MAP_W][MAP_H];

static Mesh s_cubeMesh;
static bool s_cubeInit = false;
static BoundingBox s_cubeBounds;
static Mesh s_barrelMesh;
static bool s_barrelInit = false;
static BoundingBox s_barrelBounds;

/* names must follow WorldTexId order exactly (see assets.c worldPaths[]) */
static const char *const s_texNames[TEX_COUNT] = {
    "wall_stone", "wall_stone_rough", "wall_brick", "wall_dark", "wall_cursed",
    "wall_secret", "wall_window", "door_wood", "door_gate", "floor_cobble",
    "floor_flag", "floor_wood", "floor_wood_dark", "floor_tile", "floor_crypt",
    "floor_carpet", "floor_step", "ceil_wood", "ceil_stone", "crate", "barrel"
};

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */
static inline float ClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float VComp(Vector3 v, int i) { return i == 0 ? v.x : (i == 1 ? v.y : v.z); }
static void VSetComp(Vector3 *v, int i, float val) { if (i == 0) v->x = val; else if (i == 1) v->y = val; else v->z = val; }

static Vector3 Vec3FromJson(const JsonValue *arr, Vector3 def)
{
    float f[3];
    if (Json_NumArray(arr, f, 3) == 3) return (Vector3){ f[0], f[1], f[2] };
    return def;
}

static Color TintFromJson(const JsonValue *arr, Color def)
{
    float f[3];
    if (Json_NumArray(arr, f, 3) == 3) {
        return (Color){ (unsigned char)(ClampF(f[0], 0, 1) * 255.0f + 0.5f),
                        (unsigned char)(ClampF(f[1], 0, 1) * 255.0f + 0.5f),
                        (unsigned char)(ClampF(f[2], 0, 1) * 255.0f + 0.5f), 255 };
    }
    return def;
}

static int TexIdFromName(const char *name)
{
    for (int i = 0; i < TEX_COUNT; i++) if (strcmp(s_texNames[i], name) == 0) return i;
    return -1;
}

static int FindMaterial(const char *name)
{
    for (int i = 0; i < s_materialCount; i++) if (strcmp(s_materials[i].name, name) == 0) return i;
    return -1;
}

static bool DoorBlocks(int idx)
{
    if (idx < 0 || idx >= s_doorCount) return false;
    return !s_doors[idx].opening && !s_doors[idx].opened;
}

/* ------------------------------------------------------------------------- */
/* Cached uniform locations (per shader program)                             */
/* ------------------------------------------------------------------------- */
#define MAX_U_CACHE 8
#define MAX_U_NAMES 32
typedef struct UniformCache {
    unsigned int program;
    char names[MAX_U_NAMES][32];
    int locs[MAX_U_NAMES];
    int count;
} UniformCache;
static UniformCache s_uc[MAX_U_CACHE];
static int s_ucCount = 0;

static int ULoc(Shader sh, const char *name)
{
    UniformCache *c = NULL;
    for (int i = 0; i < s_ucCount; i++) if (s_uc[i].program == sh.id) { c = &s_uc[i]; break; }
    if (!c) {
        if (s_ucCount >= MAX_U_CACHE) return -1;
        c = &s_uc[s_ucCount++];
        memset(c, 0, sizeof(*c));
        c->program = sh.id;
    }
    for (int i = 0; i < c->count; i++) if (strcmp(c->names[i], name) == 0) return c->locs[i];
    if (c->count >= MAX_U_NAMES) return -1;
    int loc = GetShaderLocation(sh, name);
    if (loc < 0) {
        /* array uniforms: try the [0] spelling as well (some GLSL compilers need it) */
        char alt[40];
        snprintf(alt, sizeof(alt), "%s[0]", name);
        loc = GetShaderLocation(sh, alt);
    }
    snprintf(c->names[c->count], 32, "%s", name);
    c->locs[c->count] = loc;
    c->count++;
    return loc;
}

static void USetFloat(Shader sh, const char *name, float v)
{
    int loc = ULoc(sh, name);
    if (loc >= 0) SetShaderValue(sh, loc, &v, SHADER_UNIFORM_FLOAT);
}

static void USetInt(Shader sh, const char *name, int v)
{
    int loc = ULoc(sh, name);
    if (loc >= 0) SetShaderValue(sh, loc, &v, SHADER_UNIFORM_INT);
}

static void USetVec3(Shader sh, const char *name, const float v[3])
{
    int loc = ULoc(sh, name);
    if (loc >= 0) SetShaderValue(sh, loc, v, SHADER_UNIFORM_VEC3);
}

static void USetVec4(Shader sh, const char *name, const float v[4])
{
    int loc = ULoc(sh, name);
    if (loc >= 0) SetShaderValue(sh, loc, v, SHADER_UNIFORM_VEC4);
}

/* ------------------------------------------------------------------------- */
/* Stairs: continuous collision surface + ray intersection                   */
/* ------------------------------------------------------------------------- */
static bool StairInBounds(const Brush *b, float x, float z)
{
    return x >= b->min.x - 1e-4f && x <= b->max.x + 1e-4f &&
           z >= b->min.z - 1e-4f && z <= b->max.z + 1e-4f;
}

static float StairSurfaceY(const Brush *b, float x, float z)
{
    float t = 0.0f;
    switch (b->highSide) {
        case HIGH_NORTH: t = (b->max.z - z) / fmaxf(b->max.z - b->min.z, 1e-5f); break;
        case HIGH_SOUTH: t = (z - b->min.z) / fmaxf(b->max.z - b->min.z, 1e-5f); break;
        case HIGH_EAST:  t = (x - b->min.x) / fmaxf(b->max.x - b->min.x, 1e-5f); break;
        default:         t = (b->max.x - x) / fmaxf(b->max.x - b->min.x, 1e-5f); break;
    }
    return b->min.y + (b->max.y - b->min.y) * ClampF(t, 0.0f, 1.0f);
}

/* plane: y + nx*x + nz*z = c  (north: nx=0, nz=A …) */
static bool RayStairs(const Brush *b, Vector3 o, Vector3 d, float maxT, float *tOut, Vector3 *nOut)
{
    float rise = b->max.y - b->min.y;
    float A, px = 0.0f, pz = 0.0f, c;
    switch (b->highSide) {
        case HIGH_NORTH:
            A = rise / fmaxf(b->max.z - b->min.z, 1e-5f);
            pz = A; c = b->min.y + A * b->max.z; break;
        case HIGH_SOUTH:
            A = rise / fmaxf(b->max.z - b->min.z, 1e-5f);
            pz = -A; c = b->min.y - A * b->min.z; break;
        case HIGH_EAST:
            A = rise / fmaxf(b->max.x - b->min.x, 1e-5f);
            px = -A; c = b->min.y - A * b->min.x; break;
        default: /* HIGH_WEST */
            A = rise / fmaxf(b->max.x - b->min.x, 1e-5f);
            px = A; c = b->min.y + A * b->max.x; break;
    }
    float denom = d.y + px * d.x + pz * d.z;
    if (fabsf(denom) < 1e-7f) return false;
    float t = (c - (o.y + px * o.x + pz * o.z)) / denom;
    if (t <= 0.0005f || t >= maxT) return false;
    Vector3 h = { o.x + d.x * t, o.y + d.y * t, o.z + d.z * t };
    if (!StairInBounds(b, h.x, h.z)) return false;
    if (h.y < b->min.y - 0.02f || h.y > b->max.y + 0.02f) return false;
    *tOut = t;
    if (nOut) *nOut = Vector3Normalize((Vector3){ px, 1.0f, pz });
    return true;
}

/* ------------------------------------------------------------------------- */
/* Ground / collision queries                                                */
/* ------------------------------------------------------------------------- */
/* Highest walkable surface (role=floor) at (x,z) not above maxY. */
float World_GroundY(float x, float z, float maxY, bool *outFound)
{
    float best = -1e9f;
    bool found = false;
    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        if (b->role != ROLE_FLOOR) continue;
        float y;
        if (b->kind == BRUSH_BOX) {
            if (x < b->min.x - 1e-4f || x > b->max.x + 1e-4f || z < b->min.z - 1e-4f || z > b->max.z + 1e-4f) continue;
            y = b->max.y;
        } else if (b->kind == BRUSH_STAIRS) {
            if (!StairInBounds(b, x, z)) continue;
            y = StairSurfaceY(b, x, z);
        } else continue;
        if (y <= maxY + 1e-3f && y > best) { best = y; found = true; }
    }
    if (outFound) *outFound = found;
    return found ? best : -1e9f;
}

/* XZ overlap of a vertical cylinder with an axis-aligned rectangle (footprint test). */
static bool CylinderNearBoxXZ(Vector3 mn, Vector3 mx, float x, float z, float r)
{
    float qx = x < mn.x ? mn.x : (x > mx.x ? mx.x : x);
    float qz = z < mn.z ? mn.z : (z > mx.z ? mx.z : z);
    float dx = x - qx, dz = z - qz;
    return dx * dx + dz * dz <= r * r + 1e-6f;
}

static bool CylinderHitsBox(Vector3 mn, Vector3 mx, float x, float z, float r, float y0, float y1)
{
    if (mx.y <= y0 + 1e-4f || mn.y >= y1 - 1e-4f) return false;
    return CylinderNearBoxXZ(mn, mx, x, z, r);
}

static bool PropOverlapCylinder(const Prop *p, float x, float z, float r, float y0, float y1)
{
    if (!p->solid || p->hp == 0.0f) return false;
    if (p->pos.y + p->size.y <= y0 + 1e-4f || p->pos.y >= y1 - 1e-4f) return false;
    if (p->round) {
        float rr = p->size.x * 0.5f + r;
        float dx = x - p->pos.x, dz = z - p->pos.z;
        return dx * dx + dz * dz < rr * rr;
    }
    Vector3 mn = { p->pos.x - p->size.x * 0.5f, p->pos.y, p->pos.z - p->size.z * 0.5f };
    Vector3 mx = { p->pos.x + p->size.x * 0.5f, p->pos.y + p->size.y, p->pos.z + p->size.z * 0.5f };
    return CylinderHitsBox(mn, mx, x, z, r, y0, y1);
}

/*
 * World_StandY —— 半径 radius 的脚底圆所覆盖范围内的最高支撑面（不高于 maxY）。
 *
 * 与 World_GroundY（只查 role=floor，供出生点 / 掉落 / 阴影使用）不同，这里包含：
 *   · 所有 collide 的盒体顶面（不仅是 floor：实心障碍的顶部同样可以站立）；
 *   · 楼梯坡面（脚底圆覆盖时按最近点取高度；站在台阶中间仍取中心处的连续坡面）；
 *   · 实心道具的顶部（木箱 / 长椅 / 祭台… —— 跳上去应当能站住而不是沉进物体里）。
 *
 * 使用“脚底圆”而不是脚底点，是为了修复边缘问题：
 *   · 上台阶/矮台时，脚底圆一碰到平台边缘就会把平台顶当作候选 → 自动迈上去；
 *   · 下台阶/矮台时，脚底圆还没完全离开平台就仍然有支撑 → 不会被平台侧面卡住。
 * 玩家/敌人的移动 (World_TryStepMove / World_MoveActor) 都用它；调用方传入的 radius 比
 * 身体碰撞半径稍大（+0.02m），保证“支撑还在”的时刻一定早于“碰撞已离开”。
 */
float World_StandY(float x, float z, float maxY, float radius, bool *outFound)
{
    float best = -1e9f;
    bool found = false;
    float r = radius > 1e-4f ? radius : 1e-4f;
    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        float y;
        if (b->role == ROLE_FLOOR) {
            if (b->kind == BRUSH_BOX) {
                if (!CylinderNearBoxXZ(b->min, b->max, x, z, r)) continue;
                y = b->max.y;
            } else if (b->kind == BRUSH_STAIRS) {
                float qx = x < b->min.x ? b->min.x : (x > b->max.x ? b->max.x : x);
                float qz = z < b->min.z ? b->min.z : (z > b->max.z ? b->max.z : z);
                if (!CylinderNearBoxXZ((Vector3){ qx, 0, qz }, (Vector3){ qx, 0, qz }, x, z, r)) continue;
                y = StairSurfaceY(b, qx, qz);
            } else continue;
        } else if (b->collide && b->kind == BRUSH_BOX) {
            /* walls, solid boxes, ceilings: their top face is a standable surface for physics */
            if (!CylinderNearBoxXZ(b->min, b->max, x, z, r)) continue;
            y = b->max.y;
        } else continue;
        if (y <= maxY + 1e-3f && y > best) { best = y; found = true; }
    }
    for (int i = 0; i < s_doorCount; i++) {
        if (!DoorBlocks(i)) continue;
        const Door *d = &s_doors[i];
        if (!CylinderNearBoxXZ(d->mn, d->mx, x, z, r)) continue;
        if (d->mx.y <= maxY + 1e-3f && d->mx.y > best) { best = d->mx.y; found = true; }
    }
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (!p->solid || p->hp == 0.0f) continue;
        float top = p->pos.y + p->size.y;
        if (top > maxY + 1e-3f || top <= best) continue;
        bool hit;
        if (p->round) {
            float rr = p->size.x * 0.5f + r;
            float dx = x - p->pos.x, dz = z - p->pos.z;
            hit = dx * dx + dz * dz <= rr * rr + 1e-6f;
        } else {
            Vector3 mn = { p->pos.x - p->size.x * 0.5f, p->pos.y, p->pos.z - p->size.z * 0.5f };
            Vector3 mx = { p->pos.x + p->size.x * 0.5f, p->pos.y + p->size.y, p->pos.z + p->size.z * 0.5f };
            hit = CylinderNearBoxXZ(mn, mx, x, z, r);
        }
        if (hit) { best = top; found = true; }
    }
    if (outFound) *outFound = found;
    return found ? best : -1e9f;
}

bool World_BlockedAt3D(float x, float z, float radius, float y0, float y1)
{
    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        if (!b->collide || b->kind != BRUSH_BOX) continue;
        if (CylinderHitsBox(b->min, b->max, x, z, radius, y0, y1)) return true;
    }
    for (int i = 0; i < s_doorCount; i++) {
        const Door *d = &s_doors[i];
        if (!DoorBlocks(i)) continue;
        if (CylinderHitsBox(d->mn, d->mx, x, z, radius, y0, y1)) return true;
    }
    for (int i = 0; i < g_propCount; i++) {
        if (PropOverlapCylinder(&g_props[i], x, z, radius, y0, y1)) return true;
    }
    return false;
}

/*
 * World_CeilingHit —— 头部从 oldHead 升到 newHead 时是否撞到某个碰撞体 / 实心道具的底面。
 * 用于跳跃时的“顶头”（例如跳进木箱底部或低矮的悬空实体）。不影响站在物体顶部。
 */
bool World_CeilingHit(float x, float z, float radius, float oldHead, float newHead, float *outBottom)
{
    float best = 1e9f;
    bool hit = false;
    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        if (!b->collide || b->kind != BRUSH_BOX) continue;
        float bottom = b->min.y;
        if (bottom < oldHead - 0.02f || bottom >= newHead - 1e-4f) continue;
        if (bottom >= best || !CylinderNearBoxXZ(b->min, b->max, x, z, radius)) continue;
        best = bottom; hit = true;
    }
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (!p->solid || p->hp == 0.0f) continue;
        float bottom = p->pos.y;
        if (bottom < oldHead - 0.02f || bottom >= newHead - 1e-4f) continue;
        if (bottom >= best) continue;
        bool overlap;
        if (p->round) {
            float rr = p->size.x * 0.5f + radius;
            float dx = x - p->pos.x, dz = z - p->pos.z;
            overlap = dx * dx + dz * dz <= rr * rr + 1e-6f;
        } else {
            Vector3 mn = { p->pos.x - p->size.x * 0.5f, p->pos.y, p->pos.z - p->size.z * 0.5f };
            Vector3 mx = { p->pos.x + p->size.x * 0.5f, p->pos.y + p->size.y, p->pos.z + p->size.z * 0.5f };
            overlap = CylinderNearBoxXZ(mn, mx, x, z, radius);
        }
        if (overlap) { best = bottom; hit = true; }
    }
    if (outBottom) *outBottom = hit ? best : 0.0f;
    return hit;
}

/*
 * 单轴移动尝试（玩家地面 / 敌人共用）：
 *   1) 用脚底圆求最高支撑面 gy（≤ 当前脚底 + stepUp）；
 *   2) 若 gy 比当前脚底低很多：玩家 (allowFall=true) 只水平移动、保持 y 由竖直物理接管下落；
 *      敌人 (allowFall=false) 始终贴地（没有重力模拟）；
 *   3) 身体区间从 gy 上方检查碰撞：较矮的台阶/平台（其顶面 == gy）不会被当成墙；
 *      下台阶时脚底圆仍有重叠 → gy 仍是平台高度 → 平台侧面也不会当成墙。
 */
static bool TryStepAxisEx(Vector3 *pos, float nx, float nz, float radius, float bodyHeight, float stepUp, bool allowFall)
{
    bool found = false;
    float gy = World_StandY(nx, nz, pos->y + stepUp + 0.001f, radius + 0.02f, &found);
    if (!found) return false;
    float drop = pos->y - gy;
    bool leavesLedge = allowFall && drop > stepUp + 0.15f;
    if (World_BlockedAt3D(nx, nz, radius, gy + 0.04f, gy + bodyHeight)) return false;
    pos->x = nx; pos->z = nz;
    if (!leavesLedge) pos->y = gy;
    return true;
}

static bool MoveBody(Vector3 *pos, float dx, float dz, float radius, float bodyHeight, float stepUp, bool allowFall)
{
    bool moved = false;
    if (dx != 0.0f && TryStepAxisEx(pos, pos->x + dx, pos->z, radius, bodyHeight, stepUp, allowFall)) moved = true;
    if (dz != 0.0f && TryStepAxisEx(pos, pos->x, pos->z + dz, radius, bodyHeight, stepUp, allowFall)) moved = true;
    return moved;
}

bool World_TryStepMove(Vector3 *pos, float dx, float dz, float radius, float bodyHeight, float stepUp)
{
    return MoveBody(pos, dx, dz, radius, bodyHeight, stepUp, true);
}

bool World_AirMove(Vector3 *pos, float dx, float dz, float radius, float bodyHeight)
{
    bool moved = false;
    if (dx != 0.0f) {
        float nx = pos->x + dx;
        if (!World_BlockedAt3D(nx, pos->z, radius, pos->y + 0.05f, pos->y + bodyHeight)) { pos->x = nx; moved = true; }
    }
    if (dz != 0.0f) {
        float nz = pos->z + dz;
        if (!World_BlockedAt3D(pos->x, nz, radius, pos->y + 0.05f, pos->y + bodyHeight)) { pos->z = nz; moved = true; }
    }
    return moved;
}

bool World_MoveActor(Vector3 *pos, float dx, float dz, float radius)
{
    /* 敌人没有重力模拟：始终贴着脚下支撑面行走（楼梯坡面 / 矮台 / 道具顶部）。 */
    return MoveBody(pos, dx, dz, radius, 1.86f, 0.42f, false);
}

int World_SurfaceKindAt(float x, float z, float feetY)
{
    float best = -1e9f;
    const char *name = NULL;
    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        if (b->role != ROLE_FLOOR) continue;
        float y;
        if (b->kind == BRUSH_BOX) {
            if (x < b->min.x || x > b->max.x || z < b->min.z || z > b->max.z) continue;
            y = b->max.y;
        } else {
            if (!StairInBounds(b, x, z)) continue;
            y = StairSurfaceY(b, x, z);
        }
        if (y <= feetY + 0.30f && y > best) {
            best = y;
            name = b->material >= 0 && b->material < s_materialCount ? s_materials[b->material].name : "";
        }
    }
    if (!name) return 0;
    if (strstr(name, "wood")) return 1;
    if (strstr(name, "carpet")) return 2;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Mesh builder (world vertices with normals + tangents)                     */
/* ------------------------------------------------------------------------- */
static void BuilderPush(Builder *b, Vector3 pos, Vector3 n, Vector2 uv, Vector4 tan)
{
    if (b->count >= b->cap) {
        int nc = b->cap ? b->cap * 2 : 512;
        WorldVertex *nv = (WorldVertex *)realloc(b->v, sizeof(WorldVertex) * (size_t)nc);
        if (!nv) return;
        b->v = nv; b->cap = nc;
    }
    WorldVertex *v = &b->v[b->count++];
    v->pos = pos; v->normal = n; v->uv = uv; v->tangent = tan;
}

/* Quad vertices are given counter-clockwise as seen from the front (raylib culls
 * back faces): p0 → p1 → p2 → p3. Triangles: 0,1,2 and 0,2,3. */
static void BuilderQuad(Builder *b, Vector3 p0, Vector3 p1, Vector3 p2, Vector3 p3, Vector3 n,
                        Vector2 uv0, Vector2 uv1, Vector2 uv2, Vector2 uv3)
{
    Vector3 e1 = Vector3Subtract(p1, p0);
    Vector3 e2 = Vector3Subtract(p3, p0);
    float len = Vector3Length(e1);
    Vector3 T = len > 1e-6f ? Vector3Scale(e1, 1.0f / len) : (Vector3){ 1, 0, 0 };
    float w = Vector3DotProduct(Vector3CrossProduct(n, T), e2) >= 0.0f ? 1.0f : -1.0f;
    Vector4 tan = { T.x, T.y, T.z, w };
    Vector3 p[4] = { p0, p1, p2, p3 };
    Vector2 uv[4] = { uv0, uv1, uv2, uv3 };
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int k = 0; k < 6; k++) BuilderPush(b, p[order[k]], n, uv[order[k]], tan);
}

/* Expand a box into 6 quads with UVs either world-projected (tiling by uvMeters)
 * or fitted 0..1 per face for uvFit materials (stained glass, doors). */
static Vector2 BoxUV(int matIdx, Vector3 p, Vector3 n, Vector3 mn, Vector3 mx, float uRep, float vRep)
{
    const LevelMaterial *m = &s_materials[matIdx];
    if (m->uvFit) {
        if (fabsf(n.y) > 0.5f) {
            return (Vector2){ (p.x - mn.x) / fmaxf(mx.x - mn.x, 1e-4f) * uRep,
                              (p.z - mn.z) / fmaxf(mx.z - mn.z, 1e-4f) * vRep };
        }
        if (fabsf(n.x) > 0.5f) {
            return (Vector2){ (p.z - mn.z) / fmaxf(mx.z - mn.z, 1e-4f) * uRep,
                              (1.0f - (p.y - mn.y) / fmaxf(mx.y - mn.y, 1e-4f)) * vRep };
        }
        return (Vector2){ (p.x - mn.x) / fmaxf(mx.x - mn.x, 1e-4f) * uRep,
                          (1.0f - (p.y - mn.y) / fmaxf(mx.y - mn.y, 1e-4f)) * vRep };
    }
    float s = 1.0f / fmaxf(m->uvMeters, 0.05f);
    if (fabsf(n.y) > 0.5f) return (Vector2){ p.x * s, p.z * s };
    if (fabsf(n.z) > 0.5f) return (Vector2){ p.x * s, -p.y * s };
    return (Vector2){ p.z * s, -p.y * s };
}

static void BuilderBox(Builder *b, int matIdx, Vector3 mn, Vector3 mx, float uRep, float vRep)
{
    float x0 = mn.x, x1 = mx.x, y0 = mn.y, y1 = mx.y, z0 = mn.z, z1 = mx.z;
    Vector3 n;
    Vector3 p0, p1, p2, p3;

    /* +Y */
    n = (Vector3){ 0, 1, 0 };
    p0 = (Vector3){ x0, y1, z1 }; p1 = (Vector3){ x1, y1, z1 }; p2 = (Vector3){ x1, y1, z0 }; p3 = (Vector3){ x0, y1, z0 };
    BuilderQuad(b, p0, p1, p2, p3, n, BoxUV(matIdx, p0, n, mn, mx, uRep, vRep), BoxUV(matIdx, p1, n, mn, mx, uRep, vRep),
                BoxUV(matIdx, p2, n, mn, mx, uRep, vRep), BoxUV(matIdx, p3, n, mn, mx, uRep, vRep));
    /* -Y */
    n = (Vector3){ 0, -1, 0 };
    p0 = (Vector3){ x0, y0, z1 }; p1 = (Vector3){ x0, y0, z0 }; p2 = (Vector3){ x1, y0, z0 }; p3 = (Vector3){ x1, y0, z1 };
    BuilderQuad(b, p0, p1, p2, p3, n, BoxUV(matIdx, p0, n, mn, mx, uRep, vRep), BoxUV(matIdx, p1, n, mn, mx, uRep, vRep),
                BoxUV(matIdx, p2, n, mn, mx, uRep, vRep), BoxUV(matIdx, p3, n, mn, mx, uRep, vRep));
    /* -Z */
    n = (Vector3){ 0, 0, -1 };
    p0 = (Vector3){ x1, y0, z0 }; p1 = (Vector3){ x0, y0, z0 }; p2 = (Vector3){ x0, y1, z0 }; p3 = (Vector3){ x1, y1, z0 };
    BuilderQuad(b, p0, p1, p2, p3, n, BoxUV(matIdx, p0, n, mn, mx, uRep, vRep), BoxUV(matIdx, p1, n, mn, mx, uRep, vRep),
                BoxUV(matIdx, p2, n, mn, mx, uRep, vRep), BoxUV(matIdx, p3, n, mn, mx, uRep, vRep));
    /* +Z */
    n = (Vector3){ 0, 0, 1 };
    p0 = (Vector3){ x0, y0, z1 }; p1 = (Vector3){ x1, y0, z1 }; p2 = (Vector3){ x1, y1, z1 }; p3 = (Vector3){ x0, y1, z1 };
    BuilderQuad(b, p0, p1, p2, p3, n, BoxUV(matIdx, p0, n, mn, mx, uRep, vRep), BoxUV(matIdx, p1, n, mn, mx, uRep, vRep),
                BoxUV(matIdx, p2, n, mn, mx, uRep, vRep), BoxUV(matIdx, p3, n, mn, mx, uRep, vRep));
    /* -X */
    n = (Vector3){ -1, 0, 0 };
    p0 = (Vector3){ x0, y0, z0 }; p1 = (Vector3){ x0, y0, z1 }; p2 = (Vector3){ x0, y1, z1 }; p3 = (Vector3){ x0, y1, z0 };
    BuilderQuad(b, p0, p1, p2, p3, n, BoxUV(matIdx, p0, n, mn, mx, uRep, vRep), BoxUV(matIdx, p1, n, mn, mx, uRep, vRep),
                BoxUV(matIdx, p2, n, mn, mx, uRep, vRep), BoxUV(matIdx, p3, n, mn, mx, uRep, vRep));
    /* +X */
    n = (Vector3){ 1, 0, 0 };
    p0 = (Vector3){ x1, y0, z1 }; p1 = (Vector3){ x1, y0, z0 }; p2 = (Vector3){ x1, y1, z0 }; p3 = (Vector3){ x1, y1, z1 };
    BuilderQuad(b, p0, p1, p2, p3, n, BoxUV(matIdx, p0, n, mn, mx, uRep, vRep), BoxUV(matIdx, p1, n, mn, mx, uRep, vRep),
                BoxUV(matIdx, p2, n, mn, mx, uRep, vRep), BoxUV(matIdx, p3, n, mn, mx, uRep, vRep));
}

static void BuilderStairs(Builder *b, const Brush *br)
{
    int n = br->steps > 0 ? br->steps : 1;
    float x0 = br->min.x, x1 = br->max.x, z0 = br->min.z, z1 = br->max.z;
    float ylo = br->min.y, rise = (br->max.y - br->min.y) / (float)n;
    for (int k = 0; k < n; k++) {
        float top = ylo + (float)(k + 1) * rise;
        Vector3 mn, mx;
        switch (br->highSide) {
            case HIGH_NORTH: {
                float run = (z1 - z0) / (float)n;
                mn = (Vector3){ x0, ylo, z1 - (float)(k + 1) * run };
                mx = (Vector3){ x1, top, z1 - (float)k * run };
                break;
            }
            case HIGH_SOUTH: {
                float run = (z1 - z0) / (float)n;
                mn = (Vector3){ x0, ylo, z0 + (float)k * run };
                mx = (Vector3){ x1, top, z0 + (float)(k + 1) * run };
                break;
            }
            case HIGH_EAST: {
                float run = (x1 - x0) / (float)n;
                mn = (Vector3){ x0 + (float)k * run, ylo, z0 };
                mx = (Vector3){ x0 + (float)(k + 1) * run, top, z1 };
                break;
            }
            default: { /* HIGH_WEST */
                float run = (x1 - x0) / (float)n;
                mn = (Vector3){ x1 - (float)(k + 1) * run, ylo, z0 };
                mx = (Vector3){ x1 - (float)k * run, top, z1 };
                break;
            }
        }
        BuilderBox(b, br->material, mn, mx, 1.0f, 1.0f);
    }
}

/* Convert a Builder into an uploaded raylib Mesh (takes ownership of data). */
static Mesh BuilderToMesh(Builder *b)
{
    Mesh m;
    memset(&m, 0, sizeof(m));
    if (b->count == 0) return m;
    int vc = b->count;
    m.vertexCount = vc;
    m.triangleCount = vc / 3;
    m.vertices = (float *)MemAlloc(sizeof(float) * 3 * (size_t)vc);
    m.normals = (float *)MemAlloc(sizeof(float) * 3 * (size_t)vc);
    m.texcoords = (float *)MemAlloc(sizeof(float) * 2 * (size_t)vc);
    m.tangents = (float *)MemAlloc(sizeof(float) * 4 * (size_t)vc);
    for (int i = 0; i < vc; i++) {
        const WorldVertex *v = &b->v[i];
        m.vertices[i * 3 + 0] = v->pos.x; m.vertices[i * 3 + 1] = v->pos.y; m.vertices[i * 3 + 2] = v->pos.z;
        m.normals[i * 3 + 0] = v->normal.x; m.normals[i * 3 + 1] = v->normal.y; m.normals[i * 3 + 2] = v->normal.z;
        m.texcoords[i * 2 + 0] = v->uv.x; m.texcoords[i * 2 + 1] = v->uv.y;
        m.tangents[i * 4 + 0] = v->tangent.x; m.tangents[i * 4 + 1] = v->tangent.y;
        m.tangents[i * 4 + 2] = v->tangent.z; m.tangents[i * 4 + 3] = v->tangent.w;
    }
    UploadMesh(&m, false);
    return m;
}

/* ------------------------------------------------------------------------- */
/* GPU resources: material objects, static world meshes, door meshes         */
/* ------------------------------------------------------------------------- */
static void FreeWorldGpu(void)
{
    for (int i = 0; i < s_materialCount; i++) {
        if (s_gpu[i].hasMesh) { UnloadMesh(s_gpu[i].mesh); s_gpu[i].hasMesh = false; }
        if (s_gpu[i].init) {
            /* Do NOT UnloadMaterial: it would unload g_texWorld/g_texNormal which are
             * owned by assets.c and shared across reloads. Just release the maps array. */
            free(s_gpu[i].world.maps);
            free(s_gpu[i].prop.maps);
            memset(&s_gpu[i].world, 0, sizeof(Material));
            memset(&s_gpu[i].prop, 0, sizeof(Material));
            s_gpu[i].init = false;
        }
    }
    for (int i = 0; i < s_doorCount; i++) {
        if (s_doors[i].hasLeaf) { UnloadMesh(s_doors[i].leafMesh); s_doors[i].hasLeaf = false; }
        if (s_doors[i].hasSlab) { UnloadMesh(s_doors[i].slabMesh); s_doors[i].hasSlab = false; }
    }
}

static void BuildDoorMeshes(void)
{
    for (int i = 0; i < s_doorCount; i++) {
        Door *d = &s_doors[i];
        if (d->material < 0 || d->material >= s_materialCount) continue;
        Builder b;
        memset(&b, 0, sizeof(b));
        if (d->kind == 0) {
            /* Local leaf: hinge on the Y axis at origin, thickness along local X,
             * leaf width along local +Z, bottom at y = 0. The closed pose maps
             * local +Z onto the wall direction via the draw transform. */
            float dx = d->mx.x - d->mn.x, dz = d->mx.z - d->mn.z;
            float h = d->mx.y - d->mn.y;
            float halfW, thick;
            if (dx >= dz) { halfW = dx * 0.5f; thick = dz; }
            else { halfW = dz * 0.5f; thick = dx; }
            halfW = fmaxf(halfW - 0.01f, 0.05f);
            thick = fmaxf(thick, 0.05f);
            BuilderBox(&b, d->material, (Vector3){ -thick * 0.5f, 0.0f, 0.0f },
                       (Vector3){ thick * 0.5f, h, halfW }, 1.0f, 1.0f);
            d->leafMesh = BuilderToMesh(&b);
            d->hasLeaf = b.count > 0;
        } else {
            float w = d->mx.x - d->mn.x, h = d->mx.y - d->mn.y;
            float uRep = fmaxf(w / 2.2f, 1.0f);
            BuilderBox(&b, d->material, d->mn, d->mx, uRep, 1.0f);
            d->slabMesh = BuilderToMesh(&b);
            d->hasSlab = b.count > 0;
        }
        free(b.v);
    }
}

static void InitMaterialGpu(int i)
{
    MatGpu *g = &s_gpu[i];
    const LevelMaterial *m = &s_materials[i];
    g->init = true;
    g->world = LoadMaterialDefault();
    g->world.shader = g_worldShader;
    g->world.maps[MATERIAL_MAP_DIFFUSE].texture = g_texWorld[m->tex];
    g->world.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    g->world.maps[MATERIAL_MAP_NORMAL].texture = g_texNormal[m->tex];
    g->prop = LoadMaterialDefault();
    g->prop.shader = g_propShader;
    g->prop.maps[MATERIAL_MAP_DIFFUSE].texture = g_texWorld[m->tex];
    g->prop.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    g->prop.maps[MATERIAL_MAP_NORMAL].texture = g_texNormal[m->tex];
}

static void BuildWorldGpu(void)
{
    Builder *builders = (Builder *)calloc((size_t)s_materialCount, sizeof(Builder));
    if (!builders) return;
    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        if (b->material < 0 || b->material >= s_materialCount) continue;
        if (b->kind == BRUSH_BOX) BuilderBox(&builders[b->material], b->material, b->min, b->max, 1.0f, 1.0f);
        else BuilderStairs(&builders[b->material], b);
    }
    int totalVerts = 0;
    for (int i = 0; i < s_materialCount; i++) {
        InitMaterialGpu(i);
        if (builders[i].count > 0) {
            s_gpu[i].mesh = BuilderToMesh(&builders[i]);
            s_gpu[i].hasMesh = true;
            totalVerts += builders[i].count;
        }
        free(builders[i].v);
    }
    free(builders);
    BuildDoorMeshes();
    TraceLog(LOG_INFO, "World meshes built: %d materials, %d vertices", s_materialCount, totalVerts);
}

/* ------------------------------------------------------------------------- */
/* JSON level loader                                                         */
/* ------------------------------------------------------------------------- */
static int RoleFromName(const char *s)
{
    if (strcmp(s, "floor") == 0) return ROLE_FLOOR;
    if (strcmp(s, "ceiling") == 0) return ROLE_CEILING;
    if (strcmp(s, "trim") == 0) return ROLE_TRIM;
    return ROLE_SOLID;
}

static int HighSideFromName(const char *s)
{
    if (strcmp(s, "south") == 0) return HIGH_SOUTH;
    if (strcmp(s, "west") == 0) return HIGH_WEST;
    if (strcmp(s, "east") == 0) return HIGH_EAST;
    return HIGH_NORTH;
}

static void LoadAtmosphere(const JsonValue *root)
{
    const JsonValue *a = Json_Get(root, "atmosphere");
    if (!a) return;
    float v[3];
    if (Json_NumArray(Json_Get(a, "ambientSky"), v, 3) == 3) { s_atmo.ambientSky[0] = v[0]; s_atmo.ambientSky[1] = v[1]; s_atmo.ambientSky[2] = v[2]; }
    if (Json_NumArray(Json_Get(a, "ambientGround"), v, 3) == 3) { s_atmo.ambientGround[0] = v[0]; s_atmo.ambientGround[1] = v[1]; s_atmo.ambientGround[2] = v[2]; }
    if (Json_NumArray(Json_Get(a, "keyDir"), v, 3) == 3) { s_atmo.keyDir[0] = v[0]; s_atmo.keyDir[1] = v[1]; s_atmo.keyDir[2] = v[2]; }
    if (Json_NumArray(Json_Get(a, "keyColor"), v, 3) == 3) { s_atmo.keyColor[0] = v[0]; s_atmo.keyColor[1] = v[1]; s_atmo.keyColor[2] = v[2]; }
    if (Json_NumArray(Json_Get(a, "fogColor"), v, 3) == 3) { s_atmo.fogColor[0] = v[0]; s_atmo.fogColor[1] = v[1]; s_atmo.fogColor[2] = v[2]; }
    s_atmo.fogStart = (float)Json_Num(Json_Get(a, "fogStart"), s_atmo.fogStart);
    s_atmo.fogEnd = (float)Json_Num(Json_Get(a, "fogEnd"), s_atmo.fogEnd);
    s_atmo.fogDensity = (float)Json_Num(Json_Get(a, "fogDensity"), s_atmo.fogDensity);
    s_atmo.exposure = (float)Json_Num(Json_Get(a, "exposure"), s_atmo.exposure);
}

static void LoadMaterialDefs(const JsonValue *root)
{
    const JsonValue *mats = Json_Get(root, "materials");
    int n = Json_Count(mats);
    for (int i = 0; i < n && s_materialCount < MAX_LEVEL_MATERIALS; i++) {
        const char *name = Json_KeyAt(mats, i);
        const JsonValue *m = Json_ValAt(mats, i);
        LevelMaterial *lm = &s_materials[s_materialCount];
        memset(lm, 0, sizeof(*lm));
        snprintf(lm->name, sizeof(lm->name), "%s", name ? name : "unnamed");
        lm->tex = TexIdFromName(Json_Str(Json_Get(m, "texture"), "wall_stone"));
        if (lm->tex < 0) lm->tex = TEX_WALL_STONE;
        lm->roughness = (float)Json_Num(Json_Get(m, "roughness"), 0.82);
        lm->metalness = (float)Json_Num(Json_Get(m, "metalness"), 0.0);
        lm->normalStrength = (float)Json_Num(Json_Get(m, "normalStrength"), 0.0);
        lm->uvMeters = (float)Json_Num(Json_Get(m, "uvMeters"), 2.2);
        lm->emissive = (float)Json_Num(Json_Get(m, "emissive"), 0.0);
        lm->uvFit = Json_Bool(Json_Get(m, "uvFit"), 0) != 0;
        float tint[3] = { 1.0f, 1.0f, 1.0f };
        Json_NumArray(Json_Get(m, "tint"), tint, 3);
        lm->tint[0] = tint[0]; lm->tint[1] = tint[1]; lm->tint[2] = tint[2];
        s_materialCount++;
    }
}

static void LoadBrushes(const JsonValue *root)
{
    const JsonValue *arr = Json_Get(root, "brushes");
    int n = Json_Count(arr);
    for (int i = 0; i < n && s_brushCount < MAX_BRUSHES; i++) {
        const JsonValue *o = Json_At(arr, i);
        Brush *b = &s_brushes[s_brushCount];
        memset(b, 0, sizeof(*b));
        const char *type = Json_Str(Json_Get(o, "type"), "box");
        b->kind = strcmp(type, "stairs") == 0 ? BRUSH_STAIRS : BRUSH_BOX;
        b->role = RoleFromName(Json_Str(Json_Get(o, "role"), "solid"));
        b->min = Vec3FromJson(Json_Get(o, "min"), (Vector3){ 0, 0, 0 });
        b->max = Vec3FromJson(Json_Get(o, "max"), (Vector3){ 1, 1, 1 });
        int mat = FindMaterial(Json_Str(Json_Get(o, "material"), "wall_stone"));
        b->material = mat >= 0 ? mat : 0;
        if (b->kind == BRUSH_BOX && b->max.x < b->min.x) { float t = b->min.x; b->min.x = b->max.x; b->max.x = t; }
        if (b->kind == BRUSH_BOX && b->max.y < b->min.y) { float t = b->min.y; b->min.y = b->max.y; b->max.y = t; }
        if (b->kind == BRUSH_BOX && b->max.z < b->min.z) { float t = b->min.z; b->min.z = b->max.z; b->max.z = t; }
        b->steps = (int)Json_Num(Json_Get(o, "steps"), 12);
        if (b->steps < 1) b->steps = 1;
        b->highSide = HighSideFromName(Json_Str(Json_Get(o, "highSide"), "north"));
        b->collide = Json_Bool(Json_Get(o, "collide"), b->role != ROLE_TRIM ? 1 : 0) != 0;
        snprintf(b->group, sizeof(b->group), "%s", Json_Str(Json_Get(o, "group"), ""));
        s_brushCount++;
    }
}

static void LoadDoors(const JsonValue *root)
{
    const JsonValue *arr = Json_Get(root, "doors");
    int n = Json_Count(arr);
    for (int i = 0; i < n && s_doorCount < MAX_DOORS; i++) {
        const JsonValue *o = Json_At(arr, i);
        Door *d = &s_doors[s_doorCount];
        memset(d, 0, sizeof(*d));
        snprintf(d->id, sizeof(d->id), "%s", Json_Str(Json_Get(o, "id"), "door"));
        snprintf(d->label, sizeof(d->label), "%s", Json_Str(Json_Get(o, "label"), "门"));
        const char *kind = Json_Str(Json_Get(o, "kind"), "wood");
        d->kind = strcmp(kind, "gate") == 0 ? 1 : (strcmp(kind, "secret") == 0 ? 2 : 0);
        d->mn = Vec3FromJson(Json_Get(o, "min"), (Vector3){ 0, 0, 0 });
        d->mx = Vec3FromJson(Json_Get(o, "max"), (Vector3){ 1, 1, 1 });
        int mat = FindMaterial(Json_Str(Json_Get(o, "material"), d->kind == 0 ? "door_wood" : "door_gate"));
        d->material = mat >= 0 ? mat : 0;
        d->swing = (float)Json_Num(Json_Get(o, "swing"), 1.0);
        d->rise = (float)Json_Num(Json_Get(o, "rise"), d->mx.y - d->mn.y);
        float seconds = (float)Json_Num(Json_Get(o, "openSeconds"), d->kind == 1 ? 1.8 : 0.9);
        d->speed = 1.0f / fmaxf(seconds, 0.05f);
        const JsonValue *nc = Json_Get(o, "navCells");
        for (int k = 0; k < Json_Count(nc) && d->navCount < MAX_DOOR_NAV_CELLS; k++) {
            float f[2];
            if (Json_NumArray(Json_At(nc, k), f, 2) == 2) {
                d->navCells[d->navCount][0] = (int)f[0];
                d->navCells[d->navCount][1] = (int)f[1];
                d->navCount++;
            }
        }
        s_doorCount++;
    }
}

static void LoadLights(const JsonValue *root)
{
    const JsonValue *arr = Json_Get(root, "lights");
    int n = Json_Count(arr);
    for (int i = 0; i < n && g_worldLightCount < MAX_WORLD_LIGHTS; i++) {
        const JsonValue *o = Json_At(arr, i);
        const char *style = Json_Str(Json_Get(o, "style"), "fill");
        Vector3 pos = Vec3FromJson(Json_Get(o, "pos"), (Vector3){ 0, 1.5f, 0 });
        float scale = (float)Json_Num(Json_Get(o, "scale"), 1.0);
        float c[3] = { 1.0f, 0.8f, 0.6f };
        Json_NumArray(Json_Get(o, "color"), c, 3);
        bool isBrazier = strcmp(style, "brazier") == 0;
        bool isSconce = strcmp(style, "sconce") == 0;
        Vector3 lightPos = pos;
        if (isSconce || isBrazier) {
            float off = (isBrazier ? 1.15f : 0.95f) * scale;
            lightPos.y += off;
            if (g_torchCount < MAX_TORCHES) {
                Torch *t = &g_torches[g_torchCount];
                t->pos = pos; t->scale = scale; t->brazier = isBrazier;
                t->seed = g_torchCount * 1.73f;
                g_torchCount++;
            }
        }
        WorldLight *L = &g_worldLights[g_worldLightCount];
        L->pos = lightPos;
        L->color = (Vector3){ c[0], c[1], c[2] };
        L->radius = (float)Json_Num(Json_Get(o, "radius"), 8.0);
        L->intensity = (float)Json_Num(Json_Get(o, "intensity"), 1.0);
        L->flicker = (float)Json_Num(Json_Get(o, "flicker"), 0.0);
        L->seed = (float)i * 1.618f + 0.37f;
        L->current = L->intensity;
        g_worldLightCount++;
    }
}

static void LoadProps(const JsonValue *root)
{
    const JsonValue *arr = Json_Get(root, "props");
    int n = Json_Count(arr);
    for (int i = 0; i < n && s_propDefCount < MAX_PROP_DEFS; i++) {
        const JsonValue *o = Json_At(arr, i);
        const char *typeName = Json_Str(Json_Get(o, "type"), "");
        int ti = Content_FindPropType(typeName);
        if (ti < 0) { TraceLog(LOG_WARNING, "Level: unknown prop type '%s'", typeName); continue; }
        const PropTypeDef *pt = &g_propTypes[ti];
        PropDef *pd = &s_propDefs[s_propDefCount++];
        memset(pd, 0, sizeof(*pd));
        pd->type = ti;
        pd->pos = Vec3FromJson(Json_Get(o, "pos"), (Vector3){ 0, 0, 0 });
        pd->size = Vec3FromJson(Json_Get(o, "size"), (Vector3){ pt->size[0], pt->size[1], pt->size[2] });
        pd->material = pt->material >= 0 ? pt->material : 0;
        pd->solid = pt->solid;
        pd->round = pt->shape == 1;
        /* clamp! archetype tint values are documented as 0..1; without clamping a value >1
         * wraps in the unsigned char cast (e.g. 1.12 → 29 blue instead of bright warm). */
        Color defTint = {
            (unsigned char)(ClampF(pt->tint[0], 0.0f, 1.0f) * 255.0f + 0.5f),
            (unsigned char)(ClampF(pt->tint[1], 0.0f, 1.0f) * 255.0f + 0.5f),
            (unsigned char)(ClampF(pt->tint[2], 0.0f, 1.0f) * 255.0f + 0.5f), 255
        };
        pd->tint = TintFromJson(Json_Get(o, "tint"), defTint);
        pd->hp = pt->hp > 0.0f ? pt->hp : -1.0f;
        pd->mat = pt->damageClass;
        pd->lootTable = pt->lootTable;
    }
}

static void LoadPickupDefs(const JsonValue *root)
{
    const JsonValue *arr = Json_Get(root, "pickups");
    int n = Json_Count(arr);
    for (int i = 0; i < n && s_pickupDefCount < MAX_PICKUP_DEFS; i++) {
        const JsonValue *o = Json_At(arr, i);
        const char *id = Json_Str(Json_Get(o, "kind"), "");
        int ki = Content_FindPickup(id);
        if (ki < 0) { TraceLog(LOG_WARNING, "Level: unknown pickup kind '%s'", id); continue; }
        PickupDef *pd = &s_pickupDefs[s_pickupDefCount++];
        pd->kind = ki;
        pd->pos = Vec3FromJson(Json_Get(o, "pos"), (Vector3){ 0, 0, 0 });
    }
}

static void LoadEnemyDefs(const JsonValue *root)
{
    const JsonValue *arr = Json_Get(root, "enemies");
    int n = Json_Count(arr);
    for (int i = 0; i < n && s_enemyDefCount < MAX_ENEMY_SPAWNS; i++) {
        const JsonValue *o = Json_At(arr, i);
        const char *id = Json_Str(Json_Get(o, "type"), "");
        int ti = Content_FindEnemy(id);
        if (ti < 0) { TraceLog(LOG_WARNING, "Level: unknown enemy type '%s'", id); continue; }
        EnemySpawnDef *ed = &s_enemyDefs[s_enemyDefCount++];
        ed->type = ti;
        ed->pos = Vec3FromJson(Json_Get(o, "pos"), (Vector3){ 0, 0, 0 });
        ed->yawDeg = (float)Json_Num(Json_Get(o, "yawDeg"), 0.0);
    }
}

static void LoadZonesAndLandmarks(const JsonValue *root)
{
    const JsonValue *zones = Json_Get(root, "zones");
    int zn = Json_Count(zones);
    for (int i = 0; i < zn && s_zoneCount < MAX_ZONES; i++) {
        const JsonValue *o = Json_At(zones, i);
        ZoneDef *z = &s_zones[s_zoneCount++];
        memset(z, 0, sizeof(*z));
        snprintf(z->name, sizeof(z->name), "%s", Json_Str(Json_Get(o, "name"), ""));
        Vector3 mn = Vec3FromJson(Json_Get(o, "min"), (Vector3){ 0, 0, 0 });
        Vector3 mx = Vec3FromJson(Json_Get(o, "max"), (Vector3){ 0, 0, 0 });
        z->minX = mn.x; z->minZ = mn.z; z->maxX = mx.x; z->maxZ = mx.z;
    }
    const JsonValue *lm = Json_Get(root, "landmarks");
    int ln = Json_Count(lm);
    for (int i = 0; i < ln && s_landmarkCount < MAX_LANDMARKS; i++) {
        const JsonValue *o = Json_At(lm, i);
        LandmarkDef *l = &s_landmarks[s_landmarkCount++];
        memset(l, 0, sizeof(*l));
        const char *kind = Json_Str(Json_Get(o, "kind"), "banner");
        l->kind = strcmp(kind, "portal") == 0 ? LANDMARK_PORTAL : LANDMARK_BANNER;
        l->pos = Vec3FromJson(Json_Get(o, "pos"), (Vector3){ 0, 0, 0 });
        float sz[2] = { 1, 1 };
        Json_NumArray(Json_Get(o, "size"), sz, 2);
        l->w = sz[0]; l->h = sz[1];
        /* Portal is a wall-mounted quad with a fixed facing (0 = facing +Z, the side the
         * player approaches from); banners keep billboard-facing the camera. */
        l->yawDeg = (float)Json_Num(Json_Get(o, "yawDeg"), 0.0);
        l->trigger = Vec3FromJson(Json_Get(o, "trigger"), l->pos);
        l->triggerRadius = (float)Json_Num(Json_Get(o, "triggerRadius"), 1.0);
    }
}

bool World_LoadLevel(const char *path)
{
    long size = 0;
    char *text = Json_ReadFile(path, &size);
    if (!text) {
        TraceLog(LOG_ERROR, "Level: cannot read %s", path);
        return false;
    }
    JsonValue *root = Json_Parse(text);
    free(text);
    if (!root) {
        TraceLog(LOG_ERROR, "Level: JSON parse error in %s", path);
        return false;
    }
    const char *format = Json_Str(Json_Get(root, "format"), "");
    if (strcmp(format, "obsidian-keep-level") != 0 || (int)Json_Num(Json_Get(root, "version"), 0) != 2) {
        TraceLog(LOG_WARNING, "Level: unexpected format/version in %s", path);
    }

    FreeWorldGpu();
    s_materialCount = 0;
    s_brushCount = 0;
    s_doorCount = 0;
    s_zoneCount = 0;
    s_landmarkCount = 0;
    s_propDefCount = 0;
    s_pickupDefCount = 0;
    s_enemyDefCount = 0;
    g_worldLightCount = 0;
    g_torchCount = 0;
    s_levelLoaded = false;

    LoadAtmosphere(root);
    LoadMaterialDefs(root);
    for (int i = 0; i < g_propTypeCount; i++) {
        g_propTypes[i].material = FindMaterial(g_propTypes[i].materialName);
        if (g_propTypes[i].material < 0) {
            TraceLog(LOG_WARNING, "Content: prop type '%s' references unknown material '%s'", g_propTypes[i].id, g_propTypes[i].materialName);
            g_propTypes[i].material = 0;
        }
    }
    LoadBrushes(root);
    LoadDoors(root);
    LoadLights(root);
    LoadProps(root);
    LoadPickupDefs(root);
    LoadEnemyDefs(root);
    LoadZonesAndLandmarks(root);

    const JsonValue *sp = Json_Get(root, "spawn");
    s_spawnPos = Vec3FromJson(Json_Get(sp, "pos"), (Vector3){ 42.9f, 0.0f, 70.84f });
    s_spawnYaw = (float)Json_Num(Json_Get(sp, "yawDeg"), 0.0) * DEG2RAD;

    Json_Free(root);

    if (s_materialCount == 0 || s_brushCount == 0) {
        TraceLog(LOG_ERROR, "Level: empty level data in %s", path);
        return false;
    }

    BuildWorldGpu();
    World_RebuildNav();
    s_levelLoaded = true;
    TraceLog(LOG_INFO, "Level loaded: %d materials, %d brushes, %d doors, %d lights, %d prop defs, %d pickups, %d enemies",
             s_materialCount, s_brushCount, s_doorCount, g_worldLightCount, s_propDefCount, s_pickupDefCount, s_enemyDefCount);
    return true;
}

/* ------------------------------------------------------------------------- */
/* Navigation grid (BFS only) — derived from geometry + doors + props        */
/* ------------------------------------------------------------------------- */
bool World_InBounds(int cx, int cy)
{
    return cx >= 0 && cy >= 0 && cx < MAP_W && cy < MAP_H;
}

bool World_NavBlocked(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return true;
    return s_navBlocked[cx][cy];
}

void World_RebuildNav(void)
{
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            float px = ((float)x + 0.5f) * CELL;
            float pz = ((float)y + 0.5f) * CELL;
            bool found = false;
            float gy = World_GroundY(px, pz, 30.0f, &found);
            bool blocked = !found;
            if (!blocked) {
                /* walls / closed doors / solid props in the body's vertical range */
                blocked = World_BlockedAt3D(px, pz, 0.30f, gy + PLAYER_STEP_HEIGHT, gy + PLAYER_BODY_HEIGHT);
            }
            if (!blocked) {
                for (int d = 0; d < s_doorCount && !blocked; d++) {
                    if (!DoorBlocks(d)) continue;
                    for (int k = 0; k < s_doors[d].navCount; k++) {
                        if (s_doors[d].navCells[k][0] == x && s_doors[d].navCells[k][1] == y) { blocked = true; break; }
                    }
                }
            }
            s_navBlocked[x][y] = blocked;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Dynamic doors                                                             */
/* ------------------------------------------------------------------------- */
int World_DoorCount(void) { return s_doorCount; }

int World_FindDoor(const char *id)
{
    for (int i = 0; i < s_doorCount; i++) if (strcmp(s_doors[i].id, id) == 0) return i;
    return -1;
}

bool World_DoorIsOpen(int idx)
{
    if (idx < 0 || idx >= s_doorCount) return false;
    return s_doors[idx].opening || s_doors[idx].opened;
}

bool World_DoorIsFullyOpen(int idx)
{
    return idx >= 0 && idx < s_doorCount && s_doors[idx].opened;
}

bool World_DoorIsClosed(int idx)
{
    return idx >= 0 && idx < s_doorCount && DoorBlocks(idx);
}

bool World_DoorIsGate(int idx)
{
    return idx >= 0 && idx < s_doorCount && s_doors[idx].kind == 1;
}

const char *World_DoorId(int idx)
{
    return (idx >= 0 && idx < s_doorCount) ? s_doors[idx].id : "";
}

const char *World_DoorLabel(int idx)
{
    return (idx >= 0 && idx < s_doorCount) ? s_doors[idx].label : "";
}

Vector3 World_DoorCenter(int idx)
{
    if (idx < 0 || idx >= s_doorCount) return (Vector3){ 0, 0, 0 };
    const Door *d = &s_doors[idx];
    return (Vector3){ (d->mn.x + d->mx.x) * 0.5f, (d->mn.y + d->mx.y) * 0.5f, (d->mn.z + d->mx.z) * 0.5f };
}

void World_OpenDoor(int idx)
{
    if (idx < 0 || idx >= s_doorCount) return;
    Door *d = &s_doors[idx];
    if (!DoorBlocks(idx)) return;
    d->opening = true;
    d->progress = 0.0f;
    World_RebuildNav();   /* door no longer blocks pathfinding while it swings open */
}

void World_UpdateDoors(float dt)
{
    for (int i = 0; i < s_doorCount; i++) {
        Door *d = &s_doors[i];
        if (!d->opening) continue;
        d->progress += dt * d->speed;
        if (d->progress >= 1.0f) {
            d->progress = 1.0f;
            d->opening = false;
            d->opened = true;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Ray casting                                                               */
/* ------------------------------------------------------------------------- */
static bool RayBox(Vector3 o, Vector3 d, Vector3 mn, Vector3 mx, float maxT, float *tOut, Vector3 *nOut)
{
    float tmin = 0.0f, tmax = maxT;
    int axis = -1;
    float nsign = 0.0f;
    for (int a = 0; a < 3; a++) {
        float oo = VComp(o, a), dd = VComp(d, a), lo = VComp(mn, a), hi = VComp(mx, a);
        if (fabsf(dd) < 1e-8f) {
            if (oo < lo || oo > hi) return false;
            continue;
        }
        float t1 = (lo - oo) / dd, t2 = (hi - oo) / dd;
        float ns = dd > 0.0f ? -1.0f : 1.0f;
        if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
        if (t1 > tmin) { tmin = t1; axis = a; nsign = ns; }
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return false;
    }
    if (axis < 0 || tmin <= 0.0005f || tmin >= maxT) return false;
    Vector3 n = { 0, 0, 0 };
    VSetComp(&n, axis, nsign);
    *tOut = tmin;
    if (nOut) *nOut = n;
    return true;
}

static float RaycastProps(Vector3 o, Vector3 d, float maxDist, int *outIndex, Vector3 *outNormal)
{
    float best = maxDist;
    int bestIdx = -1;
    Vector3 bestN = { 0, 0, 0 };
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
            if (y >= p->pos.y && y <= p->pos.y + p->size.y) {
                best = t; bestIdx = i;
                Vector3 n = { ox + d.x * t, 0.0f, oz + d.z * t };
                float nl = sqrtf(n.x * n.x + n.z * n.z);
                if (nl > 1e-5f) { n.x /= nl; n.z /= nl; }
                bestN = n;
            }
        } else {
            Vector3 mn = { p->pos.x - p->size.x * 0.5f, p->pos.y, p->pos.z - p->size.z * 0.5f };
            Vector3 mx = { p->pos.x + p->size.x * 0.5f, p->pos.y + p->size.y, p->pos.z + p->size.z * 0.5f };
            float t; Vector3 n;
            if (RayBox(o, d, mn, mx, best, &t, &n) && t < best) { best = t; bestIdx = i; bestN = n; }
        }
    }
    if (outIndex) *outIndex = bestIdx;
    if (outNormal) *outNormal = bestN;
    return best;
}

float World_RaycastFull(Vector3 origin, Vector3 dir, float maxDist, WorldHit *out)
{
    float len = Vector3Length(dir);
    if (len < 1e-7f) {
        if (out) memset(out, 0, sizeof(*out));
        return maxDist;
    }
    Vector3 d = Vector3Scale(dir, 1.0f / len);
    float best = maxDist;
    Vector3 bestN = { 0, 0, 0 };
    bool bestWall = false;
    int bestProp = -1, bestDoor = -1;

    for (int i = 0; i < s_brushCount; i++) {
        const Brush *b = &s_brushes[i];
        if (!b->collide) continue;
        float t; Vector3 n;
        if (b->kind == BRUSH_BOX) {
            if (!RayBox(origin, d, b->min, b->max, best, &t, &n) || t >= best) continue;
        } else {
            if (!RayStairs(b, origin, d, best, &t, &n) || t >= best) continue;
        }
        best = t; bestN = n; bestWall = fabsf(n.y) < 0.7f;
        bestProp = -1; bestDoor = -1;
    }
    for (int i = 0; i < s_doorCount; i++) {
        if (!DoorBlocks(i)) continue;
        float t; Vector3 n;
        if (RayBox(origin, d, s_doors[i].mn, s_doors[i].mx, best, &t, &n) && t < best) {
            best = t; bestN = n; bestWall = true; bestProp = -1; bestDoor = i;
        }
    }
    {
        int pi = -1; Vector3 pn = { 0, 0, 0 };
        float tp = RaycastProps(origin, d, best, &pi, &pn);
        if (pi >= 0 && tp < best) {
            best = tp; bestN = pn; bestWall = true; bestDoor = -1; bestProp = pi;
        }
    }

    bool hit = best < maxDist;
    if (out) {
        memset(out, 0, sizeof(*out));
        out->hit = hit;
        out->dist = hit ? best : maxDist;
        out->normal = hit ? bestN : (Vector3){ 0, 0, 0 };
        out->wall = hit && bestWall;
        out->propIndex = hit ? bestProp : -1;
        out->doorIndex = hit ? bestDoor : -1;
    }
    return hit ? best : maxDist;
}

float World_RaycastEx(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal, int *outProp)
{
    WorldHit h;
    float t = World_RaycastFull(origin, dir, maxDist, &h);
    if (outHit) *outHit = h.hit;
    if (outWall) *outWall = h.wall;
    if (outNormal) *outNormal = h.normal;
    if (outProp) *outProp = h.propIndex;
    return t;
}

float World_Raycast(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal)
{
    return World_RaycastEx(origin, dir, maxDist, outHit, outWall, outNormal, NULL);
}

float World_RaycastWalls(Vector3 origin, Vector3 dir, float maxDist, bool *outHit)
{
    WorldHit h;
    float t = World_RaycastFull(origin, dir, maxDist, &h);
    if (outHit) *outHit = h.hit;
    return t;
}

bool World_HasLOS(Vector3 a, Vector3 b)
{
    Vector3 d = Vector3Subtract(b, a);
    float len = Vector3Length(d);
    if (len < 0.05f) return true;
    d = Vector3Scale(d, 1.0f / len);
    WorldHit h;
    World_RaycastFull(a, d, len - 0.05f, &h);
    return !h.hit;
}

/* ------------------------------------------------------------------------- */
/* Destructible props                                                        */
/* ------------------------------------------------------------------------- */
void World_DamageProp(int idx, float dmg, Vector3 hitPos, Vector3 dir)
{
    if (idx < 0 || idx >= g_propCount) return;
    Prop *p = &g_props[idx];
    if (p->hp <= 0.0f) return;
    p->hp -= dmg;
    p->shake = 0.16f;
    if (p->hp > 0.0f) return;

    p->hp = 0.0f;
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
    Assets_PlaySfxPitch(metal ? SFX_BARREL_BREAK : SFX_CRATE_BREAK, 0.9f, pitch);
    Level_OnPropDestroyed(p, centre);
}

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

/* ------------------------------------------------------------------------- */
/* Rendering: dynamic lighting uniforms, world batches, doors, props         */
/* ------------------------------------------------------------------------- */
void World_SetupShader(Shader sh, const Camera3D *cam, float time)
{
    const Atmosphere *a = &s_atmo;
    USetVec3(sh, "fogColor", a->fogColor);
    USetFloat(sh, "fogStart", a->fogStart);
    USetFloat(sh, "fogEnd", a->fogEnd);
    USetFloat(sh, "fogDensity", a->fogDensity);
    USetFloat(sh, "exposure", a->exposure);
    USetVec3(sh, "ambientSky", a->ambientSky);
    USetVec3(sh, "ambientGround", a->ambientGround);
    USetVec3(sh, "keyDir", a->keyDir);
    USetVec3(sh, "keyColor", a->keyColor);
    float cp[3] = { cam ? cam->position.x : 0.0f, cam ? cam->position.y : 0.0f, cam ? cam->position.z : 0.0f };
    USetVec3(sh, "cameraPos", cp);
    float white[4] = { 1, 1, 1, 1 };
    USetVec4(sh, "tint", white);

    /* Select up to MAX_GPU_LIGHTS lights: all of them when they fit (current level has 48),
     * otherwise the nearest ones to the camera. */
    int count = g_worldLightCount;
    int chosen[MAX_GPU_LIGHTS];
    int nc = 0;
    if (count <= MAX_GPU_LIGHTS) {
        for (int i = 0; i < count; i++) chosen[nc++] = i;
    } else {
        static bool used[MAX_WORLD_LIGHTS];
        memset(used, 0, sizeof(used));
        for (int k = 0; k < MAX_GPU_LIGHTS; k++) {
            int best = -1; float bd = 1e30f;
            for (int i = 0; i < count; i++) {
                if (used[i]) continue;
                float dx = g_worldLights[i].pos.x - cp[0];
                float dy = g_worldLights[i].pos.y - cp[1];
                float dz = g_worldLights[i].pos.z - cp[2];
                float d = dx * dx + dy * dy + dz * dz;
                if (d < bd) { bd = d; best = i; }
            }
            if (best < 0) break;
            used[best] = true;
            chosen[nc++] = best;
        }
    }
    float posRadius[MAX_GPU_LIGHTS][4];
    float colInt[MAX_GPU_LIGHTS][4];
    for (int k = 0; k < nc; k++) {
        WorldLight *L = &g_worldLights[chosen[k]];
        float f = 1.0f + L->flicker * (0.55f * sinf(time * 11.3f + L->seed * 3.1f) + 0.45f * sinf(time * 6.7f + L->seed * 1.7f));
        L->current = L->intensity * f;
        posRadius[k][0] = L->pos.x; posRadius[k][1] = L->pos.y; posRadius[k][2] = L->pos.z; posRadius[k][3] = L->radius;
        colInt[k][0] = L->color.x * L->current; colInt[k][1] = L->color.y * L->current; colInt[k][2] = L->color.z * L->current; colInt[k][3] = 0.0f;
    }
    USetInt(sh, "lightCount", nc);
    int locPos = ULoc(sh, "lightPosRadius");
    if (locPos >= 0 && nc > 0) SetShaderValueV(sh, locPos, posRadius, SHADER_UNIFORM_VEC4, nc);
    int locCol = ULoc(sh, "lightColor");
    if (locCol >= 0 && nc > 0) SetShaderValueV(sh, locCol, colInt, SHADER_UNIFORM_VEC4, nc);
}

void World_SetShaderFogDensity(Shader sh, float density)
{
    USetFloat(sh, "fogDensity", density);
}

static void SetMaterialUniforms(Shader sh, int matIdx, const Color *propTint)
{
    if (matIdx < 0 || matIdx >= s_materialCount) return;
    const LevelMaterial *m = &s_materials[matIdx];
    float tr = m->tint[0], tg = m->tint[1], tb = m->tint[2];
    if (propTint) {
        tr *= propTint->r / 255.0f; tg *= propTint->g / 255.0f; tb *= propTint->b / 255.0f;
    }
    float tint[4] = { tr, tg, tb, 1.0f };
    float params[4] = { m->roughness, m->metalness, m->normalStrength, m->emissive };
    USetVec4(sh, "tint", tint);
    USetVec4(sh, "matParams", params);
}

void World_DrawBatches(void)
{
    for (int i = 0; i < s_materialCount; i++) {
        if (!s_gpu[i].hasMesh) continue;
        SetMaterialUniforms(g_worldShader, i, NULL);
        DrawMesh(s_gpu[i].mesh, s_gpu[i].world, MatrixIdentity());
    }
}

void World_DrawDoors(void)
{
    const float OPEN_ANGLE = 1.86f;   /* ~106 degrees */
    for (int i = 0; i < s_doorCount; i++) {
        const Door *d = &s_doors[i];
        if (d->material < 0 || d->material >= s_materialCount) continue;
        float e = d->progress * d->progress * (3.0f - 2.0f * d->progress);
        SetMaterialUniforms(g_worldShader, d->material, NULL);
        if (d->kind == 0 && d->hasLeaf) {
            float dx = d->mx.x - d->mn.x, dz = d->mx.z - d->mn.z;
            float theta = OPEN_ANGLE * e * (d->swing >= 0.0f ? 1.0f : -1.0f);
            Matrix A, B;
            if (dx >= dz) {
                /* leaves span X, door plane normal is Z */
                float cx = (d->mn.x + d->mx.x) * 0.5f;
                float cz = (d->mn.z + d->mx.z) * 0.5f;
                A = MatrixMultiply(MatrixRotateY(PI_F * 0.5f - theta), MatrixTranslate(d->mn.x, d->mn.y, cz));
                B = MatrixMultiply(MatrixRotateY(-PI_F * 0.5f + theta), MatrixTranslate(d->mx.x, d->mn.y, cz));
            } else {
                /* leaves span Z, door plane normal is X */
                float cx = (d->mn.x + d->mx.x) * 0.5f;
                float cz = (d->mn.z + d->mx.z) * 0.5f;
                A = MatrixMultiply(MatrixRotateY(theta), MatrixTranslate(cx, d->mn.y, d->mn.z));
                B = MatrixMultiply(MatrixRotateY(PI_F - theta), MatrixTranslate(cx, d->mn.y, d->mx.z));
            }
            DrawMesh(d->leafMesh, s_gpu[d->material].world, A);
            DrawMesh(d->leafMesh, s_gpu[d->material].world, B);
        } else if (d->hasSlab) {
            Matrix T = MatrixTranslate(0.0f, e * d->rise, 0.0f);
            DrawMesh(d->slabMesh, s_gpu[d->material].world, T);
        }
    }
}

/*
 * EnsurePropMeshes —— 懒加载道具用的两个单位基本体：立方体（木箱 / 长椅 / 石台…）与
 * 圆柱（油桶 / 火盆底座 / 火盆）。顺便记录网格的真实局部包围盒。
 */
static void EnsurePropMeshes(void)
{
    if (!s_cubeInit) {
        s_cubeMesh = GenMeshCube(1.0f, 1.0f, 1.0f);
        s_cubeBounds = GetMeshBoundingBox(s_cubeMesh);
        s_cubeInit = true;
    }
    if (!s_barrelInit) {
        s_barrelMesh = GenMeshCylinder(0.5f, 1.0f, 16);
        s_barrelBounds = GetMeshBoundingBox(s_barrelMesh);
        s_barrelInit = true;
    }
}

/*
 * PropMeshYOffset —— 单位道具网格按 size.y 缩放后，为让「网格最低点」正好等于
 * Prop.pos.y（道具逻辑约定：pos.y 是底面高度）所需的 Y 平移量。
 *
 * 踩坑（v2.2）：raylib 的两个基本体 pivot 不一致——GenMeshCube 居中（局部 y ∈ [-0.5, 0.5]），
 * 而 GenMeshCylinder 的底面就在 y=0（局部 y ∈ [0, 1]，并非居中）。之前所有道具统一按
 * 「居中 + size.y*0.5」平移，结果圆柱类道具（油桶、火盆底座、火盆）整体悬空半个身高，
 * 火苗的暗红色尾焰则从下面露出来，看起来像「火盆下面挂了红条」。
 * 现在直接读取网格真实包围盒求 pivot，不再对任何网格的局部原点做假设。
 */
static float PropMeshYOffset(bool round, float sizeY)
{
    EnsurePropMeshes();
    float minY = round ? s_barrelBounds.min.y : s_cubeBounds.min.y;
    return -minY * sizeY;
}

/*
 * World_PropVisualYRange —— 内置基本体道具「实际绘制出来的」世界 Y 范围（底面 / 顶面）。
 * 与 World_DrawProps 共用同一套网格包围盒 + 平移量；回归测试用它确认视觉底面与逻辑
 * 脚底 p->pos.y 一致（曾出现圆柱道具悬空 0.5*size.y）。导入模型的 prop 不走这套，
 * 此处返回 false。p 为空也返回 false。
 */
bool World_PropVisualYRange(const Prop *p, float *outMinY, float *outMaxY)
{
    if (!p) return false;
    EnsurePropMeshes();
    const BoundingBox *bb = p->round ? &s_barrelBounds : &s_cubeBounds;
    float ty = p->pos.y + PropMeshYOffset(p->round, p->size.y);
    if (outMinY) *outMinY = ty + bb->min.y * p->size.y;
    if (outMaxY) *outMaxY = ty + bb->max.y * p->size.y;
    return true;
}

void World_DrawProps(void)
{
    EnsurePropMeshes();
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (p->hp == 0.0f) continue;
        /* Optional imported 3D model appearance (assets3d interface): props.json prototype
         * sets "model": "<id>"; collision / support still use the prop's solid/shape/size.
         * If the model is missing or fails to load, fall back to the built-in primitive. */
        if (p->type >= 0 && p->type < g_propTypeCount && g_propTypes[p->type].modelIndex >= 0) {
            const PropTypeDef *pt = &g_propTypes[p->type];
            float modelJit = p->shake > 0.0f ? sinf(p->shake * 160.0f) * p->shake * 0.12f : 0.0f;
            Vector3 mp = { p->pos.x + modelJit, p->pos.y, p->pos.z - modelJit * 0.6f };
            if (Assets3D_DrawById(pt->modelIndex, mp, pt->modelYawDeg, pt->modelScale, p->tint)) continue;
        }
        int matIdx = p->material;
        if (matIdx < 0 || matIdx >= s_materialCount) continue;
        float jit = p->shake > 0.0f ? sinf(p->shake * 160.0f) * p->shake * 0.12f : 0.0f;
        /* The cylinder mesh rests on y=0 while the cube is centered: use the mesh's
         * real bounds (see PropMeshYOffset) so the visual bottom always sits on pos.y. */
        float ty = p->pos.y + PropMeshYOffset(p->round, p->size.y);
        Matrix mat = MatrixMultiply(MatrixScale(p->size.x, p->size.y, p->size.z),
                                    MatrixTranslate(p->pos.x + jit, ty, p->pos.z - jit * 0.6f));
        SetMaterialUniforms(g_propShader, matIdx, &p->tint);
        float psize[3] = { p->size.x, p->size.y, p->size.z };
        int locSize = ULoc(g_propShader, "propSize");
        if (locSize >= 0) SetShaderValue(g_propShader, locSize, psize, SHADER_UNIFORM_VEC3);
        float localMap = p->round ? 0.0f : 1.0f;
        USetFloat(g_propShader, "localMap", localMap);
        DrawMesh(p->round ? s_barrelMesh : s_cubeMesh, s_gpu[matIdx].prop, mat);
    }
}

/* ------------------------------------------------------------------------- */
/* Ground contact shadows (soft radial blobs; alpha blended, no depth write)  */
/* ------------------------------------------------------------------------- */
void World_DrawGroundShadows(void)
{
    static Mesh quad;
    static Material mat;
    static bool init = false;
    static int strengthLoc = -1;
    if (!init) {
        init = true;
        const float v[4][3] = { { -1, 0, -1 }, { 1, 0, -1 }, { 1, 0, 1 }, { -1, 0, 1 } };
        const float uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        memset(&quad, 0, sizeof(quad));
        quad.vertexCount = 6;
        quad.triangleCount = 2;
        quad.vertices = (float *)MemAlloc(sizeof(float) * 3 * 6);
        quad.texcoords = (float *)MemAlloc(sizeof(float) * 2 * 6);
        for (int k = 0; k < 6; k++) {
            int j = idx[k];
            quad.vertices[k * 3 + 0] = v[j][0]; quad.vertices[k * 3 + 1] = v[j][1]; quad.vertices[k * 3 + 2] = v[j][2];
            quad.texcoords[k * 2 + 0] = uv[j][0]; quad.texcoords[k * 2 + 1] = uv[j][1];
        }
        UploadMesh(&quad, false);
        mat = LoadMaterialDefault();
        mat.shader = g_shadowShader;
        strengthLoc = GetShaderLocation(g_shadowShader, "strength");
    }
    if (strengthLoc < 0) return;
    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (p->hp == 0.0f) continue;
        bool atGround = p->solid || p->round;   /* brazier bases are non-solid but grounded; bowls are elevated */
        if (!atGround) continue;
        bool found = false;
        float gy = World_GroundY(p->pos.x, p->pos.z, p->pos.y + 0.06f, &found);
        if (!found || fabsf(gy - p->pos.y) > 0.08f) continue;
        float rx = fmaxf(p->size.x * 0.68f + 0.10f, 0.30f);
        float rz = fmaxf(p->size.z * 0.68f + 0.10f, 0.30f);
        float strength = p->solid ? 0.42f : 0.28f;
        SetShaderValue(g_shadowShader, strengthLoc, &strength, SHADER_UNIFORM_FLOAT);
        Matrix m = MatrixMultiply(MatrixScale(rx, 1.0f, rz), MatrixTranslate(p->pos.x, gy + 0.014f, p->pos.z));
        DrawMesh(quad, mat, m);
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &g_enemies[i];
        if (!e->active || e->state == EST_DEAD) continue;
        bool found = false;
        float gy = World_GroundY(e->pos.x, e->pos.z, e->pos.y + 0.08f, &found);
        if (!found || fabsf(gy - e->pos.y) > 0.35f) continue;
        /* v2.4：3D 僵尸的接地阴影按碰撞半径缩放（旧版按精灵 scale 估算 0.5*scale）。 */
        float r = fmaxf(0.42f, e->radius * 1.55f);
        float strength = e->scale > 1.2f ? 0.44f : 0.36f;
        SetShaderValue(g_shadowShader, strengthLoc, &strength, SHADER_UNIFORM_FLOAT);
        Matrix m = MatrixMultiply(MatrixScale(r, 1.0f, r), MatrixTranslate(e->pos.x, gy + 0.016f, e->pos.z));
        DrawMesh(quad, mat, m);
    }
    rlEnableDepthMask();
    EndBlendMode();
}

/* ------------------------------------------------------------------------- */
/* Data accessors                                                            */
/* ------------------------------------------------------------------------- */
const Atmosphere *World_Atmosphere(void) { return &s_atmo; }
Vector3 World_SpawnPos(void) { return s_spawnPos; }
float World_SpawnYaw(void) { return s_spawnYaw; }
int World_PropDefCount(void) { return s_propDefCount; }
const PropDef *World_PropDefAt(int i) { return (i >= 0 && i < s_propDefCount) ? &s_propDefs[i] : NULL; }
int World_PickupDefCount(void) { return s_pickupDefCount; }
const PickupDef *World_PickupDefAt(int i) { return (i >= 0 && i < s_pickupDefCount) ? &s_pickupDefs[i] : NULL; }
int World_EnemySpawnCount(void) { return s_enemyDefCount; }
const EnemySpawnDef *World_EnemySpawnAt(int i) { return (i >= 0 && i < s_enemyDefCount) ? &s_enemyDefs[i] : NULL; }
int World_LandmarkCount(void) { return s_landmarkCount; }
const LandmarkDef *World_LandmarkAt(int i) { return (i >= 0 && i < s_landmarkCount) ? &s_landmarks[i] : NULL; }

const char *World_ZoneName(Vector3 pos)
{
    for (int i = 0; i < s_zoneCount; i++) {
        const ZoneDef *z = &s_zones[i];
        if (pos.x >= z->minX && pos.x < z->maxX && pos.z >= z->minZ && pos.z < z->maxZ) return z->name;
    }
    return "古堡大厅";
}

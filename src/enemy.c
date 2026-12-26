/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 敌人 AI 与精灵动画（src/enemy.c）
 * =============================================================================
 *
 *  敌人三类（EnemyType → s_defs[] 属性表）：
 *    ENEMY_GUARD      守卫        48 HP，速度 2.25，2 连发，得分 100
 *    ENEMY_ELITE      精锐守卫    84 HP，速度 2.65，3 连发，得分 250
 *    ENEMY_INQUISITOR 审判官(BOSS) 380 HP，体型 1.72×，5 连发，得分 1000
 *  所有敌人共用同一套 8 方向精灵图集（守卫用 g_texEnemyGuard，精锐 / 审判官用
 *  g_texEnemyElite），Enemy_GetFrame 按「朝向相对相机 yaw」+ 状态 + 行走帧选格。
 *
 *  AI 状态机（EnemyState）：
 *    EST_IDLE   原地左右张望（homeYaw ± 0.28rad）；玩家进入视野（hasLOS 且距离
 *               < sightRange）或贴脸 2.6m 内，或听到枪声（Enemy_AlertNoise）→ CHASE；
 *    EST_CHASE  有视线且在攻击距离内：站定等待 fireCooldown 结束 → ATTACK；
 *               有视线但太远：朝玩家直线走；无视线：沿 BFS 距离场（Enemy_RebuildField，
 *               以玩家所在格为源点）走向值最小的相邻格；被卡住时侧向绕行；
 *               同时用软分离力避免与同伴重叠；
 *    EST_ATTACK 先瞄准 aimTime，再按 shotInterval 连发 burstCount 发后回 CHASE（进入冷却）；
 *               期间若失去视线且距离 > 2.2m 立即回 CHASE；
 *    EST_PAIN   受击硬直（爆头 0.34s / 普通 0.24s，审判官 0.22s），打断点射，结束后回 CHASE；
 *    EST_DYING  0.62s 倒地动画（帧 5,0..5），完成后转 DEAD；
 *    EST_DEAD   尸体帧（5,5），不再更新。
 *  玩家阵亡后全体强制回到 IDLE 并恢复出生朝向（"驻军解散"）。
 *
 *  命中判定（玩家打敌人）：
 *    Enemy_Raycast —— 每个敌人视为竖直圆柱（半径 radius+0.06，高 height），沿射线求交；
 *    命中高度 > 身高 80% 判为爆头（outHead = true），由 player.c 乘爆头倍率。
 *  敌人开火（EnemyFireShot）：
 *    从敌人眼睛（身高 82%）朝玩家胸口发射，散布为三角分布（多数准、偶尔偏），
 *    World_Raycast 求墙/道具阻挡距离，再用 RayHitsPlayer（玩家竖直圆柱，蹲下 1.38m /
 *    站立 1.82m）判断是否命中；命中则 Player_Damage（距离 > 22m 衰减到 72%），
 *    无论命中与否都生成曳光、火花 / 弹孔、枪口火光与枪声。
 *
 *  死亡（Enemy_TakeDamage 中 hp<=0）：
 *    立即进入 DYING、kills++、score += 得分、播放死亡音效（审判官音高 0.62）、
 *    血雾、Pickup_DropLoot 掉落、审判官额外弹提示"审判官倒下了！"。
 *
 *  调用关系：
 *    Level_ReloadLayoutAndSpawn → Enemy_ResetAll / Enemy_Spawn
 *    Game_Update（STATE_PLAYING）→ Enemy_UpdateAll(dt)
 *    Player ResolveFiring → Enemy_Raycast → Enemy_TakeDamage
 *    Player FireWeapon → Enemy_AlertNoise（枪声惊动附近 IDLE 敌人）
 *    Render_Frame → Enemy_GetFrame / Enemy_GetTexture 绘制精灵
 *    QA / 测试 → Enemy_GetBoss
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Enemy g_enemies[MAX_ENEMIES];
int g_enemyCount = 0;

typedef struct EnemyDef {
    const char *nameCN;
    float hp;
    float speed;
    float scale;
    float attackRange;
    float sightRange;
    float damage;
    float cooldown;        /* pause between bursts */
    float aimTime;         /* time spent aiming before the first shot */
    float shotInterval;    /* time between shots inside a burst */
    int burst;
    float spreadDeg;
    float alertVol;
    int score;
} EnemyDef;

/*
 * s_defs —— 三种敌人的属性表（下标 = EnemyType）：
 *   nameCN 中文名；hp 生命；speed 移速(m/s)；scale 体型倍率（同时放大半径/身高/伤害范围）；
 *   attackRange 开火距离；sightRange 待机发现距离；damage 单发伤害；
 *   cooldown 两轮点射间冷却；aimTime 第一发前瞄准时间；shotInterval 点射内间隔；
 *   burst 点射发数；spreadDeg 散布(度)；alertVol 警觉/开火音量基准；score 击杀得分。
 */
static const EnemyDef s_defs[3] = {
    /* ENEMY_GUARD */
    { "守卫", 48.0f, 2.25f, 1.00f, 15.0f, 15.5f, 7.0f, 1.55f, 0.42f, 0.30f, 2, 4.2f, 0.62f, 100 },
    /* ENEMY_ELITE */
    { "精锐守卫", 84.0f, 2.65f, 1.08f, 19.0f, 18.0f, 11.0f, 1.30f, 0.36f, 0.20f, 3, 3.2f, 0.72f, 250 },
    /* ENEMY_INQUISITOR (boss) */
    { "审判官", 380.0f, 2.15f, 1.72f, 23.0f, 22.0f, 15.0f, 1.10f, 0.48f, 0.15f, 5, 3.4f, 0.95f, 1000 }
};

/* RandF —— [a,b) 随机浮点（本文件内部工具） */
static float RandF(float a, float b)
{
    return a + (b - a) * ((float)rand() / (float)RAND_MAX);
}

/* ClampF —— 浮点夹取 */
static float ClampF(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* WrapAngle —— 把弧度角折回 (-PI, PI]，供朝向差 / 相对角计算使用 */
static float WrapAngle(float a)
{
    while (a > PI_F) a -= TAU;
    while (a < -PI_F) a += TAU;
    return a;
}

/* Yaw convention: 0 = north (-Z), positive turns clockwise towards east (+X). */
/*
 * YawTo —— 从 from 指向 to 的偏航角（弧度）。约定：0 = 北(-Z)，正 = 顺时针向 +X（东），
 * 与 Player.yaw 及精灵 8 方向列的约定一致。
 */
static float YawTo(Vector3 from, Vector3 to)
{
    return atan2f(to.x - from.x, -(to.z - from.z));
}

/* TurnToward —— 朝目标角按最大步进 maxStep（弧度）平滑转身，返回新角度 */
static float TurnToward(float cur, float target, float maxStep)
{
    float diff = WrapAngle(target - cur);
    if (diff > maxStep) diff = maxStep;
    if (diff < -maxStep) diff = -maxStep;
    return WrapAngle(cur + diff);
}

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                 */
/* ------------------------------------------------------------------------- */
/* Enemy_ResetAll —— 清空全部敌人槽位与计数（Level_ReloadLayoutAndSpawn 调用） */
void Enemy_ResetAll(void)
{
    memset(g_enemies, 0, sizeof(g_enemies));
    g_enemyCount = 0;
}

/*
 * Enemy_Spawn —— 在脚底世界坐标 pos 生成一名敌人，初始朝向 yawDeg（度）。
 * 从 g_enemies[] 找第一个 active == false 的槽位；按 s_defs[type] 填入属性，
 * 半径 = 0.36*scale，身高 = 1.86*scale；随机化冷却、待机摆动相位与动画相位。
 * 位置高度会吸附到脚下可行走面（圣所高台上的敌人因此自动位于 +2.8 m）。
 * 返回：false = 类型非法或敌人池已满（MAX_ENEMIES 40）。
 * 调用者：level.c 的 Level_ReloadLayoutAndSpawn()。
 */
bool Enemy_Spawn(EnemyType type, Vector3 pos, float yawDeg)
{
    if (type < 0 || type > ENEMY_INQUISITOR) return false;
    Enemy *e = NULL;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!g_enemies[i].active) { e = &g_enemies[i]; break; }
    }
    if (!e) return false;
    const EnemyDef *def = &s_defs[type];
    memset(e, 0, sizeof(*e));
    e->active = true;
    e->type = type;
    e->state = EST_IDLE;
    e->pos = pos;
    {
        bool found = false;
        float gy = World_GroundY(pos.x, pos.z, pos.y + 0.8f, &found);
        if (found) e->pos.y = gy;
    }
    e->facingYaw = yawDeg * DEG2RAD;
    e->homeYaw = e->facingYaw;
    e->hp = e->maxHp = def->hp;
    e->speed = def->speed;
    e->scale = def->scale;
    e->radius = 0.36f * def->scale;
    e->height = 1.86f * def->scale;
    e->attackRange = def->attackRange;
    e->damage = def->damage;
    e->fireCooldown = 0.25f + RandF(0.0f, 0.55f);
    e->burstCount = def->burst;
    e->shotInterval = def->shotInterval;
    e->spreadDeg = def->spreadDeg;
    e->burstLeft = 0;
    e->aimTimer = 0.0f;
    e->idleYawOffset = (float)(rand() % 628) * 0.01f;
    e->animTime = (float)(rand() % 100) * 0.01f;
    e->walkFrame = 0;
    e->frameRow = 0;
    e->frameCol = 0;
    g_enemyCount++;
    return true;
}

/* Enemy_GetBoss —— 找到仍存活的审判官（非 DEAD / DYING），没有则返回 NULL（测试 / HUD 用） */
Enemy *Enemy_GetBoss(void)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (e->active && e->type == ENEMY_INQUISITOR && e->state != EST_DEAD && e->state != EST_DYING) return e;
    }
    return NULL;
}

/* Enemy_GetTexture —— 按类型取精灵图集：守卫用 g_texEnemyGuard，其余用 g_texEnemyElite */
Texture2D Enemy_GetTexture(EnemyType type)
{
    return (type == ENEMY_GUARD) ? g_texEnemyGuard : g_texEnemyElite;
}

/* ------------------------------------------------------------------------- */
/* Sprite frames                                                             */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_GetFrame —— 由敌人状态推导当前应显示的图集行列 (row, col)。
 *
 * 图集布局（8 方向列 × 状态行）：
 *   列：根据 (facingYaw - g_spriteViewYaw) 归一化到 8 个方向之一，方向列 = (idx+4)&7，
 *       即"敌人朝向相对相机的方向"决定看得到正面 / 侧面 / 背面；
 *   行：0 待机；1..4 行走帧（walkFrame）；5 倒地 / 受击（DYING 用列 0..5 播倒地动画，
 *       PAIN 用列 1，DEAD 用 5,5）；6 攻击（列 2 为枪口火光帧，列 1 为普通举枪）。
 * 调用者：Render_Frame（绘制敌人精灵时）。
 */
void Enemy_GetFrame(const Enemy *e, int *row, int *col)
{
    int r = 0, c = 0;

    /* Pick the facing column (8 directions) relative to the camera/view yaw. */
    float rel = WrapAngle(e->facingYaw - g_spriteViewYaw);
    if (rel < 0.0f) rel += TAU;
    int idx = (int)floorf(rel / (PI_F / 4.0f) + 0.5f) & 7;
    int dirCol = (idx + 4) & 7;
    c = dirCol;

    switch (e->state) {
        case EST_DEAD:
            r = 5; c = 5; break;
        case EST_DYING: {
            int f = (int)(e->animTime / 0.10f);
            if (f < 0) f = 0;
            if (f > 5) f = 5;
            r = 5; c = f; break;
        }
        case EST_PAIN:
            r = 5; c = 1; break;
        case EST_ATTACK:
            r = 6;
            c = (e->muzzleTimer > 0.0f) ? 2 : 1;
            break;
        case EST_CHASE:
            r = e->walkFrame;
            if (r < 0) r = 0;
            if (r > 4) r = 4;
            break;
        case EST_IDLE:
        default:
            r = 0; break;
    }
    if (row) *row = r;
    if (col) *col = c;
}

/* ------------------------------------------------------------------------- */
/* Distance field (BFS from the player's cell)                               */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_RebuildField —— 以玩家位置为目标做 4 邻域 BFS，生成全图步数距离场 dist[y][x]。
 *
 * 细节：目标格不可走时尝试 8 邻域找最近可走格；不可达格保持 -1；
 *       每帧由 Enemy_UpdateAll 重建一次（40×36=1440 格，开销很小），
 *       供所有敌人在失去视线时沿距离场下坡寻路。
 */
void Enemy_RebuildField(Vector3 target, int dist[MAP_H][MAP_W])
{
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) dist[y][x] = -1;
    }
    int tx = (int)floorf(target.x / CELL);
    int tz = (int)floorf(target.z / CELL);
    if (tx < 0) tx = 0;
    if (tx >= MAP_W) tx = MAP_W - 1;
    if (tz < 0) tz = 0;
    if (tz >= MAP_H) tz = MAP_H - 1;
    if (World_NavBlocked(tx, tz)) {
        /* Snap to the closest free neighbour so the field is still usable. */
        static const int ox[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
        static const int oz[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
        int fx = -1, fz = -1;
        for (int k = 0; k < 8; k++) {
            int nx = tx + ox[k], ny = tz + oz[k];
            if (World_InBounds(nx, ny) && !World_NavBlocked(nx, ny)) { fx = nx; fz = ny; break; }
        }
        if (fx < 0) return;
        tx = fx; tz = fz;
    }
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dz[4] = { 0, 0, 1, -1 };
    int head = 0, tail = 0;
    qx[tail] = tx; qy[tail] = tz; tail++;
    dist[tz][tx] = 0;
    while (head < tail) {
        int x = qx[head], y = qy[head]; head++;
        int d = dist[y][x];
        for (int k = 0; k < 4; k++) {
            int nx = x + dx[k], ny = y + dz[k];
            if (!World_InBounds(nx, ny)) continue;
            if (dist[ny][nx] >= 0) continue;
            if (World_NavBlocked(nx, ny)) continue;
            dist[ny][nx] = d + 1;
            qx[tail] = nx; qy[tail] = ny; tail++;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Combat helpers                                                            */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_Raycast —— 射线 vs 全部存活敌人的竖直圆柱（半径 radius+0.06），返回最近命中者。
 * 输出：outDist 命中距离；outHead 命中高度是否 > 身高 80%（爆头）；outPoint 命中点。
 * 说明：忽略 DEAD / DYING；圆柱底部从脚底 +0.05m 起算；返回 NULL 表示未命中任何敌人。
 * 调用者：Player 的 ResolveFiring（每颗弹丸先于墙检测调用，见 player.c）。
 */
Enemy *Enemy_Raycast(Vector3 origin, Vector3 dir, float maxDist, float *outDist, bool *outHead, Vector3 *outPoint)
{
    Enemy *best = NULL;
    float bestT = maxDist;
    bool bestHead = false;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (!e->active || e->state == EST_DEAD || e->state == EST_DYING) continue;
        float r = e->radius + 0.06f;
        float ox = origin.x - e->pos.x, oz = origin.z - e->pos.z;
        float a = dir.x * dir.x + dir.z * dir.z;
        if (a < 1e-6f) continue;
        float b = 2.0f * (ox * dir.x + oz * dir.z);
        float c = ox * ox + oz * oz - r * r;
        float disc = b * b - 4.0f * a * c;
        if (disc < 0.0f) continue;
        float s = sqrtf(disc);
        float t0 = (-b - s) / (2.0f * a);
        float t1 = (-b + s) / (2.0f * a);
        float top = e->pos.y + e->height;
        for (int k = 0; k < 2; k++) {
            float t = (k == 0) ? t0 : t1;
            if (t < 0.0f || t >= bestT) continue;
            float y = origin.y + dir.y * t;
            if (y < e->pos.y + 0.05f || y > top) continue;
            best = e; bestT = t;
            bestHead = (y > e->pos.y + e->height * 0.80f);
            break;
        }
    }
    if (!best) return NULL;
    if (outDist) *outDist = bestT;
    if (outHead) *outHead = bestHead;
    if (outPoint) *outPoint = (Vector3){ origin.x + dir.x * bestT, origin.y + dir.y * bestT, origin.z + dir.z * bestT };
    return best;
}

static float s_alertCooldown = 0.0f;

/*
 * PlayAlertSound —— 播放警觉音（守卫 / 精锐用 SFX_ENEMY_ALERT 随机音高，审判官用
 * SFX_INQ_ALERT 音高 0.86）。用 0.16s 全局冷却 s_alertCooldown 防止同时多声叠爆；
 * 音量随距离衰减（30m 外最低 0.10）。调用者：Enemy_UpdateAll（IDLE 醒来）、
 * Enemy_TakeDamage（IDLE 被打醒）。
 */
static void PlayAlertSound(Enemy *e, float dist)
{
    if (s_alertCooldown > 0.0f) return;
    s_alertCooldown = 0.16f;
    const EnemyDef *def = &s_defs[e->type];
    float vol = ClampF(1.0f - dist / 30.0f, 0.10f, 0.80f) * def->alertVol + 0.08f;
    if (vol > 0.85f) vol = 0.85f;
    SfxId id = (e->type == ENEMY_INQUISITOR) ? SFX_INQ_ALERT : SFX_ENEMY_ALERT;
    float pitch = (e->type == ENEMY_INQUISITOR) ? 0.86f : RandF(0.92f, 1.08f);
    Assets_PlaySfxPitch(id, vol, pitch);
    e->didAlertSound = true;
}

/* Test an enemy shot against the player's vertical body cylinder. */
/*
 * RayHitsPlayer —— 判断敌人子弹射线是否命中玩家竖直圆柱（半径 0.40m；
 * 蹲下高度 1.38m / 站立 1.82m，底面从脚底 +0.05m 起）。命中时写 outT 并返回 true。
 * 调用者：EnemyFireShot。
 */
static bool RayHitsPlayer(Vector3 o, Vector3 d, float maxT, float *outT)
{
    const float R = 0.40f;
    float ox = o.x - g_player.pos.x, oz = o.z - g_player.pos.z;
    float a = d.x * d.x + d.z * d.z;
    if (a < 1e-6f) return false;
    float b = 2.0f * (ox * d.x + oz * d.z);
    float c = ox * ox + oz * oz - R * R;
    float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return false;
    float s = sqrtf(disc);
    float ts[2] = { (-b - s) / (2.0f * a), (-b + s) / (2.0f * a) };
    float lo = g_player.pos.y + 0.05f;
    float hi = g_player.pos.y + (g_player.crouch ? 1.38f : 1.82f);
    for (int k = 0; k < 2; k++) {
        float t = ts[k];
        if (t < 0.0f || t > maxT) continue;
        float y = o.y + d.y * t;
        if (y >= lo && y <= hi) { if (outT) *outT = t; return true; }
    }
    return false;
}

/*
 * EnemyFireShot —— 敌人开一枪（点射中的一发）。
 *
 * 步骤：
 *   1) 计算朝玩家胸口的方向，叠加三角分布的水平 / 垂直散布（大多接近准星，偶尔打偏）；
 *   2) World_Raycast 求场景（墙 + 道具）阻挡距离 tw；
 *   3) RayHitsPlayer 在 [0, tw-0.02] 内判断是否打中玩家：命中 → Player_Damage
 *      （>22m 衰减 72%），生成曳光与血雾；否则若打中墙体 → 曳光 + 火花 + 弹孔；
 *   4) 置 muzzleTimer = 0.09 驱动精灵火光帧，播放 SFX_ENEMY_SHOT（审判官音高 0.70）。
 * 调用者：Enemy_UpdateAll 的 EST_ATTACK 分支。
 */
static void EnemyFireShot(Enemy *e, const EnemyDef *def, Vector3 eye, Vector3 pchest, float dist)
{
    Vector3 base = Vector3Normalize(Vector3Subtract(pchest, eye));
    float baseYaw = atan2f(base.x, -base.z);
    float basePitch = asinf(ClampF(base.y, -1.0f, 1.0f));
    float sp = def->spreadDeg * DEG2RAD;
    /* triangular distribution: mostly accurate, occasional wild shots */
    float oy = (RandF(0.0f, 1.0f) + RandF(0.0f, 1.0f) - 1.0f) * sp;
    float op = (RandF(0.0f, 1.0f) + RandF(0.0f, 1.0f) - 1.0f) * sp * 0.75f;
    float yaw = baseYaw + oy;
    float pitch = ClampF(basePitch + op, -1.45f, 1.45f);
    Vector3 dir = { sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch) };

    const float range = 46.0f;
    bool hit = false, wall = false;
    float tw = World_Raycast(eye, dir, range, &hit, &wall, NULL);
    float tHit = 0.0f;
    bool phit = RayHitsPlayer(eye, dir, tw - 0.02f, &tHit);
    Vector3 end;
    if (phit) end = (Vector3){ eye.x + dir.x * tHit, eye.y + dir.y * tHit, eye.z + dir.z * tHit };
    else if (hit) end = (Vector3){ eye.x + dir.x * tw, eye.y + dir.y * tw, eye.z + dir.z * tw };
    else end = (Vector3){ eye.x + dir.x * range, eye.y + dir.y * range, eye.z + dir.z * range };

    Vector3 muz = { e->pos.x + dir.x * 0.42f * e->scale, e->pos.y + e->height * 0.68f, e->pos.z + dir.z * 0.42f * e->scale };
    if (phit) {
        float falloff = dist > 22.0f ? 0.72f : 1.0f;
        Player_Damage(e->damage * falloff, e->pos);
        FX_AddTracer(muz, end, (Color){ 255, 168, 84, 255 }, 0.055f);
        FX_SpawnBlood(end, (Vector3){ -dir.x, 0.2f, -dir.z }, 2);
    } else if (hit) {
        FX_AddTracer(muz, end, (Color){ 255, 190, 110, 255 }, 0.055f);
        Vector3 n = { -dir.x, -dir.y, -dir.z };
        FX_SpawnSparks(end, n, 2, (Color){ 255, 180, 90, 255 }, false);
        FX_SpawnImpact(end, n, n.y > .25f, false);
    }
    e->muzzleTimer = 0.09f;
    float vol = ClampF(1.0f - dist / 36.0f, 0.10f, 0.78f) * def->alertVol + 0.10f;
    float pitchS = (e->type == ENEMY_INQUISITOR) ? 0.70f : RandF(0.92f, 1.06f);
    Assets_PlaySfxPitch(SFX_ENEMY_SHOT, vol, pitchS);
}

/*
 * Enemy_TakeDamage —— 对敌人造成一次伤害（由 Player 子弹命中后调用）。
 *
 * 流程：
 *   1) 非法 / 已死敌人直接忽略；扣血、置 hurtFlash = 0.14（闪白）；
 *   2) 处于 IDLE 被打 → 立刻转 CHASE 并播警觉音；
 *   3) hp <= 0 → 进入 EST_DYING（清空点射与火光）、kills++、score += 类型得分、
 *      按距离播放死亡音效（审判官 0.62 低吼）、血雾 10 颗、Pickup_DropLoot 掉落；
 *      审判官死亡额外弹消息；
 *   4) 否则计算受击硬直：爆头 / 单发 >= 20 / 30% 概率会打断点射，进入 EST_PAIN
 *      （爆头 0.34s，普通 0.24s，审判官 0.22s），并播 SFX_ENEMY_PAIN（非审判官）。
 * 参数：dmg 已乘爆头倍率后的伤害（倍率在 player.c 计算）；head 是否爆头；dir 子弹方向。
 * 注意：oneShot 开发者选项不在这里处理，而是 player.c 直接把 dmg 设为 99999。
 */
void Enemy_TakeDamage(Enemy *e, float dmg, bool head, Vector3 dir)
{
    if (!e || !e->active) return;
    if (e->state == EST_DEAD || e->state == EST_DYING) return;
    const EnemyDef *def = &s_defs[e->type];
    e->hp -= dmg;
    e->hurtFlash = 0.14f;

    if (e->state == EST_IDLE) {
        e->state = EST_CHASE;
        float d = Vector3Distance(e->pos, g_player.pos);
        PlayAlertSound(e, d);
    }

    if (e->hp <= 0.0f) {
        e->hp = 0.0f;
        e->state = EST_DYING;
        e->animTime = 0.0f;
        e->muzzleTimer = 0.0f;
        e->burstLeft = 0;
        g_game.kills++;
        g_game.score += def->score;
        float d = Vector3Distance(e->pos, g_player.pos);
        float vol = ClampF(1.05f - d / 38.0f, 0.18f, 0.85f);
        float pitch = (e->type == ENEMY_INQUISITOR) ? 0.62f : RandF(0.88f, 1.04f);
        Assets_PlaySfxPitch(SFX_ENEMY_DEATH, vol, pitch);
        FX_SpawnBlood((Vector3){ e->pos.x, e->pos.y + e->height * 0.55f, e->pos.z }, dir, 10);
        Pickup_DropLoot(e->pos, e->type);
        if (e->type == ENEMY_INQUISITOR) {
            FX_Message("审判官倒下了！", (Color){ 255, 214, 120, 255 }, 3.6f);
        }
        return;
    }

    /* Flinch: heavier weapons and headshots interrupt an attack burst. */
    bool stagger = head || dmg >= 20.0f || (rand() % 100) < 30;
    if (stagger && e->state != EST_PAIN) {
        e->state = EST_PAIN;
        e->stateTimer = head ? 0.34f : 0.24f;
        e->burstLeft = 0;
        float d = Vector3Distance(e->pos, g_player.pos);
        float vol = ClampF(0.85f - d / 30.0f, 0.08f, 0.5f);
        if (e->type != ENEMY_INQUISITOR) Assets_PlaySfxPitch(SFX_ENEMY_PAIN, vol, RandF(0.9f, 1.08f));
        if (e->type == ENEMY_INQUISITOR) e->stateTimer = 0.22f;
    }
}

/*
 * Enemy_AlertNoise —— 枪声 / 噪声惊动：半径 radius 内所有 IDLE 敌人立刻转 CHASE
 * （并随机化开火冷却，避免同帧一起开火）。玩家每次开火时调用（Player FireWeapon）。
 */
void Enemy_AlertNoise(Vector3 pos, float radius)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (!e->active || e->state != EST_IDLE) continue;
        float dx = e->pos.x - pos.x, dz = e->pos.z - pos.z;
        if (dx * dx + dz * dz > radius * radius) continue;
        e->state = EST_CHASE;
        e->stateTimer = 0.0f;
        e->fireCooldown = 0.3f + RandF(0.0f, 0.4f);
        e->didAlertSound = false;
    }
}

/* ------------------------------------------------------------------------- */
/* Per-frame AI update                                                       */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_UpdateAll —— 每帧驱动全部敌人的 AI 与动画（Game_Update 的 STATE_PLAYING 调用）。
 *
 * 每帧顺序：
 *   1) 以玩家为中心重建 BFS 距离场 field[][]；递减全局警觉音冷却；
 *   2) 对每个 active 敌人：推进 animTime / 闪白 / 枪口火光计时；
 *   3) DEAD 跳过；DYING 播放 0.62s 后转 DEAD；
 *   4) 玩家已死：全体强制回 IDLE、面向出生方向左右张望，不再攻击；
 *   5) 计算与玩家距离 dist、视线 hasLOS（<44m 且 World_HasLOS 通视）、期望朝向 wantYaw；
 *   6) 按状态机分支（IDLE / PAIN / ATTACK / CHASE），细节见文件头说明；
 *   7) CHASE 中移动、同伴软分离、卡住时侧向绕步、朝向平滑转动与行走帧 walkFrame 更新。
 * 参数：dt 帧间隔（秒；顿帧 hitStop 时 game.c 会传 0 或跳过调用）。
 * 调用者：Game_Update（STATE_PLAYING）、QA harness 的 step()。
 */
void Enemy_UpdateAll(float dt)
{
    static int field[MAP_H][MAP_W];
    Enemy_RebuildField(g_player.pos, field);
    if (s_alertCooldown > 0.0f) s_alertCooldown -= dt;

    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (!e->active) continue;
        const EnemyDef *def = &s_defs[e->type];

        e->animTime += dt;
        if (e->hurtFlash > 0.0f) e->hurtFlash -= dt;
        if (e->muzzleTimer > 0.0f) e->muzzleTimer -= dt;
        if (e->alertSoundTimer > 0.0f) e->alertSoundTimer -= dt;

        if (e->state == EST_DEAD) continue;
        if (e->state == EST_DYING) {
            if (e->animTime >= 0.62f) {
                e->animTime = 0.62f;
                e->state = EST_DEAD;
            }
            continue;
        }

        /* The mission is over: let the garrison stand down. */
        if (g_player.dead) {
            if (e->state != EST_IDLE) {
                e->state = EST_IDLE;
                e->facingYaw = e->homeYaw;
            }
            e->burstLeft = 0;
            e->muzzleTimer = 0.0f;
            e->facingYaw = e->homeYaw + sinf(e->animTime * 0.55f + e->idleYawOffset) * 0.28f;
            e->walkFrame = 0;
            continue;
        }

        if (e->fireCooldown > 0.0f) e->fireCooldown -= dt;

        Vector3 eye = { e->pos.x, e->pos.y + e->height * 0.82f, e->pos.z };
        Vector3 pchest = { g_player.pos.x, g_player.pos.y + (g_player.crouch ? 0.95f : 1.30f), g_player.pos.z };
        float dx = g_player.pos.x - e->pos.x;
        float dz = g_player.pos.z - e->pos.z;
        float dist = sqrtf(dx * dx + dz * dz);
        e->distanceToPlayer = dist;
        e->hasLOS = (dist < 44.0f) && World_HasLOS(eye, pchest);
        float wantYaw = YawTo(e->pos, g_player.pos);

        switch (e->state) {
            case EST_IDLE: {
                e->facingYaw = e->homeYaw + sinf(e->animTime * 0.55f + e->idleYawOffset) * 0.28f;
                e->walkFrame = 0;
                bool wake = (e->hasLOS && dist < def->sightRange) || dist < 2.6f;
                if (wake) {
                    e->state = EST_CHASE;
                    e->stateTimer = 0.0f;
                    e->fireCooldown = 0.35f + RandF(0.0f, 0.4f);
                    PlayAlertSound(e, dist);
                }
                break;
            }
            case EST_PAIN: {
                e->stateTimer -= dt;
                e->walkFrame = 0;
                if (e->stateTimer <= 0.0f) e->state = EST_CHASE;
                break;
            }
            case EST_ATTACK: {
                e->walkFrame = 0;
                e->facingYaw = TurnToward(e->facingYaw, wantYaw, 10.0f * dt);
                if (!e->hasLOS && dist > 2.2f) {
                    e->state = EST_CHASE;
                    e->burstLeft = 0;
                    e->fireCooldown = 0.3f + RandF(0.0f, 0.25f);
                    break;
                }
                e->aimTimer -= dt;
                if (e->aimTimer <= 0.0f) {
                    if (e->burstLeft > 0) {
                        EnemyFireShot(e, def, eye, pchest, dist);
                        e->burstLeft--;
                        e->aimTimer = e->shotInterval;
                    } else {
                        e->state = EST_CHASE;
                        e->fireCooldown = def->cooldown + RandF(0.0f, 0.45f);
                    }
                }
                break;
            }
            case EST_CHASE:
            default: {
                bool waitAndFire = false;
                Vector3 dir = { 0.0f, 0.0f, 0.0f };

                if (e->hasLOS && dist <= e->attackRange * 0.92f) {
                    waitAndFire = true;
                    if (e->fireCooldown <= 0.0f) {
                        e->state = EST_ATTACK;
                        e->aimTimer = def->aimTime;
                        e->burstLeft = e->burstCount;
                        e->stateTimer = 0.0f;
                        e->walkFrame = 0;
                        break;
                    }
                } else if (e->hasLOS && dist > e->attackRange * 0.92f && dist > 0.01f) {
                    dir.x = dx / dist; dir.z = dz / dist;
                } else {
                    /* Path-following: walk to the neighbour with the lowest field value. */
                    int cx = (int)floorf(e->pos.x / CELL), cy = (int)floorf(e->pos.z / CELL);
                    if (World_InBounds(cx, cy)) {
                        int best = field[cy][cx];
                        int bx = -1, by = -1;
                        if (best >= 0) {
                            static const int ox[4] = { 1, -1, 0, 0 };
                            static const int oz[4] = { 0, 0, 1, -1 };
                            for (int k = 0; k < 4; k++) {
                                int nx = cx + ox[k], ny = cy + oz[k];
                                if (!World_InBounds(nx, ny) || World_NavBlocked(nx, ny)) continue;
                                int d = field[ny][nx];
                                if (d >= 0 && d < best) { best = d; bx = nx; by = ny; }
                            }
                        }
                        if (bx >= 0) {
                            float tx = (bx + 0.5f) * CELL - e->pos.x;
                            float tz = (by + 0.5f) * CELL - e->pos.z;
                            float tl = sqrtf(tx * tx + tz * tz);
                            if (tl > 0.001f) { dir.x = tx / tl; dir.z = tz / tl; }
                        } else if (dist > 0.25f) {
                            dir.x = dx / dist; dir.z = dz / dist;
                        }
                    }
                }

                /* Soft separation so squad mates do not stack into one blob. */
                float sepx = 0.0f, sepz = 0.0f;
                for (int j = 0; j < MAX_ENEMIES; j++) {
                    if (j == i) continue;
                    Enemy *o = &g_enemies[j];
                    if (!o->active || o->state == EST_DEAD || o->state == EST_DYING) continue;
                    float ox = e->pos.x - o->pos.x, oz = e->pos.z - o->pos.z;
                    float od2 = ox * ox + oz * oz;
                    float minD = e->radius + o->radius + 0.22f;
                    if (od2 < minD * minD && od2 > 1e-5f) {
                        float od = sqrtf(od2);
                        sepx += (ox / od) * (minD - od);
                        sepz += (oz / od) * (minD - od);
                    }
                }

                float mvx = dir.x * e->speed * dt + sepx * 2.2f * dt;
                float mvz = dir.z * e->speed * dt + sepz * 2.2f * dt;
                Vector3 old = e->pos;
                if (fabsf(mvx) > 1e-6f || fabsf(mvz) > 1e-6f) {
                    World_MoveActor(&e->pos, mvx, mvz, e->radius);
                }
                float mdx = e->pos.x - old.x, mdz = e->pos.z - old.z;
                float moved = sqrtf(mdx * mdx + mdz * mdz);
                bool trying = (dir.x != 0.0f || dir.z != 0.0f);
                if (trying && moved < e->speed * dt * 0.15f) {
                    /* Slide around whatever is blocking us. */
                    float sign = ((i + (int)(e->animTime * 2.0f)) & 1) ? 1.0f : -1.0f;
                    World_MoveActor(&e->pos, -dir.z * sign * e->speed * dt, dir.x * sign * e->speed * dt, e->radius);
                    mdx = e->pos.x - old.x; mdz = e->pos.z - old.z;
                    moved = sqrtf(mdx * mdx + mdz * mdz);
                }

                if (moved > 0.0004f) {
                    e->walkFrame = 1 + ((int)(e->animTime * 8.5f) % 4);
                } else {
                    e->walkFrame = 0;
                }

                if (dir.x != 0.0f || dir.z != 0.0f) {
                    float face = (e->hasLOS && dist < e->attackRange * 1.5f) ? wantYaw : atan2f(dir.x, -dir.z);
                    e->facingYaw = TurnToward(e->facingYaw, face, 9.0f * dt);
                } else {
                    e->facingYaw = TurnToward(e->facingYaw, wantYaw, 7.0f * dt);
                }
                (void)waitAndFire;
                break;
            }
        }
    }
}

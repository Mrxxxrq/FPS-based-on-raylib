/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 敌人 AI、攻击结算与酸液弹（src/enemy.c，v2.4）
 * =============================================================================
 *  v2.4：敌人从「8 方向 × 7 行像素图集」换成 3D 蒙皮僵尸（模型 / 动画见 enemy3d.c，
 *  外观数据在 resources/defs/enemies.json、模型在 resources/models/enemies/）。本文件
 *  不再画精灵，也不再按名字特判任何敌人；一切行为由 EnemyDef 的通用字段驱动：
 *
 *  原型（6 种，见 resources/defs/enemies.json）：
 *    walker / rotten        近战挥击（melee）：贴脸后原地挥击，命中判定面前玩家
 *    runner                 疾行撕咬（melee + lungeSpeed）：高速冲刺，ATTACK 前冲一小段
 *    brute / abomination    砸地（slam）：AOE 半径 slamRadius，前摇长、可走位躲开
 *    bloated                远程喷吐（spit）：生成酸液弹，直击 / 溅射伤害
 *
 *  AI 状态机（EnemyState，只有 6 个状态）：
 *    EST_IDLE    原地待机（Idle clip 循环，身体绕 homeYaw 小幅张望）。玩家进入视线且
 *                距离 < sightRange、或贴脸 < 2.4m、或听到枪声（Enemy_AlertNoise）→ CHASE。
 *    EST_CHASE   有视线且 dist ≤ attackRange*0.92：站定等 fireCooldown 结束后进入 ATTACK；
 *                否则朝玩家直线走；无视线沿 BFS 距离场（Enemy_RebuildField）走向值最小的
 *                相邻格；卡住时侧向绕一步；同伴之间软分离。移动时 Enemy.moving=true。
 *    EST_ATTACK  actionTime 从 0 累计：
 *                  · 前摇（< hitTime）期间持续转身朝向玩家；lungeSpeed>0 时向玩家前冲；
 *                  · actionTime 越过 hitTime 的瞬间结算一次（attackHitDone=true）：
 *                      melee → 玩家在攻击距离 +0.35m 内且位于正面 ±80° → Player_Damage；
 *                      slam  → 面前落点 slamRadius 内全部受伤 + 扬尘；
 *                      spit  → 生成一枚酸液弹（见下）；
 *                  · actionTime ≥ durAttack/attackAnimSpeed → 回 CHASE，进入 cooldown。
 *    EST_PAIN    受击硬直：播放 Hit clip（actionTime 从 0 起）；stateTimer 归零 → CHASE。
 *                进入条件：爆头 / 单发伤害 ≥ staggerThreshold / 按 staggerChance 概率。
 *    EST_DYING   Death clip 一次，actionTime ≥ durDeath → EST_DEAD；期间不计入击杀 / 不挡射线。
 *    EST_DEAD    尸体定格 Death 末帧，不再更新（仍绘制）。
 *
 *  命中判定（玩家 → 敌人）：Enemy_Raycast，敌人视为竖直圆柱（半径 radius+0.06、高 height），
 *  命中高度 > 80% 身高记为爆头（攻击仍由 player.c 计算伤害倍率）。
 *
 *  酸液弹（EnemyProjectile，只由 ENEMY_ATTACK_SPIT 生成）：
 *    · 从攻击者胸口朝玩家（带 0.45 的速度提前量与 ±2° 散布）发射，速度 projectileSpeed；
 *    · 每帧做线段 vs 场景射线 World_Raycast 与线段 vs 玩家圆柱（RayHitsPlayer）取最近命中；
 *    · 撞墙 / 撞玩家 / 生命周期结束 → 在命中点按 splashRadius 做一次范围伤害（近心全额，
 *      边缘 65%），生成绿色尘雾；平时留下绿色粒子拖尾（FX_SpawnDust）。
 *
 *  调用关系：
 *    Level_ReloadLayoutAndSpawn → Enemy_ResetAll / Enemy_Spawn
 *    Game_Update（STATE_PLAYING）→ Enemy_UpdateAll(dt)（AI + 酸液弹）
 *    Player ResolveFiring → Enemy_Raycast → Enemy_TakeDamage
 *    Player FireWeapon → Enemy_AlertNoise
 *    Render_Frame → Enemy3D_DrawAll（模型）/ Enemy_DrawProjectiles（酸液弹）
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define MAX_ENEMY_PROJECTILES 32

Enemy g_enemies[MAX_ENEMIES];
int g_enemyCount = 0;
static EnemyProjectile s_projectiles[MAX_ENEMY_PROJECTILES];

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

/* WrapAngle —— 把弧度角折回 (-PI, PI] */
static float WrapAngle(float a)
{
    while (a > PI_F) a -= TAU;
    while (a < -PI_F) a += TAU;
    return a;
}

/* Yaw convention: 0 = north (-Z), positive turns clockwise towards east (+X). */
/* YawTo —— 从 from 指向 to 的偏航角（弧度），与 Player.yaw 约定一致 */
static float YawTo(Vector3 from, Vector3 to)
{
    return atan2f(to.x - from.x, -(to.z - from.z));
}

/* TurnToward —— 朝目标角按最大步进 maxStep（弧度）平滑转身 */
static float TurnToward(float cur, float target, float maxStep)
{
    float diff = WrapAngle(target - cur);
    if (diff > maxStep) diff = maxStep;
    if (diff < -maxStep) diff = -maxStep;
    return WrapAngle(cur + diff);
}

/* 敌人前方单位向量（水平面）：yaw 0 = -Z */
static Vector3 EnemyForward(float yaw)
{
    return (Vector3){ sinf(yaw), 0.0f, -cosf(yaw) };
}

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                 */
/* ------------------------------------------------------------------------- */
void Enemy_ResetAll(void)
{
    memset(g_enemies, 0, sizeof(g_enemies));
    memset(s_projectiles, 0, sizeof(s_projectiles));
    g_enemyCount = 0;
}

/*
 * Enemy_Spawn —— 在脚底世界坐标 pos 生成一名敌人，初始朝向 yawDeg（度）。
 * 属性全部取自 g_enemyDefs[type]（v2.4：radius / height 直接来自 JSON，不再由 scale 推导），
 * 位置高度吸附到脚下可行走面（高台敌人自动落在 +2.8m）。返回 false = 类型非法或池满。
 * 调用者：level.c 的 Level_ReloadLayoutAndSpawn()。
 */
bool Enemy_Spawn(EnemyType type, Vector3 pos, float yawDeg)
{
    if (type < 0 || type >= g_enemyTypeCount) return false;
    Enemy *e = NULL;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!g_enemies[i].active) { e = &g_enemies[i]; break; }
    }
    if (!e) return false;
    const EnemyDef *def = &g_enemyDefs[type];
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
    e->radius = def->radius > 0.0f ? def->radius : 0.36f * def->scale;
    e->height = def->height > 0.0f ? def->height : 1.86f * def->scale;
    e->attackRange = def->attackRange;
    e->damage = def->damage;
    e->fireCooldown = 0.30f + RandF(0.0f, 0.55f);
    e->actionTime = 0.0f;
    e->attackHitDone = false;
    e->moving = false;
    e->animTime = RandF(0.0f, 3.0f);
    e->idleYawOffset = RandF(0.0f, 3.0f);   /* 待机 / 移动循环的随机相位（秒） */
    e->stateTimer = 0.0f;
    e->hurtFlash = 0.0f;
    e->alertSoundTimer = 0.0f;
    e->didAlertSound = false;
    e->countedKill = false;
    g_enemyCount++;
    return true;
}

/* Enemy_GetBoss —— 找到仍存活的 boss 原型敌人（非 DEAD / DYING），没有返回 NULL */
Enemy *Enemy_GetBoss(void)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (e->active && g_enemyDefs[e->type].boss && e->state != EST_DEAD && e->state != EST_DYING) return e;
    }
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* Distance field (BFS from the player's cell)                               */
/* ------------------------------------------------------------------------- */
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
 * 忽略 DEAD / DYING；圆柱底部从脚底 +0.05m 起算；返回 NULL 表示未命中。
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
 * PlayAlertSound —— 播放警觉音：音量随距离衰减，音高取 EnemyDef.alertPitch（≤0 时随机）。
 * 用 0.16s 全局冷却 s_alertCooldown 防止同时多声叠爆。
 */
static void PlayAlertSound(Enemy *e, float dist)
{
    if (s_alertCooldown > 0.0f) return;
    s_alertCooldown = 0.16f;
    const EnemyDef *def = &g_enemyDefs[e->type];
    float vol = ClampF(1.0f - dist / 30.0f, 0.10f, 0.80f) * def->alertVol + 0.08f;
    if (vol > 0.85f) vol = 0.85f;
    float pitch = (def->alertPitch > 0.0f) ? def->alertPitch : RandF(0.92f, 1.08f);
    Assets_PlaySfxPitch(def->alertSfx, vol, pitch);
    e->didAlertSound = true;
}

/* 线段与玩家竖直圆柱求交（半径 0.40m；蹲 1.38m / 站 1.82m，底从脚底 +0.05m 起）。
 * 命中写 outT 并返回 true。用于酸液弹直击判定。 */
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

/* ------------------------------------------------------------------------- */
/* Enemy projectiles (bile, v2.4)                                            */
/* ------------------------------------------------------------------------- */
int Enemy_ProjectileCount(void) { return MAX_ENEMY_PROJECTILES; }
const EnemyProjectile *Enemy_ProjectileAt(int i)
{
    if (i < 0 || i >= MAX_ENEMY_PROJECTILES) return NULL;
    return &s_projectiles[i];
}

static const Color BILE_COLOR = { 120, 205, 70, 255 };

/*
 * SpawnBile —— 生成一枚朝玩家飞行的酸液弹。
 *   起点 = 攻击者胸口前 0.75*radius；目标 = 玩家胸口 + 0.45 倍速度提前量；±2° 随机散布。
 *   写入 s_projectiles[] 的一个空槽；没有空槽时静默丢弃（不会崩）。
 */
static void SpawnBile(const Enemy *e, const EnemyDef *def, float dist)
{
    int slot = -1;
    for (int i = 0; i < MAX_ENEMY_PROJECTILES; i++) if (!s_projectiles[i].active) { slot = i; break; }
    if (slot < 0) return;
    Vector3 f = EnemyForward(e->facingYaw);
    Vector3 origin = { e->pos.x + f.x * def->radius * 0.80f, e->pos.y + e->height * 0.80f, e->pos.z + f.z * def->radius * 0.80f };
    Vector3 target = { g_player.pos.x, g_player.pos.y + (g_player.crouch ? 0.95f : 1.25f), g_player.pos.z };
    float speed = def->projectileSpeed > 1.0f ? def->projectileSpeed : 12.0f;
    float eta = dist / speed;
    target.x += g_player.vx * eta * 0.45f;
    target.z += g_player.vz * eta * 0.45f;
    Vector3 dir = Vector3Normalize(Vector3Subtract(target, origin));
    float baseYaw = atan2f(dir.x, -dir.z);
    float basePitch = asinf(ClampF(dir.y, -1.0f, 1.0f));
    float yaw = baseYaw + RandF(-2.0f, 2.0f) * DEG2RAD;
    float pitch = ClampF(basePitch + RandF(-1.2f, 1.2f) * DEG2RAD, -1.2f, 1.2f);
    dir = (Vector3){ sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch) };

    EnemyProjectile *p = &s_projectiles[slot];
    memset(p, 0, sizeof(*p));
    p->active = true;
    p->pos = origin;
    p->vel = Vector3Scale(dir, speed);
    p->radius = 0.16f;
    p->splashRadius = def->splashRadius > 0.2f ? def->splashRadius : 1.8f;
    p->damage = e->damage;
    p->age = 0.0f;
    p->maxAge = 6.0f;
    p->trailTimer = 0.0f;
    p->color = BILE_COLOR;
    FX_SpawnDust(origin, 3, (Color){ 130, 200, 80, 150 });
}

/* 酸液在 at 处溅开：水平距离 splashRadius 内、垂直差 2.2m 内的玩家受伤（近心全额 / 边缘 65%），
 * 并撒一圈绿色尘雾。无论是否命中都产生视觉效果。 */
static void SplashBile(const EnemyProjectile *p, Vector3 at)
{
    if (!g_player.dead) {
        float dx = g_player.pos.x - at.x, dz = g_player.pos.z - at.z;
        float d = sqrtf(dx * dx + dz * dz);
        bool inRange = d <= p->splashRadius + 0.25f;
        float pyc = g_player.pos.y + 0.9f;
        if (inRange && fabsf(pyc - at.y) <= 2.4f) {
            float dmg = p->damage * (d < 0.6f ? 1.0f : 0.65f);
            Player_Damage(dmg, at);
        }
    }
    FX_SpawnDust(at, 12, (Color){ 105, 185, 70, 150 });
    FX_SpawnDust(at, 5, (Color){ 170, 225, 100, 110 });
}

/*
 * UpdateEnemyProjectiles —— 每帧推进所有酸液弹（线段连续检测，不穿墙）：
 *   1) 过期 → 失效；2) 以旧位置→新位置为线段，World_Raycast 求墙 / 道具命中距离，
 *   RayHitsPlayer 求玩家命中距离，取最近者结算；3) 否则移动到新位置并留下拖尾粒子。
 */
static void UpdateEnemyProjectiles(float dt)
{
    if (dt <= 0.0f) return;
    for (int i = 0; i < MAX_ENEMY_PROJECTILES; i++) {
        EnemyProjectile *p = &s_projectiles[i];
        if (!p->active) continue;
        p->age += dt;
        if (p->age > p->maxAge) { p->active = false; continue; }
        Vector3 old = p->pos;
        Vector3 next = Vector3Add(old, Vector3Scale(p->vel, dt));
        Vector3 seg = Vector3Subtract(next, old);
        float len = Vector3Length(seg);
        if (len < 1e-5f) continue;
        Vector3 dir = Vector3Scale(seg, 1.0f / len);

        bool wallHit = false, wall = false;
        WorldHit wh;
        float tw = World_RaycastFull(old, dir, len, &wh);
        wallHit = wh.hit && tw <= len;
        wall = wh.wall;
        float tPlayer = 0.0f;
        bool phit = !g_player.dead && RayHitsPlayer(old, dir, len, &tPlayer);

        if (phit && (!wallHit || tPlayer <= tw)) {
            Vector3 at = Vector3Add(old, Vector3Scale(dir, tPlayer));
            SplashBile(p, at);
            p->active = false;
            continue;
        }
        if (wallHit) {
            Vector3 at = Vector3Add(old, Vector3Scale(dir, tw));
            SplashBile(p, at);
            p->active = false;
            continue;
        }
        p->pos = next;
        p->trailTimer -= dt;
        if (p->trailTimer <= 0.0f) {
            p->trailTimer = 0.035f;
            FX_SpawnDust(p->pos, 1, (Color){ 110, 195, 75, 140 });
        }
        (void)wall;
    }
}

/* Enemy_DrawProjectiles —— 在当前 3D 相机下画酸液弹：暗绿外壳 + 亮绿内核 + 淡黄高光球。 */
void Enemy_DrawProjectiles(void)
{
    for (int i = 0; i < MAX_ENEMY_PROJECTILES; i++) {
        const EnemyProjectile *p = &s_projectiles[i];
        if (!p->active) continue;
        float r = p->radius;
        DrawSphereEx(p->pos, r * 1.55f, 10, 10, (Color){ 52, 104, 34, 255 });
        DrawSphereEx(p->pos, r * 1.10f, 10, 10, (Color){ 150, 225, 80, 255 });
        DrawSphereEx((Vector3){ p->pos.x - 0.03f, p->pos.y + 0.04f, p->pos.z - 0.03f }, r * 0.55f, 8, 8, (Color){ 225, 250, 165, 255 });
    }
}

/* ------------------------------------------------------------------------- */
/* Attacks (melee / slam / spit) — applied at the attack's hit time           */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_AttackHit —— 在 ATTACK 动作走到 hitTime 时结算一次。根据 EnemyDef.attackType：
 *   ENEMY_ATTACK_MELEE  面前 ±80°、距离 ≤ attackRange+0.35m 的玩家受伤。
 *   ENEMY_ATTACK_SLAM   落点 = 面前 slamRadius*0.35m 处；水平距离 ≤ slamRadius+0.25m、
 *                       与敌人同层（垂直差 < 2.0m）的玩家受伤；脚下扬尘。
 *   ENEMY_ATTACK_SPIT   生成一枚酸液弹（见 SpawnBile）。
 * 若配置了 sounds.attack，在此刻播放（带 ±5% 音高抖动）。
 */
static void Enemy_AttackHit(Enemy *e, const EnemyDef *def, float dist)
{
    if (def->attackSfx >= 0) {
        Assets_PlaySfxPitch(def->attackSfx, def->attackVol, def->attackPitch * RandF(0.95f, 1.05f));
    }
    Vector3 f = EnemyForward(e->facingYaw);
    Vector3 eye = { e->pos.x, e->pos.y + e->height * 0.82f, e->pos.z };
    Vector3 pchest = { g_player.pos.x, g_player.pos.y + (g_player.crouch ? 0.95f : 1.30f), g_player.pos.z };
    bool los = World_HasLOS(eye, pchest);

    if (def->attackType == ENEMY_ATTACK_SPIT) {
        SpawnBile(e, def, dist);
        return;
    }
    if (def->attackType == ENEMY_ATTACK_SLAM) {
        float reach = def->slamRadius > 0.3f ? def->slamRadius : 2.8f;
        Vector3 c = { e->pos.x + f.x * reach * 0.35f, e->pos.y, e->pos.z + f.z * reach * 0.35f };
        float dx = g_player.pos.x - c.x, dz = g_player.pos.z - c.z;
        bool hit = !g_player.dead && los && dx * dx + dz * dz <= (reach + 0.25f) * (reach + 0.25f) &&
                   fabsf(g_player.pos.y - e->pos.y) < 2.0f;
        if (hit) Player_Damage(e->damage, c);
        FX_SpawnDust(c, 16, (Color){ 150, 130, 105, 150 });
        FX_SpawnDust((Vector3){ c.x + f.x * reach * 0.55f, c.y + 0.1f, c.z + f.z * reach * 0.55f }, 8, (Color){ 130, 112, 92, 110 });
        return;
    }
    /* melee */
    float reach = def->attackRange + 0.35f;
    float dx = g_player.pos.x - e->pos.x, dz = g_player.pos.z - e->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (g_player.dead || !los || d > reach) return;
    float dot = (d > 0.001f) ? (dx * f.x + dz * f.z) / d : 1.0f;
    if (dot < 0.15f) return;   /* 玩家已经绕到身后：挥空 */
    Player_Damage(e->damage, e->pos);
    FX_SpawnBlood((Vector3){ g_player.pos.x, g_player.pos.y + 1.05f, g_player.pos.z }, (Vector3){ -f.x, 0.4f, -f.z }, 3);
}

/* ------------------------------------------------------------------------- */
/* Damage / alert                                                             */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_TakeDamage —— 对敌人造成一次伤害（Player 子弹命中后调用）。
 *   1) 非法 / 已死忽略；扣血、hurtFlash=0.14（3D 模型 G/B 压暗成红闪）；
 *   2) IDLE 被打 → CHASE + 警觉音；
 *   3) hp ≤ 0 → EST_DYING（actionTime=0，Death clip 播完后 DEAD），kills++ / score +=
 *      def->score / 死亡音效 / 血雾 / 掉落 / boss 文案；
 *   4) 否则受击硬直：head || dmg ≥ staggerThreshold || rand%100 < staggerChance → EST_PAIN
 *      （actionTime=0，stateTimer = staggerNormal / staggerHead，打断正在进行的攻击）。
 */
void Enemy_TakeDamage(Enemy *e, float dmg, bool head, Vector3 dir)
{
    if (!e || !e->active) return;
    if (e->state == EST_DEAD || e->state == EST_DYING) return;
    const EnemyDef *def = &g_enemyDefs[e->type];
    e->hp -= dmg;
    e->hurtFlash = 0.14f;

    if (e->state == EST_IDLE) {
        e->state = EST_CHASE;
        e->actionTime = 0.0f;
        e->moving = false;
        float d = Vector3Distance(e->pos, g_player.pos);
        PlayAlertSound(e, d);
    }

    if (e->hp <= 0.0f) {
        e->hp = 0.0f;
        e->state = EST_DYING;
        e->actionTime = 0.0f;
        e->attackHitDone = true;
        e->moving = false;
        e->stateTimer = 0.0f;
        g_game.kills++;
        g_game.score += def->score;
        e->countedKill = true;
        float d = Vector3Distance(e->pos, g_player.pos);
        float vol = ClampF(1.05f - d / 38.0f, 0.18f, 0.85f);
        float pitch = (def->deathPitch > 0.0f) ? def->deathPitch : RandF(0.88f, 1.04f);
        Assets_PlaySfxPitch(SFX_ENEMY_DEATH, vol, pitch);
        FX_SpawnBlood((Vector3){ e->pos.x, e->pos.y + e->height * 0.55f, e->pos.z }, dir, 12);
        FX_SpawnGore((Vector3){ e->pos.x, e->pos.y + e->height * 0.58f, e->pos.z }, dir, 3, head, true);
        Pickup_DropLoot(e->pos, e->type);
        if (def->deathMessageKey[0]) {
            FX_Message(Loc_Get(def->deathMessageKey),
                       (Color){ (unsigned char)(ClampF(def->deathMessageColor[0], 0.0f, 1.0f) * 255.0f),
                                (unsigned char)(ClampF(def->deathMessageColor[1], 0.0f, 1.0f) * 255.0f),
                                (unsigned char)(ClampF(def->deathMessageColor[2], 0.0f, 1.0f) * 255.0f), 255 }, 3.6f);
        }
        return;
    }

    /* Flinch / hit-reaction: headshots always, heavy single hits (≥ threshold), or a chance roll. */
    bool stagger = head || dmg >= def->staggerThreshold || (rand() % 100) < def->staggerChance;
    if (stagger && e->state != EST_PAIN) {
        e->state = EST_PAIN;
        e->actionTime = 0.0f;
        e->stateTimer = head ? def->staggerHead : def->staggerNormal;
        e->attackHitDone = true;     /* interrupted attack never lands */
        e->moving = false;
        e->fireCooldown = fmaxf(e->fireCooldown, 0.18f);
        float d = Vector3Distance(e->pos, g_player.pos);
        float vol = ClampF(0.85f - d / 30.0f, 0.08f, 0.5f);
        if (def->painSound) Assets_PlaySfxPitch(SFX_ENEMY_PAIN, vol, RandF(0.9f, 1.08f));
    }
}

/* Enemy_AlertNoise —— 枪声 / 噪声惊动：半径内所有 IDLE 敌人立刻转 CHASE 并随机化冷却。 */
void Enemy_AlertNoise(Vector3 pos, float radius)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (!e->active || e->state != EST_IDLE) continue;
        float dx = e->pos.x - pos.x, dz = e->pos.z - pos.z;
        if (dx * dx + dz * dz > radius * radius) continue;
        e->state = EST_CHASE;
        e->actionTime = 0.0f;
        e->moving = false;
        e->fireCooldown = 0.3f + RandF(0.0f, 0.4f);
        e->didAlertSound = false;
    }
}

/* ------------------------------------------------------------------------- */
/* Per-frame AI update                                                        */
/* ------------------------------------------------------------------------- */
/*
 * Enemy_UpdateAll —— 每帧驱动全部敌人 + 酸液弹（Game_Update 的 STATE_PLAYING 调用）。
 * 详见文件头状态机说明。dt=0（顿帧）时仍然重建距离场但不推进动画时间。
 */
void Enemy_UpdateAll(float dt)
{
    static int field[MAP_H][MAP_W];
    Enemy_RebuildField(g_player.pos, field);
    if (s_alertCooldown > 0.0f) s_alertCooldown -= dt;

    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (!e->active) continue;
        const EnemyDef *def = &g_enemyDefs[e->type];

        e->animTime += dt;
        if (e->hurtFlash > 0.0f) e->hurtFlash -= dt;
        if (e->alertSoundTimer > 0.0f) e->alertSoundTimer -= dt;

        if (e->state == EST_DEAD) continue;
        if (e->state == EST_DYING) {
            e->actionTime += dt;
            if (e->actionTime >= def->durDeath) {
                e->actionTime = def->durDeath;
                e->state = EST_DEAD;
            }
            continue;
        }

        /* The mission is over: the horde loses interest and shuffles back to its post. */
        if (g_player.dead) {
            if (e->state != EST_IDLE) {
                e->state = EST_IDLE;
                e->actionTime = 0.0f;
                e->attackHitDone = false;
            }
            e->moving = false;
            e->facingYaw = e->homeYaw + sinf(e->animTime * 0.55f + e->idleYawOffset) * 0.14f;
            continue;
        }

        if (e->state == EST_ATTACK || e->state == EST_PAIN) e->actionTime += dt;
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
                e->moving = false;
                e->facingYaw = e->homeYaw + sinf(e->animTime * 0.55f + e->idleYawOffset) * 0.14f;
                bool wake = (e->hasLOS && dist < def->sightRange) || dist < 2.4f;
                if (wake) {
                    e->state = EST_CHASE;
                    e->actionTime = 0.0f;
                    e->moving = false;
                    e->fireCooldown = 0.35f + RandF(0.0f, 0.45f);
                    PlayAlertSound(e, dist);
                }
                break;
            }
            case EST_PAIN: {
                e->moving = false;
                e->stateTimer -= dt;
                if (e->stateTimer <= 0.0f) {
                    e->state = EST_CHASE;
                    e->actionTime = 0.0f;
                    e->stateTimer = 0.0f;
                }
                break;
            }
            case EST_ATTACK: {
                e->moving = false;
                /* Keep bearing on the player through the wind-up; after the hit the swing commits. */
                float turn = (e->actionTime < def->hitTime * 0.85f) ? 7.0f : 1.2f;
                e->facingYaw = TurnToward(e->facingYaw, wantYaw, turn * dt);

                if (!e->attackHitDone) {
                    /* Optional lunge (runner): close the last metres along the facing direction. */
                    if (def->lungeSpeed > 0.0f && e->actionTime < def->hitTime && dist > 1.05f) {
                        Vector3 f = EnemyForward(e->facingYaw);
                        float step = fminf(def->lungeSpeed * dt, dist - 0.9f);
                        if (step > 0.0001f) World_MoveActor(&e->pos, f.x * step, f.z * step, e->radius);
                    }
                    if (e->actionTime >= def->hitTime) {
                        Enemy_AttackHit(e, def, dist);
                        e->attackHitDone = true;
                    }
                }
                float attackDur = def->durAttack / (def->attackAnimSpeed > 0.01f ? def->attackAnimSpeed : 1.0f);
                if (e->actionTime >= attackDur) {
                    e->state = EST_CHASE;
                    e->actionTime = 0.0f;
                    e->attackHitDone = false;
                    e->fireCooldown = def->cooldown + RandF(0.0f, 0.35f);
                }
                break;
            }
            case EST_CHASE:
            default: {
                Vector3 dir = { 0.0f, 0.0f, 0.0f };
                bool inRange = e->hasLOS && dist <= e->attackRange * 0.92f;

                if (inRange) {
                    if (e->fireCooldown <= 0.0f) {
                        e->state = EST_ATTACK;
                        e->actionTime = 0.0f;
                        e->attackHitDone = false;
                        e->moving = false;
                        e->stateTimer = 0.0f;
                        e->facingYaw = TurnToward(e->facingYaw, wantYaw, 0.6f);
                        break;
                    }
                } else if (e->hasLOS && dist > 0.01f) {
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

                /* Soft separation so the horde does not stack into one blob. */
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
                if (fabsf(mvx) > 1e-6f || fabsf(mvz) > 1e-6f) World_MoveActor(&e->pos, mvx, mvz, e->radius);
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
                /* moving drives the 3D chase clip (Move) vs idle clip while waiting on cooldown. */
                e->moving = moved > 0.0004f;

                if (dir.x != 0.0f || dir.z != 0.0f) {
                    float face = (e->hasLOS && dist < e->attackRange * 1.5f) ? wantYaw : atan2f(dir.x, -dir.z);
                    e->facingYaw = TurnToward(e->facingYaw, face, 9.0f * dt);
                } else {
                    e->facingYaw = TurnToward(e->facingYaw, wantYaw, 7.0f * dt);
                }
                break;
            }
        }
    }

    /* Bile globs keep flying even if every enemy is dead / dying. */
    UpdateEnemyProjectiles(dt);
}

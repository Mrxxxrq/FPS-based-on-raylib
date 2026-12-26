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

static const EnemyDef s_defs[3] = {
    /* ENEMY_GUARD */
    { "守卫", 48.0f, 2.25f, 1.00f, 15.0f, 15.5f, 7.0f, 1.55f, 0.42f, 0.30f, 2, 4.2f, 0.62f, 100 },
    /* ENEMY_ELITE */
    { "精锐守卫", 84.0f, 2.65f, 1.08f, 19.0f, 18.0f, 11.0f, 1.30f, 0.36f, 0.20f, 3, 3.2f, 0.72f, 250 },
    /* ENEMY_INQUISITOR (boss) */
    { "审判官", 380.0f, 2.15f, 1.72f, 23.0f, 22.0f, 15.0f, 1.10f, 0.48f, 0.15f, 5, 3.4f, 0.95f, 1000 }
};

static float RandF(float a, float b)
{
    return a + (b - a) * ((float)rand() / (float)RAND_MAX);
}

static float ClampF(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static float WrapAngle(float a)
{
    while (a > PI_F) a -= TAU;
    while (a < -PI_F) a += TAU;
    return a;
}

/* Yaw convention: 0 = north (-Z), positive turns clockwise towards east (+X). */
static float YawTo(Vector3 from, Vector3 to)
{
    return atan2f(to.x - from.x, -(to.z - from.z));
}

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
void Enemy_ResetAll(void)
{
    memset(g_enemies, 0, sizeof(g_enemies));
    g_enemyCount = 0;
}

bool Enemy_Spawn(EnemyType type, float cellX, float cellZ, float yawDeg)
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
    e->pos = (Vector3){ cellX * CELL, 0.0f, cellZ * CELL };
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

Enemy *Enemy_GetBoss(void)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (e->active && e->type == ENEMY_INQUISITOR && e->state != EST_DEAD && e->state != EST_DYING) return e;
    }
    return NULL;
}

Texture2D Enemy_GetTexture(EnemyType type)
{
    return (type == ENEMY_GUARD) ? g_texEnemyGuard : g_texEnemyElite;
}

/* ------------------------------------------------------------------------- */
/* Sprite frames                                                             */
/* ------------------------------------------------------------------------- */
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

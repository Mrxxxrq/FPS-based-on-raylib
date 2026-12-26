#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Player g_player;

const WeaponDef g_weaponDefs[3] = {
    /* nameCN, nameEN, magSize, maxReserve, pellets, damage, spreadDeg, fireDelay, reloadTime,
       autoFire, range, recoilPitch, recoilYaw, sound, viewTex, headMult */
    { "手枪",   "PISTOL",  12,  96, 1, 22.0f, 1.3f, 0.33f, 1.05f, false, 44.0f, 1.7f, 0.55f, SFX_PISTOL,  0, 2.6f },
    { "霰弹枪", "SHOTGUN",  6,  36, 8, 11.0f, 5.2f, 0.80f, 1.60f, false, 20.0f, 3.6f, 1.10f, SFX_SHOTGUN, 1, 1.7f },
    { "冲锋枪", "SMG",     32, 160, 1, 13.0f, 2.7f, 0.085f, 1.45f, true, 36.0f, 0.85f, 0.70f, SFX_SMG,    2, 2.0f }
};

static float s_emptyMsgTimer = 0.0f;

static float RandF(float a, float b)
{
    return a + (b - a) * ((float)rand() / (float)RAND_MAX);
}

static float ClampF(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

int Player_CurrentWeapon(void)
{
    return g_player.weapon;
}

void Player_ResetForLevel(void)
{
    Player *p = &g_player;
    memset(p, 0, sizeof(*p));
    memset(&p->shot, 0, sizeof(p->shot));
    p->pos = (Vector3){ 19.5f * CELL, 0.0f, 32.2f * CELL };
    p->yaw = 0.0f;
    p->pitch = -0.03f;
    p->health = 100.0f;
    p->armor = 0.0f;
    p->owned[0] = true;
    p->owned[1] = false;
    p->owned[2] = false;
    p->mag[0] = g_weaponDefs[0].magSize;
    p->reserve[0] = 48;
    p->mag[1] = 0; p->reserve[1] = 0;
    p->mag[2] = 0; p->reserve[2] = 0;
    /* Dev session: weapons unlocked from the panel stay owned (with ammo) across restarts. */
    for (int i = 1; i < 3; i++) {
        if (g_dev.unlockedWeapons[i]) {
            p->owned[i] = true;
            p->mag[i] = g_weaponDefs[i].magSize;
            p->reserve[i] = g_weaponDefs[i].maxReserve;
        }
    }
    p->weapon = 0;
    p->onGround = true;
    p->eyeOffset = PLAYER_EYE;
    p->stepTimer = 0.4f;
    p->switchTimer = 0.0f;
    p->equipPhase = 1.0f;
    p->switchTarget = 0;
    s_emptyMsgTimer = 0.0f;
}

void Player_AddShake(float amount)
{
    g_player.shake = ClampF(g_player.shake + amount, 0.0f, 1.6f);
}

void Player_Damage(float dmg, Vector3 from)
{
    (void)from;
    Player *p = &g_player;
    if (p->dead || dmg <= 0.0f) return;
    if (g_dev.invulnerable) return;
    float absorbed = 0.0f;
    if (p->armor > 0.0f) {
        absorbed = fminf(p->armor, dmg * 0.5f);
        p->armor -= absorbed;
        dmg -= absorbed;
    }
    p->health -= dmg;
    g_game.damageTaken += dmg + absorbed;
    p->hurtFlash = fminf(1.0f, p->hurtFlash + 0.5f + dmg * 0.02f);
    p->shake = ClampF(p->shake + 0.30f + dmg * 0.014f, 0.0f, 1.6f);
    p->lastDamageTime = g_game.time;
    Assets_PlaySfx(SFX_PLAYER_HURT, 0.75f);
    if (p->health <= 0.0f) {
        p->health = 0.0f;
        p->dead = true;
        p->reloading = false;
        p->vy = 0.0f;
        FX_Message("你倒在了黑曜堡的阴影之中……", (Color){ 210, 56, 48, 255 }, 4.0f);
    }
}

/* ------------------------------------------------------------------------- */
/* Pickups                                                                   */
/* ------------------------------------------------------------------------- */
bool Player_CanPickup(PickupKind kind)
{
    Player *p = &g_player;
    if (p->dead) return false;
    if (g_dev.allSigils && kind == PICKUP_SIGIL) return false;
    switch (kind) {
        case PICKUP_HEALTH_S:
        case PICKUP_HEALTH_L:   return p->health < 99.5f || g_dev.invulnerable;
        case PICKUP_ARMOR:      return p->armor < 99.5f || g_dev.invulnerable;
        case PICKUP_AMMO_BULLETS: return p->reserve[0] < g_weaponDefs[0].maxReserve;
        case PICKUP_AMMO_SHELLS:  return p->owned[1] && p->reserve[1] < g_weaponDefs[1].maxReserve;
        case PICKUP_AMMO_SMG:     return p->owned[2] && p->reserve[2] < g_weaponDefs[2].maxReserve;
        case PICKUP_WEAPON_SHOTGUN: return !p->owned[1];
        case PICKUP_WEAPON_SMG:     return !p->owned[2];
        case PICKUP_SIGIL:      return p->sigils < 3;
        default: return false;
    }
}

void Player_RequestWeapon(int slot)
{
    Player *p = &g_player;
    if (p->dead || slot < 0 || slot >= 3) return;
    if (!p->owned[slot] && !g_dev.unlockedWeapons[slot]) return;

    if (p->holstering) {
        if (slot == p->weapon) {
            /* Cancel an in-flight holster: raise the current weapon again. */
            p->holstering = false;
            p->switchTarget = p->weapon;
            p->triggerLatched = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
            return;
        }
        /* Last request wins while the old weapon is still lowering. */
        p->switchTarget = slot;
        p->reloading = false;
        p->reloadTimer = 0.0f;
        p->shellTimer = 0.0f;
        p->pumpTimer = 0.0f;
        return;
    }
    if (slot == p->weapon) return;   /* already held (or already rising) */

    p->switchTarget = slot;
    p->holstering = true;
    p->reloading = false;
    p->reloadTimer = 0.0f;
    p->shellTimer = 0.0f;
    p->pumpTimer = 0.0f;
    p->muzzleTimer = 0.0f;
    p->triggerLatched = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    p->viewKick *= 0.2f;
}

static void EquipWeapon(Player *p, int w)
{
    Player_RequestWeapon(w);
}

bool Player_Pickup(PickupKind kind)
{
    Player *p = &g_player;
    if (!Player_CanPickup(kind)) return false;
    char msg[128];
    const Color colItem = { 240, 222, 170, 255 };
    const Color colGood = { 150, 232, 150, 255 };

    switch (kind) {
        case PICKUP_HEALTH_S: {
            float before = p->health;
            p->health = fminf(100.0f, p->health + 15.0f);
            snprintf(msg, sizeof(msg), "拾取 绷带（生命 +%d）", (int)(p->health - before + 0.5f));
            FX_Message(msg, colGood, 2.2f);
            Assets_PlaySfx(SFX_PICK_HEALTH, 0.7f);
            break;
        }
        case PICKUP_HEALTH_L: {
            float before = p->health;
            p->health = fminf(100.0f, p->health + 40.0f);
            snprintf(msg, sizeof(msg), "拾取 治疗药剂（生命 +%d）", (int)(p->health - before + 0.5f));
            FX_Message(msg, colGood, 2.2f);
            Assets_PlaySfx(SFX_PICK_HEALTH, 0.8f);
            break;
        }
        case PICKUP_ARMOR: {
            float before = p->armor;
            p->armor = fminf(100.0f, p->armor + 30.0f);
            snprintf(msg, sizeof(msg), "拾取 锁子甲（护甲 +%d）", (int)(p->armor - before + 0.5f));
            FX_Message(msg, (Color){ 150, 196, 240, 255 }, 2.2f);
            Assets_PlaySfx(SFX_PICK_ARMOR, 0.75f);
            break;
        }
        case PICKUP_AMMO_BULLETS: {
            int before = p->reserve[0];
            p->reserve[0] = (p->reserve[0] + 18 > g_weaponDefs[0].maxReserve) ? g_weaponDefs[0].maxReserve : p->reserve[0] + 18;
            snprintf(msg, sizeof(msg), "拾取 手枪弹药（+%d）", p->reserve[0] - before);
            FX_Message(msg, colItem, 2.0f);
            Assets_PlaySfx(SFX_PICK_AMMO, 0.7f);
            break;
        }
        case PICKUP_AMMO_SHELLS: {
            int before = p->reserve[1];
            p->reserve[1] = (p->reserve[1] + 8 > g_weaponDefs[1].maxReserve) ? g_weaponDefs[1].maxReserve : p->reserve[1] + 8;
            snprintf(msg, sizeof(msg), "拾取 霰弹（+%d）", p->reserve[1] - before);
            FX_Message(msg, colItem, 2.0f);
            Assets_PlaySfx(SFX_PICK_AMMO, 0.7f);
            break;
        }
        case PICKUP_AMMO_SMG: {
            int before = p->reserve[2];
            p->reserve[2] = (p->reserve[2] + 40 > g_weaponDefs[2].maxReserve) ? g_weaponDefs[2].maxReserve : p->reserve[2] + 40;
            snprintf(msg, sizeof(msg), "拾取 冲锋枪弹药（+%d）", p->reserve[2] - before);
            FX_Message(msg, colItem, 2.0f);
            Assets_PlaySfx(SFX_PICK_AMMO, 0.7f);
            break;
        }
        case PICKUP_WEAPON_SHOTGUN:
            p->owned[1] = true;
            p->mag[1] = g_weaponDefs[1].magSize;
            if (p->reserve[1] < 16) p->reserve[1] = 16;
            FX_Message("获得新武器：霰弹枪（按 2 切换）", (Color){ 255, 214, 130, 255 }, 3.0f);
            Assets_PlaySfx(SFX_PICK_AMMO, 0.85f);
            EquipWeapon(p, 1);
            break;
        case PICKUP_WEAPON_SMG:
            p->owned[2] = true;
            p->mag[2] = g_weaponDefs[2].magSize;
            if (p->reserve[2] < 64) p->reserve[2] = 64;
            FX_Message("获得新武器：冲锋枪（按 3 切换）", (Color){ 255, 214, 130, 255 }, 3.0f);
            Assets_PlaySfx(SFX_PICK_AMMO, 0.85f);
            EquipWeapon(p, 2);
            break;
        case PICKUP_SIGIL:
            p->sigils++;
            snprintf(msg, sizeof(msg), "获得 黑曜圣印（%d/3）", p->sigils);
            FX_Message(msg, (Color){ 190, 160, 255, 255 }, 3.0f);
            Assets_PlaySfx(SFX_PICK_SIGIL, 0.85f);
            if (p->sigils == 3) {
                FX_Message("三枚圣印已集齐——沿大厅北侧石阶而上，开启铁闸！", (Color){ 255, 214, 130, 255 }, 4.0f);
            }
            break;
        default:
            return false;
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* Weapon helpers                                                            */
/* ------------------------------------------------------------------------- */
static void StartReload(void)
{
    Player *p = &g_player;
    int w = p->weapon;
    const WeaponDef *d = &g_weaponDefs[w];
    if (p->reloading || p->holstering || p->equipPhase < 0.98f) return;
    if (p->mag[w] >= d->magSize || (p->reserve[w] <= 0 && !g_dev.infiniteAmmo)) return;
    p->reloading = true;
    p->reloadTimer = d->reloadTime;
    p->shellTimer = 0.0f;
    Assets_PlaySfx(SFX_RELOAD, 0.7f);
}

static void FireWeapon(void);
void Dev_TestReload(void) { StartReload(); }
void Player_TestFire(void) { FireWeapon(); }

static void ResolveFiring(const WeaponDef *d, int w, Vector3 eye, Vector3 dir, Vector3 muzzle, Player *p)
{
    bool rayHit = false, wall = false;
    Vector3 n = { 0.0f, 0.0f, 0.0f };
    int propIdx = -1;
    float tw = World_RaycastEx(eye, dir, d->range, &rayHit, &wall, &n, &propIdx);
    float edist = 0.0f;
    bool head = false;
    Vector3 ep = { 0.0f, 0.0f, 0.0f };
    Enemy *e = Enemy_Raycast(eye, dir, d->range, &edist, &head, &ep);
    ShotFeedback *f = &p->shot;
    float rightAlign = 0.0f;
    if (e && (!rayHit || edist < tw)) {
        float dmg = d->damage;
        if (w == 1) dmg *= ClampF(1.05f - (edist / d->range) * 0.55f, 0.40f, 1.0f);
        if (g_dev.oneShot) dmg = 99999.0f;
        if (head) dmg *= d->headMult;
        bool wasAlive = e->state != EST_DYING && e->state != EST_DEAD;
        Enemy_TakeDamage(e, dmg, head, dir);
        bool killed = wasAlive && (e->state == EST_DYING || e->state == EST_DEAD);
        Vector3 hdir = Vector3Normalize(dir);
        /* Layered gore: fine particle spray, heavier chunks and a short-lived
         * camera-facing blood burst all pushed along the bullet direction. */
        FX_SpawnBlood(ep, hdir, head ? (killed ? 9 : 6) : (killed ? 5 : 3));
        FX_SpawnGore(ep, hdir, d->pellets > 1 ? (head ? 6 : 4) : (head ? 4 : 2), head, killed);
        if (d->pellets == 1 || killed || head) {
            FX_SpawnGoreSplat(ep, hdir, head ? 0.64f : (killed ? 0.56f : 0.38f), head, killed);
        }
        f->hit = true;
        f->killed |= killed;
        if (head) { f->head = true; p->headshotLock = 1.0f; }
        if (killed) {
            f->kill = 1.0f;
            f->hitStrength = 1.0f;
            g_game.hitStop = fmaxf(g_game.hitStop, head ? 0.07f : 0.05f);
            Player_AddShake(head ? 0.34f : 0.24f);
        } else {
            f->hitStrength = fminf(1.0f, fmaxf(f->hitStrength, dmg / e->maxHp + 0.24f));
            if (head) g_game.hitStop = fmaxf(g_game.hitStop, 0.028f);
        }
        rightAlign = Vector3DotProduct(Vector3Normalize(Vector3Subtract(ep, eye)), Vector3Normalize(Vector3CrossProduct(dir, (Vector3){0,1,0})));
        if (d->pellets == 1 || rightAlign > 0.07f || head) FX_AddTracer(muzzle, ep, head ? (Color){255,232,166,255} : (Color){255,214,149,255}, 0.065f);
    } else if (rayHit) {
        Vector3 hit = Vector3Add(eye, Vector3Scale(dir, tw));
        Vector3 nrm = n;
        if (nrm.x == 0.0f && nrm.y == 0.0f && nrm.z == 0.0f) nrm = Vector3Negate(dir);
        bool floorHit = nrm.y > 0.25f;
        if (propIdx >= 0 && propIdx < g_propCount && g_props[propIdx].hp > 0.0f) {
            /* Destructible prop (crate / barrel / pew): chips fly, the shot
             * leaves a mark and eats into the prop's hit points. */
            bool metal = g_props[propIdx].mat == PROP_MAT_METAL;
            FX_SpawnSparks(hit, nrm, d->pellets > 1 ? 4 : 3, (Color){ 255, 190, 96, 255 }, false);
            FX_SpawnDebris(hit, nrm, metal ? PROP_MAT_METAL : PROP_MAT_WOOD, d->pellets > 1 ? 4 : 3, false);
            FX_SpawnImpact(hit, nrm, !metal, metal);
            if (d->pellets == 1 || rightAlign > 0.04f) FX_AddTracer(muzzle, hit, (Color){ 251, 208, 143, 255 }, 0.055f);
            World_DamageProp(propIdx, d->damage, hit, dir);
        } else {
            FX_SpawnSparks(hit, nrm, d->pellets > 1 ? 8 : 5, (Color){ 255, 190, 96, 255 }, false);
            FX_SpawnImpact(hit, nrm, floorHit, false);
            FX_SpawnImpactSmoke(hit, nrm, floorHit);
            if (d->pellets == 1 || rightAlign > 0.04f) FX_AddTracer(muzzle, hit, (Color){ 251, 208, 143, 255 }, 0.055f);
        }
    } else if (d->pellets == 1) {
        Vector3 farPoint = Vector3Add(eye, Vector3Scale(dir, d->range * 0.8f));
        FX_AddTracer(muzzle, farPoint, (Color){237,195,128,255}, 0.045f);
    }
}

static void FireWeapon(void)
{
    Player *p = &g_player;
    int w = p->weapon;
    const WeaponDef *d = &g_weaponDefs[w];

    if (!g_dev.infiniteAmmo) p->mag[w]--;
    g_game.shotsFired++;
    p->fireCooldown = d->fireDelay;
    p->muzzleTimer = w == 0 ? 0.085f : (w == 1 ? 0.125f : 0.065f);
    p->hitAge = 0.0f;
    p->muzzlePitch = p->pitch + p->kickPitch * 0.20f;
    p->muzzleSide = (rand() & 1) ? 1.0f : -1.0f;
    p->viewKick = fminf(1.45f, p->viewKick + (w == 1 ? 1.18f : (w == 0 ? 0.98f : 0.55f)));
    p->flashFade = 1.0f;
    p->fovKick = fminf(9.0f, p->fovKick + (w == 1 ? 6.6f : (w == 0 ? 2.9f : 1.15f)));
    if (w == 2) p->smgCycle ^= 1;
    p->shot.recoil = 1.0f;
    p->shot.damagePop = 0.0f;
    p->hitMarker = 0.0f;
    p->hitMarkerKill = false;
    p->hitMarkerHead = false;
    p->shot.hit = p->shot.killed = p->shot.headshot = false;
    p->shot.kill = p->shot.head = p->shot.hitStrength = 0.0f;
    p->shot.left = p->muzzleSide > 0.0f;
    p->shot.hitSide = p->muzzleSide;
    p->shot.shakeAmount = w == 0 ? 0.34f : (w == 1 ? 1.15f : 0.12f);
    p->shot.muzzleLight = 1.0f;
    p->shot.muzzleSize = w == 1 ? 1.65f : (w == 0 ? 1.0f : 0.78f);
    p->shot.aimSpread = d->pellets > 1 ? 1.0f : 0.38f;
    int zoneX = (int)floorf(p->pos.x / CELL), zoneZ = (int)floorf(p->pos.z / CELL);
    char under = World_Cell(zoneX, zoneZ);
    int noiseKind = (under == '_' || under == 'w') ? 1 : 0;
    Assets_PlaySfxPitch(w == 1 ? SFX_SHOTGUN : (w == 2 ? SFX_SMG : SFX_PISTOL), w == 1 ? 1.0f : (w == 2 ? 0.60f : 0.87f), RandF(0.965f, 1.035f));
    Assets_PlaySfxPitch((noiseKind == 0) ? SFX_IMPACT_STONE : SFX_IMPACT_WOOD, w == 1 ? 0.44f : 0.29f, RandF(0.93f, 1.06f));
    p->kickVelPitch += d->recoilPitch * DEG2RAD * 17.0f;
    p->kickVelYaw += RandF(-1.0f, 1.0f) * d->recoilYaw * DEG2RAD * 9.5f;

    Enemy_AlertNoise(p->pos, w == 1 ? 19.0f : (w == 0 ? 15.0f : 13.0f));

    Camera3D cam = Player_GetCamera();
    Vector3 eye = cam.position;
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, eye));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up));
    static const Vector3 gunOffset[3] = { { .14f, -.075f, .52f }, { .075f, -.058f, .50f }, { .10f, -.060f, .50f } };
    Vector3 muz = Vector3Add(Vector3Add(eye, Vector3Scale(right, gunOffset[w].x)), Vector3Add(Vector3Scale(cam.up, gunOffset[w].y), Vector3Scale(fwd, gunOffset[w].z)));
    FX_SpawnMuzzleSmoke(muz, fwd, w == 1 ? (Color){168,160,150,190} : (Color){158,158,164,120});
    if (w == 1) {
        FX_SpawnMuzzleSmoke(Vector3Add(muz, Vector3Scale(fwd, .17f)), fwd, (Color){168,160,150,150});
        FX_SpawnMuzzleSmoke(Vector3Add(Vector3Add(muz, Vector3Scale(fwd, .34f)), Vector3Scale(right, RandF(-.08f, .08f))), fwd, (Color){150,144,136,115});
    }
    Player_AddShake(p->shot.shakeAmount);
    p->shot.left = p->muzzleSide > 0.0f;
    float baseSpread = d->spreadDeg * DEG2RAD * (1.0f + sinf(p->bobPhase * 2.0f) * p->bobAmount * 0.10f);
    if (w != 1) baseSpread = d->spreadDeg * DEG2RAD;
    float sp = baseSpread * (d->pellets > 1 ? 1.04f : 0.82f);
    if (w == 1) p->pumpTimer = 0.38f;

    for (int i = 0; i < d->pellets; i++) {
        // True camera direction with signed triangular jitter for shotguns; tight recoil-recovering cone for pistols/SMG.
        float a = RandF(0.0f, 1.0f) + RandF(0.0f, 1.0f) - 1.0f;
        float b = RandF(0.0f, 1.0f) + RandF(0.0f, 1.0f) - 1.0f;
        Vector3 dir = Vector3Normalize(Vector3Add(fwd, Vector3Add(Vector3Scale(right, a * sp), Vector3Scale(cam.up, b * sp * 0.94f))));
        ResolveFiring(d, w, eye, dir, muz, p);
    }

    if (p->shot.hit) {
        g_game.shotsHit++;
        p->hitMarkerKill = p->shot.killed;
        p->hitMarkerHead = p->shot.head;
        p->hitMarker = p->shot.killed ? p->headMarker : 0.22f;
        p->shot.combo++;
        p->shot.comboTime = p->shot.killed ? 2.35f : (p->weapon == 2 ? 0.94f : 1.25f);
        p->shot.damagePop = p->shot.killed ? 1.0f : 0.78f;
        Assets_PlaySfxPitch(SFX_HITMARKER, p->shot.killed ? 0.36f : 0.22f, p->shot.killed ? 0.85f : (p->shot.head ? 1.17f : 1.0f));
        Assets_PlaySfx(SFX_IMPACT_KILL, p->shot.killed ? 0.29f : 0.12f);
    } else if (p->shot.comboTime > 0.0f) {
        p->shot.combo = 0;
        p->shot.comboTime = 0.0f;
    }
}

/* ------------------------------------------------------------------------- */
/* Interaction (doors, gate, secret wall)                                    */
/* ------------------------------------------------------------------------- */
static void UpdateInteraction(Player *p)
{
    p->interactKind = 0;
    p->interactPrompt[0] = 0;
    p->interactCx = -1;
    p->interactCy = -1;

    Vector3 org = { p->pos.x, p->pos.y + 1.25f, p->pos.z };
    Vector3 hd = { sinf(p->yaw), 0.0f, -cosf(p->yaw) };
    bool hit = false, wall = false;
    float t = World_Raycast(org, hd, 1.95f, &hit, &wall, NULL);
    if (!hit || !wall || t < 0.15f) return;

    /* Step just BEYOND the surface that was hit: the ray stops on the face of
     * the blocking cell, so sampling at (t - eps) would still be in the floor
     * cell the player stands in.  (t + eps) lands inside the door / gate /
     * secret-wall cell. */
    float hx = org.x + hd.x * (t + 0.05f);
    float hz = org.z + hd.z * (t + 0.05f);
    int cx = (int)floorf(hx / CELL);
    int cy = (int)floorf(hz / CELL);
    if (!World_InBounds(cx, cy)) return;
    char c = g_map[cy][cx];
    p->interactCx = cx;
    p->interactCy = cy;

    if (c == 'D') {
        p->interactKind = 1;
        snprintf(p->interactPrompt, sizeof(p->interactPrompt), "按 E 推开木门");
    } else if (c == 'S') {
        p->interactKind = 4;
        snprintf(p->interactPrompt, sizeof(p->interactPrompt), "按 E 推动密墙");
    } else if (c == 'X') {
        if (p->sigils >= 3 || g_dev.allSigils) {
            p->interactKind = 3;
            snprintf(p->interactPrompt, sizeof(p->interactPrompt), "按 E 开启铁闸");
        } else {
            p->interactKind = 2;
            snprintf(p->interactPrompt, sizeof(p->interactPrompt), "铁闸紧闭 · 需集齐三枚黑曜圣印（%d/3）", p->sigils);
        }
    } else {
        p->interactCx = p->interactCy = -1;
        return;
    }

    if (IsKeyPressed(KEY_E)) Player_Interact();
}

/* Execute the interaction currently under the crosshair.  Triggered by E above
 * and called directly by the AutoShot regression test. */
void Player_Interact(void)
{
    Player *p = &g_player;
    if (p->interactKind == 0 || p->interactCx < 0) return;
    int ix = p->interactCx, iy = p->interactCy;
    if (p->interactKind == 1) {
        World_OpenArea(ix, iy);
        Assets_PlaySfx(SFX_DOOR, 0.8f);
        FX_Message("木门吱呀着打开了", (Color){ 232, 212, 170, 255 }, 2.2f);
        FX_SpawnDust((Vector3){ ix * CELL + CELL * 0.5f, 0.2f, iy * CELL + CELL * 0.5f }, 8, (Color){ 170, 160, 140, 120 });
        p->interactKind = 0; p->interactPrompt[0] = 0;
    } else if (p->interactKind == 3) {
        World_OpenArea(ix, iy);
        Assets_PlaySfx(SFX_GATE, 0.9f);
        FX_Message("铁闸缓缓升起——黑曜圣所就在前方！", (Color){ 255, 214, 130, 255 }, 3.6f);
        FX_SpawnDust((Vector3){ ix * CELL + CELL, 0.3f, iy * CELL + CELL * 0.5f }, 14, (Color){ 170, 160, 150, 130 });
        Player_AddShake(0.45f);
        p->interactKind = 0; p->interactPrompt[0] = 0;
    } else if (p->interactKind == 2) {
        Assets_PlaySfx(SFX_DRY_FIRE, 0.45f);
        snprintf(p->interactPrompt, sizeof(p->interactPrompt), "铁闸纹丝不动——还缺 %d 枚圣印", 3 - p->sigils);
    } else if (p->interactKind == 4) {
        World_OpenArea(ix, iy);
        Assets_PlaySfx(SFX_SECRET, 0.85f);
        FX_Message("机括轻响——密墙后竟藏着一间密室！", (Color){ 200, 176, 255, 255 }, 3.4f);
        FX_SpawnDust((Vector3){ ix * CELL + CELL * 0.5f, 0.2f, iy * CELL + CELL * 0.5f }, 12, (Color){ 160, 150, 150, 130 });
        Player_AddShake(0.3f);
        p->interactKind = 0; p->interactPrompt[0] = 0;
    }
}

/* Re-run the interaction probe without pressing E (used by AutoShot to check
 * that a door in front of the player is detected). */
void Player_ProbeInteraction(void)
{
    UpdateInteraction(&g_player);
}

static void UpdateWeapon(Player *p, float dt)
{
    if (p->holstering) {
        /* Lowering the old weapon: when it is fully off-screen swap the slot. */
        p->equipPhase -= dt / 0.115f;
        if (p->equipPhase <= 0.0f) {
            p->equipPhase = 0.0f;
            p->weapon = p->switchTarget;
            p->holstering = false;
            p->viewKick = 0.0f;
            p->landKick *= 0.35f;
            Assets_PlaySfxPitch(SFX_SWITCH, 0.42f, (float[]){ 0.92f, 1.05f, 0.82f }[p->weapon]);
        }
        return;
    }
    if (p->equipPhase < 1.0f) {
        /* Raising the freshly selected weapon. */
        p->equipPhase += dt / 0.155f;
        if (p->equipPhase >= 1.0f) p->equipPhase = 1.0f;
        return;
    }
    const WeaponDef *d = &g_weaponDefs[p->weapon];
    if (p->reloading) {
        p->reloadTimer -= dt;
        // Action timings: eject magazine / lift breech, insert a new charge, rack slide / pump. Keep the sound tied to the contact.
        float u = 1.0f - ClampF(p->reloadTimer / d->reloadTime, 0.0f, 1.0f);
        if (p->weapon == 2) {
            if (p->shellTimer <= 0.0f && u >= 0.27f && u < 0.84f) {
                p->shellTimer = 0.088f;
                Assets_PlaySfxPitch(SFX_RELOAD, 0.18f, 1.15f + u * 0.16f);
            }
            p->shellTimer -= dt;
        } else if (p->shellTimer <= 0.0f && u >= 0.46f) {
            p->shellTimer = 10.0f;
            Assets_PlaySfxPitch(SFX_RELOAD, 0.32f, p->weapon == 1 ? 0.87f : 1.07f);
        }
        if (p->reloadTimer <= 0.0f) {
            p->reloading = false;
            int need = d->magSize - p->mag[p->weapon];
            if (g_dev.infiniteAmmo) p->mag[p->weapon] = d->magSize;
            else {
                int take = need < p->reserve[p->weapon] ? need : p->reserve[p->weapon];
                p->mag[p->weapon] += take;
                p->reserve[p->weapon] -= take;
            }
            p->pumpTimer = p->weapon == 1 ? 0.22f : 0.0f;
        }
    }
    if (p->weapon == 1 && p->shot.recoil > 0.025f) {
        static bool s_pumpChambered = false;
        if (p->pumpTimer > 0.0f) {
            if (p->pumpTimer > 0.16f) Assets_PlaySfxPitch(SFX_SHELL, 0.25f, 0.74f);
            p->pumpTimer -= dt;
            if (!s_pumpChambered && p->pumpTimer <= 0.12f) {
                Assets_PlaySfxPitch(SFX_SHELL, 0.27f, 0.91f);
                s_pumpChambered = true;
            }
            if (p->pumpTimer <= 0.0f) { s_pumpChambered = false; p->pumpTimer = 0.0f; }
        }
    }
}

const char *Player_CurrentInteractPrompt(void)
{
    return g_player.interactPrompt;
}

/* Footsteps are surface-aware: plank floors, the red carpet and bare stone
 * each have their own four-shot CC0 set (see audio/SOURCES.md). */
static SfxId StepSoundAt(const Player *p, int variant)
{
    char c = World_Cell((int)floorf(p->pos.x / CELL), (int)floorf(p->pos.z / CELL));
    if (c == '_' || c == 'w') return (SfxId)(SFX_STEP_WOOD1 + (variant & 3));
    if (c == 'r') return (SfxId)(SFX_STEP_CARPET1 + (variant & 3));
    return (SfxId)(SFX_STEP_STONE1 + (variant & 3));
}

/* ------------------------------------------------------------------------- */
/* Per-frame update                                                          */
/* ------------------------------------------------------------------------- */
void Player_Update(float dt)
{
    Player *p = &g_player;
    if (p->dead) {
        if (p->hurtFlash > 0.0f) p->hurtFlash -= dt * 1.2f;
        if (p->shake > 0.0f) p->shake *= expf(-5.0f * dt);
        return;
    }

    /* ---- timers ---- */
    if (p->muzzleTimer > 0.0f) p->muzzleTimer -= dt;
    if (p->hitMarker > 0.0f) p->hitMarker -= dt;
    if (p->hurtFlash > 0.0f) p->hurtFlash -= dt * 1.9f;
    if (p->fireCooldown > 0.0f) p->fireCooldown -= dt;
    p->fovKick *= expf(-11.0f * dt);
    p->flashFade *= expf(-15.0f * dt);
    if (p->shot.comboTime > 0.0f) { p->shot.comboTime -= dt; if (p->shot.comboTime <= 0.0f) p->shot.combo = 0; }
    if (p->headMarker > 0.0f) p->headMarker -= dt;
    if (p->headshotLock > 0.0f) p->headshotLock -= dt;
    p->hitAge += dt;
    p->shot.recoil *= expf(-13.5f * dt);
    p->shot.kill *= expf(-7.0f * dt);
    p->shot.head *= expf(-12.0f * dt);
    p->shot.hitStrength *= expf(-7.0f * dt);
    p->shot.aimSpread *= expf(-8.0f * dt);
    p->shot.damagePop *= expf(-5.5f * dt);
    p->healthEcho += (p->health - p->healthEcho) * fminf(1.0f, dt * 3.5f);
    p->armorEcho += (p->armor - p->armorEcho) * fminf(1.0f, dt * 3.5f);
    if (s_emptyMsgTimer > 0.0f) s_emptyMsgTimer -= dt;
    p->viewKick *= expf(-13.0f * dt);
    p->landKick *= expf(-9.0f * dt);
    p->shake *= expf(-4.2f * dt);
    if (p->shake < 0.002f) p->shake = 0.0f;

    UpdateWeapon(p, dt);

    /* ---- look ---- */
    Vector2 md = GetMouseDelta();
    p->aimSwayX += (md.x - p->aimSwayX) * fminf(1.0f, dt * 10.0f);
    p->aimSwayY += (md.y - p->aimSwayY) * fminf(1.0f, dt * 10.0f);
    if (g_game.stateTime > 0.12f) {
        md.x = ClampF(md.x, -90.0f, 90.0f);
        md.y = ClampF(md.y, -90.0f, 90.0f);
        p->yaw += md.x * 0.0025f;
        p->pitch -= md.y * 0.0025f;
    }
    p->yaw += ((IsKeyDown(KEY_RIGHT) ? 1.0f : 0.0f) - (IsKeyDown(KEY_LEFT) ? 1.0f : 0.0f)) * 2.3f * dt;
    p->pitch += ((IsKeyDown(KEY_UP) ? 1.0f : 0.0f) - (IsKeyDown(KEY_DOWN) ? 1.0f : 0.0f)) * 1.7f * dt;
    p->pitch = ClampF(p->pitch, -1.25f, 1.25f);
    while (p->yaw > PI_F) p->yaw -= TAU;
    while (p->yaw < -PI_F) p->yaw += TAU;

    /* ---- movement ---- */
    p->crouch = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_C);
    float eyeTarget = p->crouch ? PLAYER_CROUCH_EYE : PLAYER_EYE;
    p->eyeOffset += (eyeTarget - p->eyeOffset) * fminf(1.0f, dt * 11.0f);

    float mf = (IsKeyDown(KEY_W) ? 1.0f : 0.0f) - (IsKeyDown(KEY_S) ? 1.0f : 0.0f);
    float ms = (IsKeyDown(KEY_D) ? 1.0f : 0.0f) - (IsKeyDown(KEY_A) ? 1.0f : 0.0f);
    if (mf != 0.0f || ms != 0.0f) {
        float l = sqrtf(mf * mf + ms * ms);
        mf /= l; ms /= l;
    }
    bool sprint = IsKeyDown(KEY_LEFT_SHIFT) && mf > 0.1f && !p->crouch && p->onGround;
    float speed = p->crouch ? 2.1f : (sprint ? 5.6f : 3.5f);
    float fx = sinf(p->yaw), fz = -cosf(p->yaw);
    float rx = cosf(p->yaw), rz = sinf(p->yaw);
    float wx = (fx * mf + rx * ms) * speed;
    float wz = (fz * mf + rz * ms) * speed;
    float accel = p->onGround ? 16.0f : 4.5f;
    float k = 1.0f - expf(-accel * dt);
    p->vx += (wx - p->vx) * k;
    p->vz += (wz - p->vz) * k;

    if (fabsf(p->vx) > 1e-5f) {
        if (!World_BlockedAt(p->pos.x + p->vx * dt, p->pos.z, PLAYER_RADIUS)) p->pos.x += p->vx * dt;
        else p->vx = 0.0f;
    }
    if (fabsf(p->vz) > 1e-5f) {
        if (!World_BlockedAt(p->pos.x, p->pos.z + p->vz * dt, PLAYER_RADIUS)) p->pos.z += p->vz * dt;
        else p->vz = 0.0f;
    }
    p->landImpact += (ClampF(p->vy * 0.041f, -0.19f, 0.19f) - p->landImpact) * fminf(1.0f, dt * 16.0f);

    if (p->onGround && IsKeyPressed(KEY_SPACE) && !p->crouch) {
        p->vy = 5.3f;
        p->onGround = false;
        Assets_PlaySfxPitch(StepSoundAt(p, rand() % 4), 0.42f, 0.84f);
    }
    p->vy -= 15.0f * dt;
    p->pos.y += p->vy * dt;
    if (p->pos.y <= 0.0f) {
        if (!p->onGround) {
            p->landKick = ClampF(fabsf(p->vy) * 0.022f, 0.03f, 0.20f) + 0.04f;
            Assets_PlaySfxPitch(StepSoundAt(p, rand() % 4), 0.55f, 0.84f);
        }
        p->pos.y = 0.0f;
        p->vy = 0.0f;
        p->onGround = true;
    }

    float hs = sqrtf(p->vx * p->vx + p->vz * p->vz);
    p->sprintBlend += ((sprint && hs > 1.8f ? 1.0f : 0.0f) - p->sprintBlend) * fminf(1.0f, dt * 7.0f);
    if (p->onGround && hs > 0.6f) {
        p->stepTimer -= dt * (hs / 3.5f);
        if (p->stepTimer <= 0.0f) {
            p->stepTimer = 0.48f;
            SfxId st = StepSoundAt(p, rand() % 4);
            bool soft = (st >= SFX_STEP_CARPET1 && st <= SFX_STEP_CARPET4);
            float vol = p->crouch ? 0.22f : (sprint ? 0.56f : 0.42f);
            if (soft) vol *= 0.78f;
            Assets_PlaySfxPitch(st, vol, RandF(0.93f, 1.07f));
            if (sprint) Enemy_AlertNoise(p->pos, 6.5f);
        }
        p->bobPhase += dt * hs * 1.9f;
        p->bobAmount += (1.0f - p->bobAmount) * fminf(1.0f, dt * 8.0f);
    } else {
        p->bobAmount += (0.0f - p->bobAmount) * fminf(1.0f, dt * 8.0f);
    }

    /* ---- recoil spring ---- */
    p->kickVelPitch += (-p->kickPitch * 130.0f - p->kickVelPitch * 15.0f) * dt;
    p->kickVelYaw += (-p->kickYaw * 130.0f - p->kickVelYaw * 15.0f) * dt;
    p->kickPitch += p->kickVelPitch * dt;
    p->kickYaw += p->kickVelYaw * dt;

    /* ---- weapon selection ---- */
    // Selection is decoupled from the raise/lower animation: the latest valid
    // request always wins, and pressing the current slot cancels a holster.
    static const int slotKeys[3] = { KEY_ONE, KEY_TWO, KEY_THREE };
    static const int padSlots[3] = { KEY_KP_1, KEY_KP_2, KEY_KP_3 };
    for (int i = 0; i < 3; i++) if (IsKeyPressed(slotKeys[i]) || IsKeyPressed(padSlots[i])) Player_RequestWeapon(i);
    int wheel = (int)GetMouseWheelMove();
    if (wheel != 0) {
        int base = p->holstering ? p->switchTarget : p->weapon;
        for (int n = 1; n <= 3; n++) {
            int slot = (base + (wheel > 0 ? n : 3 - n)) % 3;
            if (p->owned[slot] || g_dev.unlockedWeapons[slot]) { Player_RequestWeapon(slot); break; }
        }
    }
    if (!p->holstering && p->equipPhase >= 1.0f && !p->reloading && p->mag[p->weapon] == 0 &&
        (p->reserve[p->weapon] > 0 || g_dev.infiniteAmmo)) {
        StartReload();   /* empty magazine after a swap reloads as soon as it is raised */
    }
    if (IsKeyPressed(KEY_R)) StartReload();

    /* ---- interaction prompt & E key ---- */
    UpdateInteraction(p);

    /* ---- firing ---- */
    const WeaponDef *wd = &g_weaponDefs[p->weapon];
    bool wantFire = wd->autoFire ? IsMouseButtonDown(MOUSE_BUTTON_LEFT) : IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) p->triggerLatched = false;
    if (wantFire && !p->triggerLatched && !p->holstering && p->equipPhase >= 1.0f && !p->reloading && p->fireCooldown <= 0.0f) {
        if (p->mag[p->weapon] > 0) {
            FireWeapon();
        } else if (p->reserve[p->weapon] > 0 || g_dev.infiniteAmmo) {
            StartReload();
        } else {
            p->fireCooldown = 0.30f;
            Assets_PlaySfx(SFX_DRY_FIRE, 0.5f);
            if (s_emptyMsgTimer <= 0.0f) {
                s_emptyMsgTimer = 2.5f;
                FX_Message("弹药耗尽！", (Color){ 230, 150, 90, 255 }, 1.6f);
            }
        }
    }

    /* ---- victory: step into the shrine portal ---- */
    if (g_game.state == STATE_PLAYING) {
        float px = 20.0f * CELL, pz = 1.95f * CELL;
        float dx = p->pos.x - px, dz = p->pos.z - pz;
        if (dx * dx + dz * dz < 1.05f * 1.05f) {
            Game_SetState(STATE_VICTORY);
        }
    }
}

Camera3D Player_GetCamera(void)
{
    Player *p = &g_player;
    float bobY = sinf(p->bobPhase * 2.0f) * 0.030f * p->bobAmount;
    float eye = p->eyeOffset + bobY - p->landKick;
    float t = g_game.time;
    float sh = p->shake;
    float syaw = (sinf(t * 51.0f) * 0.65f + sinf(t * 29.0f + 1.7f) * 0.35f) * sh * 0.045f;
    float spitch = (sinf(t * 43.0f + 0.9f) * 0.7f + sinf(t * 67.0f) * 0.3f) * sh * 0.040f;
    float roll = (sinf(t * 37.0f) * 0.72f + sinf(t * 53.0f + 0.6f) * 0.28f) * sh * 0.016f + p->kickYaw * 0.55f;

    float yaw = p->yaw + p->kickYaw + syaw;
    float pitch = ClampF(p->pitch + p->kickPitch + spitch, -1.40f, 1.40f);

    Camera3D cam;
    memset(&cam, 0, sizeof(cam));
    cam.position = (Vector3){ p->pos.x, p->pos.y + eye, p->pos.z };
    cam.target = (Vector3){
        cam.position.x + sinf(yaw) * cosf(pitch),
        cam.position.y + sinf(pitch),
        cam.position.z - cosf(yaw) * cosf(pitch)
    };
    cam.up = (Vector3){ sinf(roll) * cosf(yaw), cosf(roll), sinf(roll) * sinf(yaw) };
    cam.fovy = 64.0f + p->fovKick;
    cam.projection = CAMERA_PERSPECTIVE;
    return cam;
}

/* ------------------------------------------------------------------------- */
/* HUD: first-person viewmodel + hit marker                                  */
/* ------------------------------------------------------------------------- */
/* ------------------------------------------------------------------------- */
/* First-person viewmodel                                                    */
/*                                                                           */
/* Hand-painted frames adapted from Freedoom (pistol / shotgun / chaingun).  */
/* Each frame is anchored at its bottom-centre; every pose offset (bob, aim  */
/* inertia, recoil, reload, holster, landing) is layered in window pixels so */
/* the 1280x800 window keeps the sprites pixel-crisp (nearest filtering).    */
/* ------------------------------------------------------------------------- */
static const float kAnchorX[3] = { 892.0f, 648.0f, 892.0f };
static const float kAnchorY[3] = { 820.0f, 826.0f, 800.0f };
static const float kMuzzleIdleX[3] = { -30.0f, 0.0f, 0.0f };
static const float kMuzzleIdleY[3] = { -324.0f, -346.0f, -300.0f };
static const float kMuzzleFireX[3] = { 0.0f, 0.0f, 0.0f };
static const float kMuzzleFireY[3] = { -384.0f, -356.0f, -300.0f };
static const float kFlashSize[3] = { 170.0f, 330.0f, 100.0f };

static void DrawViewFrame(Texture2D tex, float px, float py, float rotDeg, Color tint)
{
    float w = (float)tex.width, h = (float)tex.height;
    DrawTexturePro(tex, (Rectangle){ 0.0f, 0.0f, w, h }, (Rectangle){ px, py, w, h },
                   (Vector2){ w * 0.5f, h }, rotDeg, tint);
}

void Player_DrawViewModel(void)
{
    Player *p = &g_player;
    if (p->dead || p->equipPhase <= 0.015f) return;
    if (p->equipPhase < 1.0f && !p->holstering && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) p->triggerLatched = true;

    /* p->weapon is always the frame on screen: it stays on the old slot while
     * lowering and flips to the new slot the instant the swap completes. */
    int w = p->weapon;
    bool raised = !p->holstering && p->equipPhase >= 0.985f && !p->reloading;
    bool firing = raised && p->muzzleTimer > 0.0f;
    if (w < 0 || w > 2) w = 0;

    Texture2D tex = g_texView[w];
    float mdx = kMuzzleIdleX[w], mdy = kMuzzleIdleY[w];
    if (firing) {
        if (w == 2) {
            tex = p->smgCycle ? g_texViewB[2] : g_texViewFire[2];
            mdx = kMuzzleFireX[2];
            mdy = p->smgCycle ? -270.0f : -294.0f;
        } else {
            tex = g_texViewFire[w];
            mdx = kMuzzleFireX[w];
            mdy = kMuzzleFireY[w];
        }
    }

    float t = g_game.time;
    float bob = p->bobAmount;
    float swayX = sinf(p->bobPhase) * 9.0f * bob - sinf(p->bobPhase * 2.0f) * 3.0f * bob;
    float swayY = fabsf(cosf(p->bobPhase)) * 7.0f * bob;
    swayX += sinf(t * 0.9f + 0.4f) * 2.2f;
    swayY += sinf(t * 1.6f) * 1.8f + bob * fabsf(sinf(t * 3.2f)) * 2.2f;
    swayX += ClampF(p->aimSwayX * 0.55f, -16.0f, 16.0f);
    swayY += ClampF(p->aimSwayY * 0.45f, -12.0f, 12.0f);
    swayY += p->landImpact * 85.0f;
    swayX += (p->vx * cosf(p->yaw) + p->vz * sinf(p->yaw)) * 1.15f;

    float kick = p->viewKick;
    float side = p->shot.hitSide >= 0.0f ? 1.0f : -1.0f;
    if (p->muzzleSide != 0.0f) side = p->muzzleSide;
    float kickX = (w == 1 ? -18.0f : (w == 0 ? 9.0f : 3.0f)) * kick * side;
    float kickY = (w == 1 ? 46.0f : (w == 0 ? 30.0f : 9.0f)) * kick;
    float roll = (w == 1 ? 5.4f : (w == 0 ? 4.6f : 1.0f)) * kick * side;
    roll += -8.5f * p->sprintBlend;

    float drop = 0.0f, extraRoll = 0.0f, extraX = 0.0f;
    if (p->holstering) {
        float e = 1.0f - p->equipPhase;
        float k = e * e * (3.0f - 2.0f * e);
        drop += 190.0f * k;
        extraRoll += -7.0f * k;
        extraX += 26.0f * k;
    } else if (p->equipPhase < 1.0f) {
        float e = 1.0f - p->equipPhase;
        drop += 172.0f * e * e;
        extraRoll += (w == 0 ? -5.0f : 6.0f) * e;
        extraX += 18.0f * e;
    } else if (p->reloading) {
        float u = 1.0f - ClampF(p->reloadTimer / g_weaponDefs[w].reloadTime, 0.0f, 1.0f);
        float lift = sinf(ClampF(u, 0.0f, 1.0f) * PI_F);
        float sm = lift * lift * (3.0f - 2.0f * lift);
        drop += sm * (w == 2 ? 132.0f : 108.0f);
        if (w == 0) {
            float th = sinf(ClampF((u - 0.18f) / 0.62f, 0.0f, 1.0f) * PI_F);
            extraX -= th * 34.0f;
            extraRoll -= 9.0f * sm + 2.2f * sinf(u * 40.0f) * th;
            drop += 8.0f * sinf(u * 36.0f) * th;
        } else if (w == 1) {
            float load = sinf(ClampF((u - 0.20f) / 0.34f, 0.0f, 1.0f) * PI_F);
            float pump = sinf(ClampF((u - 0.66f) / 0.26f, 0.0f, 1.0f) * PI_F);
            extraX -= load * 20.0f;
            drop += load * 26.0f + pump * 34.0f;
            extraRoll += 5.0f * sm + load * 7.0f - pump * 4.0f;
        } else {
            float mag = sinf(ClampF((u - 0.15f) / 0.48f, 0.0f, 1.0f) * PI_F);
            float bolt = sinf(ClampF((u - 0.74f) / 0.20f, 0.0f, 1.0f) * PI_F);
            extraX -= mag * 14.0f + bolt * 6.0f;
            drop += mag * 60.0f + bolt * 10.0f;
            extraRoll -= mag * 5.0f;
        }
        drop += sinf(u * 6.0f) * 3.0f * sm;
    }

    float px = kAnchorX[w] + swayX + kickX + extraX;
    float py = kAnchorY[w] + swayY + kickY + drop;
    float rot = roll + extraRoll;

    /* The muzzle light warms the metal for a couple of frames after a shot. */
    float flash = ClampF(p->flashFade, 0.0f, 1.0f);
    Color tint = { 255, (unsigned char)(255 - 18.0f * flash), (unsigned char)(255 - 44.0f * flash), 255 };
    DrawViewFrame(tex, px, py, rot, tint);
    if (flash > 0.04f) {
        BeginBlendMode(BLEND_ADDITIVE);
        Color add = { 110, 76, 40, (unsigned char)(150.0f * flash) };
        DrawViewFrame(tex, px, py, rot, add);
        EndBlendMode();
    }

    if (firing) {
        float rad = rot * DEG2RAD, cs = cosf(rad), sn = sinf(rad);
        float mx = px + cs * mdx - sn * mdy;
        float my = py + sn * mdx + cs * mdy;
        float mlen = w == 1 ? 0.125f : (w == 0 ? 0.085f : 0.065f);
        float a = ClampF(p->muzzleTimer / mlen, 0.0f, 1.0f);
        float pulse = 0.86f + 0.30f * (1.0f - a);
        float fs = kFlashSize[w] * pulse;
        BeginBlendMode(BLEND_ADDITIVE);
        Color c1 = { 255, (unsigned char)(222.0f + 18.0f * kick), (unsigned char)(162.0f + 42.0f * kick), (unsigned char)(235.0f * a) };
        DrawTexturePro(g_texMuzzle, (Rectangle){ 0, 0, 128, 128 }, (Rectangle){ mx, my, fs, fs },
                       (Vector2){ fs * 0.5f, fs * 0.5f }, side * 13.0f, c1);
        if (w == 1) {
            float fs2 = fs * 0.72f;
            Color c2 = { 255, 240, 205, (unsigned char)(235.0f * a) };
            DrawTexturePro(g_texMuzzleStar, (Rectangle){ 0, 0, 128, 128 }, (Rectangle){ mx, my, fs2, fs2 },
                           (Vector2){ fs2 * 0.5f, fs2 * 0.5f }, side * 29.0f + 12.0f, c2);
        }
        EndBlendMode();
    }
}

void Player_DrawHitmarker(void)
{
    Player *p = &g_player;
    if (p->hitMarker <= 0.0f) return;
    float len = p->hitMarkerKill ? 15.0f : 9.0f;
    float a = ClampF(p->hitMarker / (p->hitMarkerKill ? 0.32f : 0.22f), 0.0f, 1.0f);
    float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f;
    float gap = 8.0f + (1.0f - a) * (p->hitMarkerKill ? 11.0f : 4.6f);
    Color c;
    if (p->hitMarkerKill) c = (Color){ 255, 122, 90, (unsigned char)(255.0f * a) };
    else if (p->hitMarkerHead) c = (Color){ 255, 221, 127, (unsigned char)(255.0f * a) };
    else c = (Color){ 242, 242, 229, (unsigned char)(235.0f * a) };
    // Diagonal X with soft-rim separation; red for kills, warm gold for a head hit.
    for (int i = 0; i < 4; i++) {
        float sx = (i & 1) ? 1.0f : -1.0f;
        float sy = (i & 2) ? 1.6f : -1.6f;
        Vector2 v0 = { cx + sx * gap, cy + sy * gap };
        Vector2 v1 = { cx + sx * (gap + len), cy + sy * (gap + len) };
        float th = p->hitMarkerKill ? 3.3f : (p->hitMarkerHead ? 2.8f : 2.1f);
        DrawLineEx(v0, v1, th + 2.0f, (Color){ 16, 10, 11, (unsigned char)(157.0f * a) });
        DrawLineEx(v0, v1, th, c);
    }
    if (p->hitMarkerKill) {
        Color rim = c; rim.a = (unsigned char)(a * 88.0f);
        DrawCircleLines(cx, cy, gap * .74f + 18.0f * (1.0f - a), rim);
    }
}

void Player_DrawShotFeedback(void)
{
    Player *p = &g_player;
    const ShotFeedback *f = &p->shot;
    const float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f;
    bool alive = g_game.state == STATE_PLAYING && !g_devUI.open;
    // Per-weapon reticle: a crosshair that blooms with recoil.
    if (alive && p->equipPhase > .8f && !p->holstering) {
        float openness = 1.0f - p->equipPhase;
        float sc = f->aimSpread;
        float gap = (p->weapon == 1 ? 11.0f : (p->weapon == 2 ? 7.0f : 6.0f)) + sc * (p->weapon == 1 ? 19.0f : (p->weapon == 2 ? 11.0f : 6.0f));
        Color c = p->weapon == 1 ? (Color){ 255, 236, 196, 240 } : (Color){ 242, 246, 236, 232 };
        Color rim = { 5, 6, 16, 215 };
        float arm = p->weapon == 1 ? 9.0f : (p->weapon == 2 ? 6.0f : 7.0f);
        float th = 2.2f;
        static const float kDirX[4] = { -1.0f, 1.0f, 0.0f, 0.0f };
        static const float kDirY[4] = { 0.0f, 0.0f, -1.0f, 1.0f };
        for (int i = 0; i < 4; i++) {
            /* Four ticks around the true screen centre (cx, cy). */
            Vector2 a = { cx + kDirX[i] * gap, cy + kDirY[i] * gap };
            Vector2 b = { cx + kDirX[i] * (gap + arm), cy + kDirY[i] * (gap + arm) };
            DrawLineEx(a, b, th + 1.65f, rim);
            DrawLineEx(a, b, th, c);
        }
        /* Centre pip keeps the aim point readable for the wide shotgun spread. */
        DrawCircle((int)cx, (int)cy, p->weapon == 1 ? 2.7f : 2.5f, rim);
        DrawCircle((int)cx, (int)cy, p->weapon == 1 ? 1.7f : 1.5f, c);
        if (p->reloading || openness > 0.0f) DrawRectangle((int)cx - 3, (int)cy + 25, 6, 16, (Color){ 188, 164, 112, 135 });
    }
    if (p->headshotLock > 0.0f && f->comboTime > 0.0f && (p->shot.hit || f->damagePop > .018f)) {
        float a = ClampF(p->headshotLock / .22f, 0.0f, 1.04f);
        Font font = Game_GetUiFont(0, 48);
        Vector2 hs = MeasureTextEx(font, "爆头", 24.0f, 2.5f);
        float hx = cx - hs.x * .5f, hy = cy - 122.0f - (1.0f - a) * 6.0f;
        DrawTextEx(font, "爆头", (Vector2){ hx + 1.7f, hy + 1.3f }, 24.0f, 2.5f, (Color){ 23, 14, 12, (unsigned char)(a * 225.0f) });
        DrawTextEx(font, "爆头", (Vector2){ hx, hy }, 24.0f, 2.5f, (Color){ 255, 214, 138, (unsigned char)(a * 255.0f) });
        DrawRectangle((int)(cx - 10), (int)(hy + 32), (int)Clamp(a * 14.0f, 0.0f, 20.0f), 2, (Color){ 242, 186, 106, (unsigned char)(215.0f * a) });
    }
    if (f->combo > 1 && f->comboTime > 0.0f) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%d 连击", f->combo);
        float a = ClampF(f->comboTime / .35f, 0.0f, 1.0f);
        float pop = ClampF(f->damagePop, 0.0f, 1.0f);
        Font font = Game_GetUiFont(0, 38);
        float x = cx + 59.0f, y = cy - 105.0f;
        float csz = pop > 0.35f ? 36.0f : 24.0f;
        DrawTextEx(font, buf, (Vector2){ x + 2, y + 2 }, csz, 1.2f, (Color){ 15, 8, 12, (unsigned char)(225.0f * a) });
        DrawTextEx(font, buf, (Vector2){ x, y }, csz, 1.2f, f->combo >= 4 ? (Color){ 244, 178, 100, (unsigned char)(255.0f * a) } : (Color){ 232, 220, 196, (unsigned char)(235.0f * a) });
    }
    int w = p->weapon;
    if (alive && (f->killed || f->head) && p->hitAge < .34f) {
        Font tag = Game_GetUiFont(0, 52);
        const char *text = f->killed ? (f->head ? "爆头击杀" : "击杀") : "爆头";
        float pop = ClampF(1.0f - p->hitAge / .34f, 0.0f, 1.0f);
        float x = cx - 55.0f * (w == 1 ? -1.0f : 1.0f), y = cy + 31.0f + p->hitAge * 15.0f;
        float sz = 24.0f;
        Vector2 ts = MeasureTextEx(tag, text, sz, 2.0f);
        Color col = f->killed ? (Color){ 255, 139, 105, (unsigned char)(255.0f * pop) } : (Color){ 255, 216, 153, (unsigned char)(255.0f * pop) };
        DrawRectangle((int)(x - 4), (int)(y + 1), (int)ts.x + 8, (int)ts.y + 1, (Color){ 12, 8, 13, (unsigned char)(136.0f * pop) });
        DrawTextEx(tag, text, (Vector2){ x + 1.5f, y + 1.5f }, sz, 2.0f, (Color){ 20, 10, 10, (unsigned char)(225.0f * pop) });
        DrawTextEx(tag, text, (Vector2){ x, y }, sz, 2.0f, col);
    }
}

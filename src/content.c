/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 内容包加载（src/content.c）
 * =============================================================================
 *
 *  引擎 / 资源分离的边界：
 *    · engine（src/*.c）只实现通用机制：碰撞 / 渲染 / 光照 / AI 状态机 / 武器状态机 /
 *      背包规则解释器 / 掉落表解释器 / 文案格式化。代码里不写死武器、敌人、道具、
 *      关卡数值或坐标。
 *    · content（resources/**）定义“这款游戏是什么”：manifest → 关卡 JSON、武器 /
 *      敌人 / 拾取物 / 道具原型 / 掉落表 / 规则 / 文案。
 *  本模块把 game.json 指向的内容文件加载进若干固定容量的原型数组，并提供按 id
 *  查找与传统 UI 文案格式化。修改数值 / 名称 / 贴图路径 / 掉落权重只改资源，无需重编译。
 *
 *  加载顺序（有依赖）：
 *     文案 → weapons → pickups（引用 weapon id）→ loot（引用 pickup / weapon id）
 *          → enemies（引用 loot id）→ props（引用 loot / material 名）→ rules（引用 weapon id）
 * =============================================================================
 */
#include "game.h"
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

WeaponDef g_weaponDefs[MAX_WEAPONS];
int g_weaponCount = 0;
EnemyDef g_enemyDefs[MAX_ENEMY_TYPES];
int g_enemyTypeCount = 0;
PickupTypeDef g_pickupTypes[MAX_PICKUP_TYPES];
int g_pickupTypeCount = 0;
PropTypeDef g_propTypes[MAX_PROP_TYPES];
int g_propTypeCount = 0;
LootTable g_lootTables[MAX_LOOT_TABLES];
int g_lootTableCount = 0;
ContentRules g_rules;

#define MAX_LOC_ENTRIES 320
static char s_locKeys[MAX_LOC_ENTRIES][48];
static char s_locVals[MAX_LOC_ENTRIES][768];
static int s_locCount = 0;

typedef struct ObjectiveRule {
    char doorOpen[24];
    char doorClosed[24];
    int relicsAtLeast;        /* -1 = 不检查 */
    bool devAllRelics;
    bool devUnlocked;
    char textKey[40];
} ObjectiveRule;
static ObjectiveRule s_objectives[MAX_OBJECTIVES];
static int s_objectiveCount = 0;

static char s_levelPath[160] = "levels/obsidian_keep.json";
static bool s_loaded = false;

/* ------------------------------------------------------------------------- */
/* helpers                                                                   */
/* ------------------------------------------------------------------------- */
static void CopyStr(char *dst, size_t n, const char *src)
{
    if (!dst || n == 0) return;
    snprintf(dst, n, "%s", src ? src : "");
}

static Texture2D LoadPointTexture(const char *path)
{
    Texture2D t = LoadTexture(path);
    if (t.id == 0) TraceLog(LOG_WARNING, "Content: missing texture %s", path);
    else SetTextureFilter(t, TEXTURE_FILTER_POINT);
    return t;
}

static void ReadVec2(const JsonValue *arr, float *x, float *y, float dx, float dy)
{
    float f[2];
    if (Json_NumArray(arr, f, 2) == 2) { *x = f[0]; *y = f[1]; }
    else { *x = dx; *y = dy; }
}

static void ReadVec3(const JsonValue *arr, float *o, float dx, float dy, float dz)
{
    float f[3];
    if (Json_NumArray(arr, f, 3) == 3) { o[0] = f[0]; o[1] = f[1]; o[2] = f[2]; }
    else { o[0] = dx; o[1] = dy; o[2] = dz; }
}

static JsonValue *LoadJsonFile(const char *path)
{
    char *text = Json_ReadFile(path, NULL);
    if (!text) { TraceLog(LOG_ERROR, "Content: cannot read %s", path); return NULL; }
    JsonValue *root = Json_Parse(text);
    free(text);
    if (!root) TraceLog(LOG_ERROR, "Content: invalid JSON in %s", path);
    return root;
}

typedef struct SfxBinding { const char *name; int id; } SfxBinding;
static const SfxBinding s_sfxBindings[] = {
    { "pistol", SFX_PISTOL }, { "shotgun", SFX_SHOTGUN }, { "smg", SFX_SMG },
    { "enemy_shot", SFX_ENEMY_SHOT }, { "enemy_alert", SFX_ENEMY_ALERT },
    { "enemy_pain", SFX_ENEMY_PAIN }, { "enemy_death", SFX_ENEMY_DEATH },
    { "inquisitor_alert", SFX_INQ_ALERT }, { "pickup_health", SFX_PICK_HEALTH },
    { "pickup_ammo", SFX_PICK_AMMO }, { "pickup_armor", SFX_PICK_ARMOR },
    { "pickup_sigil", SFX_PICK_SIGIL }, { "shell", SFX_SHELL }, { "reload", SFX_RELOAD },
    { "door_open", SFX_DOOR }, { "gate_open", SFX_GATE },
};
static int SfxFromKey(const char *name)
{
    if (!name) return SFX_PISTOL;
    for (int i = 0; i < (int)(sizeof(s_sfxBindings) / sizeof(s_sfxBindings[0])); i++) {
        if (strcmp(s_sfxBindings[i].name, name) == 0) return s_sfxBindings[i].id;
    }
    TraceLog(LOG_WARNING, "Content: unknown sfx key '%s'", name);
    return SFX_PISTOL;
}

/* ------------------------------------------------------------------------- */
/* id lookups                                                                */
/* ------------------------------------------------------------------------- */
int Content_FindWeapon(const char *id)
{
    for (int i = 0; i < g_weaponCount; i++) if (strcmp(g_weaponDefs[i].id, id) == 0) return i;
    return -1;
}
int Content_FindEnemy(const char *id)
{
    for (int i = 0; i < g_enemyTypeCount; i++) if (strcmp(g_enemyDefs[i].id, id) == 0) return i;
    return -1;
}
int Content_FindPickup(const char *id)
{
    for (int i = 0; i < g_pickupTypeCount; i++) if (strcmp(g_pickupTypes[i].id, id) == 0) return i;
    return -1;
}
int Content_FindPropType(const char *id)
{
    for (int i = 0; i < g_propTypeCount; i++) if (strcmp(g_propTypes[i].id, id) == 0) return i;
    return -1;
}
int Content_FindLootTable(const char *id)
{
    for (int i = 0; i < g_lootTableCount; i++) if (strcmp(g_lootTables[i].id, id) == 0) return i;
    return -1;
}

/* ------------------------------------------------------------------------- */
/* locale                                                                    */
/* ------------------------------------------------------------------------- */
static void LoadLocale(const char *path)
{
    s_locCount = 0;
    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    int n = Json_Count(root);
    for (int i = 0; i < n && s_locCount < MAX_LOC_ENTRIES; i++) {
        const char *key = Json_KeyAt(root, i);
        const JsonValue *v = Json_ValAt(root, i);
        if (strcmp(key, "comment") == 0 || Json_Type(v) != JSON_STRING) continue;
        CopyStr(s_locKeys[s_locCount], sizeof(s_locKeys[s_locCount]), key);
        CopyStr(s_locVals[s_locCount], sizeof(s_locVals[s_locCount]), Json_Str(v, ""));
        s_locCount++;
    }
    Json_Free(root);
}

const char *Loc_Get(const char *key)
{
    for (int i = 0; i < s_locCount; i++) if (strcmp(s_locKeys[i], key) == 0) return s_locVals[i];
    return key;
}

static char s_fmtBuf[8][1024];
static int s_fmtNext = 0;

const char *Loc_Fmt(const char *key, ...)
{
    const char *tmpl = Loc_Get(key);
    char *out = s_fmtBuf[s_fmtNext++ % 8];
    CopyStr(out, 1024, tmpl);
    va_list ap;
    va_start(ap, key);
    for (;;) {
        const char *tok = va_arg(ap, const char *);
        if (!tok) break;
        const char *val = va_arg(ap, const char *);
        if (!val) break;
        char pat[48];
        snprintf(pat, sizeof(pat), "{%s}", tok);
        size_t pl = strlen(pat);
        char *hit;
        while ((hit = strstr(out, pat)) != NULL) {
            size_t tail = strlen(hit + pl);
            size_t vl = strlen(val);
            if ((size_t)(hit - out) + vl + tail + 1 > 1024) break;
            memmove(hit + vl, hit + pl, tail + 1);
            memcpy(hit, val, vl);
        }
    }
    va_end(ap);
    return out;
}

/* ------------------------------------------------------------------------- */
/* weapons                                                                   */
/* ------------------------------------------------------------------------- */
static void LoadWeaponDefs(const char *path)
{
    g_weaponCount = 0;
    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    const JsonValue *arr = Json_Get(root, "weapons");
    int n = Json_Count(arr);
    for (int i = 0; i < n && g_weaponCount < MAX_WEAPONS; i++) {
        const JsonValue *o = Json_At(arr, i);
        WeaponDef *w = &g_weaponDefs[g_weaponCount++];
        memset(w, 0, sizeof(*w));
        w->texIdle.id = w->texFire.id = w->texFireB.id = w->texUI.id = 0;
        CopyStr(w->id, sizeof(w->id), Json_Str(Json_Get(o, "id"), "weapon"));
        CopyStr(w->nameCN, sizeof(w->nameCN), Json_Str(Json_Get(o, "nameCN"), w->id));
        CopyStr(w->nameEN, sizeof(w->nameEN), Json_Str(Json_Get(o, "nameEN"), w->id));
        w->magSize = (int)Json_Num(Json_Get(o, "magSize"), 12);
        w->maxReserve = (int)Json_Num(Json_Get(o, "maxReserve"), 96);
        w->pellets = (int)Json_Num(Json_Get(o, "pellets"), 1);
        w->damage = (float)Json_Num(Json_Get(o, "damage"), 10.0);
        w->spreadDeg = (float)Json_Num(Json_Get(o, "spreadDeg"), 1.0);
        w->fireDelay = (float)Json_Num(Json_Get(o, "fireDelay"), 0.3);
        w->reloadTime = (float)Json_Num(Json_Get(o, "reloadTime"), 1.0);
        w->autoFire = Json_Bool(Json_Get(o, "autoFire"), 0) != 0;
        w->range = (float)Json_Num(Json_Get(o, "range"), 40.0);
        w->recoilPitch = (float)Json_Num(Json_Get(o, "recoilPitch"), 1.0);
        w->recoilYaw = (float)Json_Num(Json_Get(o, "recoilYaw"), 0.5);
        w->headMult = (float)Json_Num(Json_Get(o, "headMult"), 1.0);
        w->sound = (SfxId)SfxFromKey(Json_Str(Json_Get(o, "sound"), "pistol"));
        const char *profile = Json_Str(Json_Get(o, "viewProfile"), "pistol");
        w->viewProfile = strcmp(profile, "shotgun") == 0 ? 1 : (strcmp(profile, "smg") == 0 ? 2 : 0);

        const JsonValue *sp = Json_Get(o, "sprites");
        const char *idlePath = Json_Str(Json_Get(sp, "idle"), NULL);
        const char *firePath = Json_Str(Json_Get(sp, "fire"), NULL);
        const char *fireBPath = Json_Str(Json_Get(sp, "fireB"), NULL);
        const char *uiPath = Json_Str(Json_Get(sp, "ui"), NULL);
        if (idlePath) w->texIdle = LoadPointTexture(idlePath);
        if (firePath) w->texFire = LoadPointTexture(firePath);
        if (fireBPath) { w->texFireB = LoadPointTexture(fireBPath); w->hasFireB = w->texFireB.id > 0; }
        if (uiPath) w->texUI = LoadPointTexture(uiPath);

        ReadVec2(Json_Get(o, "anchor"), &w->anchorX, &w->anchorY, 892.0f, 820.0f);
        ReadVec2(Json_Get(o, "muzzleIdle"), &w->muzzleIdleX, &w->muzzleIdleY, 0.0f, -320.0f);
        ReadVec2(Json_Get(o, "muzzleFire"), &w->muzzleFireX, &w->muzzleFireY, 0.0f, -360.0f);
        if (Json_Get(o, "muzzleFireB")) ReadVec2(Json_Get(o, "muzzleFireB"), &w->muzzleFireBX, &w->muzzleFireBY, w->muzzleFireX, w->muzzleFireY);
        else { w->muzzleFireBX = w->muzzleFireX; w->muzzleFireBY = w->muzzleFireY; }
        w->flashSize = (float)Json_Num(Json_Get(o, "flashSize"), 170.0);
        w->muzzleTime = (float)Json_Num(Json_Get(o, "muzzleTime"), 0.085);
        w->muzzlePower = (float)Json_Num(Json_Get(o, "muzzlePower"), 0.5);
        w->shake = (float)Json_Num(Json_Get(o, "shake"), 0.3);
        w->muzzleSize = (float)Json_Num(Json_Get(o, "muzzleSize"), 1.0);
        w->muzzleLight = 1.0f;
        w->aimSpread = (float)Json_Num(Json_Get(o, "aimSpread"), 0.38);
        w->pumpTime = (float)Json_Num(Json_Get(o, "pumpTime"), 0.0);
        w->viewKick = (float)Json_Num(Json_Get(o, "viewKick"), 0.8);
        w->fovKick = (float)Json_Num(Json_Get(o, "fovKick"), 2.0);
        w->noiseRadius = (float)Json_Num(Json_Get(o, "noiseRadius"), 14.0);
        w->fireVolume = (float)Json_Num(Json_Get(o, "fireVolume"), 0.8);
        w->impactVolume = (float)Json_Num(Json_Get(o, "impactVolume"), 0.3);
        w->comboTime = (float)Json_Num(Json_Get(o, "comboTime"), 1.25);
        const JsonValue *kick = Json_Get(o, "kick");
        w->kickX = (float)Json_Num(Json_Get(kick, "x"), 0.0);
        w->kickY = (float)Json_Num(Json_Get(kick, "y"), 20.0);
        w->roll = (float)Json_Num(Json_Get(kick, "roll"), 2.0);
        w->equipRoll = (float)Json_Num(Json_Get(kick, "equipRoll"), 0.0);
        w->reloadDrop = (float)Json_Num(Json_Get(kick, "reloadDrop"), 110.0);
        ReadVec3(Json_Get(o, "gunOffset"), w->gunOffset, 0.1f, -0.06f, 0.5f);
        const JsonValue *ret = Json_Get(o, "reticle");
        w->reticleGap = (float)Json_Num(Json_Get(ret, "gap"), 6.0);
        w->reticleSpread = (float)Json_Num(Json_Get(ret, "spread"), 6.0);
        w->reticleArm = (float)Json_Num(Json_Get(ret, "arm"), 7.0);
        float rc[4] = { 242, 246, 236, 232 };
        if (Json_NumArray(Json_Get(ret, "color"), rc, 4) == 4 && rc[0] <= 1.0f && rc[1] <= 1.0f && rc[2] <= 1.0f) {
            rc[0] *= 255; rc[1] *= 255; rc[2] *= 255; rc[3] *= 255;
        }
        w->reticleColor = (Color){ (unsigned char)rc[0], (unsigned char)rc[1], (unsigned char)rc[2], (unsigned char)rc[3] };
    }
    Json_Free(root);
}

/* ------------------------------------------------------------------------- */
/* pickups                                                                   */
/* ------------------------------------------------------------------------- */
static void LoadPickupDefs(const char *path)
{
    g_pickupTypeCount = 0;
    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    const JsonValue *arr = Json_Get(root, "pickups");
    int n = Json_Count(arr);
    for (int i = 0; i < n && g_pickupTypeCount < MAX_PICKUP_TYPES; i++) {
        const JsonValue *o = Json_At(arr, i);
        PickupTypeDef *p = &g_pickupTypes[g_pickupTypeCount++];
        memset(p, 0, sizeof(*p));
        CopyStr(p->id, sizeof(p->id), Json_Str(Json_Get(o, "id"), "pickup"));
        CopyStr(p->name, sizeof(p->name), Json_Str(Json_Get(o, "name"), p->id));
        const char *effect = Json_Str(Json_Get(o, "effect"), "health");
        p->effect = strcmp(effect, "armor") == 0 ? PICKUP_EFFECT_ARMOR :
                    (strcmp(effect, "ammo") == 0 ? PICKUP_EFFECT_AMMO :
                    (strcmp(effect, "weapon") == 0 ? PICKUP_EFFECT_WEAPON :
                    (strcmp(effect, "sigil") == 0 ? PICKUP_EFFECT_SIGIL : PICKUP_EFFECT_HEALTH)));
        p->amount = (float)Json_Num(Json_Get(o, "amount"), 0.0);
        p->weaponIndex = -1;
        const char *wid = Json_Str(Json_Get(o, "weapon"), NULL);
        if (wid) {
            p->weaponIndex = Content_FindWeapon(wid);
            if (p->weaponIndex < 0) TraceLog(LOG_WARNING, "Content: pickup '%s' references unknown weapon '%s'", p->id, wid);
        }
        p->reserveMin = (int)Json_Num(Json_Get(o, "reserveMin"), 0);
        CopyStr(p->texturePath, sizeof(p->texturePath), Json_Str(Json_Get(o, "texture"), ""));
        if (p->texturePath[0]) p->tex = LoadPointTexture(p->texturePath);
        p->size = (float)Json_Num(Json_Get(o, "size"), 0.58);
        p->radius = (float)Json_Num(Json_Get(o, "radius"), 1.15);
        p->bobAmp = (float)Json_Num(Json_Get(o, "bobAmp"), 0.06);
        p->bobSpeed = (float)Json_Num(Json_Get(o, "bobSpeed"), 2.3);
        p->pulse = Json_Bool(Json_Get(o, "pulse"), 0) != 0;
        float tint[3] = { 1, 1, 1 };
        Json_NumArray(Json_Get(o, "tint"), tint, 3);
        p->tint = (Color){ (unsigned char)(tint[0] * 255.0f), (unsigned char)(tint[1] * 255.0f), (unsigned char)(tint[2] * 255.0f), 255 };
        CopyStr(p->messageKey, sizeof(p->messageKey), Json_Str(Json_Get(o, "message"), "pickup.health"));
        p->sound = (SfxId)SfxFromKey(Json_Str(Json_Get(o, "sound"), "pickup_health"));
        p->volume = (float)Json_Num(Json_Get(o, "volume"), 0.7);
        ReadVec3(Json_Get(o, "color"), p->msgColor, 0.94f, 0.87f, 0.67f);
    }
    Json_Free(root);
}

/* ------------------------------------------------------------------------- */
/* loot tables                                                               */
/* ------------------------------------------------------------------------- */
static int ResolvePickupId(const JsonValue *v)
{
    if (!v) return -1;
    if (Json_Type(v) == JSON_NULL) return -1;
    const char *id = Json_Str(v, NULL);
    if (!id) return -1;
    int idx = Content_FindPickup(id);
    if (idx < 0) TraceLog(LOG_WARNING, "Content: loot references unknown pickup '%s'", id);
    return idx;
}

static void LoadLootTables(const char *path)
{
    g_lootTableCount = 0;
    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    const JsonValue *tables = Json_Get(root, "tables");
    int tn = Json_Count(tables);
    for (int i = 0; i < tn && g_lootTableCount < MAX_LOOT_TABLES; i++) {
        LootTable *t = &g_lootTables[g_lootTableCount++];
        memset(t, 0, sizeof(*t));
        CopyStr(t->id, sizeof(t->id), Json_KeyAt(tables, i));
        const JsonValue *arr = Json_ValAt(tables, i);
        int en = Json_Count(arr);
        for (int k = 0; k < en && t->count < MAX_LOOT_ENTRIES; k++) {
            const JsonValue *o = Json_At(arr, k);
            LootEntry *e = &t->entries[t->count++];
            memset(e, 0, sizeof(*e));
            int weight = (int)Json_Num(Json_Get(o, "weight"), 0);
            e->weight = weight;
            e->always = weight <= 0;
            e->ifOwnedWeapon = -1;
            const JsonValue *pk = Json_Get(o, "pickup");
            if (Json_Type(pk) == JSON_OBJECT) {
                e->conditional = true;
                e->ifOwnedWeapon = Content_FindWeapon(Json_Str(Json_Get(pk, "ifOwnedWeapon"), ""));
                e->thenPickup = ResolvePickupId(Json_Get(pk, "then"));
                e->elsePickup = ResolvePickupId(Json_Get(pk, "else"));
            } else {
                e->pickup = ResolvePickupId(pk);
            }
            const JsonValue *off = Json_Get(o, "offset");
            if (off) ReadVec3(off, e->offset, 0.0f, 0.0f, 0.0f);
        }
    }
    Json_Free(root);
}

/* ------------------------------------------------------------------------- */
/* enemies                                                                   */
/* ------------------------------------------------------------------------- */
/*
 * LoadEnemyDefs —— 读取 resources/defs/enemies.json（v2.4：3D 僵尸版）。
 * 新增字段：model（GLB 路径，相对 resources/）、anims{idle,move,attack,hit,death}（clip 名）、
 * attackType(melee|slam|spit)、radius/height（碰撞圆柱，米）、hitTime、attackAnimSpeed、
 * hitAnimSpeed、moveAnimSpeed、lungeSpeed、slamRadius、projectileSpeed、splashRadius、
 * staggerThreshold / staggerChance、sounds.attack/attackPitch/attackVol。
 * 模型下标与 clip 下标 / 时长由 Enemy3D_LoadAll 在之后解析并写回。
 */
static void LoadEnemyDefs(const char *path)
{
    g_enemyTypeCount = 0;
    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    const JsonValue *arr = Json_Get(root, "enemies");
    int n = Json_Count(arr);
    for (int i = 0; i < n && g_enemyTypeCount < MAX_ENEMY_TYPES; i++) {
        const JsonValue *o = Json_At(arr, i);
        EnemyDef *e = &g_enemyDefs[g_enemyTypeCount++];
        memset(e, 0, sizeof(*e));
        CopyStr(e->id, sizeof(e->id), Json_Str(Json_Get(o, "id"), "enemy"));
        CopyStr(e->nameCN, sizeof(e->nameCN), Json_Str(Json_Get(o, "nameCN"), e->id));
        e->hp = (float)Json_Num(Json_Get(o, "hp"), 50.0);
        e->speed = (float)Json_Num(Json_Get(o, "speed"), 2.2);
        e->scale = (float)Json_Num(Json_Get(o, "scale"), 1.0);
        if (!(e->scale > 0.05f)) e->scale = 1.0f;
        e->radius = (float)Json_Num(Json_Get(o, "radius"), 0.36f * e->scale);
        e->height = (float)Json_Num(Json_Get(o, "height"), 1.86f * e->scale);
        e->attackRange = (float)Json_Num(Json_Get(o, "attackRange"), 2.0);
        e->sightRange = (float)Json_Num(Json_Get(o, "sightRange"), 15.0);
        e->damage = (float)Json_Num(Json_Get(o, "damage"), 8.0);
        e->cooldown = (float)Json_Num(Json_Get(o, "cooldown"), 1.5);
        e->alertVol = (float)Json_Num(Json_Get(o, "alertVol"), 0.65);
        e->score = (int)Json_Num(Json_Get(o, "score"), 100);
        e->boss = Json_Bool(Json_Get(o, "boss"), 0) != 0;
        ReadVec3(Json_Get(o, "tint"), e->tint, 1, 1, 1);
        const JsonValue *snd = Json_Get(o, "sounds");
        e->alertSfx = (SfxId)SfxFromKey(Json_Str(Json_Get(snd, "alert"), "enemy_alert"));
        e->alertPitch = (float)Json_Num(Json_Get(snd, "alertPitch"), 0.0);
        e->deathPitch = (float)Json_Num(Json_Get(snd, "deathPitch"), 0.0);
        e->painSound = Json_Bool(Json_Get(snd, "pain"), 1) != 0;
        {
            const char *akey = Json_Str(Json_Get(snd, "attack"), NULL);
            e->attackSfx = akey ? (SfxId)SfxFromKey(akey) : (SfxId)-1;
            e->attackPitch = (float)Json_Num(Json_Get(snd, "attackPitch"), 1.0);
            e->attackVol = (float)Json_Num(Json_Get(snd, "attackVol"), 0.5);
        }
        const JsonValue *st = Json_Get(o, "stagger");
        e->staggerNormal = (float)Json_Num(Json_Get(st, "normal"), 0.30);
        e->staggerHead = (float)Json_Num(Json_Get(st, "head"), 0.45);
        e->staggerThreshold = (float)Json_Num(Json_Get(o, "staggerThreshold"), 20.0);
        e->staggerChance = (int)Json_Num(Json_Get(o, "staggerChance"), 30);
        CopyStr(e->deathMessageKey, sizeof(e->deathMessageKey), Json_Str(Json_Get(o, "deathMessageKey"), ""));
        ReadVec3(Json_Get(o, "deathMessageColor"), e->deathMessageColor, 1.0f, 0.84f, 0.47f);
        e->lootTable = Content_FindLootTable(Json_Str(Json_Get(o, "lootTable"), ""));

        /* ---- 3D 模型 / 动画 ---- */
        CopyStr(e->modelPath, sizeof(e->modelPath), Json_Str(Json_Get(o, "model"), ""));
        e->modelIndex = -1;
        e->clipIdle = e->clipMove = e->clipAttack = e->clipHit = e->clipDeath = -1;
        const JsonValue *an = Json_Get(o, "anims");
        CopyStr(e->animIdle, sizeof(e->animIdle), Json_Str(Json_Get(an, "idle"), "Idle"));
        CopyStr(e->animMove, sizeof(e->animMove), Json_Str(Json_Get(an, "move"), "Walk"));
        CopyStr(e->animAttack, sizeof(e->animAttack), Json_Str(Json_Get(an, "attack"), "Attack"));
        CopyStr(e->animHit, sizeof(e->animHit), Json_Str(Json_Get(an, "hit"), "Hit"));
        CopyStr(e->animDeath, sizeof(e->animDeath), Json_Str(Json_Get(an, "death"), "Death"));
        const char *at = Json_Str(Json_Get(o, "attackType"), "melee");
        e->attackType = strcmp(at, "slam") == 0 ? ENEMY_ATTACK_SLAM : (strcmp(at, "spit") == 0 ? ENEMY_ATTACK_SPIT : ENEMY_ATTACK_MELEE);
        e->hitTime = (float)Json_Num(Json_Get(o, "hitTime"), 0.55);
        e->attackAnimSpeed = (float)Json_Num(Json_Get(o, "attackAnimSpeed"), 1.0);
        e->hitAnimSpeed = (float)Json_Num(Json_Get(o, "hitAnimSpeed"), 1.0);
        e->moveAnimSpeed = (float)Json_Num(Json_Get(o, "moveAnimSpeed"), 1.0);
        e->lungeSpeed = (float)Json_Num(Json_Get(o, "lungeSpeed"), 0.0);
        e->slamRadius = (float)Json_Num(Json_Get(o, "slamRadius"), 2.8);
        e->projectileSpeed = (float)Json_Num(Json_Get(o, "projectileSpeed"), 12.0);
        e->splashRadius = (float)Json_Num(Json_Get(o, "splashRadius"), 1.8);
    }
    Json_Free(root);
}

/* ------------------------------------------------------------------------- */
/* prop archetypes                                                           */
/* ------------------------------------------------------------------------- */
static void LoadPropTypes(const char *path)
{
    g_propTypeCount = 0;
    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    const JsonValue *props = Json_Get(root, "props");
    int n = Json_Count(props);
    for (int i = 0; i < n && g_propTypeCount < MAX_PROP_TYPES; i++) {
        PropTypeDef *p = &g_propTypes[g_propTypeCount++];
        memset(p, 0, sizeof(*p));
        CopyStr(p->id, sizeof(p->id), Json_KeyAt(props, i));
        const JsonValue *o = Json_ValAt(props, i);
        p->shape = strcmp(Json_Str(Json_Get(o, "shape"), "box"), "cylinder") == 0 ? 1 : 0;
        CopyStr(p->materialName, sizeof(p->materialName), Json_Str(Json_Get(o, "material"), "floor_step"));
        ReadVec3(Json_Get(o, "size"), p->size, 1.0f, 1.0f, 1.0f);
        ReadVec3(Json_Get(o, "tint"), p->tint, 1.0f, 1.0f, 1.0f);
        for (int k = 0; k < 3; k++) p->tint[k] = p->tint[k] < 0.0f ? 0.0f : (p->tint[k] > 1.0f ? 1.0f : p->tint[k]);
        p->solid = Json_Bool(Json_Get(o, "solid"), 1) != 0;
        p->hp = (float)Json_Num(Json_Get(o, "hp"), 0.0);
        const char *dc = Json_Str(Json_Get(o, "damageClass"), "stone");
        p->damageClass = strcmp(dc, "wood") == 0 ? PROP_MAT_WOOD : (strcmp(dc, "metal") == 0 ? PROP_MAT_METAL : PROP_MAT_STONE);
        const char *lt = Json_Str(Json_Get(o, "lootTable"), NULL);
        p->lootTable = lt ? Content_FindLootTable(lt) : -1;
        p->material = -1;
        CopyStr(p->modelId, sizeof(p->modelId), Json_Str(Json_Get(o, "model"), ""));
        p->modelIndex = -1;
        p->modelYawDeg = (float)Json_Num(Json_Get(o, "modelYawDeg"), 0.0);
        p->modelScale = (float)Json_Num(Json_Get(o, "modelScale"), 1.0);
        if (!(p->modelScale > 0.0001f)) p->modelScale = 1.0f;
    }
    Json_Free(root);
}

/* ------------------------------------------------------------------------- */
/* rules + objectives                                                        */
/* ------------------------------------------------------------------------- */
static void LoadRules(const char *path)
{
    memset(&g_rules, 0, sizeof(g_rules));
    g_rules.maxHealth = 100.0f; g_rules.maxArmor = 100.0f;
    g_rules.startHealth = 100.0f; g_rules.startArmor = 0.0f;
    g_rules.startPitch = -0.03f;
    /* v2.3 玩家移动手感默认值（rules.json 的 movement{} 可逐项覆盖）。 */
    g_rules.walkSpeed = 4.8f;
    g_rules.sprintSpeed = 7.6f;
    g_rules.crouchSpeed = 2.8f;
    g_rules.jumpVelocity = 6.2f;
    g_rules.gravity = 15.0f;
    g_rules.groundAccel = 18.0f;
    g_rules.airAccel = 6.0f;
    CopyStr(g_rules.relicName, sizeof(g_rules.relicName), "圣印");
    CopyStr(g_rules.relicShort, sizeof(g_rules.relicShort), "圣印");
    g_rules.relicRequired = 3;
    g_rules.gateRequiresRelics = 3;
    g_rules.startWeapon = 0;
    s_objectiveCount = 0;

    JsonValue *root = LoadJsonFile(path);
    if (!root) return;
    g_rules.maxHealth = (float)Json_Num(Json_Get(root, "maxHealth"), 100.0);
    g_rules.maxArmor = (float)Json_Num(Json_Get(root, "maxArmor"), 100.0);
    g_rules.startHealth = (float)Json_Num(Json_Get(root, "startHealth"), 100.0);
    g_rules.startArmor = (float)Json_Num(Json_Get(root, "startArmor"), 0.0);
    g_rules.startPitch = (float)Json_Num(Json_Get(root, "startPitchRad"), -0.03);
    CopyStr(g_rules.relicName, sizeof(g_rules.relicName), Json_Str(Json_Get(root, "relicName"), "圣印"));
    CopyStr(g_rules.relicShort, sizeof(g_rules.relicShort), Json_Str(Json_Get(root, "relicShort"), "圣印"));
    g_rules.relicRequired = (int)Json_Num(Json_Get(root, "relicRequired"), 3);
    g_rules.gateRequiresRelics = (int)Json_Num(Json_Get(root, "gateRequiresRelics"), g_rules.relicRequired);
    g_rules.startWeapon = Content_FindWeapon(Json_Str(Json_Get(root, "startWeapon"), "pistol"));
    if (g_rules.startWeapon < 0 && g_weaponCount > 0) g_rules.startWeapon = 0;
    CopyStr(g_rules.allRelicsMessageKey, sizeof(g_rules.allRelicsMessageKey),
            Json_Str(Json_Get(root, "allRelicsMessageKey"), "msg.all_relics"));

    /* movement{}：玩家 X/Z 水平速度、Y 起跳速度、重力与加减速响应。全部走内容包，
     * 改手感不用重新编译；非正数视为无效并回落到上面的默认值。 */
    const JsonValue *mv = Json_Get(root, "movement");
    if (mv) {
        g_rules.walkSpeed    = (float)Json_Num(Json_Get(mv, "walkSpeed"), g_rules.walkSpeed);
        g_rules.sprintSpeed  = (float)Json_Num(Json_Get(mv, "sprintSpeed"), g_rules.sprintSpeed);
        g_rules.crouchSpeed  = (float)Json_Num(Json_Get(mv, "crouchSpeed"), g_rules.crouchSpeed);
        g_rules.jumpVelocity = (float)Json_Num(Json_Get(mv, "jumpVelocity"), g_rules.jumpVelocity);
        g_rules.gravity      = (float)Json_Num(Json_Get(mv, "gravity"), g_rules.gravity);
        g_rules.groundAccel  = (float)Json_Num(Json_Get(mv, "groundAccel"), g_rules.groundAccel);
        g_rules.airAccel     = (float)Json_Num(Json_Get(mv, "airAccel"), g_rules.airAccel);
    }
    if (g_rules.walkSpeed <= 0.1f) g_rules.walkSpeed = 4.8f;
    if (g_rules.sprintSpeed <= 0.1f) g_rules.sprintSpeed = 7.6f;
    if (g_rules.crouchSpeed <= 0.1f) g_rules.crouchSpeed = 2.8f;
    if (g_rules.jumpVelocity <= 0.1f) g_rules.jumpVelocity = 6.2f;
    if (g_rules.gravity <= 0.1f) g_rules.gravity = 15.0f;
    if (g_rules.groundAccel <= 0.1f) g_rules.groundAccel = 18.0f;
    if (g_rules.airAccel <= 0.1f) g_rules.airAccel = 6.0f;

    const JsonValue *lo = Json_Get(root, "startLoadout");
    int ln = Json_Count(lo);
    for (int i = 0; i < ln && g_rules.startLoadoutCount < MAX_WEAPONS; i++) {
        const JsonValue *o = Json_At(lo, i);
        int wi = Content_FindWeapon(Json_Str(Json_Get(o, "weapon"), ""));
        if (wi < 0) continue;
        int k = g_rules.startLoadoutCount++;
        g_rules.startLoadout[k].weapon = wi;
        g_rules.startLoadout[k].mag = (int)Json_Num(Json_Get(o, "mag"), g_weaponDefs[wi].magSize);
        g_rules.startLoadout[k].reserve = (int)Json_Num(Json_Get(o, "reserve"), 0);
    }
    if (g_rules.startLoadoutCount == 0 && g_weaponCount > 0) {
        g_rules.startLoadout[0].weapon = g_rules.startWeapon;
        g_rules.startLoadout[0].mag = g_weaponDefs[g_rules.startWeapon].magSize;
        g_rules.startLoadout[0].reserve = g_weaponDefs[g_rules.startWeapon].maxReserve / 2;
        g_rules.startLoadoutCount = 1;
    }
    if (g_rules.startWeapon < 0) g_rules.startWeapon = 0;

    const JsonValue *objs = Json_Get(root, "objectives");
    int on = Json_Count(objs);
    for (int i = 0; i < on && s_objectiveCount < MAX_OBJECTIVES; i++) {
        const JsonValue *o = Json_At(objs, i);
        ObjectiveRule *r = &s_objectives[s_objectiveCount++];
        memset(r, 0, sizeof(*r));
        CopyStr(r->doorOpen, sizeof(r->doorOpen), Json_Str(Json_Get(o, "ifDoorOpen"), ""));
        CopyStr(r->doorClosed, sizeof(r->doorClosed), Json_Str(Json_Get(o, "ifDoorClosed"), ""));
        r->relicsAtLeast = (int)Json_Num(Json_Get(o, "ifRelicsAtLeast"), -1);
        r->devAllRelics = Json_Bool(Json_Get(o, "ifDevAllRelics"), 0) != 0;
        r->devUnlocked = Json_Bool(Json_Get(o, "ifDevUnlocked"), 0) != 0;
        CopyStr(r->textKey, sizeof(r->textKey), Json_Str(Json_Get(o, "text"), ""));
    }
    Json_Free(root);
}

const char *Content_ObjectiveText(void)
{
    char got[16], need[16], missing[16];
    snprintf(got, sizeof(got), "%d", g_player.sigils);
    snprintf(need, sizeof(need), "%d", g_rules.relicRequired);
    snprintf(missing, sizeof(missing), "%d", g_rules.relicRequired - g_player.sigils > 0 ? g_rules.relicRequired - g_player.sigils : 0);
    for (int i = 0; i < s_objectiveCount; i++) {
        const ObjectiveRule *r = &s_objectives[i];
        bool ok = true;
        if (r->doorOpen[0]) {
            int di = World_FindDoor(r->doorOpen);
            if (di < 0 || !World_DoorIsOpen(di)) ok = false;
        }
        if (ok && r->doorClosed[0]) {
            int di = World_FindDoor(r->doorClosed);
            if (di >= 0 && !World_DoorIsClosed(di)) ok = false;
        }
        if (ok && r->relicsAtLeast >= 0 && g_player.sigils < r->relicsAtLeast) ok = false;
        if (ok && r->devAllRelics && !g_dev.allSigils) ok = false;
        if (ok && r->devUnlocked && !g_dev.unlocked) ok = false;
        if (!ok) continue;
        return Loc_Fmt(r->textKey, "relic", g_rules.relicName, "got", got, "need", need, "missing", missing, NULL);
    }
    return "";
}

/* ------------------------------------------------------------------------- */
/* entry points                                                              */
/* ------------------------------------------------------------------------- */
const char *Content_LevelPath(void) { return s_levelPath; }

int Content_Load(const char *manifestPath)
{
    JsonValue *root = LoadJsonFile(manifestPath);
    if (!root) return 0;
    const char *locale = Json_Str(Json_Get(root, "locale"), "locale/zh-CN.json");
    const char *weapons = Json_Str(Json_Get(root, "weapons"), "defs/weapons.json");
    const char *pickups = Json_Str(Json_Get(root, "pickups"), "defs/pickups.json");
    const char *loot = Json_Str(Json_Get(root, "loot"), "defs/loot.json");
    const char *enemies = Json_Str(Json_Get(root, "enemies"), "defs/enemies.json");
    const char *props = Json_Str(Json_Get(root, "props"), "defs/props.json");
    const char *rules = Json_Str(Json_Get(root, "rules"), "defs/rules.json");
    const char *models = Json_Str(Json_Get(root, "models"), "defs/models.json");
    char modelsPath[160];
    CopyStr(modelsPath, sizeof(modelsPath), models);
    CopyStr(s_levelPath, sizeof(s_levelPath), Json_Str(Json_Get(root, "level"), s_levelPath));

    LoadLocale(locale);
    LoadWeaponDefs(weapons);
    LoadPickupDefs(pickups);
    LoadLootTables(loot);
    LoadEnemyDefs(enemies);
    LoadPropTypes(props);
    LoadRules(rules);
    Json_Free(root);
    /* 3D 模型注册表（当前可为空）。在 GL 上下文就绪之后调用；props.json 里写 "model" 的原型
     * 会在这里绑定模型下标，真正加载 / 绘制由 Assets3D_Load / Assets3D_DrawById 懒执行。 */
    Assets3D_LoadManifest(modelsPath);
    for (int i = 0; i < g_propTypeCount; i++) {
        PropTypeDef *pt = &g_propTypes[i];
        if (!pt->modelId[0]) continue;
        pt->modelIndex = Assets3D_FindIndex(pt->modelId);
        if (pt->modelIndex < 0) {
            TraceLog(LOG_WARNING, "Content: prop type '%s' references unknown model asset '%s'", pt->id, pt->modelId);
        }
    }
    /* 3D 敌人模型 + 骨骼动画（v2.4）：enemy defs 已读完、GL 上下文就绪。模型 / clip 的
     * 下标与时长写回 EnemyDef；失败只记录 ERROR，不会让进程崩溃。 */
    Enemy3D_LoadAll();
    s_loaded = true;
    TraceLog(LOG_INFO, "Content pack loaded: locale=%d weapons=%d enemies=%d pickups=%d propTypes=%d lootTables=%d objectives=%d",
             s_locCount, g_weaponCount, g_enemyTypeCount, g_pickupTypeCount, g_propTypeCount, g_lootTableCount, s_objectiveCount);
    return g_weaponCount > 0;
}

void Content_Unload(void)
{
    for (int i = 0; i < g_weaponCount; i++) {
        WeaponDef *w = &g_weaponDefs[i];
        if (w->texIdle.id) UnloadTexture(w->texIdle);
        if (w->texFire.id) UnloadTexture(w->texFire);
        if (w->texFireB.id) UnloadTexture(w->texFireB);
        if (w->texUI.id) UnloadTexture(w->texUI);
    }
    for (int i = 0; i < g_pickupTypeCount; i++) if (g_pickupTypes[i].tex.id) UnloadTexture(g_pickupTypes[i].tex);
    Enemy3D_UnloadAll();
    Assets3D_Unload();
    g_weaponCount = g_pickupTypeCount = g_enemyTypeCount = 0;
    s_loaded = false;
}

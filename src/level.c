/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 关卡实例化与掉落表（src/level.c）
 * =============================================================================
 *
 *  v2 起，关卡内容不再写死在 C 里：光源、道具、拾取物、敌人出生点、区域名、
 *  传送门坐标全部来自 resources/levels/obsidian_keep.json（由 world.c 解析）。
 *  本文件只负责「把关卡定义实例化成运行时对象」以及「道具被打碎后掉什么」：
 *
 *    Level_ReloadLayoutAndSpawn()
 *        World_LoadLevel(JSON)       读取几何 / 材质 / 门 / 光源 / 各类定义
 *        → 实例化 PropDef → g_props[]（可破坏物每次重开都恢复）
 *        → World_RebuildNav()        连同实心道具一起重算寻路阻挡
 *        → 生成拾取物 / 敌人（数据中的世界坐标，已含圣所 +2.8 m 高台高度）
 *        → Player_ResetForLevel()    出生点 / 朝向来自 JSON spawn
 *        → 清空本局统计
 *
 *    Level_OnPropDestroyed()         木箱 / 油桶 / 长椅各自的掉落概率表
 *
 *  敌人与拾取物的世界坐标直接用米；旧版「格坐标 × CELL」的换算已移除。
 * =============================================================================
 */
#include "game.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

Prop g_props[MAX_PROPS];
int g_propCount = 0;

/* 把关卡定义里的道具模板实例化到运行时数组（所有可破坏物的耐久 / 掉落随之复位）。 */
static void InstantiateProps(void)
{
    g_propCount = 0;
    int n = World_PropDefCount();
    for (int i = 0; i < n && g_propCount < MAX_PROPS; i++) {
        const PropDef *pd = World_PropDefAt(i);
        if (!pd) continue;
        Prop *p = &g_props[g_propCount++];
        memset(p, 0, sizeof(*p));
        p->pos = pd->pos;
        p->size = pd->size;
        p->material = pd->material;
        p->solid = pd->solid;
        p->round = pd->round;
        p->tint = pd->tint;
        p->hp = pd->hp > 0.0f ? pd->hp : -1.0f;
        p->maxHp = pd->hp > 0.0f ? pd->hp : -1.0f;
        p->mat = (unsigned char)pd->mat;
        p->loot = pd->loot;
        p->shake = 0.0f;
    }
}

/*
 * Level_ResetDynamic —— 清空随关卡重置的动态对象（不重新读 JSON / 不重建网格）。
 * 供外部 harness 或未来「只重置动态」的场景使用。
 */
void Level_ResetDynamic(void)
{
    g_propCount = 0;
    FX_Reset();
    Pickups_Reset();
    Enemy_ResetAll();
}

/*
 * Level_ReloadLayoutAndSpawn —— 开始 / 重开一局的完整装载流程（由 Game_StartNew 调用）。
 * 固定随机种子，保证掉落与敌人动画相位可复现。
 */
void Level_ReloadLayoutAndSpawn(void)
{
    srand(20261226u);
    g_propCount = 0;

    if (!World_LoadLevel("levels/obsidian_keep.json")) {
        TraceLog(LOG_ERROR, "Fatal: level failed to load");
    }

    FX_Reset();
    Pickups_Reset();
    Enemy_ResetAll();

    InstantiateProps();
    World_RebuildNav();      /* include solid props in the enemy navigation grid */

    for (int i = 0; i < World_PickupDefCount(); i++) {
        const PickupDef *pd = World_PickupDefAt(i);
        if (pd) Pickup_Spawn(pd->kind, pd->pos);
    }
    for (int i = 0; i < World_EnemySpawnCount(); i++) {
        const EnemySpawnDef *ed = World_EnemySpawnAt(i);
        if (ed) Enemy_Spawn(ed->type, ed->pos, ed->yawDeg);
    }

    Player_ResetForLevel();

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

/* 道具被打碎时的掉落表（由 world.c 的 World_DamageProp 调用）。 */
void Level_OnPropDestroyed(const Prop *p, Vector3 at)
{
    (void)at;
    if (!p || p->loot == 0) return;
    int r = rand() % 100;
    Vector3 pos = { p->pos.x, p->pos.y, p->pos.z };   /* 保留平台高度 */
    if (p->loot == 1) {              /* crate */
        if (r < 28) Pickup_SpawnWorld(PICKUP_AMMO_BULLETS, pos);
        else if (r < 46) Pickup_SpawnWorld(PICKUP_HEALTH_S, pos);
        else if (r < 62) Pickup_SpawnWorld(g_player.owned[1] ? PICKUP_AMMO_SHELLS : PICKUP_AMMO_BULLETS, pos);
        else if (r < 78) Pickup_SpawnWorld(g_player.owned[2] ? PICKUP_AMMO_SMG : PICKUP_HEALTH_S, pos);
        else if (r < 91) Pickup_SpawnWorld(PICKUP_ARMOR, pos);
        else Pickup_SpawnWorld(PICKUP_HEALTH_L, pos);
    } else if (p->loot == 2) {       /* barrel */
        if (r < 42) Pickup_SpawnWorld(PICKUP_AMMO_BULLETS, pos);
        else if (r < 72) Pickup_SpawnWorld(PICKUP_HEALTH_S, pos);
        else Pickup_SpawnWorld(PICKUP_ARMOR, pos);
    } else if (p->loot == 3) {       /* pew */
        Pickup_SpawnWorld(r < 55 ? PICKUP_ARMOR : PICKUP_HEALTH_L, pos);
    }
}

/* 拾取物贴图路径（历史接口，保留给测试 / 工具；assets.c 有等价表）。 */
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
    return (kind >= 0 && kind < PICKUP_KIND_COUNT) ? paths[kind] : paths[0];
}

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

float Level_CellX(float cx) { return cx * CELL; }
float Level_CellZ(float cz) { return cz * CELL; }
Vector3 Level_CellPos(float cx, float cz) { return (Vector3){ cx * CELL, 0.0f, cz * CELL }; }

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

static void AddWallTorch(float cx, float cz, float y, float scale, float intensity, float radius, Color col)
{
    AddTorch(cx, cz, y, scale, false, intensity, radius, col);
}

/* Hang a sconce on the wall touching floor cell (fcx, fcz) on the given side.
 * The sprite sits a few centimetres in front of the wall face so it never
 * clips into the masonry. */
static void AddTorchOnWall(int fcx, int fcz, int side, float y, float scale, float intensity, float radius, Color col)
{
    float cx = fcx + 0.5f, cz = fcz + 0.5f;
    if (side == SIDE_N) cz = fcz + 0.07f;
    else if (side == SIDE_S) cz = fcz + 0.93f;
    else if (side == SIDE_W) cx = fcx + 0.07f;
    else cx = fcx + 0.93f;
    AddWallTorch(cx, cz, y, scale, intensity, radius, col);
}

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

static void AddBrazierBase(float cx, float cz, float scale)
{
    /* Non-solid carved stone bowl that carries the brazier flame. */
    Prop *p = AllocProp(cx, cz, 0.0f, 0.84f * scale, 0.96f * scale, 0.84f * scale,
                        TEX_FLOOR_STEP, true, (Color){ 178, 172, 168, 255 });
    if (p) p->solid = false;
}

static void AddBrazier(float cx, float cz, float scale, float intensity, float radius, Color col)
{
    AddTorch(cx, cz, 0.05f, scale, true, intensity, radius, col);
    AddBrazierBase(cx, cz, scale);
}

static void AddExtraLight(float cx, float cz, float y, Color col, float radius, float intensity)
{
    if (g_extraLightCount >= MAX_EXTRA_LIGHTS) return;
    StaticLight *l = &g_extraLights[g_extraLightCount++];
    l->pos = (Vector3){ cx * CELL, y, cz * CELL };
    l->color = col; l->radius = radius; l->intensity = intensity;
}

static void AddProp(float cx, float cz, float y, float sx, float sy, float sz, int tex, bool round, Color tint)
{
    AllocProp(cx, cz, y, sx, sy, sz, tex, round, tint);
}

static void AddPillar(float cx, float cz, float size, int tex, Color tint)
{
    AddProp(cx, cz, 0.0f, size, WALL_HEIGHT, size, tex, false, tint);
}

/* Breakable wooden crate: drops supplies when shot apart. */
static void AddCrate(float cx, float cz, float y, float size)
{
    Prop *p = AllocProp(cx, cz, y, size, size, size, TEX_CRATE, false, (Color){ 236, 228, 216, 255 });
    if (p) { p->hp = p->maxHp = 40.0f; p->mat = PROP_MAT_WOOD; p->loot = LOOT_CRATE; }
}

/* Breakable metal drum. */
static void AddBarrel(float cx, float cz, float diameter, float height)
{
    Prop *p = AllocProp(cx, cz, 0.0f, diameter, height, diameter, TEX_BARREL, true, (Color){ 226, 226, 232, 255 });
    if (p) { p->hp = p->maxHp = 32.0f; p->mat = PROP_MAT_METAL; p->loot = LOOT_BARREL; }
}

/* Breakable wooden bench / pew. */
static void AddBench(float cx, float cz, float sx, float sy, float sz, Color tint)
{
    Prop *p = AllocProp(cx, cz, 0.0f, sx, sy, sz, TEX_FLOOR_WOOD_DARK, false, tint);
    if (p) { p->hp = p->maxHp = 70.0f; p->mat = PROP_MAT_WOOD; p->loot = LOOT_BENCH; }
}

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

void Level_ResetDynamic(void)
{
    g_torchCount = 0;
    g_extraLightCount = 0;
    g_propCount = 0;
    FX_Reset();
    Pickups_Reset();
    Enemy_ResetAll();
}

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

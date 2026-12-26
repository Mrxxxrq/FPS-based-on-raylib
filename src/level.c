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

static void AddBrazierBase(float cx, float cz, float scale)
{
    /* Non-solid carved stone bowl that carries the brazier flame. */
    if (g_propCount >= MAX_PROPS) return;
    Prop *p = &g_props[g_propCount++];
    memset(p, 0, sizeof(*p));
    p->pos = (Vector3){ cx * CELL, 0.0f, cz * CELL };
    p->size = (Vector3){ 0.84f * scale, 0.96f * scale, 0.84f * scale };
    p->tex = TEX_WALL_STONE_ROUGH;
    p->solid = false;
    p->round = true;
    p->tint = (Color){ 188, 178, 168, 255 };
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
    if (g_propCount >= MAX_PROPS) return;
    Prop *p = &g_props[g_propCount++];
    memset(p, 0, sizeof(*p));
    p->pos = (Vector3){ cx * CELL, y, cz * CELL };
    p->size = (Vector3){ sx, sy, sz };
    p->tex = tex;
    p->solid = true;
    p->round = round;
    p->tint = tint;
}

static void AddCrate(float cx, float cz, float y, float size)
{
    AddProp(cx, cz, y, size, size, size, TEX_CRATE, false, WHITE);
}

static void AddPillar(float cx, float cz, float size, int tex, bool outdoor)
{
    float tone = outdoor ? 200.0f : 178.0f;
    Color tint = { (unsigned char)tone, (unsigned char)tone, (unsigned char)tone, 255 };
    AddProp(cx, cz, 0.0f, size, 4.2f, size, tex, false, tint);
}

static void AddBarrel(float cx, float cz, float diameter, float height)
{
    AddProp(cx, cz, 0.0f, diameter, height, diameter, TEX_BARREL, true, (Color){ 235, 225, 215, 255 });
}

static void BuildLevelGeometry(void)
{
    g_torchCount = 0;
    g_extraLightCount = 0;
    g_propCount = 0;

    const Color warm = { 255, 152, 74, 255 };
    const Color warmHall = { 255, 162, 86, 255 };
    const Color warmCrypt = { 255, 142, 70, 255 };
    const Color warmCursed = { 255, 116, 70, 255 };

    /* ---------------- Courtyard ---------------- */
    AddWallTorch(17.5f, 26.07f, 1.95f, 1.0f, 1.05f, 8.4f, warm);
    AddWallTorch(22.5f, 26.07f, 1.95f, 1.0f, 1.05f, 8.4f, warm);
    AddBrazier(15.6f, 30.1f, 1.25f, 1.35f, 10.5f, warm);
    AddBrazier(24.4f, 30.1f, 1.25f, 1.35f, 10.5f, warm);

    AddPillar(14.5f, 27.2f, 1.0f, TEX_WALL_STONE_ROUGH, true);
    AddPillar(25.5f, 27.2f, 1.0f, TEX_WALL_STONE_ROUGH, true);
    AddPillar(14.5f, 32.5f, 1.0f, TEX_WALL_STONE_ROUGH, true);
    AddPillar(25.5f, 32.5f, 1.0f, TEX_WALL_STONE_ROUGH, true);
    AddCrate(10.0f, 29.2f, 0.0f, 1.1f);
    AddCrate(11.12f, 29.25f, 0.0f, 1.1f);
    AddCrate(10.55f, 29.22f, 1.1f, 0.95f);
    AddCrate(22.9f, 27.0f, 0.0f, 0.95f);
    AddCrate(29.9f, 32.7f, 0.0f, 0.9f);
    AddBarrel(12.0f, 32.2f, 0.72f, 0.95f);
    AddBarrel(28.4f, 32.7f, 0.72f, 0.95f);
    /* dry fountain */
    AddProp(27.6f, 30.3f, 0.0f, 2.8f, 0.9f, 2.8f, TEX_WALL_STONE_ROUGH, true, (Color){ 190, 190, 200, 255 });

    /* ---------------- Great Hall ---------------- */
    AddWallTorch(12.08f, 19.5f, 1.95f, 1.0f, 1.08f, 8.2f, warmHall);
    AddWallTorch(12.08f, 23.5f, 1.95f, 1.0f, 1.08f, 8.2f, warmHall);
    AddWallTorch(27.92f, 19.5f, 1.95f, 1.0f, 1.08f, 8.2f, warmHall);
    AddWallTorch(27.92f, 23.5f, 1.95f, 1.0f, 1.08f, 8.2f, warmHall);
    AddWallTorch(15.5f, 21.06f, 1.9f, 0.95f, 1.0f, 7.8f, warmHall);
    AddWallTorch(24.5f, 21.06f, 1.9f, 0.95f, 1.0f, 7.8f, warmHall);
    AddPillar(15.5f, 20.5f, 0.95f, TEX_WALL_STONE_ROUGH, false);
    AddPillar(24.5f, 20.5f, 0.95f, TEX_WALL_STONE_ROUGH, false);
    AddPillar(15.5f, 23.5f, 0.95f, TEX_WALL_STONE_ROUGH, false);
    AddPillar(24.5f, 23.5f, 0.95f, TEX_WALL_STONE_ROUGH, false);

    /* ---------------- Armory + secret vault ---------------- */
    AddWallTorch(6.08f, 19.5f, 1.95f, 1.0f, 1.0f, 7.6f, warmHall);
    AddWallTorch(6.08f, 22.7f, 1.95f, 1.0f, 0.98f, 7.6f, warmHall);
    AddWallTorch(10.92f, 22.4f, 1.95f, 1.0f, 0.98f, 7.6f, warmHall);
    AddWallTorch(2.08f, 21.5f, 1.88f, 0.9f, 1.05f, 6.6f, warmHall);
    AddCrate(7.2f, 18.8f, 0.0f, 1.15f);
    AddCrate(7.2f, 18.8f, 1.15f, 0.8f);
    AddCrate(9.5f, 18.8f, 0.0f, 1.0f);
    AddCrate(10.35f, 22.7f, 0.0f, 0.9f);
    AddBarrel(10.3f, 21.9f, 0.72f, 0.95f);
    AddBarrel(6.55f, 22.68f, 0.72f, 0.95f);

    /* ---------------- Chapel ---------------- */
    AddWallTorch(29.08f, 17.5f, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddWallTorch(29.08f, 23.5f, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddWallTorch(37.92f, 17.5f, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddWallTorch(37.92f, 23.5f, 2.0f, 1.0f, 1.0f, 8.0f, warmHall);
    AddBrazier(31.4f, 18.1f, 1.2f, 1.2f, 9.2f, warmHall);
    AddBrazier(36.6f, 18.1f, 1.2f, 1.2f, 9.2f, warmHall);
    AddPillar(30.5f, 17.5f, 0.9f, TEX_WALL_DARK, false);
    AddPillar(36.5f, 17.5f, 0.9f, TEX_WALL_DARK, false);
    AddPillar(30.5f, 23.5f, 0.9f, TEX_WALL_DARK, false);
    AddPillar(36.5f, 23.5f, 0.9f, TEX_WALL_DARK, false);
    AddProp(34.0f, 17.55f, 0.0f, 3.2f, 1.25f, 1.25f, TEX_WALL_STONE_ROUGH, false, (Color){ 205, 195, 180, 255 });
    /* two pews */
    AddProp(30.7f, 22.55f, 0.0f, 1.8f, 0.72f, 0.5f, TEX_FLOOR_WOOD_DARK, false, (Color){ 205, 185, 165, 255 });
    AddProp(36.3f, 22.55f, 0.0f, 1.8f, 0.72f, 0.5f, TEX_FLOOR_WOOD_DARK, false, (Color){ 205, 185, 165, 255 });
    /* cool moonlight through the stained glass */
    AddExtraLight(33.0f, 16.6f, 2.8f, (Color){ 120, 150, 255, 255 }, 8.0f, 0.48f);
    AddExtraLight(37.6f, 20.5f, 2.7f, (Color){ 120, 150, 255, 255 }, 7.0f, 0.34f);

    /* ---------------- Crypt ---------------- */
    AddWallTorch(14.5f, 7.08f, 1.95f, 1.0f, 0.92f, 7.2f, warmCrypt);
    AddWallTorch(17.5f, 7.08f, 1.95f, 1.0f, 0.92f, 7.2f, warmCrypt);
    AddWallTorch(22.5f, 7.08f, 1.95f, 1.0f, 0.92f, 7.2f, warmCrypt);
    AddWallTorch(25.5f, 7.08f, 1.95f, 1.0f, 0.92f, 7.2f, warmCrypt);
    AddWallTorch(11.08f, 11.5f, 1.95f, 1.0f, 0.95f, 7.2f, warmCrypt);
    AddWallTorch(30.92f, 11.5f, 1.95f, 1.0f, 0.95f, 7.2f, warmCrypt);
    AddBrazier(18.25f, 9.85f, 1.1f, 1.08f, 8.0f, warmCrypt);
    AddBrazier(21.75f, 9.85f, 1.1f, 1.08f, 8.0f, warmCrypt);
    AddPillar(14.5f, 10.5f, 0.9f, TEX_WALL_DARK, false);
    AddPillar(17.5f, 11.5f, 0.9f, TEX_WALL_DARK, false);
    AddPillar(23.5f, 11.5f, 0.9f, TEX_WALL_DARK, false);
    AddPillar(26.5f, 10.5f, 0.9f, TEX_WALL_DARK, false);
    AddProp(20.0f, 8.65f, 0.0f, 2.9f, 1.12f, 1.2f, TEX_WALL_DARK, false, (Color){ 195, 185, 185, 255 });
    /* stone sarcophagi */
    AddProp(13.0f, 12.55f, 0.0f, 2.0f, 0.82f, 0.95f, TEX_WALL_DARK, false, (Color){ 168, 160, 164, 255 });
    AddProp(27.0f, 12.55f, 0.0f, 2.0f, 0.82f, 0.95f, TEX_WALL_DARK, false, (Color){ 168, 160, 164, 255 });
    AddExtraLight(18.5f, 7.8f, 2.6f, (Color){ 110, 140, 240, 255 }, 6.5f, 0.30f);
    AddExtraLight(25.0f, 7.8f, 2.6f, (Color){ 110, 140, 240, 255 }, 6.5f, 0.28f);

    /* ---------------- Obsidian shrine (exit) ---------------- */
    AddBrazier(18.35f, 4.75f, 1.05f, 1.15f, 7.4f, warmCursed);
    AddBrazier(21.65f, 4.75f, 1.05f, 1.15f, 7.4f, warmCursed);
    AddExtraLight(20.0f, 4.3f, 1.9f, (Color){ 120, 155, 255, 255 }, 7.6f, 1.15f);
}

static void SpawnAllEntities(void)
{
    /* ------- Pickups ------- */
    /* Courtyard */
    Pickup_Spawn(PICKUP_HEALTH_S, 10.4f, 30.7f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_BULLETS, 30.2f, 30.6f, 0.0f);
    /* Great Hall */
    Pickup_Spawn(PICKUP_AMMO_BULLETS, 13.3f, 22.9f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_S, 26.6f, 21.2f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SHELLS, 17.0f, 18.8f, 0.0f);
    /* Armory */
    Pickup_Spawn(PICKUP_WEAPON_SHOTGUN, 9.1f, 21.0f, 0.0f);
    Pickup_Spawn(PICKUP_SIGIL, 7.2f, 18.85f, 1.95f);
    Pickup_Spawn(PICKUP_AMMO_BULLETS, 8.7f, 22.8f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SHELLS, 9.85f, 22.15f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_S, 6.55f, 19.6f, 0.0f);
    /* Secret vault */
    Pickup_Spawn(PICKUP_WEAPON_SMG, 3.2f, 21.2f, 0.0f);
    Pickup_Spawn(PICKUP_ARMOR, 2.65f, 21.9f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_L, 3.6f, 20.35f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SMG, 2.65f, 20.35f, 0.0f);
    /* Chapel */
    Pickup_Spawn(PICKUP_HEALTH_S, 29.65f, 23.95f, 0.0f);
    Pickup_Spawn(PICKUP_ARMOR, 37.35f, 16.75f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SHELLS, 29.6f, 18.1f, 0.0f);
    Pickup_Spawn(PICKUP_SIGIL, 34.0f, 18.7f, 0.92f);
    /* Crypt */
    Pickup_Spawn(PICKUP_HEALTH_S, 11.9f, 8.9f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SHELLS, 12.0f, 11.7f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_SMG, 29.7f, 9.1f, 0.0f);
    Pickup_Spawn(PICKUP_ARMOR, 29.7f, 12.0f, 0.0f);
    Pickup_Spawn(PICKUP_AMMO_BULLETS, 18.3f, 12.9f, 0.0f);
    Pickup_Spawn(PICKUP_HEALTH_L, 21.6f, 12.9f, 0.0f);
    Pickup_Spawn(PICKUP_SIGIL, 20.0f, 10.15f, 0.92f);

    /* ------- Enemies ------- */
    /* Courtyard */
    Enemy_Spawn(ENEMY_GUARD, 20.0f, 28.6f, 180.0f);
    Enemy_Spawn(ENEMY_GUARD, 12.6f, 29.1f, 95.0f);
    Enemy_Spawn(ENEMY_GUARD, 26.9f, 27.9f, 250.0f);
    /* Great Hall */
    Enemy_Spawn(ENEMY_GUARD, 17.8f, 22.1f, 180.0f);
    Enemy_Spawn(ENEMY_GUARD, 20.0f, 19.3f, 180.0f);
    Enemy_Spawn(ENEMY_ELITE, 23.4f, 21.0f, 200.0f);
    /* Armory */
    Enemy_Spawn(ENEMY_GUARD, 8.2f, 20.9f, 100.0f);
    Enemy_Spawn(ENEMY_GUARD, 9.2f, 22.0f, 250.0f);
    /* Chapel */
    Enemy_Spawn(ENEMY_INQUISITOR, 34.0f, 20.0f, 180.0f);
    Enemy_Spawn(ENEMY_GUARD, 31.2f, 19.8f, 150.0f);
    Enemy_Spawn(ENEMY_GUARD, 36.8f, 19.8f, 210.0f);
    Enemy_Spawn(ENEMY_ELITE, 32.0f, 23.8f, 20.0f);
    /* Crypt */
    Enemy_Spawn(ENEMY_ELITE, 16.3f, 9.2f, 160.0f);
    Enemy_Spawn(ENEMY_ELITE, 24.0f, 9.3f, 200.0f);
    Enemy_Spawn(ENEMY_GUARD, 19.3f, 11.2f, 180.0f);
    Enemy_Spawn(ENEMY_GUARD, 19.8f, 12.9f, 180.0f);
    Enemy_Spawn(ENEMY_GUARD, 27.6f, 11.0f, 270.0f);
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

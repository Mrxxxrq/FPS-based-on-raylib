/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 自动截图与交互回归脚本（src/autoshot.c）
 * =============================================================================
 *
 *  仅在以 -DAUTOSHOT 编译时被 main() 调用（AutoShot_Run），不属于正式可执行文件。
 *  作用：不依赖人工操作，驱动游戏走一遍"标题 → 出生 → 大厅 → 军械库 → 礼拜堂 →
 *  石阶 → 圣所 → 暂停 / 帮助 / 阵亡 / 胜利"的固定路线，把每步画面保存为
 *  screenshots/shot_01..18_*.png，同时用日志回归 gameplay 与渲染断言
 *  （INTERACT / HEIGHT / STEP / PROP / LEDGE / ASSET3D / GROUND / PORTAL TEST）。
 *  其中 4 个关键交互：
 *    · 南木门：站在前庭走廊准星对准门格 (19,24)(20,24)，应出现"按 E 推开木门"，
 *      按 E 后两格打开且可穿过；
 *    · 军械库木门 (10,17)(10,18)；
 *    · 礼拜堂木门 (30,17)(30,18)；
 *    · 北侧铁闸 (19,11)(20,11)：圣印为 0 时保持关闭（kind=2 锁定），设为 3 后可以开启（kind=3）。
 *  注意：脚本里的坐标与新地图 castle.map 强绑定，改地图布局时需要同步更新。
 *    ShotPlace 参数是"格坐标"，与 level.c 的布置习惯一致；每张截图前先 ShotSim
 *    跑若干帧让敌人 AI / 动画进入目标状态，并清掉受伤闪屏 / 镜头震动保证画面干净。
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ------------------------------------------------------------------------- */
/* AutoShot: developer-only screenshot harness (build with -DAUTOSHOT).      */
/* Drives the game through a scripted tour of the keep and saves PNGs into   */
/* the project's screenshots/ folder (g_screenshotDir, resolved in main.c).  */
/* It is NOT part of the normal executable.                                  */
/* ------------------------------------------------------------------------- */
/*
 * ShotRender —— 渲染若干帧并截图保存到 screenshots/<shotName>。
 * 细节：TakeScreenshot 读取的是最近一次 EndDrawing 呈现的缓冲，所以至少渲染 2 帧；
 *       shotName 为 NULL 时只渲染不保存。
 */
static void ShotRender(int frames, const char *shotName)
{
    /* TakeScreenshot() after EndDrawing() reads the buffer that was just
     * presented, so always render at least two identical frames first. */
    if (frames < 2) frames = 2;
    for (int i = 0; i < frames; i++) {
        g_game.time += 1.0f / 60.0f;
        World_UpdateDoors(1.0f / 60.0f);
        BeginDrawing();
        ClearBackground(BLACK);
        Render_Frame();
        Game_DrawOverlay();
        EndDrawing();
    }
    if (shotName) {
        char path[SHOT_DIR_MAX + 64];
        snprintf(path, sizeof(path), "%s/%s", g_screenshotDir, shotName);
        TakeScreenshot(path);
    }
}

/*
 * ShotPlace —— 把玩家瞬移到格坐标 (cx,cz)、朝向 yawDeg（度，0=北）、俯仰 pitchDeg（度），
 * 并清零速度、置为落地状态（避免镜头残留上一次的抖动 / 下落）。
 */
static void ShotPlace(float cx, float cz, float yawDeg, float pitchDeg)
{
    Player *p = &g_player;
    p->pos = (Vector3){ cx * CELL, 0.0f, cz * CELL };
    {
        bool found = false;
        float gy = World_GroundY(p->pos.x, p->pos.z, 30.0f, &found);
        if (found) p->pos.y = gy;
    }
    p->yaw = yawDeg * DEG2RAD;
    p->pitch = pitchDeg * DEG2RAD;
    p->vx = p->vz = 0.0f;
    p->vy = 0.0f;
    p->onGround = true;
}

/*
 * ShotSim —— 推进若干帧"世界模拟"（只更新敌人与特效，不跑玩家输入），
 * 结束后强制清掉玩家受击闪屏 / 抖动 / 后坐力并把生命回满、开火冷却清零，
 * 让接下来的截图构图稳定、不被战斗反馈污染。
 */
static void ShotSim(int frames)
{
    for (int i = 0; i < frames; i++) {
        g_game.time += 1.0f / 60.0f;
        g_game.playTime += 1.0f / 60.0f;
        World_UpdateDoors(1.0f / 60.0f);
        Enemy_UpdateAll(1.0f / 60.0f);
        FX_Update(1.0f / 60.0f);
    }
    g_player.hurtFlash = 0.0f;
    g_player.shake = 0.0f;
    g_player.fireShake = 0.0f;
    g_player.kickPitch = g_player.kickYaw = 0.0f;
    g_player.kickVelPitch = g_player.kickVelYaw = 0.0f;
    g_player.viewKick = 0.0f;
    g_player.health = 100.0f;
    g_player.fireCooldown = 0.0f;
}

/* ------------------------------------------------------------------------- */
/* v2.4 zombie tests: sandbox helpers                                        */
/* ------------------------------------------------------------------------- */
/* Put the player at a world position (x,z) on the floor, facing yawDeg, with full
 * health and no armor / shake / leftover input velocity. */
static void ZombieTestPlayer(float x, float z, float yawDeg)
{
    Player *p = &g_player;
    p->pos = (Vector3){ x, 0.0f, z };
    bool found = false;
    float gy = World_GroundY(x, z, 30.0f, &found);
    if (found) p->pos.y = gy;
    p->yaw = yawDeg * DEG2RAD;
    p->pitch = 0.0f;
    p->vx = p->vy = p->vz = 0.0f;
    p->onGround = true;
    p->crouch = false;
    p->dead = false;
    p->health = 100.0f;
    p->armor = 0.0f;
    p->hurtFlash = 0.0f;
    p->shake = 0.0f;
    p->fireShake = 0.0f;
    p->stepOffsetY = 0.0f;
    p->landKick = 0.0f;
    p->fireCooldown = 0.0f;
}

/* Spawn one enemy (after Enemy_ResetAll) already aggroed: EST_CHASE, cooldown 0,
 * facing yawDeg. Returns slot 0. */
static Enemy *ZombieTestSpawn(const char *id, float x, float z, float yawDeg)
{
    int ti = Content_FindEnemy(id);
    if (ti < 0) return NULL;
    if (!Enemy_Spawn(ti, (Vector3){ x, 0.0f, z }, yawDeg)) return NULL;
    Enemy *e = &g_enemies[0];
    e->state = EST_CHASE;
    e->fireCooldown = 0.0f;
    e->actionTime = 0.0f;
    e->attackHitDone = false;
    e->moving = false;
    return e;
}

/*
 * AutoShot_Run —— 自动回归主流程（14 个截图节点 + 4 组交互断言），由 main() 调用；
 * 函数返回后 main() 直接进入退出清理。所有断言结果只写日志（TraceLog INFO / 终端），
 * 由外部脚本比对关键字。
 */
void AutoShot_Run(void)
{
    srand(20261226u);

    /* 01 - title screen */
    Game_SetState(STATE_TITLE);
    ShotRender(40, "shot_01_title.png");

    /* 02 - spawn in the antechamber (黑曜前庭) */
    Game_StartNew();
    g_game.stateTime = 1.0f;
    ShotRender(24, "shot_02_spawn.png");

    /* 03 - first firefight in the great hall */
    ShotPlace(20.0f, 22.8f, 0.0f, -1.5f);
    ShotSim(55);
    ShotRender(3, "shot_03_hall_fight.png");

    /* 04 - great hall seen from the south-east corner */
    ShotPlace(23.4f, 22.4f, -34.0f, 0.0f);
    ShotSim(52);
    ShotRender(3, "shot_04_hall.png");

    /* 05 - shotgun viewmodel with muzzle flash + headshot marker */
    g_player.weapon = 1;
    g_player.owned[1] = true;
    g_player.mag[1] = 5;
    g_player.reserve[1] = 22;
    g_player.muzzleTimer = 0.065f;
    g_player.viewKick = 0.85f;
    g_player.hitMarker = 0.22f;
    g_player.hitMarkerHead = true;
    g_player.switchTimer = 0.0f;
    g_game.shotsFired = 14;
    g_game.shotsHit = 9;
    ShotRender(1, "shot_05_shotgun_flash.png");
    g_player.muzzleTimer = 0.0f;
    g_player.hitMarker = 0.0f;

    /* 06 - armory (west wing), SMG rack and gunsmith bench */
    ShotPlace(9.2f, 21.0f, 288.0f, -3.0f);
    g_player.weapon = 0;
    g_player.mag[0] = 10;
    ShotSim(34);
    ShotRender(3, "shot_06_armory.png");

    /* 07 - chapel (east wing), facing the inquisitor's flock */
    ShotPlace(31.4f, 22.4f, 22.0f, 3.0f);
    ShotSim(78);
    g_player.weapon = 2;
    g_player.owned[2] = true;
    g_player.mag[2] = 24;
    g_player.reserve[2] = 96;
    ShotSim(6);
    ShotRender(2, "shot_07_chapel.png");

    /* 08 - the real 3D stair flight behind the opened gate */
    World_OpenDoor(World_FindDoor("gate"));
    for (int i = 0; i < 150; i++) World_UpdateDoors(1.0f / 60.0f);   /* let the portcullis rise */
    ShotPlace(19.5f, 11.35f, 0.0f, 3.0f);
    g_player.weapon = 0;
    g_player.mag[0] = 8;
    ShotSim(44);
    ShotRender(3, "shot_08_stairs.png");

    /* 09 - obsidian shrine beyond the stairs */
    /* v2.4: stand a bit further back on the plateau so the 3.4m boss (abomination) does not
     * fill the whole frame; the horde + braziers + portal stay readable. */
    ShotPlace(19.5f, 7.5f, 0.0f, 0.0f);
    g_player.weapon = 0;
    ShotSim(10);
    ShotRender(4, "shot_09_shrine.png");

    /* 10 - pause menu */
    g_player.sigils = 2;
    g_game.kills = 6;
    Game_SetState(STATE_PAUSED);
    g_game.stateTime = 0.5f;
    ShotRender(3, "shot_10_pause.png");

    /* 11 - controls overlay */
    g_player.hurtFlash = 0.0f;
    Game_SetState(STATE_HELP);
    ShotRender(3, "shot_11_help.png");

    /* 12 - death screen */
    g_player.health = 0.0f;
    g_player.dead = true;
    g_player.hurtFlash = 0.0f;
    Game_SetState(STATE_DEAD);
    g_game.stateTime = 2.0f;
    ShotRender(3, "shot_12_dead.png");

    /* 13 - victory screen (all 18 zombies in the keep) */
    g_game.kills = g_game.totalEnemies;
    g_game.score = 5200;
    g_game.playTime = 512.0f;
    g_game.shotsFired = 164;
    g_game.shotsHit = 101;
    g_game.damageTaken = 86;
    g_player.hurtFlash = 0.0f;
    Game_SetState(STATE_VICTORY);
    g_game.stateTime = 3.0f;
    ShotRender(3, "shot_13_victory.png");

    /* 14/15 - interaction regression test.  The player stands in the south
     * corridor in front of the wooden door of the hall: it must be detected
     * and pressing E must turn both door cells into walkable floor. */
    Game_StartNew();
    g_game.stateTime = 1.0f;
    g_game.kills = 0;
    g_game.playTime = 12.0f;
    ShotPlace(19.5f, 25.72f, 0.0f, -4.0f);
    Player_ProbeInteraction();
    TraceLog(LOG_INFO, "INTERACT TEST: prompt=\"%s\" kind=%d door=%s",
             Player_CurrentInteractPrompt(), g_player.interactKind,
             g_player.interactDoor >= 0 ? World_DoorId(g_player.interactDoor) : "none");
    ShotRender(3, "shot_14_door_prompt.png");

    Player_Interact();
    int frontDoor = World_FindDoor("front_door");
    bool doorOpened = World_DoorIsOpen(frontDoor);
    bool doorWalkable = !World_DoorIsClosed(frontDoor);
    Vector3 walker = g_player.pos;
    bool movedThrough = World_MoveActor(&walker, 0.0f, -3.0f, PLAYER_RADIUS);
    TraceLog(LOG_INFO, "INTERACT TEST: after E doorOpened=%d walkable=%d movedThrough=%d prompt=\"%s\"",
             (int)doorOpened, (int)doorWalkable, (int)movedThrough, Player_CurrentInteractPrompt());
    for (int i = 0; i < 32; i++) World_UpdateDoors(1.0f / 60.0f);   /* let the double doors swing visibly open */
    ShotRender(3, "shot_15_door_open.png");

    /* Same probe on the other interactive cells of the keep. */
    ShotPlace(11.72f, 17.5f, 270.0f, 0.0f);      /* hall -> armory (west corridor) */
    Player_ProbeInteraction();
    int armoryHit = g_player.interactDoor;
    Player_Interact();
    TraceLog(LOG_INFO, "INTERACT TEST armory door: door=%d opened=%d",
             armoryHit, (int)(World_DoorIsOpen(World_FindDoor("armory_door")) && !World_DoorIsClosed(World_FindDoor("armory_door"))));

    ShotPlace(29.28f, 17.5f, 90.0f, 0.0f);       /* hall -> chapel (east corridor) */
    Player_ProbeInteraction();
    int chapelHit = g_player.interactDoor;
    Player_Interact();
    TraceLog(LOG_INFO, "INTERACT TEST chapel door: door=%d opened=%d",
             chapelHit, (int)(World_DoorIsOpen(World_FindDoor("chapel_door")) && !World_DoorIsClosed(World_FindDoor("chapel_door"))));

    ShotPlace(19.5f, 12.28f, 0.0f, 0.0f);        /* hall -> sealed gate atop the stairs */
    g_player.sigils = 0;
    Player_ProbeInteraction();
    int lockedKind = g_player.interactKind;
    Player_Interact();
    int gateDoor = World_FindDoor("gate");
    bool gateStaysShut = World_DoorIsClosed(gateDoor);
    g_player.sigils = 3;
    Player_ProbeInteraction();
    int unlockedKind = g_player.interactKind;
    Player_Interact();
    bool gateOpened = World_DoorIsOpen(gateDoor) && !World_DoorIsClosed(gateDoor);
    TraceLog(LOG_INFO, "INTERACT TEST gate: lockedKind=%d staysShut=%d unlockedKind=%d opened=%d",
             lockedKind, (int)gateStaysShut, unlockedKind, (int)gateOpened);

    /* ---- v2 height regression: walk a probe up the real staircase ---- */
    {
        Vector3 heightWalker = { 19.5f * CELL, 0.0f, 25.6f };
        float hallY = World_GroundY(heightWalker.x, heightWalker.z, 20.0f, NULL);
        heightWalker.y = hallY;
        for (int i = 0; i < 62; i++) World_MoveActor(&heightWalker, 0.0f, -0.1f, PLAYER_RADIUS);
        bool onRamp = heightWalker.z < 24.2f && heightWalker.z > 17.6f && heightWalker.y > 1.2f && heightWalker.y < 2.8f;
        bool plateauFound = false;
        float plateauY = World_GroundY(19.5f * CELL, 6.4f * CELL, 20.0f, &plateauFound);
        bool blockedOnRamp = World_BlockedAt3D(heightWalker.x, heightWalker.z, PLAYER_RADIUS, heightWalker.y + 0.36f, heightWalker.y + 1.8f);
        bool enemyOnPlateau = false;
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (g_enemies[i].active && g_enemyDefs[g_enemies[i].type].boss) enemyOnPlateau = fabsf(g_enemies[i].pos.y - 2.8f) < 0.05f;
        }
        TraceLog(LOG_INFO, "HEIGHT TEST: hallY=%.2f rampPos=(%.2f,%.2f,%.2f) onRamp=%d rampFree=%d plateauY=%.2f plateauFound=%d bossOnPlateau=%d",
                 hallY, heightWalker.x, heightWalker.y, heightWalker.z, (int)onRamp, (int)!blockedOnRamp, plateauY, (int)plateauFound, (int)enemyOnPlateau);
    }

    /* ---- v2.1 generic collision regressions -------------------------------------------
     * These test the shared World_StandY / TryStepAxisEx / World_CeilingHit machinery, not
     * level-specific hacks: walking up / down the hall dais, a full staircase round trip,
     * standing on a solid prop top, and solid brazier blocking + bullet hits. */
    {
        /* A) great-hall dais: walk straight up and straight back down without jumping */
        Vector3 dw = { 44.0f, 0.0f, 47.0f };
        bool upOk = true, downOk = true;
        for (int i = 0; i < 80; i++) {
            float oldZ = dw.z;
            World_TryStepMove(&dw, 0.0f, -0.1f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT);
            if (dw.z > oldZ - 0.09f) upOk = false;
        }
        float daisTopY = dw.y;
        for (int i = 0; i < 80; i++) {
            float oldZ = dw.z;
            World_TryStepMove(&dw, 0.0f, 0.1f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT);
            if (dw.z < oldZ + 0.09f) downOk = false;
        }
        TraceLog(LOG_INFO, "STEP TEST dais: upY=%.3f downY=%.3f endZ=%.2f upOk=%d downOk=%d",
                 daisTopY, dw.y, dw.z, (int)upOk, (int)downOk);
    }
    {
        /* B) full staircase round trip: threshold -> ramp -> plateau -> ramp -> hall */
        Vector3 sw = { 19.5f * CELL, 0.0f, 25.6f };
        bool upOk = true, downOk = true;
        float peak = 0.0f;
        for (int i = 0; i < 120; i++) {
            float oldZ = sw.z;
            World_TryStepMove(&sw, 0.0f, -0.1f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT);
            if (sw.z > oldZ - 0.09f) upOk = false;
            if (sw.y > peak) peak = sw.y;
        }
        float topY = sw.y, topZ = sw.z;
        for (int i = 0; i < 140; i++) {
            float oldZ = sw.z;
            World_TryStepMove(&sw, 0.0f, 0.1f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT);
            if (sw.z < oldZ + 0.09f) downOk = false;
        }
        TraceLog(LOG_INFO, "STEP TEST stairs full: topY=%.3f topZ=%.2f peakY=%.3f backY=%.3f backZ=%.2f upOk=%d downOk=%d",
                 topY, topZ, peak, sw.y, sw.z, (int)upOk, (int)downOk);
    }
    {
        /* C) solid props are real 3D bodies: bench top standable, brazier blocks movement & rays */
        int benchIdx = Content_FindPropType("gunsmith_bench");
        int brazierIdx = Content_FindPropType("brazier_base");
        bool benchFound = false, brazierChecked = false, brazierBlocks = false, brazierRay = false, brazierNotSteppable = false;
        float benchTop = -1.0f;
        for (int i = 0; i < g_propCount; i++) {
            const Prop *p = &g_props[i];
            if (p->type == benchIdx && !benchFound) {
                benchFound = true;
                bool f = false;
                benchTop = World_StandY(p->pos.x, p->pos.z, 1.2f, 0.25f, &f);   /* as if standing on the armory floor */
                if (!f) benchTop = -1.0f;
            }
            if (p->type == brazierIdx && !brazierChecked) {
                brazierChecked = true;
                brazierBlocks = World_BlockedAt3D(p->pos.x, p->pos.z, 0.30f, 0.10f, p->pos.y + p->size.y - 0.05f);
                WorldHit h;
                Vector3 o = { p->pos.x, p->pos.y + 0.6f, p->pos.z + 2.5f };
                World_RaycastFull(o, (Vector3){ 0.0f, 0.0f, -1.0f }, 5.0f, &h);
                brazierRay = h.hit && h.propIndex == i;
                bool f = false;
                float reachable = World_StandY(p->pos.x, p->pos.z, 0.36f, 0.30f, &f);   /* from ground: only the floor is ≤ step height */
                brazierNotSteppable = f && reachable <= 0.36f;
            }
        }
        TraceLog(LOG_INFO, "PROP TEST: benchFound=%d benchTop=%.2f brazierBlocks=%d brazierRay=%d brazierNotSteppable=%d",
                 (int)benchFound, benchTop, (int)brazierBlocks, (int)brazierRay, (int)brazierNotSteppable);
        if (benchFound && benchTop > 0.3f) {
            /* Player-style step move (allowFall=true): walking off a tall prop top must not be
             * blocked by its side; y stays at the ledge height so the vertical physics can fall. */
            Vector3 lw = { 0 };
            for (int i = 0; i < g_propCount; i++) {
                if (g_props[i].type == benchIdx) { lw = g_props[i].pos; lw.y = benchTop; break; }
            }
            bool movedAll = true;
            for (int i = 0; i < 24; i++) {
                float ox = lw.x;
                if (!World_TryStepMove(&lw, 0.1f, 0.0f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT) || lw.x < ox + 0.09f) movedAll = false;
            }
            bool below = false;
            float floorBelow = World_StandY(lw.x, lw.z, lw.y + 0.05f, PLAYER_RADIUS, &below);
            bool wouldFall = movedAll && fabsf(lw.y - benchTop) < 0.02f && below && floorBelow < 0.4f;
            TraceLog(LOG_INFO, "LEDGE TEST: offBenchX=%.2f keptY=%.2f floorBelow=%.2f movedAll=%d wouldFall=%d",
                     lw.x, lw.y, floorBelow, (int)movedAll, (int)wouldFall);
        }
    }
    {
        /* D) 3D model import interface (assets3d): registry is empty for now, but validation
         * must reject unsupported extensions, absolute paths, traversal and missing files. */
        char why[160] = "";
        int registered = Assets3D_Count();
        bool rootOk = Assets3D_ResourceRoot()[0] != 0;
        bool extRejected = !Assets3D_ValidatePath("levels/obsidian_keep.json", why, sizeof(why));
        bool traversalRejected = !Assets3D_ValidatePath("../game.json", why, sizeof(why));
        bool absoluteRejected = !Assets3D_ValidatePath("C:/Windows/win.ini", why, sizeof(why));
        bool missingRejected = !Assets3D_ValidatePath("models/does_not_exist.glb", why, sizeof(why));
        bool unknownRejected = Assets3D_Find("no_such_model") == NULL;
        TraceLog(LOG_INFO, "ASSET3D TEST: registered=%d rootOk=%d extRejected=%d traversalRejected=%d absoluteRejected=%d missingRejected=%d unknownRejected=%d formats=%s",
                 registered, (int)rootOk, (int)extRejected, (int)traversalRejected, (int)absoluteRejected,
                 (int)missingRejected, (int)unknownRejected, Assets3D_SupportedFormats());
    }
    {
        /* E) Visual grounding (v2.2): built-in primitives must be DRAWN with their lowest
         * point on the logical base p->pos.y.  GenMeshCylinder rests on y=0 while GenMeshCube
         * is centered; one shared "centered" pivot made every round prop (barrels, braziers)
         * hover half a body height above its shadow.  World_PropVisualYRange uses the same
         * mesh bounds as World_DrawProps, so this catches a wrong pivot assumption. */
        int checked = 0, roundChecked = 0, hovered = 0;
        float worstGap = 0.0f;
        for (int i = 0; i < g_propCount; i++) {
            const Prop *p = &g_props[i];
            float lo = 0.0f, hi = 0.0f;
            if (!World_PropVisualYRange(p, &lo, &hi)) continue;
            checked++;
            if (p->round) roundChecked++;
            float gap = fabsf(lo - p->pos.y);
            if (gap > worstGap) worstGap = gap;
            if (gap > 0.002f || fabsf(hi - (p->pos.y + p->size.y)) > 0.002f) hovered++;
        }
        TraceLog(LOG_INFO, "GROUND TEST: props=%d round=%d hovered=%d worstGap=%.4f", checked, roundChecked, hovered, worstGap);
    }
    {
        /* F) Portal facing (v2.2): the shrine portal must be a FIXED wall quad, not a
         * camera-facing billboard.  Ask for its draw yaw from two camera positions far
         * apart: the portal yaw must stay identical (and equal to landmarks[].yawDeg);
         * a banner (still a billboard) must change with the camera.  Also confirm the quad
         * is flush against the shrine north wall (inner face z = 2.2). */
        const LandmarkDef *portal = NULL, *banner = NULL;
        for (int i = 0; i < World_LandmarkCount(); i++) {
            const LandmarkDef *l = World_LandmarkAt(i);
            if (l->kind == LANDMARK_PORTAL && !portal) portal = l;
            if (l->kind == LANDMARK_BANNER && !banner) banner = l;
        }
        if (portal) {
            Vector3 camA = { 38.0f, 3.6f, 12.0f }, camB = { 50.0f, 3.6f, 9.0f };
            float yawA = Render_LandmarkYawRad(portal, camA);
            float yawB = Render_LandmarkYawRad(portal, camB);
            bool fixed = fabsf(yawA - yawB) < 1e-5f && fabsf(yawA - portal->yawDeg * DEG2RAD) < 1e-5f;
            bool bannerMoves = false;
            if (banner) bannerMoves = fabsf(Render_LandmarkYawRad(banner, camA) - Render_LandmarkYawRad(banner, camB)) > 0.1f;
            TraceLog(LOG_INFO, "PORTAL TEST: fixed=%d yawA=%.3f yawB=%.3f yawDeg=%.1f bannerStillBillboard=%d pos=(%.2f,%.2f,%.2f) wallZ=2.20",
                     (int)fixed, yawA, yawB, portal->yawDeg, (int)bannerMoves, portal->pos.x, portal->pos.y, portal->pos.z);
        } else {
            TraceLog(LOG_WARNING, "PORTAL TEST: no portal landmark in level");
        }
    }

    /* G) Game-feel tuning (v2.3): faster movement (X/Z horizontal + Y jump impulse) driven by
     * rules.json → movement{}, higher weapon damage, and a dedicated per-shot camera kick
     * whose magnitude must satisfy shotgun > SMG > pistol.  Player_TestFire runs the real
     * FireWeapon path, so the shake values read back are the ones the game actually applies. */
    for (int i = 0; i < MAX_ENEMIES; i++) g_enemies[i].active = false;   /* clean showcase frame from here on */
    for (int i = 0; i < MAX_MESSAGES; i++) g_messages[i].life = 0.0f;
    {
        int wiPistol = Content_FindWeapon("pistol"), wiSmg = Content_FindWeapon("smg"), wiShotgun = Content_FindWeapon("shotgun");
        int wi[3] = { wiPistol, wiSmg, wiShotgun };
        Player saved = g_player;
        float shakeBy[3] = { 0.0f, 0.0f, 0.0f };
        float kickDeg[3] = { 0.0f, 0.0f, 0.0f };   /* peak view-vs-aim angular deflection, degrees */
        bool camKick[3] = { false, false, false };
        bool aimPure = true;
        for (int k = 0; k < 3; k++) {
            if (wi[k] < 0) continue;
            g_player.weapon = wi[k];
            g_player.mag[wi[k]] = 3;
            g_player.fireCooldown = 0.0f;
            g_player.reloading = false;
            g_player.holstering = false;
            g_player.equipPhase = 1.0f;
            g_player.fireShake = 0.0f;
            g_player.shake = 0.0f;
            g_player.pitch = 1.15f;   /* shoot at the ceiling: pure presentation test, no accidental kills */
            Player_TestFire();
            shakeBy[k] = g_player.shot.shakeAmount;   /* = weapons.json "shake" impulse */
            /* The view camera must visibly move while the shot shake is alive... */
            float baseTime = g_game.time;
            float maxDelta = 0.0f;
            Camera3D aim1 = Player_GetAimCamera();
            for (int j = 0; j < 12; j++) {
                g_game.time = baseTime + (float)j * 0.004f;
                Camera3D vc = Player_GetCamera(), ac = Player_GetAimCamera();
                float d = sqrtf((vc.target.x - ac.target.x) * (vc.target.x - ac.target.x) +
                                (vc.target.y - ac.target.y) * (vc.target.y - ac.target.y) +
                                (vc.target.z - ac.target.z) * (vc.target.z - ac.target.z));
                if (d > maxDelta) maxDelta = d;
            }
            g_game.time = baseTime;
            kickDeg[k] = maxDelta * RAD2DEG;
            camKick[k] = maxDelta > 0.002f;
            /* ...while the aim camera must be identical with or without fireShake (trajectories stay pure). */
            float fsSave = g_player.fireShake;
            g_player.fireShake = 0.0f;
            Camera3D aim0 = Player_GetAimCamera();
            g_player.fireShake = fsSave;
            if (fabsf(aim1.target.x - aim0.target.x) + fabsf(aim1.target.y - aim0.target.y) + fabsf(aim1.target.z - aim0.target.z) > 1e-6f) aimPure = false;
        }
        g_player = saved;
        const WeaponDef *wp = wiPistol >= 0 ? &g_weaponDefs[wiPistol] : NULL;
        const WeaponDef *ws = wiSmg >= 0 ? &g_weaponDefs[wiSmg] : NULL;
        const WeaponDef *wg = wiShotgun >= 0 ? &g_weaponDefs[wiShotgun] : NULL;
        bool speedUp = g_rules.walkSpeed > 3.5f && g_rules.sprintSpeed > 5.6f && g_rules.crouchSpeed > 2.1f && g_rules.jumpVelocity > 5.3f;
        bool dmgUp = wp && ws && wg && wp->damage > 22.0f && ws->damage > 13.0f && wg->damage > 11.0f;
        bool order = shakeBy[2] > shakeBy[1] && shakeBy[1] > shakeBy[0];   /* shotgun > SMG > pistol */
        /* sustained SMG peak while holding the trigger: impulse / (1 - decay over one fire interval) */
        float smgSteady = ws ? ws->shake / (1.0f - expf(-8.0f * ws->fireDelay)) : 0.0f;
        bool steadyOrder = smgSteady > shakeBy[0] && smgSteady < shakeBy[2];
        bool kickOrder = kickDeg[2] > kickDeg[1] && kickDeg[1] > kickDeg[0];
        bool tuned = speedUp && dmgUp && order && steadyOrder && kickOrder && aimPure && camKick[0] && camKick[1] && camKick[2];
        /* NOTE: raylib TraceLog truncates at 255 chars, keep this line compact. */
        TraceLog(LOG_INFO, "FEEL TEST: walk=%.2f sprint=%.2f crouch=%.2f jump=%.2f | damage pistol/smg/shotgun=%.1f/%.1f/%.1fx%d | shotShake pistol=%.2f smg=%.2f(steady %.2f) shotgun=%.2f | kickDeg=%.2f/%.2f/%.2f | order=%d aimPure=%d tuned=%d",
                 g_rules.walkSpeed, g_rules.sprintSpeed, g_rules.crouchSpeed, g_rules.jumpVelocity,
                 wp ? wp->damage : 0.0f, ws ? ws->damage : 0.0f, wg ? wg->damage : 0.0f, wg ? wg->pellets : 0,
                 shakeBy[0], shakeBy[1], smgSteady, shakeBy[2],
                 kickDeg[0], kickDeg[1], kickDeg[2], (int)order,
                 (int)aimPure, (int)tuned);
    }

    /* 16 - close-up of a great-hall corner brazier: solid body, grounded and shadowed */
    g_player.hurtFlash = 0.0f; g_player.health = 100.0f;
    ShotPlace(19.2f, 21.25f, -95.0f, -6.0f);
    ShotRender(3, "shot_16_hall_brazier.png");

    /* 17 - the shrine portal seen from 42 degrees off-axis: it is a FIXED quad flush on the
     * north wall (z=2.21, yawDeg=0 → facing +Z), so it shows real perspective foreshortening
     * instead of rotating to stare at the camera like a billboard. */
    ShotPlace(40.4f / CELL, 6.2f / CELL, 42.0f, -6.0f);
    ShotRender(3, "shot_17_portal_fixed.png");

    /* 18 - a round prop close-up: the oil barrel in the great hall's north-west corner is a
     * cylinder mesh, so its base must rest on the floor (it used to hover 0.5*height). */
    ShotPlace(30.0f / CELL, 35.0f / CELL, 31.5f, -12.0f);
    ShotRender(3, "shot_18_grounded_barrel.png");

    /* ===================================================================== */
    /* v2.4: 3D zombies — roster, clips, spawn validity, attack behaviours    */
    /* ===================================================================== */
    Game_StartNew();
    g_game.stateTime = 1.0f;
    {
        int types = g_enemyTypeCount, loaded = Enemy3D_LoadedModelCount();
        int melee = 0, slam = 0, spit = 0, boss = 0, clipsOk = 1, missing = 0;
        for (int i = 0; i < types; i++) {
            const EnemyDef *d = &g_enemyDefs[i];
            if (d->attackType == ENEMY_ATTACK_MELEE) melee++;
            else if (d->attackType == ENEMY_ATTACK_SLAM) slam++;
            else if (d->attackType == ENEMY_ATTACK_SPIT) spit++;
            if (d->boss) boss++;
            if (d->modelIndex < 0 || d->clipIdle < 0 || d->clipMove < 0 || d->clipAttack < 0 || d->clipHit < 0 || d->clipDeath < 0 ||
                d->durIdle <= 0.1f || d->durMove <= 0.1f || d->durAttack <= 0.1f || d->durHit <= 0.1f || d->durDeath <= 0.1f) clipsOk = 0;
            if (Enemy3D_LoadedClipCount(d->modelIndex) < 5) missing++;
        }
        int blockedSpawns = 0, badGround = 0, spawns = 0;
        for (int i = 0; i < MAX_ENEMIES; i++) {
            const Enemy *e = &g_enemies[i];
            if (!e->active) continue;
            spawns++;
            if (World_BlockedAt3D(e->pos.x, e->pos.z, e->radius * 0.80f, e->pos.y + 0.15f, e->pos.y + e->height * 0.55f)) {
                blockedSpawns++;
                TraceLog(LOG_INFO, "  ZOMBIE SPAWN blocked: %s at (%.2f,%.2f,%.2f) r=%.2f", g_enemyDefs[e->type].id, e->pos.x, e->pos.y, e->pos.z, e->radius);
            }
            bool f = false;
            float gy = World_GroundY(e->pos.x, e->pos.z, e->pos.y + 0.05f, &f);
            if (!f || fabsf(gy - e->pos.y) > 0.03f) {
                badGround++;
                TraceLog(LOG_INFO, "  ZOMBIE SPAWN badY: %s at (%.2f,%.2f,%.2f) ground=%.2f found=%d", g_enemyDefs[e->type].id, e->pos.x, e->pos.y, e->pos.z, gy, (int)f);
            }
        }
        int mask = (melee ? 1 : 0) | (slam ? 2 : 0) | (spit ? 4 : 0);
        int ok = clipsOk && missing == 0 && mask == 7 && boss >= 1 && blockedSpawns == 0 && badGround == 0 && types >= 4 && spawns > 14;
        TraceLog(LOG_INFO, "ZOMBIE TEST: types=%d spawns=%d models=%d melee=%d slam=%d spit=%d boss=%d clipsOk=%d blocked=%d badY=%d ok=%d",
                 types, spawns, loaded, melee, slam, spit, boss, clipsOk, blockedSpawns, badGround, ok);
    }

    /* 19 - live horde in the great hall (real AI running for a moment before the shot) */
    for (int i = 0; i < MAX_MESSAGES; i++) g_messages[i].life = 0.0f;
    ShotPlace(19.5f, 23.4f, 0.0f, -2.5f);
    ShotSim(36);
    ShotRender(3, "shot_19_zombie_horde.png");

    /* 20 - bloated zombie spitting a bile glob at the player: staged so the projectile is
     * caught mid-flight (bloated at z=34, player at z=42; attack spawns the glob at 0.633s). */
    for (int i = 0; i < MAX_MESSAGES; i++) g_messages[i].life = 0.0f;
    Enemy_ResetAll();
    ZombieTestPlayer(44.0f, 42.0f, 0.0f);
    g_game.kills = 0; g_game.score = 0; g_game.playTime = 12.0f;
    {
        Enemy *spitter = ZombieTestSpawn("bloated", 44.0f, 34.0f, 180.0f);
        (void)spitter;
        for (int f = 0; f < 53; f++) { Enemy_UpdateAll(1.0f / 60.0f); FX_Update(1.0f / 60.0f); }
        g_player.hurtFlash = 0.0f; g_player.shake = 0.0f;
        ShotRender(2, "shot_20_bile_spit.png");
    }

    /* ---- deterministic combat micro-tests (open dais area: player at 44,40) ---- */
    {
        const float DT = 1.0f / 60.0f;
        Enemy *e;

        /* A) melee: walker 1.6 m in front hits at hitTime for 11 damage; moving away whiffs. */
        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        e = ZombieTestSpawn("walker", 44.0f, 38.4f, 180.0f);
        int meleeHit = 0, meleeDmg = 0; float meleeT = 0.0f;
        for (int f = 0; f < 100 && e; f++) {
            Enemy_UpdateAll(DT);
            if (!meleeHit && g_player.health < 99.99f) { meleeHit = 1; meleeT = (float)(f + 1) * DT; meleeDmg = (int)(100.0f - g_player.health + 0.5f); }
        }
        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        e = ZombieTestSpawn("walker", 44.0f, 38.4f, 180.0f);
        for (int f = 0; f < 12 && e; f++) Enemy_UpdateAll(DT);      /* 0.2 s into the 0.62 s wind-up */
        ZombieTestPlayer(44.0f, 49.5f, 0.0f);                      /* step out of reach */
        for (int f = 0; f < 86 && e; f++) Enemy_UpdateAll(DT);
        int meleeMiss = g_player.health >= 99.99f;
        TraceLog(LOG_INFO, "ZOMBIE MELEE TEST: hit=%d t=%.2f dmg=%d whiff=%d ok=%d", meleeHit, meleeT, meleeDmg, meleeMiss, (int)(meleeHit && meleeDmg == 11 && meleeT > 0.45f && meleeT < 0.95f && meleeMiss));

        /* B) slam: brute deals 24 in a 3 m AOE at 0.72 s; side-stepping 6 m avoids it. */
        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        e = ZombieTestSpawn("brute", 44.0f, 37.6f, 180.0f);
        int slamHit = 0, slamDmg = 0; float slamT = 0.0f;
        for (int f = 0; f < 130 && e; f++) {
            Enemy_UpdateAll(DT);
            if (!slamHit && g_player.health < 99.99f) { slamHit = 1; slamT = (float)(f + 1) * DT; slamDmg = (int)(100.0f - g_player.health + 0.5f); }
        }
        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        e = ZombieTestSpawn("brute", 44.0f, 37.6f, 180.0f);
        for (int f = 0; f < 12 && e; f++) Enemy_UpdateAll(DT);
        ZombieTestPlayer(50.0f, 40.0f, 0.0f);                      /* 6 m sideways, outside the slam radius */
        for (int f = 0; f < 100 && e; f++) Enemy_UpdateAll(DT);
        int slamDodge = g_player.health >= 99.99f;
        TraceLog(LOG_INFO, "ZOMBIE SLAM TEST: hit=%d t=%.2f dmg=%d dodge=%d ok=%d", slamHit, slamT, slamDmg, slamDodge, (int)(slamHit && slamDmg == 24 && slamT > 0.55f && slamT < 1.05f && slamDodge));

        /* C) spit: bloated 8 m away launches a bile glob at 0.62 s; it flies, hits and splashes. */
        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        e = ZombieTestSpawn("bloated", 44.0f, 48.0f, 0.0f);
        int projSeen = 0, maxProj = 0, spitHit = 0; float projT = 0.0f, spitT = 0.0f, spitDmg = 0.0f;
        for (int f = 0; f < 200 && e; f++) {
            Enemy_UpdateAll(DT);
            int active = 0;
            for (int k = 0; k < Enemy_ProjectileCount(); k++) { const EnemyProjectile *p = Enemy_ProjectileAt(k); if (p && p->active) active++; }
            if (active > maxProj) maxProj = active;
            if (active > 0 && !projSeen) { projSeen = 1; projT = (float)(f + 1) * DT; }
            if (!spitHit && g_player.health < 99.99f) { spitHit = 1; spitT = (float)(f + 1) * DT; spitDmg = 100.0f - g_player.health; }
        }
        int spitOk = projSeen && maxProj >= 1 && spitHit && spitDmg > 5.0f && projT > 0.45f && projT < 0.95f && spitT > projT + 0.3f;
        TraceLog(LOG_INFO, "ZOMBIE SPIT TEST: proj=%d max=%d spawnT=%.2f hit=%d hitT=%.2f dmg=%.1f ok=%d", projSeen, maxProj, projT, spitHit, spitT, spitDmg, spitOk);
    }

    /* D) hit reaction -> recovery, death -> corpse hold; and a real pistol shot landing on a zombie. */
    {
        const float DT = 1.0f / 60.0f;
        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        Enemy *e = ZombieTestSpawn("walker", 44.0f, 34.0f, 180.0f);
        int pain = 0, painRecover = 0, dying = 0, dead = 0, killCounted = 0;
        if (e) {
            e->state = EST_IDLE;   /* stand still for this isolated check */
            Enemy_TakeDamage(e, 25.0f, false, (Vector3){ 0.0f, 0.0f, 1.0f });
            pain = (e->state == EST_PAIN && e->actionTime == 0.0f);
            int guard = 0;
            while (e->state == EST_PAIN && guard < 150) { Enemy_UpdateAll(DT); guard++; }
            painRecover = (e->state == EST_CHASE);
            int killsBefore = g_game.kills;
            Enemy_TakeDamage(e, 9999.0f, true, (Vector3){ 0.0f, 0.0f, 1.0f });
            dying = (e->state == EST_DYING && g_game.kills == killsBefore + 1);
            killCounted = (g_game.kills == killsBefore + 1);
            float durD = g_enemyDefs[e->type].durDeath;
            int n = (int)(durD / DT) + 3;
            for (int f = 0; f < n; f++) Enemy_UpdateAll(DT);
            dead = (e->state == EST_DEAD);
        }
        TraceLog(LOG_INFO, "ZOMBIE STATE TEST: pain=%d recover=%d dying=%d killCounted=%d deadHold=%d ok=%d",
                 pain, painRecover, dying, killCounted, dead, (int)(pain && painRecover && dying && killCounted && dead));

        Enemy_ResetAll();
        ZombieTestPlayer(44.0f, 40.0f, 0.0f);
        e = ZombieTestSpawn("walker", 44.0f, 35.0f, 180.0f);
        int shootHit = 0; float hpBefore = e ? e->hp : 0.0f;
        if (e) {
            e->state = EST_IDLE;
            int wi = Content_FindWeapon("pistol");
            if (wi < 0) wi = 0;
            g_player.weapon = wi;
            g_player.mag[wi] = 5;
            g_player.equipPhase = 1.0f;
            g_player.holstering = false;
            g_player.reloading = false;
            g_player.fireCooldown = 0.0f;
            /* aim at the walker's chest (1.05 m above its feet) from the camera at eye height */
            float eyeY = g_player.pos.y + g_player.eyeOffset;
            g_player.pitch = atan2f((e->pos.y + 1.05f) - eyeY, 5.0f);
            Player_TestFire();
            shootHit = (e->hp < hpBefore - 1.0f);
        }
        TraceLog(LOG_INFO, "ZOMBIE SHOOT TEST: hpBefore=%.0f hpAfter=%.0f damageApplied=%d hit=%d", hpBefore, e ? e->hp : 0.0f, (int)(hpBefore - (e ? e->hp : 0.0f)), shootHit);
    }

}

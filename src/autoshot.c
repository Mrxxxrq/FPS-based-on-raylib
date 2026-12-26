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
static void ShotRender(int frames, const char *shotName)
{
    /* TakeScreenshot() after EndDrawing() reads the buffer that was just
     * presented, so always render at least two identical frames first. */
    if (frames < 2) frames = 2;
    for (int i = 0; i < frames; i++) {
        g_game.time += 1.0f / 60.0f;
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

static void ShotPlace(float cx, float cz, float yawDeg, float pitchDeg)
{
    Player *p = &g_player;
    p->pos = (Vector3){ cx * CELL, 0.0f, cz * CELL };
    p->yaw = yawDeg * DEG2RAD;
    p->pitch = pitchDeg * DEG2RAD;
    p->vx = p->vz = 0.0f;
    p->vy = 0.0f;
    p->onGround = true;
}

static void ShotSim(int frames)
{
    for (int i = 0; i < frames; i++) {
        g_game.time += 1.0f / 60.0f;
        g_game.playTime += 1.0f / 60.0f;
        Enemy_UpdateAll(1.0f / 60.0f);
        FX_Update(1.0f / 60.0f);
    }
    g_player.hurtFlash = 0.0f;
    g_player.shake = 0.0f;
    g_player.kickPitch = g_player.kickYaw = 0.0f;
    g_player.kickVelPitch = g_player.kickVelYaw = 0.0f;
    g_player.viewKick = 0.0f;
    g_player.health = 100.0f;
    g_player.fireCooldown = 0.0f;
}

void AutoShot_Run(void)
{
    srand(20261226u);

    /* 01 - title screen */
    Game_SetState(STATE_TITLE);
    ShotRender(40, "shot_01_title.png");

    /* 02 - spawn in the courtyard */
    Game_StartNew();
    g_game.stateTime = 1.0f;
    ShotRender(24, "shot_02_spawn.png");

    /* 03 - courtyard firefight seen from the middle of the yard */
    ShotPlace(19.5f, 30.6f, 0.0f, -1.5f);
    ShotSim(55);
    ShotRender(3, "shot_03_courtyard.png");

    /* 04 - great hall */
    ShotPlace(23.6f, 22.9f, -38.0f, 0.0f);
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

    /* 06 - armory */
    ShotPlace(9.9f, 21.6f, -86.0f, -3.0f);
    g_player.weapon = 0;
    g_player.mag[0] = 10;
    ShotSim(34);
    ShotRender(3, "shot_06_armory.png");

    /* 07 - chapel, facing the inquisitor */
    ShotPlace(30.2f, 21.7f, 62.0f, 1.5f);
    ShotSim(78);
    g_player.weapon = 2;
    g_player.owned[2] = true;
    g_player.mag[2] = 24;
    g_player.reserve[2] = 96;
    ShotSim(6);
    ShotRender(2, "shot_07_chapel_boss.png");

    /* 08 - crypt */
    ShotPlace(20.0f, 15.6f, 0.0f, -1.0f);
    g_player.weapon = 0;
    g_player.mag[0] = 8;
    ShotSim(44);
    ShotRender(3, "shot_08_crypt.png");

    /* 09 - obsidian shrine through the raised gate */
    World_OpenArea(19, 6);
    World_OpenArea(20, 6);
    ShotPlace(20.0f, 6.6f, 0.0f, 0.0f);
    g_player.weapon = 0;
    ShotSim(10);
    ShotRender(4, "shot_09_shrine.png");

    /* 10 - pause menu */
    g_player.sigils = 2;
    g_game.kills = 7;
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

    /* 13 - victory screen */
    g_game.kills = 17;
    g_game.score = 4250;
    g_game.playTime = 512.0f;
    g_game.shotsFired = 164;
    g_game.shotsHit = 101;
    g_game.damageTaken = 86;
    g_player.hurtFlash = 0.0f;
    Game_SetState(STATE_VICTORY);
    g_game.stateTime = 3.0f;
    ShotRender(3, "shot_13_victory.png");

    /* 14/15 - interaction regression test.  The player has cleared the
     * courtyard and stands in front of the north door: it must be detected
     * ("按 E 推开木门") and pressing E must turn it into walkable floor. */
    Game_StartNew();
    g_game.stateTime = 1.0f;
    g_game.kills = 3;
    g_game.playTime = 46.0f;
    ShotPlace(19.5f, 26.72f, 0.0f, -4.0f);
    Player_ProbeInteraction();
    TraceLog(LOG_INFO, "INTERACT TEST: prompt=\"%s\" kind=%d cell=(%d,%d)",
             Player_CurrentInteractPrompt(), g_player.interactKind, g_player.interactCx, g_player.interactCy);
    ShotRender(3, "shot_14_door_prompt.png");

    Player_Interact();
    bool doorOpened = g_doorOpen[19][25] && g_doorOpen[20][25];
    bool doorWalkable = !World_CellBlocks(19, 25) && !World_CellBlocks(20, 25);
    Vector3 walker = g_player.pos;
    bool movedThrough = World_MoveActor(&walker, 0.0f, -3.0f, PLAYER_RADIUS);
    TraceLog(LOG_INFO, "INTERACT TEST: after E doorOpened=%d walkable=%d movedThrough=%d prompt=\"%s\"",
             (int)doorOpened, (int)doorWalkable, (int)movedThrough, Player_CurrentInteractPrompt());
    ShotRender(3, "shot_15_door_open.png");

    /* Same probe on the other interactive cells of the keep. */
    ShotPlace(12.72f, 20.5f, 270.0f, 0.0f);      /* great hall -> armory */
    Player_ProbeInteraction();
    Player_Interact();
    TraceLog(LOG_INFO, "INTERACT TEST armory door: cell=(%d,%d) opened=%d",
             g_player.interactCx, g_player.interactCy, (int)(g_doorOpen[11][20] && !World_CellBlocks(11, 20)));

    ShotPlace(27.28f, 20.5f, 90.0f, 0.0f);       /* great hall -> chapel */
    Player_ProbeInteraction();
    Player_Interact();
    TraceLog(LOG_INFO, "INTERACT TEST chapel door: cell=(%d,%d) opened=%d",
             g_player.interactCx, g_player.interactCy, (int)(g_doorOpen[28][20] && !World_CellBlocks(28, 20)));

    ShotPlace(6.72f, 21.5f, 270.0f, 0.0f);       /* armory -> secret vault */
    Player_ProbeInteraction();
    Player_Interact();
    TraceLog(LOG_INFO, "INTERACT TEST secret wall: cell=(%d,%d) opened=%d",
             g_player.interactCx, g_player.interactCy, (int)(g_doorOpen[5][21] && !World_CellBlocks(5, 21)));

    ShotPlace(19.5f, 7.72f, 0.0f, 0.0f);         /* crypt -> sealed gate */
    g_player.sigils = 0;
    Player_ProbeInteraction();
    int lockedKind = g_player.interactKind;
    Player_Interact();
    bool gateStaysShut = !g_doorOpen[19][6] && World_CellBlocks(19, 6);
    g_player.sigils = 3;
    Player_ProbeInteraction();
    int unlockedKind = g_player.interactKind;
    Player_Interact();
    bool gateOpened = g_doorOpen[19][6] && g_doorOpen[20][6] && !World_CellBlocks(19, 6);
    TraceLog(LOG_INFO, "INTERACT TEST gate: lockedKind=%d staysShut=%d unlockedKind=%d opened=%d",
             lockedKind, (int)gateStaysShut, unlockedKind, (int)gateOpened);
}

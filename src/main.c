#include "game.h"
#include "resource_dir.h"   /* raylib-quickstart template helper */
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* OBSIDIAN KEEP - entry point                                               */
/*                                                                           */
/* main.c only boots the engine and runs the frame loop.  Everything else is */
/* split into dedicated modules that talk to each other through game.h:      */
/*                                                                           */
/*   resource_dir.h  template helper: SearchAndSetResourceDir("resources")  */
/*   assets.c   textures, fonts, sounds, shaders, shared meshes              */
/*   world.c    map, collision, ray casts, baked lighting, world meshes      */
/*   level.c    torch / prop / pickup / enemy layout of the keep             */
/*   player.c   movement, weapons, pickups, interaction, viewmodel           */
/*   enemy.c    guard / elite / inquisitor AI and sprite animation           */
/*   fx.c       particles, tracers, messages, pickups                        */
/*   render.c   low-res 3D scene, billboards, post-processing, HUD           */
/*   game.c     state machine, menus, overlays, scoring                      */
/*   autoshot.c optional screenshot harness (-DAUTOSHOT)                     */
/* ------------------------------------------------------------------------- */

/* Resolved once at start-up: <project>/screenshots (sibling of resources/). */
char g_screenshotDir[SHOT_DIR_MAX] = "screenshots";

/* All game assets live in ONE folder, resources/.  The template's
 * SearchAndSetResourceDir() finds it (working dir, exe dir, or up to three
 * levels above the exe dir) and switches the working directory into it, so
 * every asset path used by the modules is a plain relative path such as
 * "textures/wall_stone.png" or "shaders/world.vs". */
static void SetupPaths(void)
{
    if (!SearchAndSetResourceDir("resources"))
        TraceLog(LOG_WARNING, "RESOURCE: resources/ not found next to \"%s\"", GetWorkingDirectory());

    /* Screenshot folder: strip the trailing "resources" component, add
     * "screenshots".  raylib resolves relative export paths against the
     * current directory itself, so keep this one absolute. */
    snprintf(g_screenshotDir, sizeof(g_screenshotDir), "%s", GetWorkingDirectory());
    size_t len = strlen(g_screenshotDir);
    while (len > 0 && (g_screenshotDir[len - 1] == '/' || g_screenshotDir[len - 1] == '\\'))
        g_screenshotDir[--len] = '\0';
    if (len >= 9 && strcmp(g_screenshotDir + len - 9, "resources") == 0)
        g_screenshotDir[len - 9] = '\0';
    strncat(g_screenshotDir, "/screenshots", sizeof(g_screenshotDir) - strlen(g_screenshotDir) - 1);
    MakeDirectory(g_screenshotDir);
}

int main(void)
{
    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(SCREEN_W, SCREEN_H, "黑曜堡 · OBSIDIAN KEEP");
    SetExitKey(KEY_NULL);
    InitAudioDevice();
    SetTargetFPS(60);

    SetupPaths();       /* -> resources/ (all assets) + screenshots/ (output) */

    Assets_Load();
#ifdef DEV_CAPTURE
    extern int DevCapture_Run(void);
    return DevCapture_Run();
#endif
    Render_Init();
    Game_Init();

#ifdef AUTOSHOT
    AutoShot_Run();
#else
    while (!WindowShouldClose() && !g_game.quitRequested) {
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;
        if (dt < 0.0f) dt = 0.0f;

        Game_Update(dt);

        BeginDrawing();
        ClearBackground(BLACK);
        Render_Frame();
        Game_DrawOverlay();
        EndDrawing();

        if (IsKeyPressed(KEY_F12)) {
            static int shotIndex = 0;
            char path[SHOT_DIR_MAX + 32];
            snprintf(path, sizeof(path), "%s/obsidian_keep_%02d.png", g_screenshotDir, shotIndex++);
            TakeScreenshot(path);
        }
    }
#endif

    Assets_Unload();
    Render_Shutdown();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}

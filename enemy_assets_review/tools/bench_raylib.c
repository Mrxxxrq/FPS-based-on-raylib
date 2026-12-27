/* bench_raylib.c 鈥?research helper: how expensive is CPU-skinned zombie animation in raylib 6.5? */
#include "raylib.h"
#include "raymath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static double NowMs(void) { return GetTime() * 1000.0; }

int main(int argc, char **argv)
{
    const char *modelPath = argc > 1 ? argv[1] : "enemy_assets_review/vinish/zombie-walker-png.glb";
    int instances = argc > 2 ? atoi(argv[2]) : 10;
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(640, 400, "zombie perf probe");
    SetTargetFPS(0);

    Model model = LoadModel(modelPath);
    int animCount = 0;
    ModelAnimation *anims = LoadModelAnimations(modelPath, &animCount);
    int runIdx = 0, idleIdx = 0;
    for (int i = 0; i < animCount; i++) {
        if (strcmp(anims[i].name, "Run") == 0) runIdx = i;
        if (strcmp(anims[i].name, "Idle") == 0) idleIdx = i;
    }
    if (animCount <= 0) { printf("no animations\n"); return 1; }
    printf("model=%s meshes=%d anims=%d instances=%d\n", modelPath, model.meshCount, animCount, instances);

    Camera3D cam = { 0 };
    cam.position = (Vector3){ 0.0f, 1.8f, 6.0f };
    cam.target = (Vector3){ 0.0f, 1.1f, 0.0f };
    cam.up = (Vector3){ 0.0f, 1.0f, 0.0f };
    cam.fovy = 60.0f;
    cam.projection = CAMERA_PERSPECTIVE;

    /* warm-up */
    UpdateModelAnimation(model, anims[runIdx], 0.0f);

    int frames = 120;
    double tUpdate = 0.0, tDraw = 0.0;
    for (int f = 0; f < frames; f++) {
        float time = (float)(f % 60) / 60.0f;
        double a = NowMs();
        for (int k = 0; k < instances; k++) {
            UpdateModelAnimation(model, anims[(k & 1) ? runIdx : idleIdx], time + k * 0.13f);
        }
        double b = NowMs();
        BeginDrawing();
        ClearBackground((Color){ 20, 22, 30, 255 });
        BeginMode3D(cam);
        for (int k = 0; k < instances; k++) {
            float ang = (float)k * (2.0f * 3.14159265f / (float)instances);
            DrawModelEx(model, (Vector3){ sinf(ang) * 2.0f, 0.0f, cosf(ang) * 2.0f - 2.0f }, (Vector3){ 0, 1, 0 }, 180.0f, (Vector3){ 1, 1, 1 }, WHITE);
        }
        EndMode3D();
        EndDrawing();
        double c = NowMs();
        if (f >= 10) { tUpdate += b - a; tDraw += c - b; }
    }
    int counted = frames - 10;
    printf("per frame (blocking, no vsync limit honoured offscreen): update=%.2f ms  draw=%.2f ms  total=%.2f ms  => %.1f fps (instances=%d)\n",
           tUpdate / counted, tDraw / counted, (tUpdate + tDraw) / counted, 1000.0 / ((tUpdate + tDraw) / counted), instances);
    UnloadModelAnimations(anims, animCount);
    UnloadModel(model);
    CloseWindow();
    return 0;
}

/*
 * preview_raylib.c 閳?standalone research tool for the v2.4 enemy shortlist.
 * NOT part of the game build (lives outside src/, no FPS.make rule).
 *
 * Loads one rigged GLB with raylib's real LoadModel / LoadModelAnimations /
 * UpdateModelAnimation path and renders stills for a manifest of clips, so the
 * candidate assets can be judged with the engine that will actually draw them.
 *
 * usage: preview_raylib.exe <model.glb> <anim.glb or "-"> <outDir> <manifest.txt>
 * manifest lines: clipName|timeSeconds|yawDeg|output.png
 */
#include "raylib.h"
#include "raymath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef DEG2RAD
#define DEG2RAD (PI/180.0f)
#endif

static ModelAnimation *FindAnim(ModelAnimation *anims, int count, const char *name)
{
    for (int i = 0; i < count; i++) {
        if (anims[i].name && strcmp(anims[i].name, name) == 0) return &anims[i];
    }
    return NULL;
}

/*
 * RemapAnimations 鈥?KayKit characters and KayKit animation libraries use the same
 * 23-bone rig but a DIFFERENT joint order (verified: Skeleton_Warrior starts with
 * root,hips,spine,chest while Rig_Medium_General starts with root,hips,upperleg.l,...).
 * raylib's UpdateModelAnimation indexes poses by bone INDEX, so applying the library
 * directly collapses the character. For this preview we reorder every keyframe by
 * bone NAME into the character's joint order. (The real integration would do the
 * same at load time or bake merged GLBs offline.)
 */
static void RemapAnimations(Model *model, ModelAnimation *anims, int animCount, const Model *animModel)
{
    int n = (int)model->skeleton.boneCount;
    int an = (int)animModel->skeleton.boneCount;
    int *map = (int *)malloc(sizeof(int) * (size_t)n);
    int matched = 0;
    for (int ci = 0; ci < n; ci++) {
        map[ci] = -1;
        const char *nm = model->skeleton.bones[ci].name;
        for (int ai = 0; ai < an; ai++) {
            if (strcmp(animModel->skeleton.bones[ai].name, nm) == 0) { map[ci] = ai; matched++; break; }
        }
    }
    printf("remap: matched %d / %d character bones by name\n", matched, n);
    for (int k = 0; k < animCount; k++) {
        for (int f = 0; f < anims[k].keyframeCount; f++) {
            Transform *src = anims[k].keyframePoses[f];
            Transform *dst = (Transform *)malloc(sizeof(Transform) * (size_t)n);
            for (int ci = 0; ci < n; ci++) {
                int ai = map[ci];
                if (ai >= 0) dst[ci] = src[ai];
                else { dst[ci].translation = (Vector3){ 0, 0, 0 }; dst[ci].rotation = (Quaternion){ 0, 0, 0, 1 }; dst[ci].scale = (Vector3){ 1, 1, 1 }; }
            }
            anims[k].keyframePoses[f] = dst;
        }
        anims[k].boneCount = (unsigned int)n;
    }
    free(map);
}

int main(int argc, char **argv)
{
    if (argc < 5) {
        printf("usage: preview_raylib.exe <model.glb> <anim.glb or -> <outDir> <manifest.txt>\n");
        return 2;
    }
    const char *modelPath = argv[1];
    const char *animPath = strcmp(argv[2], "-") == 0 ? argv[1] : argv[2];
    const char *outDir = argv[3];
    const char *manifestPath = argv[4];

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(1280, 800, "enemy asset preview (research tool)");
    SetTargetFPS(30);

    Model model = LoadModel(modelPath);
    printf("model=%s meshes=%d materials=%d bones=%d\n", modelPath, model.meshCount, model.materialCount, model.skeleton.boneCount);
    if (model.meshCount <= 0) { printf("ERROR: no meshes\n"); CloseWindow(); return 1; }

    int animCount = 0;
    ModelAnimation *anims = LoadModelAnimations(animPath, &animCount);
    printf("animations=%d from %s\n", animCount, animPath);
    if (animCount <= 0) { printf("ERROR: no animations\n"); UnloadModel(model); CloseWindow(); return 1; }
    if (strcmp(modelPath, animPath) != 0) {
        Model animModel = LoadModel(animPath);   /* only needed to read the animation rig's bone names */
        RemapAnimations(&model, anims, animCount, &animModel);
        UnloadModel(animModel);
    }
    int valid = 0;
    for (int i = 0; i < animCount; i++) if (IsModelAnimationValid(model, anims[i])) valid++;
    printf("animations valid for this skeleton: %d / %d\n", valid, animCount);

    BoundingBox bb = GetModelBoundingBox(model);
    Vector3 size = Vector3Subtract(bb.max, bb.min);
    Vector3 center = Vector3Scale(Vector3Add(bb.min, bb.max), 0.5f);
    printf("bbox min=(%.2f,%.2f,%.2f) max=(%.2f,%.2f,%.2f) size=(%.2f,%.2f,%.2f)\n",
           bb.min.x, bb.min.y, bb.min.z, bb.max.x, bb.max.y, bb.max.z, size.x, size.y, size.z);
    float floorY = bb.min.y - 0.01f;
    float extent = fmaxf(size.x, fmaxf(size.y, size.z));
    float dist = extent * 2.15f;
    if (dist < 3.2f) dist = 3.2f;

    FILE *mf = fopen(manifestPath, "r");
    if (!mf) { printf("ERROR: cannot open manifest %s\n", manifestPath); return 1; }
    char line[512];
    int rendered = 0, failed = 0;
    while (fgets(line, sizeof(line), mf)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
        if (n == 0 || line[0] == '#') continue;
        char *clip = strtok(line, "|");
        char *tstr = strtok(NULL, "|");
        char *ystr = strtok(NULL, "|");
        char *out = strtok(NULL, "|");
        if (!clip || !tstr || !ystr || !out) continue;
        ModelAnimation *a = FindAnim(anims, animCount, clip);
        if (!a) { printf("MISSING clip '%s' for %s\n", clip, out); failed++; continue; }
        float t = (float)atof(tstr);
        float frame = t * 60.0f;   /* raylib 6.5 samples glTF clips at GLTF_FRAMERATE=60 */
        if (frame < 0.0f) frame = 0.0f;
        if (frame > (float)(a->keyframeCount - 1)) frame = (float)(a->keyframeCount - 1);
        float yaw = (float)atof(ystr) * DEG2RAD;

        UpdateModelAnimation(model, *a, frame);

        Camera3D cam = { 0 };
        cam.position = (Vector3){ center.x + sinf(yaw) * dist, center.y + size.y * 0.16f, center.z + cosf(yaw) * dist };
        cam.target = (Vector3){ center.x, center.y + size.y * 0.02f, center.z };
        cam.up = (Vector3){ 0.0f, 1.0f, 0.0f };
        cam.fovy = 38.0f;
        cam.projection = CAMERA_PERSPECTIVE;

        char path[900];
        snprintf(path, sizeof(path), "%s/%s", outDir, out);
        for (int f = 0; f < 2; f++) {
            BeginDrawing();
            ClearBackground((Color){ 22, 24, 32, 255 });
            BeginMode3D(cam);
            DrawPlane((Vector3){ center.x, floorY, center.z }, (Vector2){ extent * 5.0f, extent * 5.0f }, (Color){ 58, 62, 72, 255 });
            // 1 m reference grid on the floor (helps judge model scale)
            for (int g = -6; g <= 6; g++) {
                DrawLine3D((Vector3){ center.x + g, floorY + 0.004f, center.z - 6 }, (Vector3){ center.x + g, floorY + 0.004f, center.z + 6 }, (Color){ 84, 90, 104, 255 });
                DrawLine3D((Vector3){ center.x - 6, floorY + 0.004f, center.z + g }, (Vector3){ center.x + 6, floorY + 0.004f, center.z + g }, (Color){ 84, 90, 104, 255 });
            }
            DrawModel(model, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
            EndMode3D();
            DrawText(TextFormat("%s  |  %s  t=%.2fs  yaw=%s", GetFileName(modelPath), clip, t, ystr), 10, 10, 16, (Color){ 220, 224, 232, 255 });
            EndDrawing();
        }
        TakeScreenshot(path);
        printf("shot %s clip=%s t=%.2f frame=%.1f/%d (%s)\n", out, clip, t, frame, a->keyframeCount, IsModelAnimationValid(model, *a) ? "valid" : "INVALID");
        rendered++;
    }
    fclose(mf);
    printf("DONE rendered=%d failed=%d\n", rendered, failed);
    UnloadModelAnimations(anims, animCount);
    UnloadModel(model);
    CloseWindow();
    return failed ? 1 : 0;
}






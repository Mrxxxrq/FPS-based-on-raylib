/*
 * assets3d.c —— 3D 模型资产导入接口实现（详见 assets3d.h 的契约说明）
 *
 * 资源根目录来自 resource_dir.h 的 SearchAndSetResourceDir("resources")（main.c 已调用，
 * 这里再做一次兜底）。所有模型路径都必须写成相对 resources/ 的路径；本模块在加载前
 * 统一做归一化与合法性校验，避免游戏读到工作目录之外的文件。
 */
#include "game.h"
#include "json.h"
#include "resource_dir.h"
#include "assets3d.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static ModelAsset s_models[ASSETS3D_MAX_MODELS];
static int s_modelCount = 0;
static char s_root[512] = "";
static bool s_rootReady = false;

const char *Assets3D_SupportedFormats(void)
{
    return "glb, gltf, obj, iqm, m3d, vox";
}

static void EnsureResourceRoot(void)
{
    if (s_rootReady) return;
    s_rootReady = true;
    /* Normal path: main.c SetupPaths() already called SearchAndSetResourceDir("resources"),
     * so cwd is the resources root (contains game.json / defs/). If the API is used from a
     * different cwd (tests, tools), fall back to the resource_dir.h lookup contract. */
    if (!(FileExists("game.json") && DirectoryExists("defs"))) {
        SearchAndSetResourceDir("resources");
    }
    const char *cwd = GetWorkingDirectory();
    snprintf(s_root, sizeof(s_root), "%s", cwd ? cwd : ".");
    size_t n = strlen(s_root);
    while (n > 0 && (s_root[n - 1] == '/' || s_root[n - 1] == '\\')) s_root[--n] = '\0';
}

const char *Assets3D_ResourceRoot(void)
{
    EnsureResourceRoot();
    return s_root;
}

static bool IsSupportedFormat(const char *ext, char outFmt[8])
{
    static const char *const kFormats[] = { "glb", "gltf", "obj", "iqm", "m3d", "vox" };
    if (!ext || !ext[0] || strlen(ext) > 6) return false;
    for (size_t i = 0; i < sizeof(kFormats) / sizeof(kFormats[0]); i++) {
        if (strcmp(ext, kFormats[i]) == 0) { snprintf(outFmt, 8, "%s", ext); return true; }
    }
    return false;
}

/* Normalize a relative path to forward slashes and reject anything that could escape resources/. */
static bool NormalizeAssetPath(const char *raw, char *out, size_t outSize, char outFmt[8], char *reason, size_t rn)
{
#define ASSET_FAIL(msg) do { if (reason && rn) snprintf(reason, rn, "%s", msg); return false; } while (0)
    if (!raw || !raw[0]) ASSET_FAIL("file path is empty");
    if (strlen(raw) >= ASSETS3D_PATH_MAX || strlen(raw) >= outSize) ASSET_FAIL("file path is too long");
    if (raw[0] == '/' || raw[0] == '\\') ASSET_FAIL("absolute paths are not allowed");
    if (isalpha((unsigned char)raw[0]) && raw[1] == ':') ASSET_FAIL("drive-qualified paths are not allowed");
    size_t j = 0;
    bool atSegmentStart = true;
    for (size_t i = 0; raw[i]; i++) {
        unsigned char c = (unsigned char)raw[i];
        if (c == '\\') c = '/';
        if (c < 0x20) ASSET_FAIL("control characters are not allowed in paths");
        if (c == ':') ASSET_FAIL("':' is not allowed in asset paths");
        if (c == '/') {
            if (atSegmentStart) ASSET_FAIL("empty path segment / leading slash");
            if (j + 1 >= outSize) ASSET_FAIL("file path is too long");
            out[j++] = '/';
            atSegmentStart = true;
            continue;
        }
        if (atSegmentStart) {
            /* reject "." and ".." segments */
            if (c == '.' && (raw[i + 1] == '/' || raw[i + 1] == '\\' || raw[i + 1] == '\0')) ASSET_FAIL("'.' path segments are not allowed");
            if (c == '.' && raw[i + 1] == '.' && (raw[i + 2] == '/' || raw[i + 2] == '\\' || raw[i + 2] == '\0')) ASSET_FAIL("'..' path traversal is not allowed");
            atSegmentStart = false;
        }
        if (j + 1 >= outSize) ASSET_FAIL("file path is too long");
        out[j++] = (char)c;
    }
    out[j] = '\0';
    if (j == 0) ASSET_FAIL("file path is empty");
    const char *dot = strrchr(out, '.');
    if (!dot || dot[1] == '\0') ASSET_FAIL("missing file extension");
    char ext[8];
    size_t en = strlen(dot + 1);
    if (en >= sizeof(ext)) ASSET_FAIL("unsupported model format (supported: glb, gltf, obj, iqm, m3d, vox)");
    for (size_t i = 0; i < en; i++) ext[i] = (char)tolower((unsigned char)dot[i + 1]);
    ext[en] = '\0';
    if (!IsSupportedFormat(ext, outFmt)) ASSET_FAIL("unsupported model format (supported: glb, gltf, obj, iqm, m3d, vox)");
    return true;
#undef ASSET_FAIL
}

bool Assets3D_ValidatePath(const char *relativePath, char *reason, size_t reasonSize)
{
    EnsureResourceRoot();
    if (reason && reasonSize) reason[0] = '\0';
    char norm[ASSETS3D_PATH_MAX];
    char fmt[8];
    if (!NormalizeAssetPath(relativePath, norm, sizeof(norm), fmt, reason, reasonSize)) return false;
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", s_root, norm);
    if (!FileExists(full)) {
        if (reason && reasonSize) snprintf(reason, reasonSize, "file not found under resources/: %s", norm);
        return false;
    }
    return true;
}

int Assets3D_FindIndex(const char *id)
{
    if (!id) return -1;
    for (int i = 0; i < s_modelCount; i++) if (strcmp(s_models[i].id, id) == 0) return i;
    return -1;
}

ModelAsset *Assets3D_Find(const char *id)
{
    int i = Assets3D_FindIndex(id);
    return i >= 0 ? &s_models[i] : NULL;
}

ModelAsset *Assets3D_At(int index)
{
    return (index >= 0 && index < s_modelCount) ? &s_models[index] : NULL;
}

int Assets3D_Count(void) { return s_modelCount; }

void Assets3D_Unload(void)
{
    for (int i = 0; i < s_modelCount; i++) {
        if (s_models[i].loaded) UnloadModel(s_models[i].model);
        memset(&s_models[i], 0, sizeof(s_models[i]));
    }
    s_modelCount = 0;
}

int Assets3D_LoadManifest(const char *manifestPath)
{
    EnsureResourceRoot();
    Assets3D_Unload();
    if (!manifestPath || !manifestPath[0]) return 0;
    char *text = Json_ReadFile(manifestPath, NULL);
    if (!text) {
        TraceLog(LOG_WARNING, "Assets3D: model manifest '%s' not found (registry empty; interface still callable)", manifestPath);
        return 0;
    }
    JsonValue *root = Json_Parse(text);
    free(text);
    if (!root) { TraceLog(LOG_WARNING, "Assets3D: invalid JSON in model manifest %s", manifestPath); return 0; }
    const JsonValue *models = Json_Get(root, "models");
    int declared = Json_Count(models);
    for (int i = 0; i < declared && s_modelCount < ASSETS3D_MAX_MODELS; i++) {
        const char *id = Json_KeyAt(models, i);
        const JsonValue *o = Json_ValAt(models, i);
        ModelAsset *a = &s_models[s_modelCount];
        memset(a, 0, sizeof(*a));
        snprintf(a->id, sizeof(a->id), "%s", id ? id : "unnamed");
        a->importScale = (float)Json_Num(Json_Get(o, "scale"), 1.0);
        if (!(a->importScale > 0.0001f)) a->importScale = 1.0f;
        {
            float pf[3] = { 0.0f, 0.0f, 0.0f };
            Json_NumArray(Json_Get(o, "pivot"), pf, 3);
            a->pivot = (Vector3){ pf[0], pf[1], pf[2] };
        }
        a->preload = Json_Bool(Json_Get(o, "preload"), 0) != 0;
        const char *file = Json_Str(Json_Get(o, "file"), "");
        char reason[160] = "";
        char norm[ASSETS3D_PATH_MAX];
        char fmt[8];
        if (!NormalizeAssetPath(file, norm, sizeof(norm), fmt, reason, sizeof(reason))) {
            a->failed = true;
            snprintf(a->error, sizeof(a->error), "%s", reason);
            TraceLog(LOG_WARNING, "Assets3D: model '%s' rejected: %s", a->id, reason);
        } else {
            snprintf(a->file, sizeof(a->file), "%s", norm);
            snprintf(a->format, sizeof(a->format), "%s", fmt);
            char full[1024];
            snprintf(full, sizeof(full), "%s/%s", s_root, norm);
            if (!FileExists(full)) {
                a->failed = true;
                snprintf(a->error, sizeof(a->error), "file not found under resources/: %s", norm);
                TraceLog(LOG_WARNING, "Assets3D: model '%s' file missing: %s", a->id, norm);
            } else {
                TraceLog(LOG_INFO, "Assets3D: registered '%s' -> %s (%s, %s)", a->id, a->file, a->format, a->preload ? "preload" : "lazy");
            }
        }
        s_modelCount++;
    }
    Json_Free(root);
    for (int i = 0; i < s_modelCount; i++) {
        if (s_models[i].preload && !s_models[i].failed) Assets3D_Load(s_models[i].id);
    }
    TraceLog(LOG_INFO, "3D asset registry: %d model(s) declared (root: %s; formats: %s)", s_modelCount, s_root, Assets3D_SupportedFormats());
    return s_modelCount;
}

ModelAsset *Assets3D_Load(const char *id)
{
    EnsureResourceRoot();
    ModelAsset *a = Assets3D_Find(id);
    if (!a) return NULL;
    if (a->loaded) return a;
    char reason[160] = "";
    if (!Assets3D_ValidatePath(a->file, reason, sizeof(reason))) {
        a->failed = true;
        snprintf(a->error, sizeof(a->error), "%s", reason);
        TraceLog(LOG_WARNING, "Assets3D: cannot load '%s': %s", a->id, reason);
        return NULL;
    }
    TraceLog(LOG_INFO, "Assets3D: loading model '%s' from resources/%s ...", a->id, a->file);
    Model m = LoadModel(a->file);
    if (m.meshCount <= 0 || m.meshes == NULL) {
        a->failed = true;
        snprintf(a->error, sizeof(a->error), "raylib LoadModel() produced no meshes (corrupt or unsupported asset)");
        TraceLog(LOG_WARNING, "Assets3D: LoadModel('%s') failed for '%s'", a->file, a->id);
        return NULL;
    }
    a->model = m;
    a->loaded = true;
    a->failed = false;
    a->error[0] = '\0';
    BoundingBox bb = GetModelBoundingBox(m);
    float s = a->importScale;
    a->bounds.min = (Vector3){ (bb.min.x - a->pivot.x) * s, (bb.min.y - a->pivot.y) * s, (bb.min.z - a->pivot.z) * s };
    a->bounds.max = (Vector3){ (bb.max.x - a->pivot.x) * s, (bb.max.y - a->pivot.y) * s, (bb.max.z - a->pivot.z) * s };
    int tris = 0;
    for (int i = 0; i < m.meshCount; i++) tris += m.meshes[i].triangleCount;
    TraceLog(LOG_INFO, "Assets3D: loaded '%s' meshes=%d materials=%d triangles=%d bounds=(%.2f..%.2f, %.2f..%.2f, %.2f..%.2f)",
             a->id, m.meshCount, m.materialCount, tris,
             a->bounds.min.x, a->bounds.max.x, a->bounds.min.y, a->bounds.max.y, a->bounds.min.z, a->bounds.max.z);
    return a;
}

bool Assets3D_DrawById(int index, Vector3 position, float yawDeg, float scale, Color tint)
{
    ModelAsset *a = Assets3D_At(index);
    if (!a) return false;
    if (!a->loaded && !Assets3D_Load(a->id)) return false;
    float s = a->importScale * scale;
    /* The model's pivot point should land on `position`: offset the draw position by the
     * rotated, scaled -pivot. (Yaw follows raylib's MatrixRotateY convention.) */
    float rad = yawDeg * DEG2RAD;
    float cs = cosf(rad), sn = sinf(rad);
    float px = -a->pivot.x * s, py = -a->pivot.y * s, pz = -a->pivot.z * s;
    Vector3 pos = { position.x + px * cs + pz * sn, position.y + py, position.z - px * sn + pz * cs };
    DrawModelEx(a->model, pos, (Vector3){ 0.0f, 1.0f, 0.0f }, yawDeg, (Vector3){ s, s, s }, tint);
    return true;
}

bool Assets3D_Draw(const char *id, Vector3 position, float yawDeg, float scale, Color tint)
{
    int idx = Assets3D_FindIndex(id);
    if (idx < 0) return false;
    return Assets3D_DrawById(idx, position, yawDeg, scale, tint);
}

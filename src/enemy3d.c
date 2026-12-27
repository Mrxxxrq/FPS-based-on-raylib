/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 3D 敌人模型与骨骼动画（src/enemy3d.c，v2.4）
 * =============================================================================
 *  敌人外观从 v2.3 的 8 方向 × 7 行像素图集（enemy_guard.png / enemy_elite.png）
 *  换成真正的 3D 蒙皮模型（resources/models/enemies/*.glb，来源与许可见
 *  resources/models/enemies/SOURCES.md）。模型全部来自 vinish.dev 的 Zombie 系列
 *  （CC BY 4.0）：每只 6–9 万三角面、66 根骨、贴图内嵌、动画内嵌在同一個 GLB 里：
 *      Idle 4.0s / Walk 1.9s / Run 0.72s / Attack 1.4s / Bite 1.7s
 *      Hit 0.9s / Death 3.0s / Scream 2.6s   （raylib 按 60fps 重采样）
 *
 *  本模块只负责「资产 / 姿态 / 绘制」，AI 状态机仍在 enemy.c：
 *      Content_Load → Enemy3D_LoadAll()      每个 EnemyDef.modelPath 懒加载一次
 *                                              LoadModel + LoadModelAnimations，按名字解析
 *                                              idle/move/attack/hit/death 五条 clip 的下标与时长
 *      Enemy3D_DrawAll()（Render_Frame 每帧）
 *                                             对每个 active 敌人：按 Enemy.state / moving /
 *                                             actionTime 选 clip 与时间 → UpdateModelAnimation
 *                                             （CPU 蒙皮）→ DrawModelEx（绕 Y 朝向 facingYaw）
 *      Content_Unload → Enemy3D_UnloadAll()  UnloadModelAnimations + UnloadModel
 *
 *  动画状态（与 EnemyState 一一对应，见 Enemy3D_ClipForEnemy）：
 *      EST_IDLE    Idle 循环（animTime + 相位）
 *      EST_CHASE   moving → Move clip 循环（animTime * moveAnimSpeed）；原地等待 → Idle
 *      EST_ATTACK  Attack / Bite clip 一次，时间 = actionTime * attackAnimSpeed
 *      EST_PAIN    Hit clip，时间 = actionTime * hitAnimSpeed（duration 由 enemy.c 的 stagger 控制）
 *      EST_DYING   Death clip，时间 = actionTime（到时长后 enemy.c 置 EST_DEAD）
 *      EST_DEAD    Death clip 最后一帧定格（尸体留在地上）
 *
 *  坐标约定：模型原始朝 +Z、脚底在 y=0、单位为米；Enemy.facingYaw 约定 0 = -Z（北），
 *  顺时针为正。绕 Y 旋转 180° - facingYaw 可把模型正面转到敌人朝向（已验证）。
 *  朝向 / 缩放的唯一来源是 Enemy 运行时字段；本模块不写死任何敌人名字或数值。
 * =============================================================================
 */
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define GLTF_ANIM_FPS 60.0f   /* raylib 6.5 的 LoadModelAnimations 以 60fps 重采样（GLTF_FRAMERATE） */

typedef struct EnemyModelAsset {
    bool used;
    char path[128];
    Model model;
    ModelAnimation *anims;
    int animCount;
    float height;             /* bind pose 包围盒高度（米，未乘 def->scale） */
} EnemyModelAsset;

static EnemyModelAsset s_assets[MAX_ENEMY_TYPES];
static int s_assetCount = 0;
static bool s_loaded = false;

/* 当前 clip 时长（秒）：keyframeCount = floor(duration*60)+1。 */
static float ClipSeconds(const ModelAnimation *a)
{
    if (!a || a->keyframeCount <= 1) return 0.0f;
    return (float)(a->keyframeCount - 1) / GLTF_ANIM_FPS;
}

static float LoopTime(float t, float dur)
{
    if (dur <= 0.0001f) return 0.0f;
    t = fmodf(t, dur);
    if (t < 0.0f) t += dur;
    return t;
}

static int FindClip(const EnemyModelAsset *a, const char *name)
{
    for (int i = 0; i < a->animCount; i++) {
        if (a->anims[i].name[0] && strcmp(a->anims[i].name, name) == 0) return i;
    }
    return -1;
}

/* 按名字解析一条 clip；找不到时告警并退回 fallback。返回下标（≥0）。 */
static int ResolveClip(const EnemyModelAsset *a, const char *animName, int fallback, const char *what, const char *defId)
{
    int idx = FindClip(a, animName);
    if (idx >= 0) return idx;
    TraceLog(LOG_WARNING, "Enemy3D: '%s' has no clip '%s' for %s; falling back to '%s'",
             defId, animName, what, a->anims[fallback].name);
    return fallback;
}

static int FindAssetByPath(const char *path)
{
    for (int i = 0; i < s_assetCount; i++) {
        if (s_assets[i].used && strcmp(s_assets[i].path, path) == 0) return i;
    }
    return -1;
}

/*
 * LoadAsset —— 加载一个 GLB（模型 + 同文件全部动画）。同一路径只加载一次（brute 被
 * brute / abomination 两个原型复用）。返回资产下标，失败返回 -1。
 */
static int LoadAsset(const char *path)
{
    int existing = FindAssetByPath(path);
    if (existing >= 0) return existing;
    if (s_assetCount >= MAX_ENEMY_TYPES) return -1;

    EnemyModelAsset *a = &s_assets[s_assetCount];
    memset(a, 0, sizeof(*a));
    Model m = LoadModel(path);
    if (m.meshCount <= 0) {
        TraceLog(LOG_ERROR, "Enemy3D: LoadModel('%s') failed (no meshes)", path);
        if (m.meshes) UnloadModel(m);
        return -1;
    }
    int animCount = 0;
    ModelAnimation *anims = LoadModelAnimations(path, &animCount);
    if (!anims || animCount <= 0) {
        TraceLog(LOG_ERROR, "Enemy3D: '%s' has no readable animations", path);
        if (anims) UnloadModelAnimations(anims, animCount);
        UnloadModel(m);
        return -1;
    }
    BoundingBox bb = GetModelBoundingBox(m);
    a->used = true;
    snprintf(a->path, sizeof(a->path), "%s", path);
    a->model = m;
    a->anims = anims;
    a->animCount = animCount;
    a->height = bb.max.y - bb.min.y;
    int idx = s_assetCount++;
    TraceLog(LOG_INFO, "Enemy3D: loaded '%s' meshes=%d bones=%d anims=%d height=%.2fm", path, m.meshCount, (int)m.skeleton.boneCount, animCount, a->height);
    return idx;
}

/*
 * Enemy3D_LoadAll —— 遍历 g_enemyDefs[]，为每个带 model 的敌人原型加载 GLB 并解析 clip。
 * 调用者：Content_Load（GL 上下文已就绪、enemy defs 已读完）。可重复调用（先卸载旧的）。
 * 同时补齐原型里的 radius / height 缺省值（来自模型包围盒与 scale）。
 */
bool Enemy3D_LoadAll(void)
{
    Enemy3D_UnloadAll();
    bool allOk = true;
    for (int i = 0; i < g_enemyTypeCount; i++) {
        EnemyDef *d = &g_enemyDefs[i];
        d->modelIndex = -1;
        d->clipIdle = d->clipMove = d->clipAttack = d->clipHit = d->clipDeath = -1;
        if (!d->modelPath[0]) { TraceLog(LOG_ERROR, "Enemy3D: enemy '%s' has no model", d->id); allOk = false; continue; }
        int mi = LoadAsset(d->modelPath);
        if (mi < 0) { TraceLog(LOG_ERROR, "Enemy3D: enemy '%s' model '%s' unusable", d->id, d->modelPath); allOk = false; continue; }
        const EnemyModelAsset *a = &s_assets[mi];
        d->modelIndex = mi;
        d->clipIdle = ResolveClip(a, d->animIdle, 0, "idle", d->id);
        int base = d->clipIdle;
        d->clipMove = ResolveClip(a, d->animMove, base, "move", d->id);
        d->clipAttack = ResolveClip(a, d->animAttack, base, "attack", d->id);
        d->clipHit = ResolveClip(a, d->animHit, base, "hit", d->id);
        d->clipDeath = ResolveClip(a, d->animDeath, base, "death", d->id);
        d->durIdle = ClipSeconds(&a->anims[d->clipIdle]);
        d->durMove = ClipSeconds(&a->anims[d->clipMove]);
        d->durAttack = ClipSeconds(&a->anims[d->clipAttack]);
        d->durHit = ClipSeconds(&a->anims[d->clipHit]);
        d->durDeath = ClipSeconds(&a->anims[d->clipDeath]);
        if (d->durDeath <= 0.05f) d->durDeath = 0.6f;
        if (d->radius <= 0.0f) d->radius = 0.36f * d->scale;
        if (d->height <= 0.0f) d->height = a->height * d->scale;
        if (!(d->attackAnimSpeed > 0.01f)) d->attackAnimSpeed = 1.0f;
        if (!(d->hitAnimSpeed > 0.01f)) d->hitAnimSpeed = 1.0f;
        if (!(d->moveAnimSpeed > 0.01f)) d->moveAnimSpeed = 1.0f;
    }
    s_loaded = true;
    TraceLog(LOG_INFO, "Enemy3D: %d enemy type(s) bound to %d model file(s)", g_enemyTypeCount, s_assetCount);
    return allOk;
}

void Enemy3D_UnloadAll(void)
{
    for (int i = 0; i < s_assetCount; i++) {
        EnemyModelAsset *a = &s_assets[i];
        if (!a->used) continue;
        if (a->anims) UnloadModelAnimations(a->anims, a->animCount);
        UnloadModel(a->model);
        memset(a, 0, sizeof(*a));
    }
    s_assetCount = 0;
    s_loaded = false;
}

int Enemy3D_LoadedModelCount(void) { return s_assetCount; }
int Enemy3D_LoadedClipCount(int assetIndex)
{
    if (assetIndex < 0 || assetIndex >= s_assetCount) return 0;
    return s_assets[assetIndex].animCount;
}

/* 选择该敌人此刻应播放的 clip 与 clip 内时间（秒）。 */
static void Enemy3D_ClipForEnemy(const Enemy *e, const EnemyDef *d, int *outClip, float *outTime)
{
    int clip = d->clipIdle;
    float dur = d->durIdle;
    float t = LoopTime(e->animTime + e->idleYawOffset, dur);
    switch (e->state) {
        case EST_CHASE:
            if (e->moving) {
                clip = d->clipMove;
                dur = d->durMove;
                t = LoopTime(e->animTime * d->moveAnimSpeed + e->idleYawOffset, dur);
            }
            break;
        case EST_ATTACK:
            clip = d->clipAttack;
            dur = d->durAttack;
            t = e->actionTime * d->attackAnimSpeed;
            if (t > dur) t = dur;
            break;
        case EST_PAIN:
            clip = d->clipHit;
            dur = d->durHit;
            t = e->actionTime * d->hitAnimSpeed;
            if (t > dur) t = dur;
            break;
        case EST_DYING:
            clip = d->clipDeath;
            dur = d->durDeath;
            t = e->actionTime;
            if (t > dur) t = dur;
            break;
        case EST_DEAD:
            clip = d->clipDeath;
            dur = d->durDeath;
            t = dur;   /* 倒地最后一帧定格 */
            break;
        case EST_IDLE:
        default:
            break;
    }
    if (t < 0.0f) t = 0.0f;
    *outClip = clip;
    *outTime = t;
}

/*
 * Enemy3D_DrawAll —— 绘制全部存活 / 倒地敌人（v2.4 取代 render.c 里的 DrawEnemies 精灵循环）。
 *   · 按敌人状态选 clip（见文件头），UpdateModelAnimation 的 frame = 秒 * 60；
 *   · UpdateModelAnimation 会把蒙皮结果写回共享 Model 的顶点缓冲，所以「每画一个敌人之前
 *     立刻按它自己的 clip / 时间更新姿态」，同一原型的多个敌人不会串帧；
 *   · 受击 hurtFlash 把 G/B 压暗模拟红闪；tint 来自 enemies.json；
 *   · 倒地 / 尸体（DYING / DEAD）继续绘制；不做精灵排序（3D 深度测试已处理遮挡）。
 * 调用者：render.c → Render_Frame（3D 场景阶段，DrawLevelSprites 之后）。
 */
void Enemy3D_DrawAll(void)
{
    if (!s_loaded) return;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &g_enemies[i];
        if (!e->active) continue;
        const EnemyDef *d = &g_enemyDefs[e->type];
        if (d->modelIndex < 0 || d->modelIndex >= s_assetCount) continue;
        EnemyModelAsset *a = &s_assets[d->modelIndex];
        int clip = d->clipIdle;
        float sec = 0.0f;
        Enemy3D_ClipForEnemy(e, d, &clip, &sec);
        if (clip < 0 || clip >= a->animCount) continue;
        const ModelAnimation *anim = &a->anims[clip];
        float frame = sec * GLTF_ANIM_FPS;
        int last = anim->keyframeCount - 1;
        if (last < 0) last = 0;
        if (frame > (float)last) frame = (float)last;
        if (frame < 0.0f) frame = 0.0f;
        UpdateModelAnimation(a->model, *anim, frame);

        float dim = 1.0f;
        if (e->hurtFlash > 0.0f) dim = 1.0f - 0.55f * (e->hurtFlash > 0.14f ? 1.0f : e->hurtFlash / 0.14f);
        Color tint = {
            (unsigned char)(255.0f * (d->tint[0] < 0.0f ? 0.0f : (d->tint[0] > 1.0f ? 1.0f : d->tint[0]))),
            (unsigned char)(255.0f * (d->tint[1] < 0.0f ? 0.0f : (d->tint[1] > 1.0f ? 1.0f : d->tint[1])) * dim),
            (unsigned char)(255.0f * (d->tint[2] < 0.0f ? 0.0f : (d->tint[2] > 1.0f ? 1.0f : d->tint[2])) * dim),
            255
        };
        /* 模型原始朝 +Z：绕 Y 旋转 180° - facingYaw 后正面朝向敌人前方（0 = 北 / -Z）。 */
        float rotDeg = 180.0f - e->facingYaw * RAD2DEG;
        DrawModelEx(a->model, e->pos, (Vector3){ 0.0f, 1.0f, 0.0f }, rotDeg,
                    (Vector3){ e->scale, e->scale, e->scale }, tint);
    }
}

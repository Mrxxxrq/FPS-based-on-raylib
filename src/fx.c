/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 特效与拾取物系统（src/fx.c）
 * =============================================================================
 *
 *  本模块管理所有"短命、非实体"的东西，分六类对象池（全部是 game.h 里的静态数组）：
 *
 *    g_particles[]  粒子：血雾、火花（ember 加色）、烟尘、木/金属/石碎片、枪口烟、
 *                   火把飘出的火星（FX_Update 中每 0.075s 由随机火把生成 1 颗）。
 *    g_tracers[]    曳光：子弹轨迹线段，按寿命沿线头推进 + 淡出（加色混合绘制）。
 *    g_impacts[]    弹孔贴花：贴在墙面/地面，7.5s 后消失（FX_UpdateMarks 计时）。
 *    g_gore[]       血花 billboard：受击主血雾 + 随子弹飞溅的小血滴。
 *    g_messages[]   屏幕顶部中央消息条：拾取 / 目标 / 提示（FX_Message 写入，
 *                   FX_DrawMessages 在 HUD 阶段绘制）。
 *    g_pickups[]    拾取物：地图固定刷新 + 敌人 / 道具掉落；Pickup_UpdateAll 每帧
 *                   做"水平距离 + 可拾取判断"，超过阈值就调用 Player_Pickup。
 *
 *  坐标与绘制：
 *    粒子 / 血花使用世界坐标（米），绘制时用 GetWorldToScreenEx 投影到 640×400
 *    的低分辨率画面（RENDER_W×RENDER_H）上用 2D 方式画，这样像素尺寸可被精确
 *    控制（px = size * 420 / (dist + 0.4)），并自然被后处理放大。
 *    曳光与弹孔则使用 DrawLine3D / DrawBillboardPro 在 3D 阶段绘制（受深度影响）。
 *
 *  调用关系：
 *    玩家开火命中   → FX_SpawnImpact / FX_SpawnImpactSmoke / FX_SpawnBlood /
 *                    FX_SpawnSparks / FX_AddTracer / FX_Message / FX_SpawnMuzzleSmoke
 *    敌人受击 / 死亡 → FX_SpawnGore / FX_SpawnGoreSplat / FX_SpawnBlood
 *    道具被打碎     → FX_SpawnDebris（World_DamageProp 调用）
 *    敌人 / 道具掉落 → Pickup_DropLoot / Pickup_SpawnWorld
 *    Game_Update    → FX_Update / Pickup_UpdateAll（仅 STATE_PLAYING，顿帧时跳过）
 *    Render_Frame   → FX_DrawTracers / FX_DrawImpacts / FX_DrawParticles（3D 阶段）
 *                     FX_DrawMessages（HUD 阶段）
 *
 *  粒子复用规则：life <= 0 视为空闲槽；AllocParticle 从头扫描找空位，池满返回 NULL，
 *  调用方直接放弃剩余粒子（不扩容、不报错）。
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Particle g_particles[MAX_PARTICLES];
Tracer g_tracers[MAX_TRACERS];
Message g_messages[MAX_MESSAGES];
Pickup g_pickups[MAX_PICKUPS];
Impact g_impacts[MAX_FX_MARKS];
GoreSprite g_gore[MAX_GORE_SPRITES];

static int s_tracerNext = 0;
static float RandF(float a, float b);
static Particle *AllocParticle(void);

/* Impacts_Reset —— 清空弹孔与血花池（FX_Reset / Game_StartNew / Level_Reload 时调用） */
void Impacts_Reset(void)
{
    memset(g_impacts, 0, sizeof(g_impacts));
    memset(g_gore, 0, sizeof(g_gore));
}

/*
 * DrawImpactFacet —— [历史遗留，当前未被调用] 早期用 3D 三角形拼弹孔碎片的辅助函数，
 * 现已改为 DrawBillboardPro 贴图贴花（FX_DrawImpacts）。保留源码仅作参考，可安全删除。
 */
static void DrawImpactFacet(Vector3 p, Vector3 u, Vector3 v, Vector3 cam, float au, float av, float bu, float bv, Color c)
{
    Vector3 a = Vector3Add(p, Vector3Add(Vector3Scale(u, au * .065f), Vector3Scale(v, av * .065f)));
    Vector3 b = Vector3Add(p, Vector3Add(Vector3Scale(u, bu * .065f), Vector3Scale(v, bv * .065f)));
    Vector3 toward = Vector3Subtract(cam, a);
    if (Vector3DotProduct(Vector3CrossProduct(Vector3Subtract(b, a), toward), Vector3Subtract(p, a)) < 0.0f) {
        Vector3 swap = a; a = b; b = swap;
    }
    DrawTriangle3D(a, b, p, c);
}

/* FX_UpdateMarks —— 推进弹孔寿命，到期关闭（由 FX_Update 每帧调用） */
void FX_UpdateMarks(float dt)
{
    for (int i = 0; i < MAX_FX_MARKS; i++) {
        Impact *m = &g_impacts[i];
        if (m->active && (m->age += dt) >= m->life) m->active = false;
    }
}

/*
 * FX_SpawnImpact —— 在命中点生成一个弹孔贴花。
 * 参数：pos 命中点世界坐标；normal 表面法线（沿法线外推 1.8cm 防止 z-fighting）；
 *       wood / metal 决定残留色与尺寸（石 0.115 / 木 0.105 / 金属 0.075）。
 * 细节：池满时覆盖 age 最大的旧弹孔；surface 字段 0 石 / 1 木 / 2 金属。
 * 调用者：Player 子弹命中墙 / 道具（ResolveFiring），以及敌人子弹命中墙面。
 */
void FX_SpawnImpact(Vector3 pos, Vector3 normal, bool wood, bool metal)
{
    int idx = 0;
    for (int i = 0; i < MAX_FX_MARKS; i++) {
        if (!g_impacts[i].active) { idx = i; break; }
        if (g_impacts[i].age > g_impacts[idx].age) idx = i;
    }
    float sz = metal ? 0.075f : (wood ? 0.105f : 0.115f);
    g_impacts[idx] = (Impact){ true, Vector3Add(pos, Vector3Scale(normal, 0.018f)), normal, 0.0f, 7.5f,
        metal ? (Color){ 176, 182, 196, 235 } : (wood ? (Color){ 236, 206, 168, 235 } : (Color){ 206, 206, 214, 238 }),
        metal ? 2 : (wood ? 1 : 0), sz * RandF(0.88f, 1.12f), RandF(0.0f, 360.0f) };
}

/*
 * FX_SpawnImpactSmoke —— 子弹命中瞬间的短促烟尘（木 3 颗棕烟 / 石 4 颗灰烟），
 * 沿法线方向喷出后缓慢上飘（gravity 为负）。调用者：Player 命中墙 / 道具时。
 */
void FX_SpawnImpactSmoke(Vector3 pos, Vector3 normal, bool wood)
{
    for (int i = 0; i < (wood ? 3 : 4); i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        p->pos = Vector3Add(pos, Vector3Scale(normal, 0.035f));
        p->vel = (Vector3){ normal.x * RandF(.22f, .85f) + RandF(-.24f, .24f), fmaxf(.13f, normal.y) * RandF(.3f, .75f), normal.z * RandF(.22f, .85f) + RandF(-.24f, .24f) };
        p->gravity = -0.66f;
        p->life = p->maxLife = RandF(.27f, .61f);
        p->size = RandF(.12f, .24f);
        p->ember = false;
        p->color = wood ? (Color){ 138, 112, 85, 122 } : (Color){ 169, 162, 151, 86 };
    }
}

/*
 * FX_SpawnGore —— 敌人中弹 / 爆头 / 击杀时的血雾粒子。
 * 参数：pos 受伤点；dir 子弹方向（带动喷溅）；count 粒子数；head 爆头（喷得更远更凶）；
 *       killed 击杀（血点更不透明）。颜色在亮红 / 暗红 / 肉粉三色间轮换，受重力 6.35。
 * 调用者：Enemy_TakeDamage（命中 / 击杀时）、Player 的爆头反馈。
 */
void FX_SpawnGore(Vector3 pos, Vector3 dir, int count, bool head, bool killed)
{
    if (count <= 0) return;
    for (int i = 0; i < count; i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        Vector3 push = Vector3Scale(dir, RandF(.2f, 1.5f));
        p->pos = Vector3Add(pos, (Vector3){ RandF(-.11f,.11f), RandF(-.075f,.075f), RandF(-.11f,.11f) });
        p->vel = (Vector3){ push.x + RandF(-1.02f,1.02f) + (head ? dir.x * .52f : 0.0f), RandF(.32f,1.65f), push.z + RandF(-1.02f,1.02f) };
        p->gravity = 6.35f;
        p->life = p->maxLife = RandF(.34f, .93f);
        p->size = RandF(.046f, .098f);
        p->ember = false;
        p->color = i % 3 == 0 ? (Color){ 192, 39, 39, (unsigned char)(killed ? 218 : 173) }
                              : (i % 3 == 1 ? (Color){ 135, 18, 31, (unsigned char)(killed ? 208 : 162) }
                                            : (Color){ 155, 92, 77, (unsigned char)(head ? 156 : 122) });
    }
}

/*
 * FX_SpawnGoreSplat —— 生成 3 个带贴图的"大血花"billboard（g_gore 池）：
 *   第 1 个贴在伤口处（径向放大并淡出，击杀时持续更久、颜色更亮），
 *   第 2、3 个较小并沿子弹方向飞溅（带空气阻力，速度指数衰减）。
 * 参数：size 基础尺寸（世界米）；head / killed 影响颜色与寿命。
 * 调用者：Enemy_TakeDamage。
 */
void FX_SpawnGoreSplat(Vector3 pos, Vector3 dir, float size, bool head, bool killed)
{
    /* One main burst right at the wound plus two faster droplets that fly
     * with the bullet; all are camera-facing sprites drawn by FX_DrawParticles. */
    int spawned = 0;
    for (int i = 0; i < MAX_GORE_SPRITES && spawned < 3; i++) {
        GoreSprite *g = &g_gore[i];
        if (g->active) continue;
        bool main = spawned == 0;
        memset(g, 0, sizeof(*g));
        g->active = true;
        g->pos = Vector3Add(pos, (Vector3){ main ? 0.0f : RandF(-.10f, .10f), main ? 0.02f : RandF(-.14f, .12f), main ? 0.0f : RandF(-.10f, .10f) });
        float speed = main ? 0.35f : RandF(1.3f, 2.6f);
        g->vel = (Vector3){ dir.x * speed + RandF(-.5f, .5f), main ? RandF(.15f, .5f) : RandF(.25f, 1.2f), dir.z * speed + RandF(-.5f, .5f) };
        g->life = main ? (killed ? 0.30f : 0.22f) : RandF(0.20f, 0.36f);
        g->age = 0.0f;
        g->size = size * (main ? 1.0f : RandF(0.30f, 0.48f));
        g->grow = main ? size * 1.35f : size * 0.5f;
        g->rot = RandF(0.0f, TAU);
        g->rotVel = RandF(-4.5f, 4.5f);
        g->color = main ? (head ? (Color){ 255, 208, 196, 255 } : (Color){ 238, 176, 164, 255 })
                        : (Color){ 220, 120, 112, 255 };
        spawned++;
    }
}

/* RandF —— 返回 [a, b) 区间随机浮点数（用 rand() / RAND_MAX 线性映射，本文件内部工具） */
static float RandF(float a, float b)
{
    return a + (b - a) * ((float)rand() / (float)RAND_MAX);
}

/*
 * FX_Reset —— 清空粒子 / 曳光 / 消息 / 血花（弹孔由 Impacts_Reset 管，新开局两者都会被调）。
 * 调用者：Game_StartNew()、Level_ReloadLayoutAndSpawn()。
 */
void FX_Reset(void)
{
    memset(g_particles, 0, sizeof(g_particles));
    memset(g_tracers, 0, sizeof(g_tracers));
    memset(g_messages, 0, sizeof(g_messages));
    memset(g_gore, 0, sizeof(g_gore));
    s_tracerNext = 0;
}

/* AllocParticle —— 从 g_particles 池里找第一个 life <= 0 的空槽，池满返回 NULL */
static Particle *AllocParticle(void)
{
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (g_particles[i].life <= 0.0f) return &g_particles[i];
    }
    return NULL;
}

/*
 * FX_SpawnBlood —— 敌人中弹时的纯粒子血雾（不含贴图血花）。
 * 参数：pos 世界位置；dir 喷射主方向；count 粒子数量。
 * 颜色随机三档红，重力 6.2，寿命 0.35–0.75s。调用者：Player 命中敌人 / Enemy_TakeDamage。
 */
void FX_SpawnBlood(Vector3 pos, Vector3 dir, int count)
{
    for (int i = 0; i < count; i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        Vector3 v = {
            dir.x * RandF(0.8f, 3.0f) + RandF(-1.6f, 1.6f),
            RandF(0.6f, 2.2f),
            dir.z * RandF(0.8f, 3.0f) + RandF(-1.6f, 1.6f)
        };
        p->pos = (Vector3){ pos.x + RandF(-0.08f, 0.08f), pos.y + RandF(-0.1f, 0.1f), pos.z + RandF(-0.08f, 0.08f) };
        p->vel = v;
        p->life = p->maxLife = RandF(0.35f, 0.75f);
        p->size = RandF(0.035f, 0.065f);
        p->gravity = 6.2f;
        p->ember = false;
        int t = rand() % 3;
        p->color = t == 0 ? (Color){ 188, 26, 34, 255 } : (t == 1 ? (Color){ 118, 14, 22, 255 } : (Color){ 80, 8, 14, 255 });
    }
}

/*
 * FX_SpawnSparks —— 加色火花（ember = true）。
 * 参数：pos / dir 发射点与方向；count 数量；base 主色；
 *       cool = true 时用青 / 紫色（魔法 / 圣印类），否则橙黄与 base 交替。
 * 调用者：命中金属（油桶 / 铁质道具）、敌人子弹打墙、FX_SpawnDebris(金属)。
 */
void FX_SpawnSparks(Vector3 pos, Vector3 dir, int count, Color base, bool cool)
{
    for (int i = 0; i < count; i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        Vector3 v = {
            dir.x * RandF(0.6f, 2.6f) + RandF(-1.8f, 1.8f),
            RandF(0.4f, 2.4f),
            dir.z * RandF(0.6f, 2.6f) + RandF(-1.8f, 1.8f)
        };
        p->pos = (Vector3){ pos.x + RandF(-0.04f, 0.04f), pos.y + RandF(-0.04f, 0.04f), pos.z + RandF(-0.04f, 0.04f) };
        p->vel = v;
        p->life = p->maxLife = RandF(0.14f, 0.34f);
        p->size = RandF(0.022f, 0.045f);
        p->gravity = 6.5f;
        p->ember = true;
        if (cool) {
            p->color = (rand() % 2) ? (Color){ 150, 226, 244, 255 } : (Color){ 210, 160, 246, 255 };
        } else {
            p->color = (rand() % 2) ? base : (Color){ 255, 236, 172, 255 };
        }
    }
}

/*
 * FX_SpawnDust —— 缓慢上飘的烟尘团（重力 -0.15）。
 * 调用者：道具破碎（World_DamageProp）、门 / 铁闸开启时的落尘等。
 */
void FX_SpawnDust(Vector3 pos, int count, Color color)
{
    for (int i = 0; i < count; i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        p->pos = (Vector3){ pos.x + RandF(-0.25f, 0.25f), pos.y + RandF(0.1f, 0.7f), pos.z + RandF(-0.25f, 0.25f) };
        p->vel = (Vector3){ RandF(-0.5f, 0.5f), RandF(0.1f, 0.7f), RandF(-0.5f, 0.5f) };
        p->life = p->maxLife = RandF(0.6f, 1.2f);
        p->size = RandF(0.09f, 0.18f);
        p->gravity = -0.15f;
        p->ember = false;
        p->color = color;
    }
}

/* Chunks and splinters thrown out when a crate, barrel, pew or bench is shot
 * apart (material: PROP_MAT_WOOD / PROP_MAT_METAL / PROP_MAT_STONE). */
/*
 * FX_SpawnDebris —— 道具破碎时飞出的碎片（木 / 金属 / 石三套配色）。
 * 参数：pos 破碎中心；dir 子弹方向（碎屑沿此方向喷）；
 *       material = PROP_MAT_WOOD / PROP_MAT_METAL / PROP_MAT_STONE；
 *       count 碎片数量（World_DamageProp 按物件体积算 12..28）；heavy 加大扩散并触发金属火花。
 * 说明：碎片与普通粒子共用池（ember = false，受 7.0 重力）。
 * 调用者：World_DamageProp()（world.c）与 Player 的局部命中反馈。
 */
void FX_SpawnDebris(Vector3 pos, Vector3 dir, int material, int count, bool heavy)
{
    if (count <= 0) return;
    bool metal = (material == PROP_MAT_METAL);
    for (int i = 0; i < count; i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        float spread = heavy ? 2.1f : 1.15f;
        Vector3 push = Vector3Scale(dir, RandF(0.3f, 2.2f));
        p->pos = (Vector3){ pos.x + RandF(-.26f, .26f), pos.y + RandF(-.26f, .30f), pos.z + RandF(-.26f, .26f) };
        p->vel = (Vector3){ push.x + RandF(-spread, spread), RandF(.9f, 3.0f), push.z + RandF(-spread, spread) };
        p->gravity = 7.0f;
        p->life = p->maxLife = RandF(.45f, .95f);
        p->size = RandF(.05f, .12f);
        p->ember = false;
        if (metal) p->color = (rand() % 3 == 0) ? (Color){ 196, 202, 216, 255 } : (Color){ 96, 100, 112, 255 };
        else if (material == PROP_MAT_STONE) p->color = (rand() & 1) ? (Color){ 158, 154, 150, 255 } : (Color){ 112, 108, 106, 255 };
        else p->color = (rand() % 3 == 0) ? (Color){ 176, 140, 96, 255 } : ((rand() & 1) ? (Color){ 132, 96, 62, 255 } : (Color){ 96, 68, 44, 255 });
    }
    if (metal) FX_SpawnSparks(pos, dir, heavy ? 10 : 4, (Color){ 255, 204, 128, 255 }, false);
}

/*
 * FX_SpawnMuzzleSmoke —— 枪口硝烟（4 颗上飘烟团）。
 * 调用者：Player 的 FireWeapon（按武器 / 开火帧调用）。
 */
void FX_SpawnMuzzleSmoke(Vector3 pos, Vector3 dir, Color color)
{
    for (int i = 0; i < 4; i++) {
        Particle *p = AllocParticle();
        if (!p) return;
        p->pos = (Vector3){ pos.x + RandF(-0.05f, 0.05f), pos.y + RandF(-0.05f, 0.05f), pos.z + RandF(-0.05f, 0.05f) };
        p->vel = (Vector3){ dir.x * RandF(0.5f, 1.5f) + RandF(-0.3f, 0.3f), RandF(0.25f, 0.8f), dir.z * RandF(0.5f, 1.5f) + RandF(-0.3f, 0.3f) };
        p->life = p->maxLife = RandF(0.35f, 0.7f);
        p->size = RandF(0.08f, 0.15f);
        p->gravity = -0.35f;
        p->ember = false;
        p->color = color;
    }
}

/*
 * FX_AddTracer —— 添加一条曳光（a 枪口 → b 命中点）。
 * 池满时用环形游标 s_tracerNext 覆盖最旧的一条。调用者：Player 开火、敌人开火。
 */
void FX_AddTracer(Vector3 a, Vector3 b, Color color, float life)
{
    int idx = -1;
    for (int i = 0; i < MAX_TRACERS; i++) {
        if (g_tracers[i].life <= 0.0f) { idx = i; break; }
    }
    if (idx < 0) { idx = s_tracerNext; s_tracerNext = (s_tracerNext + 1) % MAX_TRACERS; }
    Tracer *t = &g_tracers[idx];
    t->a = a; t->b = b; t->color = color; t->life = t->maxLife = life;
}

/*
 * FX_Message —— 在屏幕顶部推送一条消息（新消息插最前，其余依次后移，最多 5 条）。
 * 参数：text 文案；color 文字色；duration 显示秒数。
 * 调用者：拾取物品、目标提示、开发者提示、受伤死亡提示等。
 */
void FX_Message(const char *text, Color color, float duration)
{
    for (int i = MAX_MESSAGES - 1; i > 0; i--) g_messages[i] = g_messages[i - 1];
    Message *m = &g_messages[0];
    snprintf(m->text, sizeof(m->text), "%s", text);
    m->color = color;
    m->life = m->maxLife = duration;
}

/*
 * FX_Update —— 每帧推进全部特效：
 *   1) FX_UpdateMarks 推进弹孔；
 *   2) 粒子：寿命衰减、重力积分、撞地反弹（y < 0.02 时反弹 25% 并减速）；
 *   3) 曳光寿命、血花（重力 + 空气阻力 + 旋转）、消息计时；
 *   4) 火把余烬：每 0.075 秒从随机火把位置生成一颗上飘的火星（加色）。
 * 调用者：Game_Update() 的 STATE_PLAYING 分支（顿帧 hitStop 时跳过）。
 */
void FX_Update(float dt)
{
    FX_UpdateMarks(dt);
    for (int i = 0; i < MAX_PARTICLES; i++) {
        Particle *p = &g_particles[i];
        if (p->life <= 0.0f) continue;
        p->life -= dt;
        p->vel.y -= p->gravity * dt;
        p->pos.x += p->vel.x * dt;
        p->pos.y += p->vel.y * dt;
        p->pos.z += p->vel.z * dt;
        if (p->pos.y < 0.02f) { p->pos.y = 0.02f; p->vel.y = -p->vel.y * 0.25f; p->vel.x *= 0.5f; p->vel.z *= 0.5f; }
    }
    for (int i = 0; i < MAX_TRACERS; i++) {
        if (g_tracers[i].life > 0.0f) g_tracers[i].life -= dt;
    }
    for (int i = 0; i < MAX_GORE_SPRITES; i++) {
        GoreSprite *g = &g_gore[i];
        if (!g->active) continue;
        g->age += dt;
        if (g->age >= g->life) { g->active = false; continue; }
        g->vel.y -= 5.2f * dt;
        g->vel.x *= expf(-2.8f * dt);
        g->vel.z *= expf(-2.8f * dt);
        g->pos.x += g->vel.x * dt;
        g->pos.y += g->vel.y * dt;
        g->pos.z += g->vel.z * dt;
        g->rot += g->rotVel * dt;
    }
    for (int i = 0; i < MAX_MESSAGES; i++) {
        if (g_messages[i].life > 0.0f) g_messages[i].life -= dt;
    }
    /* ambient torch embers */
    static float emberAcc = 0.0f;
    emberAcc += dt;
    while (emberAcc > 0.075f && g_torchCount > 0) {
        emberAcc -= 0.075f;
        Torch *t = &g_torches[rand() % g_torchCount];
        Particle *p = AllocParticle();
        if (p) {
            p->pos = (Vector3){ t->pos.x + RandF(-0.12f, 0.12f) * t->scale, t->pos.y + (1.22f + RandF(-0.08f, 0.15f)) * t->scale, t->pos.z + RandF(-0.06f, 0.06f) };
            p->vel = (Vector3){ RandF(-0.18f, 0.18f), RandF(0.45f, 1.0f), RandF(-0.12f, 0.12f) };
            p->life = p->maxLife = RandF(0.45f, 0.95f);
            p->size = RandF(0.025f, 0.045f);
            p->gravity = -0.3f;
            p->ember = true;
            p->color = (rand() % 2) ? (Color){ 255, 170, 62, 255 } : (Color){ 255, 116, 40, 255 };
        }
    }
}

/*
 * FX_DrawTracers —— 加色混合绘制曳光：一条亮线从 a 向 b 推进（按寿命折算进度），
 * 头部用暖白核心 + 橙色外缘，尾迹两段渐淡。
 * 调用者：Render_Frame() 的 3D 绘制阶段（世界网格之后 / billboard 之前）。
 */
void FX_DrawTracers(void)
{
    BeginBlendMode(BLEND_ADDITIVE);
    for (int i = 0; i < MAX_TRACERS; i++) {
        Tracer *t = &g_tracers[i];
        if (t->life <= 0.0f) continue;
        float a = 1.0f - Clamp(t->life / t->maxLife, 0.0f, 1.0f);
        float fade = (1.0f - a) * (1.0f - a) * (3.0f - 2.0f * (1.0f - a));
        Vector3 from = Vector3Lerp(t->a, t->b, fmaxf(0.0f, a - 0.07f));
        Vector3 head = Vector3Lerp(t->a, t->b, fminf(1.0f, a + 0.085f));
        Vector3 next = Vector3Lerp(t->a, t->b, fminf(1.0f, a + 0.31f));
        float strength = t->maxLife > 0.058f ? 0.68f : 0.91f;
        Color core = { 255, (unsigned char)(219.0f + 20.0f * fade), 165, (unsigned char)(196.0f * strength * fade) };
        Color edge = { 253, 178, 92, (unsigned char)(86.0f * strength * fade) };
        DrawLine3D(from, head, edge);
        DrawLine3D(head, next, edge);
        DrawLine3D(Vector3Lerp(from, head, .36f), head, core);
    }
    EndBlendMode();
}

/*
 * FX_DrawImpacts —— 用 DrawBillboardPro 把 g_impacts 里的弹孔贴花画到墙面 / 地面。
 * 相机取当前状态相机：标题 / 帮助用 TitleCameraForFx()，其余用 Player_GetCamera()。
 * 贴图 g_texBulletHole 256×256，按 m->size 与 m->rot 摆放，随寿命最后约 0.38s 淡出。
 * 调用者：Render_Frame()。
 */
void FX_DrawImpacts(void)
{
    Camera3D activeCam = (g_game.state == STATE_TITLE || g_game.state == STATE_HELP) ? TitleCameraForFx() : Player_GetCamera();
    for (int i = 0; i < MAX_FX_MARKS; i++) {
        Impact *m = &g_impacts[i];
        if (!m->active) continue;
        float fade = Clamp((m->life - m->age) * 2.6f, 0.0f, 1.0f);
        if (fade <= 0.01f) continue;
        Color c = m->color;
        c.a = (unsigned char)(m->color.a * fade);
        Vector2 size = { m->size, m->size };
        DrawBillboardPro(activeCam, g_texBulletHole, (Rectangle){ 0.0f, 0.0f, 256.0f, 256.0f },
                         m->pos, (Vector3){ 0.0f, 1.0f, 0.0f }, size, (Vector2){ size.x * 0.5f, size.y * 0.5f },
                         m->rot, c);
    }
}

/*
 * FX_DrawParticles —— 把血花与粒子投影到 640×400 的低分辨率画面并用 2D 方式绘制。
 *
 * 绘制策略：
 *   - 先画 g_gore 血花贴图：用 GetWorldToScreenEx 投影到 RENDER_W×RENDER_H 坐标，
 *     按距离换算像素大小（sizeM * 250 / (dist + 0.35)），前 12% 寿命快速淡入；
 *   - 再画 g_particles：
 *       · 摄像机后方 / 太远的剔除；
 *       · 火花（ember）用一条指向速度反方向的短线模拟拖尾（DrawLineEx）；
 *       · 烟雾（!ember 且 gravity < 0）用 Kenney 烟雾贴图绘制柔和团块并随寿命膨胀；
 *       · 其余实体粒子（血滴 / 碎屑）按像素大小画方块，加一圈半透明光晕。
 * 参数：cam 当前渲染相机（render.c 传入 g_renderCam）。
 * 调用者：Render_Frame()（3D 阶段末尾，在低分辨率目标内）。
 */
void FX_DrawParticles(Camera3D cam)
{
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));

    /* Textured gore bursts (camera-facing sprites in the 640x400 scene). */
    for (int i = 0; i < MAX_GORE_SPRITES; i++) {
        GoreSprite *g = &g_gore[i];
        if (!g->active) continue;
        Vector3 rel = Vector3Subtract(g->pos, cam.position);
        if (Vector3DotProduct(rel, fwd) < 0.25f) continue;
        Vector2 sc = GetWorldToScreenEx(g->pos, cam, RENDER_W, RENDER_H);
        float dist = Vector3Distance(cam.position, g->pos);
        float u = Clamp(g->age / g->life, 0.0f, 1.0f);
        float sizeM = g->size + g->grow * u;
        float px = Clamp(sizeM * 250.0f / (dist + 0.35f), 3.0f, 120.0f);
        float alpha = (1.0f - u) * (1.0f - u);
        if (u < 0.12f) alpha = u / 0.12f;
        Color c = g->color;
        c.a = (unsigned char)(c.a * alpha);
        DrawTexturePro(g_texBloodSplat, (Rectangle){ 0.0f, 0.0f, 256.0f, 256.0f },
                       (Rectangle){ sc.x, sc.y, px, px }, (Vector2){ px * 0.5f, px * 0.5f },
                       g->rot * RAD2DEG, c);
    }

    for (int i = 0; i < MAX_PARTICLES; i++) {
        Particle *p = &g_particles[i];
        if (p->life <= 0.0f) continue;
        if (Vector3DotProduct(Vector3Subtract(p->pos, cam.position), fwd) < 0.3f) continue;
        Vector2 s = GetWorldToScreenEx(p->pos, cam, RENDER_W, RENDER_H);
        if (s.x < -8 || s.y < -8 || s.x > RENDER_W + 8 || s.y > RENDER_H + 8) continue;
        float dist = Vector3Distance(cam.position, p->pos);
        float px = Clamp(p->size * 420.0f / (dist + 0.4f), 1.0f, 10.0f);
        bool smoke = !p->ember && p->gravity < 0.0f;   /* rising grey puffs: muzzle/impact smoke, dust */
        if (smoke) px = Clamp(px * (1.4f + (1.0f - p->life / p->maxLife) * 1.8f), 1.5f, 26.0f);
        float a = Clamp(p->life / p->maxLife * 1.8f, 0.0f, 1.0f);
        Color c = p->color;
        c.a = (unsigned char)(c.a * a);
        Vector3 tail = Vector3Subtract(p->pos, Vector3Scale(p->vel, p->ember ? 0.042f : 0.019f));
        Vector2 s0 = GetWorldToScreenEx(tail, cam, RENDER_W, RENDER_H);
        if (p->ember && Vector2Distance(s0, s) > 0.55f && Vector2Distance(s0, s) < 41.0f) {
            DrawLineEx(s0, s, px > 3.8f ? 1.9f : 1.15f, c);
            if (p->life < p->maxLife * .63f) {
                c.a = (unsigned char)(c.a * .55f);
                DrawLineEx(s, Vector2Lerp(s, s0, .56f), 1.0f, c);
            }
        } else if (smoke) {
            /* Soft CC0 smoke puff (Kenney) instead of a hard square. */
            float sz = px * 2.35f;
            DrawTexturePro(g_texSmoke, (Rectangle){ 0.0f, 0.0f, 128.0f, 128.0f },
                           (Rectangle){ s.x - sz * 0.5f, s.y - sz * 0.5f, sz, sz },
                           (Vector2){ 0.0f, 0.0f }, 0.0f, c);
        } else if (px >= 3.0f) {
            if (p->gravity > 0.0f) {
                Color halo = c; halo.a = (unsigned char)(c.a * .46f);
                DrawCircleV(s, px * .96f, halo);
            }
            DrawRectangle((int)(s.x - px * 0.5f), (int)(s.y - px * 0.5f), (int)px, (int)px, c);
        } else {
            DrawRectangle((int)s.x, (int)s.y, (int)px, (int)px, c);
        }
    }
}

/*
 * FX_DrawMessages —— 在屏幕顶部居中依次绘制 g_messages（新消息在最上），
 * 最后 0.45 秒线性淡出。直接以 1280×800 屏幕坐标绘制（HUD 层）。
 * 调用者：Render_Frame() 的 HUD 阶段（Game_DrawOverlay 之前）。
 */
void FX_DrawMessages(void)
{
    int y = 66;
    for (int i = 0; i < MAX_MESSAGES; i++) {
        Message *m = &g_messages[i];
        if (m->life <= 0.0f) continue;
        float a = Clamp(m->life / 0.45f, 0.0f, 1.0f);
        Vector2 size = MeasureTextEx(g_fontHud, m->text, 24, 0.8f);
        float x = (SCREEN_W - size.x) * 0.5f;
        Color bg = { 8, 8, 14, (unsigned char)(150 * a) };
        DrawRectangle((int)x - 18, y - 7, (int)size.x + 36, 38, bg);
        Color c = m->color; c.a = (unsigned char)(255 * a);
        Color sh = { 0, 0, 0, (unsigned char)(200 * a) };
        DrawTextEx(g_fontHud, m->text, (Vector2){ x + 2, y + 2 }, 24, 0.8f, sh);
        DrawTextEx(g_fontHud, m->text, (Vector2){ x, y }, 24, 0.8f, c);
        y += 40;
    }
}

/* =========================================================================
 * 拾取物（Pickups）
 *   g_pickups[] 里每个槽位是一个独立拾取物：地图初始布置由 level.c 调 Pickup_Spawn，
 *   箱子 / 敌人掉落由 Level_OnPropDestroyed / Pickup_DropLoot 调 Pickup_SpawnWorld。
 *   拾取判定：水平距离 < 1.15m（圣印 1.45m）且 Player_CanPickup 为真且 age > 0.2s
 *   → Player_Pickup(kind)，成功则把槽位 active 置 false。
 * ========================================================================= */
/* ------------------------------------------------------------------------- */
/* Pickups                                                                   */
/* ------------------------------------------------------------------------- */
/* Pickups_Reset —— 清空全部拾取物（Game_StartNew / Level_ReloadLayoutAndSpawn 调用） */
void Pickups_Reset(void)
{
    memset(g_pickups, 0, sizeof(g_pickups));
}

/*
 * Pickup_Spawn —— 在指定世界坐标（x, 底部高度 y, z）生成一个关卡固定拾取物。
 * 返回：false = 池已满（MAX_PICKUPS 72）。
 * 调用者：level.c 的 Level_ReloadLayoutAndSpawn()。
 */
bool Pickup_Spawn(PickupKind kind, Vector3 pos)
{
    for (int i = 0; i < MAX_PICKUPS; i++) {
        Pickup *p = &g_pickups[i];
        if (p->active) continue;
        p->active = true;
        p->kind = kind;
        p->pos = pos;
        p->phase = (float)(rand() % 628) * 0.01f;
        p->age = 0.0f;
        return true;
    }
    return false;
}

/*
 * Pickup_SpawnWorld —— 按世界坐标生成掉落拾取物（y 固定贴地 0.04）。
 * 防卡墙：如果落点被墙 / 实心道具挡住（World_BlockedAt），依次尝试 ±0.6m 的
 * 四个方向挪到空地；都失败就原地生成。
 * 调用者：Level_OnPropDestroyed（箱 / 桶 / 长椅掉落）、Pickup_DropLoot（敌人掉落）。
 */
void Pickup_SpawnWorld(PickupKind kind, Vector3 pos)
{
    for (int i = 0; i < MAX_PICKUPS; i++) {
        Pickup *p = &g_pickups[i];
        if (p->active) continue;
        p->active = true;
        p->kind = kind;
        /* snap to the walkable surface under the drop point (keeps plateau height) */
        bool found = false;
        float gy = World_GroundY(pos.x, pos.z, pos.y + 0.75f, &found);
        if (!found) { p->active = false; continue; }
        p->pos = (Vector3){ pos.x, gy + 0.04f, pos.z };
        /* nudge drops off walls / solid props a little */
        if (World_BlockedAt3D(p->pos.x, p->pos.z, 0.30f, gy + 0.08f, gy + 0.85f)) {
            static const float ox[4] = { 0.6f, -0.6f, 0.0f, 0.0f };
            static const float oz[4] = { 0.0f, 0.0f, 0.6f, -0.6f };
            for (int k = 0; k < 4; k++) {
                float nx = pos.x + ox[k], nz = pos.z + oz[k];
                bool f2 = false;
                float gy2 = World_GroundY(nx, nz, gy + 0.35f, &f2);
                if (f2 && !World_BlockedAt3D(nx, nz, 0.25f, gy2 + 0.08f, gy2 + 0.85f)) {
                    p->pos = (Vector3){ nx, gy2 + 0.04f, nz };
                    break;
                }
            }
        }
        p->phase = (float)(rand() % 628) * 0.01f;
        p->age = 0.0f;
        return;
    }
}

/*
 * Pickup_DropLoot —— 敌人死亡掉落表（与道具掉落表 Level_OnPropDestroyed 独立）。
 *   ENEMY_GUARD      36% 概率：子弹 / 绷带 / 霰弹 / 护甲（按 r 分段）；
 *   ENEMY_ELITE      68% 概率：护甲 / 治疗药剂 / SMG 弹药 / 霰弹；
 *   ENEMY_INQUISITOR 必掉 3 件：治疗药剂 + 护甲 + SMG 弹药（错开 ±0.7m 摆放）。
 * 调用者：Enemy_TakeDamage（死亡时）。
 */
void Pickup_DropLoot(Vector3 pos, EnemyType type)
{
    int r = rand() % 100;
    if (type == ENEMY_GUARD) {
        if (r < 36) {
            if (r < 13) Pickup_SpawnWorld(PICKUP_AMMO_BULLETS, pos);
            else if (r < 24) Pickup_SpawnWorld(PICKUP_HEALTH_S, pos);
            else if (r < 30) Pickup_SpawnWorld(PICKUP_AMMO_SHELLS, pos);
            else Pickup_SpawnWorld(PICKUP_ARMOR, pos);
        }
    } else if (type == ENEMY_ELITE) {
        if (r < 68) {
            if (r < 20) Pickup_SpawnWorld(PICKUP_ARMOR, pos);
            else if (r < 40) Pickup_SpawnWorld(PICKUP_HEALTH_L, pos);
            else if (r < 58) Pickup_SpawnWorld(PICKUP_AMMO_SMG, pos);
            else Pickup_SpawnWorld(PICKUP_AMMO_SHELLS, pos);
        }
    } else {
        Pickup_SpawnWorld(PICKUP_HEALTH_L, (Vector3){ pos.x + 0.7f, pos.y, pos.z });
        Pickup_SpawnWorld(PICKUP_ARMOR, (Vector3){ pos.x - 0.7f, pos.y, pos.z });
        Pickup_SpawnWorld(PICKUP_AMMO_SMG, (Vector3){ pos.x, pos.y, pos.z + 0.7f });
    }
}

/*
 * Pickup_UpdateAll —— 每帧拾取检测（仅 STATE_PLAYING 调用）。
 *   1) 递增 age，出生 0.2 秒内不可拾取（防止刚扔出来就被瞬间吸走）；
 *   2) 玩家阵亡时跳过；
 *   3) 只比较水平距离（忽略高度，所以台面上的圣印也能从地面捡到）；
 *   4) Player_CanPickup → Player_Pickup，成功则关闭该槽位。
 */
void Pickup_UpdateAll(float dt)
{
    for (int i = 0; i < MAX_PICKUPS; i++) {
        Pickup *p = &g_pickups[i];
        if (!p->active) continue;
        p->age += dt;
        if (p->age < 0.20f || g_player.dead) continue;
        float dx = p->pos.x - g_player.pos.x, dz = p->pos.z - g_player.pos.z;
        float r = (p->kind == PICKUP_SIGIL) ? 1.45f : 1.15f;
        if (dx * dx + dz * dz > r * r) continue;
        if (fabsf(p->pos.y - g_player.pos.y) > 1.6f) continue;   /* different storey / plateau */
        if (!Player_CanPickup(p->kind)) continue;
        if (Player_Pickup(p->kind)) {
            p->active = false;
        }
    }
}

/*
 * Pickup_DrawAll —— 把拾取物画成带上下浮动（bob）的 billboard。
 *   尺寸：普通 0.58m，护甲 0.64，大治疗 0.68，武器 0.92，圣印 0.86（带脉冲呼吸与更高浮动）。
 *   参数：(cam, camPos) 当前未使用（保留接口），time 为全局时间（驱动动画）。
 *   调用者：Render_Frame()（3D 阶段的 billboard 循环中）。
 */
void Pickup_DrawAll(Camera3D cam, Vector3 camPos, float time)
{
    (void)cam; (void)camPos;
    for (int i = 0; i < MAX_PICKUPS; i++) {
        Pickup *p = &g_pickups[i];
        if (!p->active) continue;
        float w = 0.58f, h = 0.58f;
        float bob = sinf(time * 2.3f + p->phase) * 0.06f;
        Color tint = WHITE;
        switch (p->kind) {
            case PICKUP_HEALTH_L: w = h = 0.68f; tint = (Color){ 255, 240, 228, 255 }; break;
            case PICKUP_ARMOR: w = h = 0.64f; break;
            case PICKUP_WEAPON_SHOTGUN: case PICKUP_WEAPON_SMG: w = h = 0.92f; break;
            case PICKUP_SIGIL: {
                w = h = 0.86f + sinf(time * 3.0f + p->phase) * 0.04f;
                bob = sinf(time * 2.0f + p->phase) * 0.14f;
                float pulse = 0.82f + 0.18f * sinf(time * 4.0f + p->phase);
                tint = (Color){ 255, (unsigned char)(235 * pulse), (unsigned char)(215 * pulse), 255 };
                break;
            }
            default: break;
        }
        Vector3 pos = { p->pos.x, p->pos.y + 0.22f + bob, p->pos.z };
        Render_DrawBillboard(g_texPickup[p->kind], (Vector4){ 0, 0, 1, 1 }, pos, w, h, tint);
    }
}

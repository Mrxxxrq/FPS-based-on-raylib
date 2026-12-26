/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 渲染管线：场景 / 精灵 / 后处理 / HUD（src/render.c）
 * =============================================================================
 *
 *  一帧的完整渲染顺序（Render_Frame）：
 *
 *    1. 选相机：标题 / 帮助 → TitleCamera() 大厅环绕机位；阵亡 → 贴地倒毙机位；
 *       其余 → Player_GetCamera()。并把相机 yaw 写入 g_spriteViewYaw（敌人选朝向列用）。
 *    2. 上传全局着色器 uniform：雾颜色 / 距离 / 浓度（world / prop / sprite 三套）、
 *       sprite 默认 tint / uvRect / alphaCut。
 *    3. 3D 场景画到 640×400 的 g_target（低分辨率 RenderTexture）：
 *         ClearBackground(夜空色) → BeginMode3D
 *         DrawSky（天空筒）→ World_DrawBatches（墙 / 地 / 顶）→ World_DrawProps（道具）
 *         → DrawLevelSprites（旗帜 / 传送门 / 火把与火焰）→ DrawEnemies（远到近排序）
 *         → Pickup_DrawAll → FX_DrawImpacts（弹孔，参与深度）
 *         → FX_DrawTracers（加色，独立批）→ 退出 3D
 *         → FX_DrawParticles（在 640×400 目标内用 2D 投影绘制粒子 / 血花）
 *    4. post.fs 放大到 1280×800：暗角 / 扫描线 / 受伤红闪 / 低血脉冲 / 枪口闪。
 *       统一驱动量：time、damageFlash（hurtFlash ≤ 1，阵亡 0.55）、lowHealth（生命 < 35
 *       时脉动，阵亡 0.85）、muzzle（开火余辉 / 装填末段微光）。
 *       注：命中 / 击杀的 dmg / low 覆盖写在 SetShaderValue 之后（遗留顺序问题，
 *           当前不生效；只有 muzzle 被重新上传，修改后处理反馈时请注意这里）。
 *    5. 第一人称武器（Player_DrawViewModel）：在窗口坐标直接画，位于后处理之上、HUD 之下；
 *       暂停 / 阵亡 / 开发者面板打开 / 收枪到底时不画。
 *    6. HUD（DrawHud，仅 STATE_PLAYING）：底部状态板、左上区域名、右上击杀与计时、
 *       底部目标条、装填进度条、开发者标记、交互提示、浮动消息（FX_DrawMessages）。
 *    7. Render_DrawViewModelLayer：准星 / 命中 / 爆头 / 连击（Player_DrawShotFeedback），
 *       放在 HUD 之后保证读数不被武器遮挡；开发者面板打开时隐藏。
 *    菜单 / 暂停 / 帮助 / 结算 / 开发者面板由 game.c 的 Game_DrawOverlay 在 Render_Frame
 *    之后绘制（最顶层）。
 *
 *  着色器与材质分工：
 *    world.fs   静态世界网格：顶点色（World_LightAt 烘焙）× 贴图，叠加雾 + tint，
 *               天空网格也复用它（DrawSky 把 fogDensity 临时置 0）。
 *    prop.fs    道具：按局部坐标三向投影平铺贴图，再乘 tint（含烘焙光照）与雾。
 *    sprite.fs  billboard：uvRect 子图 + alphaCut 镂空 + tint + 雾；共享 g_quadMesh。
 *    post.fs    屏幕后处理。
 *
 *  追加顺序细节：
 *    DrawBillboardCut 的矩阵 = Scale(w,h,1) · RotateY(面向相机) · Translate(pos)，即
 *    四边形的底边中心落在 pos 上（火把 / 敌人 / 拾取物都以此贴地或贴锚点）。
 *    DrawEnemies 用插入排序按水平距离从远到近绘制，避免近处敌人被远处盖住。
 * =============================================================================
 */
#include "game.h"
#include "rlgl.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

float g_spriteViewYaw = 0.0f;

static Mesh s_skyMesh;
static Material s_skyMat;
static Camera3D s_cam;

/* Game_IsPlaying —— 当前是否处于正常游玩态（STATE_PLAYING），供 UI / 测试判断 */
bool Game_IsPlaying(void)
{
    return g_game.state == STATE_PLAYING;
}

/* ------------------------------------------------------------------------- */
/* Sky cylinder (panorama)                                                   */
/* ------------------------------------------------------------------------- */
/*
 * BuildSkyMesh —— 生成天空筒：36 段、半径 78m、y ∈ [-8, 30] 的开口圆筒，
 * 贴图 g_texSky 水平平铺一圈（u 加 0.23 偏移避开接缝），顶点色全白。
 * 材质在 Render_Init 中绑定 g_worldShader + g_texSky。
 */
static void BuildSkyMesh(void)
{
    const int seg = 36;
    const float R = 78.0f, yBot = -8.0f, yTop = 30.0f;
    memset(&s_skyMesh, 0, sizeof(s_skyMesh));
    s_skyMesh.vertexCount = seg * 6;
    s_skyMesh.triangleCount = seg * 2;
    s_skyMesh.vertices = (float *)MemAlloc(sizeof(float) * 3 * s_skyMesh.vertexCount);
    s_skyMesh.texcoords = (float *)MemAlloc(sizeof(float) * 2 * s_skyMesh.vertexCount);
    s_skyMesh.colors = (unsigned char *)MemAlloc(sizeof(unsigned char) * 4 * s_skyMesh.vertexCount);
    int vi = 0;
    for (int i = 0; i < seg; i++) {
        float a0 = (float)i / (float)seg * TAU;
        float a1 = (float)(i + 1) / (float)seg * TAU;
        float u0 = (float)i / (float)seg + 0.23f;
        float u1 = (float)(i + 1) / (float)seg + 0.23f;
        Vector3 b0 = { sinf(a0) * R, yBot, cosf(a0) * R };
        Vector3 b1 = { sinf(a1) * R, yBot, cosf(a1) * R };
        Vector3 t0 = { b0.x, yTop, b0.z };
        Vector3 t1 = { b1.x, yTop, b1.z };
        Vector3 vtx[6] = { b0, b1, t1, b0, t1, t0 };
        float uv[6][2] = { { u0, 1.0f }, { u1, 1.0f }, { u1, 0.0f }, { u0, 1.0f }, { u1, 0.0f }, { u0, 0.0f } };
        for (int k = 0; k < 6; k++) {
            s_skyMesh.vertices[vi * 3 + 0] = vtx[k].x;
            s_skyMesh.vertices[vi * 3 + 1] = vtx[k].y;
            s_skyMesh.vertices[vi * 3 + 2] = vtx[k].z;
            s_skyMesh.texcoords[vi * 2 + 0] = uv[k][0];
            s_skyMesh.texcoords[vi * 2 + 1] = uv[k][1];
            s_skyMesh.colors[vi * 4 + 0] = 255;
            s_skyMesh.colors[vi * 4 + 1] = 255;
            s_skyMesh.colors[vi * 4 + 2] = 255;
            s_skyMesh.colors[vi * 4 + 3] = 255;
            vi++;
        }
    }
    UploadMesh(&s_skyMesh, false);
}

/*
 * Render_Init —— 渲染模块初始化（main 在 Assets_Load 之后、Game_Init 之前调用）。
 * 建立天空网格与 s_skyMat（world.fs + g_texSky），并把共享 quad 材质重置为白色。
 */
void Render_Init(void)
{
    BuildSkyMesh();
    s_skyMat = LoadMaterialDefault();
    s_skyMat.shader = g_worldShader;
    s_skyMat.maps[MATERIAL_MAP_DIFFUSE].texture = g_texSky;
    s_skyMat.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    g_quadMat.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
}

/*
 * Render_Shutdown —— 释放渲染模块自有资源（只 UnloadMesh(s_skyMesh)；
 * s_skyMat 的贴图归 assets.c，不能用 UnloadMaterial 重复卸载）。
 */
void Render_Shutdown(void)
{
    /* Only release the mesh here: UnloadMaterial() would also unload the
     * diffuse texture (g_texSky), which is owned and freed by assets.c. */
    UnloadMesh(s_skyMesh);
}

/*
 * DrawSky —— 以相机 XZ 为中心绘制天空筒（关闭背面剔除 / 临时关闭雾 / tint = 白）。
 * 调用者：Render_Frame（BeginMode3D 后第一个绘制）。
 */
static void DrawSky(Vector3 camPos)
{
    /* The panorama is drawn with the world shader but must not be fogged. */
    World_SetShaderFogDensity(g_worldShader, 0.0f);
    Matrix m = MatrixTranslate(camPos.x, 0.0f, camPos.z);
    rlDisableBackfaceCulling();
    DrawMesh(s_skyMesh, s_skyMat, m);
    rlEnableBackfaceCulling();
    World_SetShaderFogDensity(g_worldShader, World_Atmosphere()->fogDensity);
}

/* ------------------------------------------------------------------------- */
/* Billboards                                                                */
/* ------------------------------------------------------------------------- */
/*
 * DrawSpriteQuad —— 用共享 g_quadMesh 画一个竖立的贴图四边形（底边中心在 pos）。
 * yawRad 是四边形绕 Y 轴的朝向（弧度）；直接决定它「面朝哪边」，与相机无关。
 */
static void DrawSpriteQuad(Texture2D tex, Vector4 uv, Vector3 pos, float w, float h, Color tint, float cut, float yawRad)
{
    Matrix mat = MatrixMultiply(MatrixMultiply(MatrixScale(w, h, 1.0f), MatrixRotateY(yawRad)),
                                MatrixTranslate(pos.x, pos.y, pos.z));
    float t[4] = { tint.r / 255.0f, tint.g / 255.0f, tint.b / 255.0f, 1.0f };
    float u[4] = { uv.x, uv.y, uv.z, uv.w };
    SetShaderValue(g_spriteShader, g_sprLocTint, t, SHADER_UNIFORM_VEC4);
    SetShaderValue(g_spriteShader, g_sprLocUvRect, u, SHADER_UNIFORM_VEC4);
    SetShaderValue(g_spriteShader, g_sprLocAlphaCut, &cut, SHADER_UNIFORM_FLOAT);
    g_quadMat.maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    DrawMesh(g_quadMesh, g_quadMat, mat);
}

/*
 * DrawBillboardCut —— 核心 billboard 绘制：让单位四边形绕 Y 轴朝向相机，底边中心放在 pos。
 * 参数：tex 贴图；uv 子矩形 (x,y,w,h)（图集选格）；pos 底边中心世界坐标；w/h 世界尺寸；
 *       tint 颜色；cut alphaCut（低于此 alpha 的像素被 sprite.fs discard，用于镂空精灵）。
 * 每次调用都写入 sprite.fs 的 tint / uvRect / alphaCut 并替换共享材质贴图后 DrawMesh。
 */
static void DrawBillboardCut(Texture2D tex, Vector4 uv, Vector3 pos, float w, float h, Color tint, float cut)
{
    Vector3 toCam = { s_cam.position.x - pos.x, 0.0f, s_cam.position.z - pos.z };
    if (fabsf(toCam.x) < 1e-5f && fabsf(toCam.z) < 1e-5f) toCam.z = 1.0f;
    float yaw = atan2f(toCam.x, toCam.z);
    DrawSpriteQuad(tex, uv, pos, w, h, tint, cut, yaw);
}

/* Render_DrawBillboard —— 对外公开的 billboard 接口（alphaCut 固定 0.45），供拾取物 / 敌人等调用 */
void Render_DrawBillboard(Texture2D tex, Vector4 uv, Vector3 pos, float w, float h, Color tint)
{
    DrawBillboardCut(tex, uv, pos, w, h, tint, 0.45f);
}

/* ------------------------------------------------------------------------- */
/* World sprites: torches, flames, banners, portal                           */
/* ------------------------------------------------------------------------- */
/*
 * Render_LandmarkYawRad —— 某个 landmark 本帧的绘制朝向（弧度）。
 *   · portal：固定为关卡数据里的 yawDeg（0 = 面向 +Z），不随相机位置变化——它是嵌在
 *     圣所北墙上的拱门，不是贴脸旋转的精灵；
 *   · banner：旗帜是布片，仍旧面向相机的 billboard（沿用 DrawBillboardCut 的算法）。
 * 绘制（DrawLevelSprites）与 autoshot 的 PORTAL TEST 共用本函数。
 */
float Render_LandmarkYawRad(const LandmarkDef *l, Vector3 camPos)
{
    if (l->kind == LANDMARK_PORTAL) return l->yawDeg * DEG2RAD;
    Vector3 toCam = { camPos.x - l->pos.x, 0.0f, camPos.z - l->pos.z };
    if (fabsf(toCam.x) < 1e-5f && fabsf(toCam.z) < 1e-5f) toCam.z = 1.0f;
    return atan2f(toCam.x, toCam.z);
}

/*
 * DrawLevelSprites —— 绘制关卡内的场景精灵：
 *   1) 旗帜（landmarks[].kind=banner）：始终面向相机的 billboard；
 *   2) 圣所传送门（landmarks[].kind=portal）：朝向固定的墙挂四边形（yawDeg=0 → 面向 +Z，
 *      即玩家上台阶后走来的方向；不再随相机旋转），两层贴图 + 脉动尺寸 + 加色辉光；
 *   3) 全部火把 / 火盆：壁挂托架（g_texTorch，仅非火盆）+ 4 帧火焰图集循环
 *      （frame = (t*11 + seed*3.1) & 3，每帧 0.25 宽），火焰尺寸随双频正弦闪烁，
 *      再加一层偏暗的加色层模拟光晕。
 * 调用者：Render_Frame（3D 阶段，道具之后、敌人之前）。
 */
static void DrawLevelSprites(void)
{
    float t = g_game.time;

    /* Banners and the portal come from the level JSON landmarks[]. */
    for (int i = 0; i < World_LandmarkCount(); i++) {
        const LandmarkDef *l = World_LandmarkAt(i);
        if (l->kind == LANDMARK_BANNER) {
            DrawBillboardCut(g_texBanner, (Vector4){ 0, 0, 1, 1 }, l->pos, l->w, l->h,
                             (Color){ 214, 204, 196, 255 }, 0.4f);
        } else if (l->kind == LANDMARK_PORTAL) {
            float pulse = 0.5f + 0.5f * sinf(t * 2.3f);
            float w = l->w + 0.06f * pulse;
            float h = l->h + 0.08f * pulse;
            /* Fixed facing (level data landmarks[].yawDeg): the portal is a wall-mounted
             * arch, so it must NOT billboard toward the camera like a pickup or enemy. */
            float yaw = Render_LandmarkYawRad(l, s_cam.position);
            Color pt = { 255, (unsigned char)(208 + 40 * pulse), (unsigned char)(236 + 19 * pulse), 255 };
            DrawSpriteQuad(g_texPortal, (Vector4){ 0, 0, 1, 1 }, l->pos, w, h, pt, 0.16f, yaw);
            BeginBlendMode(BLEND_ADDITIVE);
            float glow = 0.30f + 0.25f * pulse;
            Color gt = { (unsigned char)(70 * glow), (unsigned char)(96 * glow), (unsigned char)(150 * glow), 255 };
            DrawSpriteQuad(g_texPortal, (Vector4){ 0, 0, 1, 1 }, l->pos, w * 1.06f, h * 1.05f, gt, 0.16f, yaw);
            EndBlendMode();
        }
    }

    /* Torches, braziers and their animated flames. */
    for (int i = 0; i < g_torchCount; i++) {
        Torch *tc = &g_torches[i];
        float sc = tc->scale;
        if (!tc->brazier) {
            DrawBillboardCut(g_texTorch, (Vector4){ 0, 0, 1, 1 }, tc->pos,
                             0.46f * sc, 0.92f * sc, (Color){ 235, 228, 220, 255 }, 0.4f);
        }
        int frame = ((int)(t * 11.0f + tc->seed * 3.1f)) & 3;
        Vector4 fuv = { frame * 0.25f, 0.0f, 0.25f, 1.0f };
        float flick = 1.0f + 0.06f * sinf(t * 13.0f + tc->seed * 2.3f) + 0.04f * sinf(t * 7.3f + tc->seed);
        float fw, fh, fy;
        float lightY = tc->pos.y + (tc->brazier ? 1.15f : 0.95f) * sc;
        if (tc->brazier) {
            fw = 1.02f * sc * flick;
            fh = 1.48f * sc * flick;
            fy = lightY - fh * 0.55f;
        } else {
            fw = 0.36f * sc * flick;
            fh = 0.54f * sc * flick;
            fy = lightY - fh * 0.50f;
        }
        Vector3 fp = { tc->pos.x, fy, tc->pos.z };
        DrawBillboardCut(g_texFlame, fuv, fp, fw, fh, (Color){ 255, 250, 240, 255 }, 0.22f);
        BeginBlendMode(BLEND_ADDITIVE);
        Color gt = tc->brazier ? (Color){ 46, 25, 9, 255 } : (Color){ 34, 18, 6, 255 };
        DrawBillboardCut(g_texFlame, fuv, fp, fw * 1.12f, fh * 1.06f, gt, 0.22f);
        EndBlendMode();
    }
}

/* ------------------------------------------------------------------------- */
/* Enemies + player weapons (billboard sprites)                              */
/* ------------------------------------------------------------------------- */
/*
 * DrawEnemies —— 按水平距离"远 → 近"插入排序后绘制所有敌人精灵：
 *   - Enemy_GetFrame 取得图集行列（8 列 × 7 行），UV 子矩形 = (col/8, row/7, 1/8, 1/7)；
 *   - 尺寸 2.40m × scale；受击闪白（hurtFlash 期间 G/B 通道降低）；审判官略偏冷色；
 *   - 开火计时 muzzleTimer > 0 且在开火朝向的枪口位置叠一枚加色火光（审判官橙色）。
 * 调用者：Render_Frame（3D 阶段，DrawLevelSprites 之后）。
 */
static void DrawEnemies(void)
{
    int order[MAX_ENEMIES];
    float dist2[MAX_ENEMIES];
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy *e = &g_enemies[i];
        if (!e->active) continue;
        float dx = e->pos.x - s_cam.position.x, dz = e->pos.z - s_cam.position.z;
        order[n] = i;
        dist2[n] = dx * dx + dz * dz;
        n++;
    }
    /* insertion sort: far to near */
    for (int a = 1; a < n; a++) {
        int oi = order[a];
        float od = dist2[a];
        int b = a - 1;
        while (b >= 0 && dist2[b] < od) {
            order[b + 1] = order[b];
            dist2[b + 1] = dist2[b];
            b--;
        }
        order[b + 1] = oi;
        dist2[b + 1] = od;
    }

    for (int k = 0; k < n; k++) {
        Enemy *e = &g_enemies[order[k]];
        int row = 0, col = 0;
        Enemy_GetFrame(e, &row, &col);
        Vector4 uv = { col / 8.0f, row / 7.0f, 1.0f / 8.0f, 1.0f / 7.0f };
        float sc = e->scale;
        float size = 2.40f * sc;
        const EnemyDef *ed = &g_enemyDefs[e->type];
        Color tint;
        {
            float dim = 1.0f;
            if (e->hurtFlash > 0.0f) dim = 1.0f - 0.47f * Clamp(e->hurtFlash / 0.14f, 0.0f, 1.0f);
            tint = (Color){ (unsigned char)(ed->tint[0] * 255.0f), (unsigned char)(ed->tint[1] * 255.0f * dim), (unsigned char)(ed->tint[2] * 255.0f * dim), 255 };
        }
        Vector3 base = { e->pos.x, e->pos.y, e->pos.z };
        DrawBillboardCut(Enemy_GetTexture(e->type), uv, base, size, size, tint, 0.5f);

        if (e->muzzleTimer > 0.0f && e->state != EST_DEAD && e->state != EST_DYING) {
            float f = 0.62f * sc;
            Vector3 fw = { sinf(e->facingYaw), 0.0f, -cosf(e->facingYaw) };
            Vector3 mp = {
                e->pos.x + fw.x * 0.46f * sc,
                e->pos.y + e->height * 0.64f - f * 0.5f,
                e->pos.z + fw.z * 0.46f * sc
            };
            Color fc = { (unsigned char)(ed->muzzleColor[0] * 255.0f), (unsigned char)(ed->muzzleColor[1] * 255.0f), (unsigned char)(ed->muzzleColor[2] * 255.0f), 255 };
            BeginBlendMode(BLEND_ADDITIVE);
            DrawBillboardCut(g_texMuzzle, (Vector4){ 0, 0, 1, 1 }, mp, f, f, fc, 0.18f);
            EndBlendMode();
        }
    }
}

/* ------------------------------------------------------------------------- */
/* HUD helpers                                                               */
/* ------------------------------------------------------------------------- */
/* ------------------------------------------------------------------------- */
/* Pixel UI kit helpers (Dark Dwellers GUI, CC0)                             */
/* ------------------------------------------------------------------------- */
/*
 * UI_DrawNineSlice —— 九宫格拉伸绘制（面板 / 边框）：把源图切成四角（固定 srcMargin*scale）
 * 与四边 / 中心（拉伸），把 dst 区域铺满。调用者：DrawHud 底部状态板、game.c 菜单面板。
 */
void UI_DrawNineSlice(Texture2D tex, Rectangle dst, float srcMargin, float scale, Color tint)
{
    const float w = (float)tex.width, h = (float)tex.height;
    const float m = srcMargin, ms = m * scale;
    const float tw = w - 2.0f * m, th = h - 2.0f * m;
    float dw = dst.width - 2.0f * ms, dh = dst.height - 2.0f * ms;
    if (dw < 0.0f) dw = 0.0f;
    if (dh < 0.0f) dh = 0.0f;
    const Vector2 z = { 0.0f, 0.0f };
    DrawTexturePro(tex, (Rectangle){ 0.0f, 0.0f, m, m }, (Rectangle){ dst.x, dst.y, ms, ms }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ w - m, 0.0f, m, m }, (Rectangle){ dst.x + dst.width - ms, dst.y, ms, ms }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ 0.0f, h - m, m, m }, (Rectangle){ dst.x, dst.y + dst.height - ms, ms, ms }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ w - m, h - m, m, m }, (Rectangle){ dst.x + dst.width - ms, dst.y + dst.height - ms, ms, ms }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ m, 0.0f, tw, m }, (Rectangle){ dst.x + ms, dst.y, dw, ms }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ m, h - m, tw, m }, (Rectangle){ dst.x + ms, dst.y + dst.height - ms, dw, ms }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ 0.0f, m, m, th }, (Rectangle){ dst.x, dst.y + ms, ms, dh }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ w - m, m, m, th }, (Rectangle){ dst.x + dst.width - ms, dst.y + ms, ms, dh }, z, 0.0f, tint);
    DrawTexturePro(tex, (Rectangle){ m, m, tw, th }, (Rectangle){ dst.x + ms, dst.y + ms, dw, dh }, z, 0.0f, tint);
}

/*
 * UI_DrawThreeSlice —— 水平三段拉伸（按钮 / 横幅）：左右端盖保持 capL / capR（源像素 × scale），
 * 中间拉伸填满 dst，高度按 src.height * scale。调用者：game.c 的菜单按钮与标题横幅。
 */
void UI_DrawThreeSlice(Texture2D tex, Rectangle src, float capL, float capR, Rectangle dst, float scale, Color tint)
{
    const float cl = capL * scale, cr = capR * scale;
    const float dh = src.height * scale;
    const Vector2 z = { 0.0f, 0.0f };
    float midDst = dst.width - cl - cr;
    const float midSrc = src.width - capL - capR;
    if (midDst < 0.0f) midDst = 0.0f;
    DrawTexturePro(tex, (Rectangle){ src.x, src.y, capL, src.height }, (Rectangle){ dst.x, dst.y, cl, dh }, z, 0.0f, tint);
    if (midDst > 0.0f && midSrc > 0.0f) {
        DrawTexturePro(tex, (Rectangle){ src.x + capL, src.y, midSrc, src.height }, (Rectangle){ dst.x + cl, dst.y, midDst, dh }, z, 0.0f, tint);
    }
    DrawTexturePro(tex, (Rectangle){ src.x + src.width - capR, src.y, capR, src.height },
                   (Rectangle){ dst.x + dst.width - cr, dst.y, cr, dh }, z, 0.0f, tint);
}

/*
 * DrawTextAligned —— 带投影的文字绘制：align 0 左对齐 / 1 居中 / 2 右对齐；
 * 先画偏移 (2~3px) 的黑色投影再画正文，保证低分辨率像素字在亮背景上也可读。
 */
static void DrawTextAligned(Font font, const char *text, float x, float y, float size, float spacing, Color color, int align)
{
    Vector2 sz = MeasureTextEx(font, text, size, spacing);
    if (align == 1) x -= sz.x * 0.5f;
    else if (align == 2) x -= sz.x;
    Color sh = { 0, 0, 0, (unsigned char)(color.a * 190 / 255) };
    float off = size >= 36.0f ? 3.0f : 2.0f;
    DrawTextEx(font, text, (Vector2){ x + off, y + off }, size, spacing, sh);
    DrawTextEx(font, text, (Vector2){ x, y }, size, spacing, color);
}

/*
 * DrawReloadBar —— 准星下方（460px 处）的装填进度条：仅在 reloading 时显示，
 * 进度按 1 - reloadTimer/reloadTime，下面写Loc_Get("hud.reloading")。
 */
static void DrawReloadBar(void)
{
    Player *p = &g_player;
    if (!p->reloading) return;
    const WeaponDef *d = &g_weaponDefs[p->weapon];
    float t = Clamp(1.0f - p->reloadTimer / d->reloadTime, 0.0f, 1.0f);
    float cx = SCREEN_W * 0.5f;
    int bx = (int)cx - 66, by = 460;
    DrawRectangle(bx - 3, by - 3, 138, 22, (Color){ 17, 19, 67, 240 });
    DrawRectangle(bx - 3, by - 3, 138, 1, (Color){ 107, 105, 155, 255 });
    DrawRectangle(bx - 3, by + 18, 138, 1, (Color){ 51, 35, 112, 255 });
    DrawRectangle(bx, by, 132, 16, (Color){ 51, 35, 112, 255 });
    int fw = (int)(128.0f * t);
    if (fw > 0) {
        DrawRectangle(bx + 2, by + 2, fw, 12, (Color){ 244, 161, 58, 255 });
        DrawRectangle(bx + 2, by + 2, fw, 3, (Color){ 255, 210, 128, 255 });
    }
    DrawTextAligned(g_fontHud, Loc_Get("hud.reloading"), cx, 484.0f, 24.0f, 1.0f, (Color){ 246, 230, 196, 255 }, 1);
}

/*
 * DrawHud —— 游戏中 HUD（仅 STATE_PLAYING 时由 Render_Frame 调用）。
 *
 * 布局（1280×800）：
 *   底部 y=684..800 状态板（9-slice 像素面板 g_texUiPanelA + 顶边橙线）：
 *     左侧：生命图标 + 数值（≤50 变橙、≤25 红色脉动）+ "生命"；
 *           护甲图标 + 数值 + "护甲"；
 *     中部：当前武器图标 + 弹匣数（0 红色 / ≤1/4 橙色）+ "/ 备弹" + 武器中文名；
 *     右侧：三枚圣印槽（已得高亮）+ "圣印 x/3"。
 *   左上：橙色竖条 + 区域名（World_ZoneName）。
 *   右上：击杀 x / 总敌人数、用时 mm:ss。
 *   底部上方 y≈644：目标条（Game_ObjectiveText）居中带深色底。
 *   y=436：交互提示（普通橙色边框，锁定的铁闸提示用红色边框与文字）。
 *   其他：装填进度条、"开发者 · 各开关"标记（顶部居中）、无限弹药时的Loc_Get("hud.unlimited")字样、
 *         屏幕顶部消息（FX_DrawMessages）。
 */
static void DrawHud(void)
{
    Player *p = &g_player;
    const float T = g_game.time;
    const float cx = SCREEN_W * 0.5f;

    /* ---- bottom status plate: 9-slice pixel frame from the UI kit ---- */
    DrawRectangle(0, 690, SCREEN_W, 110, (Color){ 17, 19, 67, 244 });
    UI_DrawNineSlice(g_texUiPanelA, (Rectangle){ 0.0f, 684.0f, (float)SCREEN_W, 116.0f }, 24.0f, 1.0f,
                     (Color){ 176, 170, 216, 255 });
    DrawRectangle(0, 684, SCREEN_W, 2, (Color){ 244, 161, 58, 255 });

    /* health */
    Color hpCol = (Color){ 250, 244, 228, 255 };
    if (p->health <= 50.0f) hpCol = (Color){ 244, 190, 96, 255 };
    if (p->health <= 25.0f) {
        float pulse = 0.5f + 0.5f * sinf(T * 9.0f);
        hpCol = (Color){ (unsigned char)(232 + 23 * pulse), (unsigned char)(44 + 26 * pulse), 46, 255 };
    }
    DrawTexturePro(g_texIcon[ICON_HEALTH], (Rectangle){ 0, 0, 64, 64 }, (Rectangle){ 34, 712, 62, 62 }, (Vector2){ 0, 0 }, 0.0f, WHITE);
    char buf[96], buf2[96];
    snprintf(buf, sizeof(buf), "%d", (int)ceilf(p->health - 0.01f));
    DrawTextAligned(g_fontBig, buf, 106.0f, 712.0f, 48.0f, 1.0f, hpCol, 0);
    DrawTextAligned(g_fontHud, Loc_Get("hud.health"), 108.0f, 770.0f, 24.0f, 1.0f, (Color){ 210, 204, 236, 255 }, 0);

    /* armor */
    Color arCol = p->armor > 0.5f ? (Color){ 170, 214, 255, 255 } : (Color){ 130, 126, 160, 255 };
    DrawTexturePro(g_texIcon[ICON_ARMOR], (Rectangle){ 0, 0, 64, 64 }, (Rectangle){ 228, 712, 62, 62 }, (Vector2){ 0, 0 }, 0.0f, WHITE);
    snprintf(buf, sizeof(buf), "%d", (int)ceilf(p->armor - 0.01f));
    DrawTextAligned(g_fontBig, buf, 300.0f, 712.0f, 48.0f, 1.0f, arCol, 0);
    DrawTextAligned(g_fontHud, Loc_Get("hud.armor"), 302.0f, 770.0f, 24.0f, 1.0f, (Color){ 210, 204, 236, 255 }, 0);

    /* ammo + weapon */
    int w = p->weapon;
    const WeaponDef *wd = &g_weaponDefs[w];
    DrawTexturePro(wd->texUI, (Rectangle){ 0, 0, 112, 56 }, (Rectangle){ 456, 712, 112, 56 }, (Vector2){ 0, 0 }, 0.0f, WHITE);
    Color magCol = (Color){ 255, 240, 208, 255 };
    if (p->mag[w] == 0) magCol = (Color){ 255, 104, 86, 255 };
    else if (p->mag[w] <= wd->magSize / 4) magCol = (Color){ 244, 190, 96, 255 };
    snprintf(buf, sizeof(buf), "%d", p->mag[w]);
    DrawTextAligned(g_fontBig, buf, 600.0f, 712.0f, 48.0f, 1.0f, magCol, 0);
    Vector2 msz = MeasureTextEx(g_fontBig, buf, 48.0f, 1.0f);
    snprintf(buf2, sizeof(buf2), "/ %d", p->reserve[w]);
    DrawTextAligned(g_fontHud, buf2, 600.0f + msz.x + 12.0f, 740.0f, 24.0f, 1.0f, (Color){ 208, 200, 232, 255 }, 0);
    DrawTextAligned(g_fontHud, wd->nameCN, 602.0f, 770.0f, 24.0f, 1.0f, (Color){ 244, 196, 108, 255 }, 0);

    /* sigils (right side of the panel) */
    {
        int need = g_rules.relicRequired > 0 ? g_rules.relicRequired : 1;
        float spacing = need > 1 ? fminf(50.0f, 148.0f / (float)(need - 1)) : 0.0f;
        for (int i = 0; i < g_rules.relicRequired; i++) {
            Color c = (i < p->sigils) ? WHITE : (Color){ 90, 84, 128, 170 };
            DrawTexturePro(g_texIcon[ICON_SIGIL], (Rectangle){ 0, 0, 64, 64 },
                           (Rectangle){ 952.0f + i * spacing, 714.0f, 48.0f, 48.0f }, (Vector2){ 0, 0 }, 0.0f, c);
        }
        char got[16], needbuf[16];
        snprintf(got, sizeof(got), "%d", p->sigils);
        snprintf(needbuf, sizeof(needbuf), "%d", g_rules.relicRequired);
        const char *rt = Loc_Fmt("hud.relic", "short", g_rules.relicShort, "got", got, "need", needbuf, NULL);
        DrawTextAligned(g_fontHud, rt, 1110.0f, 726.0f, 24.0f, 1.0f,
                        p->sigils >= g_rules.relicRequired ? (Color){ 255, 210, 110, 255 } : (Color){ 214, 208, 244, 255 }, 0);
    }

    /* ---- top-left: zone name ---- */
    const char *zone = World_ZoneName(p->pos);
    DrawRectangle(20, 12, 6, 36, (Color){ 244, 161, 58, 255 });
    DrawTextAligned(g_fontHeading, zone, 36.0f, 12.0f, 36.0f, 2.0f, (Color){ 250, 236, 204, 255 }, 0);

    /* ---- top-right: kills + timer ---- */
    {
        char kb[16], tb[16];
        snprintf(kb, sizeof(kb), "%d", g_game.kills);
        snprintf(tb, sizeof(tb), "%d", g_game.totalEnemies);
        snprintf(buf, sizeof(buf), "%s", Loc_Fmt("hud.kills", "kills", kb, "total", tb, NULL));
    }
    DrawTextAligned(g_fontHud, buf, (float)SCREEN_W - 28.0f, 16.0f, 24.0f, 1.0f, (Color){ 248, 238, 214, 255 }, 2);
    Game_FormatTime(g_game.playTime, buf2, sizeof(buf2));
    snprintf(buf, sizeof(buf), "%s", Loc_Fmt("hud.time", "time", buf2, NULL));
    DrawTextAligned(g_fontHud, buf, (float)SCREEN_W - 28.0f, 46.0f, 24.0f, 1.0f, (Color){ 206, 198, 232, 255 }, 2);

    /* ---- objective (bottom centre above the panel) ---- */
    {
        const char *obj = Game_ObjectiveText();
        Vector2 osz = MeasureTextEx(g_fontHud, obj, 24.0f, 1.0f);
        float ox = cx - osz.x * 0.5f;
        float oy = 644.0f;
        DrawRectangle((int)ox - 22, (int)oy - 6, (int)osz.x + 44, 38, (Color){ 17, 19, 67, 214 });
        DrawRectangle((int)ox - 22, (int)oy - 6, 4, 38, (Color){ 244, 161, 58, 255 });
        DrawTextAligned(g_fontHud, obj, cx, oy, 24.0f, 1.0f, (Color){ 244, 228, 190, 255 }, 1);
    }

    /* Reticle, hitmarker, streaks, and weapon lighting are drawn after post FX. */
    DrawReloadBar();
    {
        char devBuf[160]; snprintf(devBuf, sizeof(devBuf), "%s", Loc_Get("dev.tag"));
        if (g_dev.invulnerable) strncat(devBuf, Loc_Get("dev.tag.invulnerable"), sizeof(devBuf) - strlen(devBuf) - 1);
        if (g_dev.infiniteAmmo) strncat(devBuf, Loc_Get("dev.tag.infinite_ammo"), sizeof(devBuf) - strlen(devBuf) - 1);
        if (g_dev.oneShot) strncat(devBuf, Loc_Get("dev.tag.oneshot"), sizeof(devBuf) - strlen(devBuf) - 1);
        if (g_dev.allSigils) strncat(devBuf, Loc_Get("dev.tag.all_sigils"), sizeof(devBuf) - strlen(devBuf) - 1);
        if (g_dev.unlocked) strncat(devBuf, Loc_Get("dev.tag.unlocked"), sizeof(devBuf) - strlen(devBuf) - 1);
        if (g_dev.invulnerable || g_dev.infiniteAmmo || g_dev.oneShot || g_dev.allSigils || g_dev.unlocked) {
            Vector2 dv = MeasureTextEx(g_fontHud, devBuf, 24.0f, 1.0f);
            DrawTextAligned(g_fontHud, devBuf, cx - dv.x * 0.5f, 12.0f, 24.0f, 1.0f, (Color){ 148, 230, 196, 235 }, 0);
        }
    }
    if (g_dev.infiniteAmmo) DrawTextAligned(g_fontHud, Loc_Get("hud.unlimited"), 406.0f, 724.0f, 24.0f, 1.0f, (Color){ 164, 236, 200, 255 }, 0);

    /* ---- interaction prompt ---- */
    const char *prompt = Player_CurrentInteractPrompt();
    if (prompt[0] != 0) {
        bool locked = (p->interactKind == 2);
        Vector2 psz = MeasureTextEx(g_fontHud, prompt, 24.0f, 1.0f);
        float pw = psz.x + 48.0f, ph = 46.0f;
        float px = cx - pw * 0.5f, py = 436.0f;
        DrawRectangle((int)px - 3, (int)py - 3, (int)pw + 6, (int)ph + 6,
                      locked ? (Color){ 200, 80, 110, 235 } : (Color){ 244, 161, 58, 235 });
        DrawRectangle((int)px, (int)py, (int)pw, (int)ph, (Color){ 17, 19, 67, 236 });
        DrawTextAligned(g_fontHud, prompt, cx, py + 11.0f, 24.0f, 1.0f,
                        locked ? (Color){ 255, 176, 150, 255 } : (Color){ 250, 232, 190, 255 }, 1);
    }

    /* ---- floating messages ---- */
    FX_DrawMessages();
}

/* ------------------------------------------------------------------------- */
/* Cameras                                                                   */
/* ------------------------------------------------------------------------- */
/*
 * TitleCamera —— 标题 / 帮助界面的环绕机位：在古堡大厅南侧（(20,22.5) 格附近）
 * 缓慢左右摆动并微微起伏，看向北面的圆厅 / 石阶方向。
 */
static Camera3D TitleCamera(void)
{
    float t = g_game.time;
    Camera3D cam;
    memset(&cam, 0, sizeof(cam));
    cam.position = (Vector3){
        20.0f * CELL + sinf(t * 0.13f) * 1.5f,
        2.55f + sinf(t * 0.31f) * 0.16f,
        22.5f * CELL + cosf(t * 0.11f) * 0.45f
    };
    cam.target = (Vector3){ 20.0f * CELL + sinf(t * 0.09f) * 0.9f, 3.0f, 13.0f * CELL };
    cam.up = (Vector3){ 0.0f, 1.0f, 0.0f };
    cam.fovy = 60.0f;
    cam.projection = CAMERA_PERSPECTIVE;
    return cam;
}

/* TitleCameraForFx —— 给 FX_DrawImpacts 等需要"当前展示相机"的代码取标题机位（game.h 导出） */
Camera3D TitleCameraForFx(void)
{
    return TitleCamera();
}

/* ------------------------------------------------------------------------- */
/* Frame                                                                     */
/* ------------------------------------------------------------------------- */
/*
 * Render_Frame —— 绘制一整帧（main 主循环每帧调用一次，位于 BeginDrawing/EndDrawing 之间）。
 * 具体阶段见文件头"渲染管线"说明。参数：无（读取全局 g_game / g_player 等状态）。
 */
void Render_Frame(void)
{
    Player *p = &g_player;
    GameState st = g_game.state;
    Camera3D cam;

    if (st == STATE_TITLE || st == STATE_HELP) {
        cam = TitleCamera();
    } else if (st == STATE_DEAD) {
        cam = Player_GetCamera();
        cam.position.y = p->pos.y + 0.42f;
        Vector3 d = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        cam.target = (Vector3){ cam.position.x + d.x, cam.position.y + d.y * 0.55f - 0.05f, cam.position.z + d.z };
        cam.fovy = 60.0f;
    } else {
        cam = Player_GetCamera();
    }
    s_cam = cam;
    g_spriteViewYaw = atan2f(cam.target.x - cam.position.x, -(cam.target.z - cam.position.z));

    /* ---- per-frame lighting / fog / camera uniforms for world + props ---- */
    World_SetupShader(g_worldShader, &s_cam, g_game.time);
    World_SetupShader(g_propShader, &s_cam, g_game.time);
    float fogCol[3] = { World_Atmosphere()->fogColor[0], World_Atmosphere()->fogColor[1], World_Atmosphere()->fogColor[2] };
    float fStart = World_Atmosphere()->fogStart, fEnd = World_Atmosphere()->fogEnd, fDens = World_Atmosphere()->fogDensity;
    SetShaderValue(g_spriteShader, g_sprLocFogColor, fogCol, SHADER_UNIFORM_VEC3);
    SetShaderValue(g_spriteShader, g_sprLocFogStart, &fStart, SHADER_UNIFORM_FLOAT);
    SetShaderValue(g_spriteShader, g_sprLocFogEnd, &fEnd, SHADER_UNIFORM_FLOAT);
    SetShaderValue(g_spriteShader, g_sprLocFogDensity, &fDens, SHADER_UNIFORM_FLOAT);
    float one[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    SetShaderValue(g_spriteShader, g_sprLocTint, one, SHADER_UNIFORM_VEC4);
    float uvFull[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    SetShaderValue(g_spriteShader, g_sprLocUvRect, uvFull, SHADER_UNIFORM_VEC4);
    float cutDef = 0.45f;
    SetShaderValue(g_spriteShader, g_sprLocAlphaCut, &cutDef, SHADER_UNIFORM_FLOAT);

    /* ---- 3D scene into the low-res target ---- */
    BeginTextureMode(g_target);
    ClearBackground((Color){ 9, 8, 22, 255 });   /* matches the panorama's upper sky */
    BeginMode3D(s_cam);
    DrawSky(s_cam.position);
    World_DrawBatches();
    World_DrawDoors();
    World_DrawGroundShadows();
    World_DrawProps();
    DrawLevelSprites();
    DrawEnemies();
    Pickup_DrawAll(s_cam, s_cam.position, g_game.time);
    /* Textured bullet-hole decals are depth-tested against the world. */
    FX_DrawImpacts();
    EndMode3D();
    BeginMode3D(s_cam);
    FX_DrawTracers();
    EndMode3D();
    if (st == STATE_PLAYING || st == STATE_PAUSED) FX_DrawParticles(s_cam);
    EndTextureMode();

    /* ---- post-processing to the window ---- */
    float ptime = g_game.time;
    float dmg = Clamp(p->hurtFlash, 0.0f, 1.0f);
    float low = 0.0f;
    if (st == STATE_PLAYING || st == STATE_PAUSED) {
        if (p->health < 35.0f) low = (1.0f - p->health / 35.0f) * (0.62f + 0.16f * sinf(g_game.time * 5.5f));
    }
    if (st == STATE_DEAD) { dmg = 0.55f; low = 0.85f; }
    float muzzle = 0.0f;
    if (st == STATE_PLAYING && p->muzzleTimer > 0.0f) {
        const WeaponDef *wd = &g_weaponDefs[p->weapon];
        float mlen = wd->muzzleTime;
        float mstr = wd->muzzlePower;
        muzzle = Clamp(p->muzzleTimer / mlen, 0.0f, 1.0f) * mstr;
    }
    if (st == STATE_PLAYING && p->reloading && p->reloadTimer < 0.1f) muzzle = 0.20f * (p->reloadTimer / 0.1f);

    SetShaderValue(g_postShader, g_postTime, &ptime, SHADER_UNIFORM_FLOAT);
    SetShaderValue(g_postShader, g_postDamage, &dmg, SHADER_UNIFORM_FLOAT);
    SetShaderValue(g_postShader, g_postLowHealth, &low, SHADER_UNIFORM_FLOAT);
    if (st == STATE_PLAYING) {
        if (p->shot.kill > .005f) dmg = p->shot.kill * .18f;
        if (p->shot.hitStrength > .01f && !p->shot.killed) low = p->shot.hitStrength * .112f;
        if (p->reloading) muzzle = 0.0f;
    }
    SetShaderValue(g_postShader, g_postMuzzle, &muzzle, SHADER_UNIFORM_FLOAT);

    BeginShaderMode(g_postShader);
    DrawTexturePro(g_target.texture,
                   (Rectangle){ 0.0f, 0.0f, (float)RENDER_W, -(float)RENDER_H },
                   (Rectangle){ 0.0f, 0.0f, (float)SCREEN_W, (float)SCREEN_H },
                   (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
    EndShaderMode();

    /* ---- first-person weapon sits above the world but below the HUD ---- */
    if ((st == STATE_PLAYING || st == STATE_PAUSED) && !g_devUI.open && !p->dead && p->equipPhase > 0.015f) {
        Player_DrawViewModel();
    }
    /* ---- HUD overlay (pause draws its own clean overlay in game.c) ---- */
    if (st == STATE_PLAYING) {
        DrawHud();
    }
    Render_DrawViewModelLayer();
}

/* Reticle, hit marker and streak badges sit on the final window, above the
 * HUD panel, so they stay readable regardless of the viewmodel pose. */
/*
 * Render_DrawViewModelLayer —— HUD 之上的最后一层：准星 / 命中标记 / 爆头 / 连击文字。
 * 开发者面板打开时隐藏。调用者：Render_Frame 末尾。
 */
void Render_DrawViewModelLayer(void)
{
    if (!g_devUI.open) {
        Player_DrawShotFeedback();
    }
}

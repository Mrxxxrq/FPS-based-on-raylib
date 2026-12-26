/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 资源加载与播放（src/assets.c）
 * =============================================================================
 *
 *  职责：把 resources/ 下的全部第三方 / 自制素材一次性载入内存，并提供统一的
 *  播放 / 绘制入口。本文件不包含任何游戏规则，只有「加载、过滤方式、缓存句柄」。
 *
 *  加载内容：
 *    - g_texWorld[]       21 张世界贴图（墙 / 地板 / 天花 / 门 / 闸 / 窗 / 箱 / 桶）。
 *                         全部使用 LoadTexSmooth（mipmap + 双线性）并设 REPEAT，
 *                         因为墙地面按 2×2 周期平铺，写实照片材质需要平滑采样。
 *    - g_texEnemy* 等     敌人精灵、武器第一人称帧、拾取物、特效贴图、图标、UI 套件，
 *                         均为手绘 / 像素素材，用 LoadTexPoint 保持锐利。
 *    - 字体                Fusion Pixel 12px（SIL OFL 1.1），字符表来自
 *                         fonts/ui_glyphs.txt（由 src/ 中的全部非 ASCII 字符生成）。
 *    - g_sfx[] / Music    全部音效（SfxId → audio/*.wav）与两首循环音乐流。
 *    - 着色器              world / prop / sprite / post，并缓存全部 uniform 位置。
 *    - g_target           640×400 低分辨率 RenderTexture，后处理放大到 1280×800。
 *
 *  调用关系：
 *    main() → Assets_Load() → Assets_InitMeshes()（建立共享 billboard 网格）
 *    任意模块 → Assets_PlaySfx / Assets_PlaySfxPitch 播放音效
 *    进程退出 → Assets_Unload() 统一释放（含 Render 相关纹理与 rt）
 *
 *  资源缺失策略：LoadTex* / LoadSound 失败时打印 LOG_WARNING 并返回空句柄，
 *  后续使用处（Assets_PlaySfx、绘制）会检查并跳过，不会崩溃。
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ---- 全局资源句柄（extern 声明见 game.h） ---------------------------------- */
Texture2D g_texWorld[TEX_COUNT];
Texture2D g_texNormal[TEX_COUNT];
Texture2D g_texEnemyGuard, g_texEnemyElite, g_texSky;
Texture2D g_texView[3];
Texture2D g_texViewFire[3];
Texture2D g_texViewB[3];
Texture2D g_texPickup[PICKUP_KIND_COUNT];
Texture2D g_texBanner, g_texFlame, g_texTorch, g_texPortal, g_texMuzzle, g_texMuzzleStar, g_texBulletHole, g_texBloodSplat, g_texSmoke, g_texCrosshair;
Texture2D g_texUiPanelA, g_texUiPanelC, g_texUiPanelE, g_texUiBtnA, g_texUiBtnC, g_texUiBtnD, g_texUiBtnE, g_texUiHeaderC, g_texUiHeaderE, g_texUiBar;
Texture2D g_texIcon[ICON_COUNT];
Texture2D g_texWeaponUI[3];

Font g_fontHud, g_fontBig, g_fontTitle, g_fontHeading;
Sound g_sfx[SFX_COUNT];
Music g_musicAmbient, g_musicOrgan;
Shader g_worldShader, g_spriteShader, g_propShader, g_postShader;
RenderTexture2D g_target;
Mesh g_quadMesh;
Material g_quadMat;

/* ---- 着色器 uniform 位置缓存（避免每帧按字符串查找） -----------------------
 * world / prop 的 uniform 句柄（含光源数组）由 world.c 按 shader.id 缓存。 */
int g_sprLocFogColor, g_sprLocFogStart, g_sprLocFogEnd, g_sprLocFogDensity;
int g_sprLocTint, g_sprLocUvRect, g_sprLocAlphaCut;
int g_postTime, g_postDamage, g_postLowHealth, g_postMuzzle;

/*
 * LoadTexPoint —— 载入像素风贴图：点采样（最近邻），不生成 mipmap。
 * 用于敌人 / 拾取物 / 第一人称武器 / UI / 小特效等需要保持像素颗粒的素材。
 * 缺失时打 WARNING 并返回空纹理（id == 0）。
 */
static Texture2D LoadTexPoint(const char *path)
{
    Texture2D t = LoadTexture(path);
    if (t.id == 0) TraceLog(LOG_WARNING, "Missing texture: %s", path);
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
    return t;
}

/*
 * LoadTexSmooth —— 载入写实风贴图：生成 mipmap + 双线性过滤。
 * 用于世界 PBR 翻拍材质（512² 或 512×1024）与高温 / 烟尘等柔和特效贴图。
 * mipmap 让远处墙面在 640×400 低分辨率下不闪烁、不出现摩尔纹。
 */
static Texture2D LoadTexSmooth(const char *path)
{
    Texture2D t = LoadTexture(path);
    if (t.id == 0) TraceLog(LOG_WARNING, "Missing texture: %s", path);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}

/*
 * MakeNormalMap —— 由漫反射贴图的亮度生成切线空间法线贴图（运行时、仅启动时一次）。
 *
 * 现有素材只有 1K 漫反射照片，没有法线通道。这里把亮度当作高度场：先做 3×3 模糊
 * 去掉 JPEG 噪点，再用中心差分求 dH/du、dH/dv，法线 = normalize(-dH/du·s, -dH/dv·s, 1)，
 * 编码到 RGB。砖缝 / 木纹 / 石板凸起因此能在动态点光下产生真实的明暗起伏。
 * 每个材质在 JSON 里用 normalStrength 控制强度（0 = 关闭）。
 * 返回：带 mipmap、双线性、REPEAT 的法线贴图；失败返回 id==0。
 */
static Texture2D MakeNormalMap(const char *path)
{
    Texture2D result = { 0 };
    Image img = LoadImage(path);
    if (!img.data) { TraceLog(LOG_WARNING, "Normal map: cannot load %s", path); return result; }
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    int w = img.width, h = img.height;
    unsigned char *px = (unsigned char *)img.data;
    float *lum = (float *)malloc(sizeof(float) * (size_t)w * (size_t)h);
    float *blur = (float *)malloc(sizeof(float) * (size_t)w * (size_t)h);
    if (!lum || !blur) { free(lum); free(blur); UnloadImage(img); return result; }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int i = (y * w + x) * 4;
            lum[y * w + x] = (0.299f * px[i] + 0.587f * px[i + 1] + 0.114f * px[i + 2]) / 255.0f;
        }
    }
    for (int y = 0; y < h; y++) {
        int yu = (y + h - 1) % h, yd = (y + 1) % h;
        for (int x = 0; x < w; x++) {
            int xl = (x + w - 1) % w, xr = (x + 1) % w;
            blur[y * w + x] = (lum[yu * w + xl] + 2.0f * lum[yu * w + x] + lum[yu * w + xr] +
                              2.0f * lum[y * w + xl] + 4.0f * lum[y * w + x] + 2.0f * lum[y * w + xr] +
                              lum[yd * w + xl] + 2.0f * lum[yd * w + x] + lum[yd * w + xr]) / 16.0f;
        }
    }
    Image out = { 0 };
    out.width = w; out.height = h; out.mipmaps = 1;
    out.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    out.data = MemAlloc((size_t)w * (size_t)h * 4);
    unsigned char *op = (unsigned char *)out.data;
    const float strength = 5.0f;
    for (int y = 0; y < h; y++) {
        int yu = (y + h - 1) % h, yd = (y + 1) % h;
        for (int x = 0; x < w; x++) {
            int xl = (x + w - 1) % w, xr = (x + 1) % w;
            float dx = (blur[y * w + xr] - blur[y * w + xl]) * 0.5f;
            float dy = (blur[yd * w + x] - blur[yu * w + x]) * 0.5f;
            float nx = -dx * strength, ny = -dy * strength, nz = 1.0f;
            float inv = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
            int i = (y * w + x) * 4;
            op[i + 0] = (unsigned char)(Clamp((nx * inv) * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f);
            op[i + 1] = (unsigned char)(Clamp((ny * inv) * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f);
            op[i + 2] = (unsigned char)(Clamp((nz * inv) * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f);
            op[i + 3] = 255;
        }
    }
    result = LoadTextureFromImage(out);
    GenTextureMipmaps(&result);
    SetTextureFilter(result, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(result, TEXTURE_WRAP_REPEAT);
    UnloadImage(out);
    UnloadImage(img);
    free(lum);
    free(blur);
    return result;
}

/*
 * LoadSfxFile —— 载入 audio/ 目录下的单个音效文件。
 * 返回 frameCount == 0 的 Sound 视为加载失败（播放前都会检查）。
 */
static Sound LoadSfxFile(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "audio/%s", name);
    Sound s = LoadSound(path);
    if (s.frameCount == 0) TraceLog(LOG_WARNING, "Missing sound: %s", path);
    return s;
}

/*
 * Utf8Next —— 极简 UTF-8 解码器（只负责把字节流切成码点）。
 * 参数：*pp 指向当前字节指针，*outCp 写入解码出的 Unicode 码点。
 * 返回：消耗的字节数（1–4），遇到 '\0' 或非法序列返回 0。
 * 仅用于 BuildGlyphList 解析 ui_glyphs.txt，不参与任何运行时逻辑。
 */
static int Utf8Next(const unsigned char **pp, int *outCp)
{
    const unsigned char *p = *pp;
    unsigned char c = *p;
    if (c == 0) return 0;
    if (c < 0x80) { *outCp = c; *pp = p + 1; return 1; }
    if ((c & 0xE0) == 0xC0 && p[1]) { *outCp = ((c & 0x1F) << 6) | (p[1] & 0x3F); *pp = p + 2; return 2; }
    if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
        *outCp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        *pp = p + 3; return 3;
    }
    if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
        *outCp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        *pp = p + 4; return 4;
    }
    *pp = p + 1;
    return 0;
}

/*
 * BuildGlyphList —— 构造传给 LoadFontEx 的字符码点表。
 *
 * 字体图集只包含这张表里的字符：先用 ASCII 32..126 打底，再把 resources/fonts/
 * ui_glyphs.txt 中所有非空白字符（由工具扫描 src/*.c、src/*.h 生成）加进来，
 * 最后补几个常用中文标点，防止 glyph 文件过期时连标点都缺。
 *
 * 参数：out 输出码点数组，cap 数组容量；返回实际写入数量。
 * 维护提示：新增中文文案后运行生成脚本刷新 ui_glyphs.txt 即可，无需改代码。
 */
static int BuildGlyphList(int *out, int cap)
{
    static bool seen[65536];        /* 去重表：只支持 BMP 基本平面（中文都在此范围） */
    memset(seen, 0, sizeof(seen));
    int n = 0;
    /* 1) 可打印 ASCII（含英文、数字、半角符号，HUD 与菜单英文部分需要） */
    for (int c = 32; c < 127 && n < cap; c++) { out[n++] = c; seen[c] = true; }

    /* 2) ui_glyphs.txt 中的所有非 ASCII 字符 */
    unsigned char *buf = NULL;
    int size = 0;
    buf = LoadFileData("fonts/ui_glyphs.txt", &size);
    if (buf && size > 0) {
        const unsigned char *p = buf;
        while (*p && n < cap) {
            int cp = 0;
            if (!Utf8Next(&p, &cp)) break;
            if (cp == '\r' || cp == '\n' || cp == ' ' || cp == '\t') continue;
            if (cp > 0 && cp < 65536 && !seen[cp]) { seen[cp] = true; out[n++] = cp; }
        }
        UnloadFileData(buf);
    } else {
        TraceLog(LOG_WARNING, "ui_glyphs.txt not found - Chinese glyphs will be missing");
    }
    /* 3) 保底标点：。，：；！？·—“”「」（×） */
    const int extra[] = { 0x3002, 0xFF0C, 0xFF1A, 0xFF1B, 0xFF01, 0xFF1F, 0x00B7, 0x2014, 0x201C, 0x201D, 0x3001, 0xFF08, 0xFF09, 0x00D7 };
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]) && n < cap; i++) {
        if (!seen[extra[i]]) { seen[extra[i]] = true; out[n++] = extra[i]; }
    }
    return n;
}

/*
 * LoadUiFont —— 用指定码点表载入字体并设为点采样。
 * 参数：path TTF 路径；size 基础字号（12）；cps/count 码点表。
 * 说明：Fusion Pixel 是 12px 点阵字体，绘制时按 12 的整数倍给 fontSize（12/24/36…）
 *       并保持点采样，就能得到清晰的像素字形。
 */
static Font LoadUiFont(const char *path, int size, const int *cps, int count)
{
    Font f = LoadFontEx(path, size, (int *)cps, count);
    if (f.texture.id == 0) TraceLog(LOG_WARNING, "Font failed: %s", path);
    SetTextureFilter(f.texture, TEXTURE_FILTER_POINT);
    return f;
}

/*
 * Assets_InitMeshes —— 建立全局共享的单位 billboard 四边形与材质。
 *
 * 网格位于 XY 平面、正面朝 +Z，宽 1 高 1、原点在底边中心：这样调用方给出
 * 「底端中心世界坐标 + 宽 + 高」就能直接铺一个竖立贴图（敌人、火把、拾取物、
 * 血花、弹孔等都复用它）。UV 左上 v=0 对应贴图顶部。
 * 材质 g_quadMat 绑定 g_spriteShader，实际绘制时按对象临时替换 diffuse 贴图。
 * 调用者：Assets_Load() 末尾。绘制入口：Render_DrawBillboard()（render.c）。
 */
void Assets_InitMeshes(void)
{
    float verts[] = {
        -0.5f, 0.0f, 0.0f,
         0.5f, 0.0f, 0.0f,
         0.5f, 1.0f, 0.0f,
        -0.5f, 1.0f, 0.0f
    };
    float uvs[] = { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f };
    unsigned char cols[] = { 255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255 };
    unsigned short idx[] = { 0, 1, 2, 0, 2, 3 };

    memset(&g_quadMesh, 0, sizeof(g_quadMesh));
    g_quadMesh.vertexCount = 4;
    g_quadMesh.triangleCount = 2;
    g_quadMesh.vertices = (float *)MemAlloc(sizeof(verts));
    memcpy(g_quadMesh.vertices, verts, sizeof(verts));
    g_quadMesh.texcoords = (float *)MemAlloc(sizeof(uvs));
    memcpy(g_quadMesh.texcoords, uvs, sizeof(uvs));
    g_quadMesh.colors = (unsigned char *)MemAlloc(sizeof(cols));
    memcpy(g_quadMesh.colors, cols, sizeof(cols));
    g_quadMesh.indices = (unsigned short *)MemAlloc(sizeof(idx));
    memcpy(g_quadMesh.indices, idx, sizeof(idx));
    UploadMesh(&g_quadMesh, false);

    g_quadMat = LoadMaterialDefault();
    g_quadMat.shader = g_spriteShader;
    g_quadMat.maps[MATERIAL_MAP_DIFFUSE].texture = g_texPickup[0];
    g_quadMat.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
}

/*
 * Assets_Load —— 一次性载入全部运行时资源。
 *
 * 顺序很重要：
 *   1) 世界贴图（需在 Render / World 初始化之前）
 *   2) 精灵、特效、UI、图标
 *   3) 字体（依赖 ui_glyphs.txt）
 *   4) 音效与音乐流
 *   5) 着色器与 uniform 句柄
 *   6) Assets_InitMeshes()（依赖 g_spriteShader）
 *   7) 低分辨率渲染目标 g_target（点采样，保持 640×400 的像素边缘）
 *
 * 调用者：main()（在 SetupPaths() 之后、Render_Init() / Game_Init() 之前）。
 */
void Assets_Load(void)
{
    /* 注意：数组下标必须与 game.h 的 WorldTexId 枚举严格一致 */
    const char *worldPaths[TEX_COUNT] = {
        "textures/wall_stone.png",
        "textures/wall_stone_rough.png",
        "textures/wall_brick.png",
        "textures/wall_dark.png",
        "textures/wall_cursed.png",
        "textures/wall_secret.png",
        "textures/window_gothic.png",
        "textures/door_wood.png",
        "textures/door_gate.png",
        "textures/floor_cobble.png",
        "textures/floor_flag.png",
        "textures/floor_wood.png",
        "textures/floor_wood_dark.png",
        "textures/floor_tile.png",
        "textures/floor_crypt.png",
        "textures/floor_carpet.png",
        "textures/floor_step.png",
        "textures/ceil_wood.png",
        "textures/ceil_stone.png",
        "textures/crate.png",
        "textures/barrel.png"
    };
    /* 世界贴图均为实拍 PBR / 古门照片材质（来源见 textures/SOURCES.md），
     * 统一 mipmap + 双线性 + REPEAT 平铺。 */
    for (int i = 0; i < TEX_COUNT; i++) {
        g_texWorld[i] = LoadTexSmooth(worldPaths[i]);
        SetTextureWrap(g_texWorld[i], TEXTURE_WRAP_REPEAT);
        g_texNormal[i] = MakeNormalMap(worldPaths[i]);
    }

    /* --- 敌人与天空 --- */
    g_texEnemyGuard = LoadTexPoint("sprites/enemy_guard.png");
    g_texEnemyElite = LoadTexPoint("sprites/enemy_elite.png");
    g_texSky = LoadTexPoint("sky/sky_pano.png");

    /* --- 第一人称武器帧（Freedoom 改编，见 weapon/README.md） ---
     * view 为待机；viewFire 为开火帧；viewB 仅冲锋枪有第二开火帧（联动机枪循环）。
     * 手枪 / 霰弹枪没有第二开火帧，占位指向自己的待机帧（不会被采样到）。 */
    g_texView[0] = LoadTexPoint("sprites/view_pistol.png");
    g_texView[1] = LoadTexPoint("sprites/view_shotgun.png");
    g_texView[2] = LoadTexPoint("sprites/view_smg.png");
    g_texViewFire[0] = LoadTexPoint("sprites/view_pistol_fire.png");
    g_texViewFire[1] = LoadTexPoint("sprites/view_shotgun_fire.png");
    g_texViewFire[2] = LoadTexPoint("sprites/view_smg.png");
    g_texViewB[0] = g_texView[0];
    g_texViewB[1] = g_texView[1];
    g_texViewB[2] = LoadTexPoint("sprites/view_smg_b.png");

    /* --- 拾取物图标（下标与 PickupKind 一致；大小治疗共用同一贴图） --- */
    const char *pickupPaths[PICKUP_KIND_COUNT] = {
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
    for (int i = 0; i < PICKUP_KIND_COUNT; i++) g_texPickup[i] = LoadTexPoint(pickupPaths[i]);

    /* --- 场景 / 特效贴图 --- */
    g_texBanner = LoadTexPoint("sprites/banner.png");
    g_texFlame = LoadTexPoint("sprites/flame.png");
    g_texTorch = LoadTexPoint("sprites/torch_sconce.png");
    g_texPortal = LoadTexPoint("sprites/portal.png");
    /* 枪口火光 / 弹孔 / 血花 / 烟雾为柔和素材，使用平滑过滤 */
    g_texMuzzle = LoadTexSmooth("weapon/muzzle_bloom.png");
    g_texMuzzleStar = LoadTexSmooth("sprites/fx_muzzle_star.png");
    g_texBulletHole = LoadTexSmooth("sprites/decal_bullet_hole.png");
    g_texBloodSplat = LoadTexSmooth("sprites/fx_blood_splat.png");
    g_texSmoke = LoadTexSmooth("sprites/fx_smoke.png");
    g_texCrosshair = LoadTexPoint("sprites/crosshair.png");

    /* --- 像素 UI 套件（Dark Dwellers GUI，CC0，来源见 ui/dd/SOURCES.md） --- */
    g_texUiPanelA = LoadTexPoint("ui/dd/panel_a.png");
    g_texUiPanelC = LoadTexPoint("ui/dd/panel_c.png");
    g_texUiPanelE = LoadTexPoint("ui/dd/panel_e.png");
    g_texUiBtnA = LoadTexPoint("ui/dd/btn_a.png");
    g_texUiBtnC = LoadTexPoint("ui/dd/btn_c.png");
    g_texUiBtnD = LoadTexPoint("ui/dd/btn_d.png");
    g_texUiBtnE = LoadTexPoint("ui/dd/btn_e.png");
    g_texUiHeaderC = LoadTexPoint("ui/dd/header_c.png");
    g_texUiHeaderE = LoadTexPoint("ui/dd/header_e.png");
    g_texUiBar = LoadTexPoint("ui/dd/bar_a.png");

    /* --- HUD 图标与武器图标 --- */
    const char *iconPaths[ICON_COUNT] = {
        "sprites/icon_health.png",
        "sprites/icon_armor.png",
        "sprites/icon_ammo.png",
        "sprites/icon_sigil.png",
        "sprites/icon_skull.png"
    };
    for (int i = 0; i < ICON_COUNT; i++) g_texIcon[i] = LoadTexPoint(iconPaths[i]);
    const char *weaponUiPaths[3] = {
        "ui/weapon_pistol.png",
        "ui/weapon_shotgun.png",
        "ui/weapon_smg.png"
    };
    for (int i = 0; i < 3; i++) g_texWeaponUI[i] = LoadTexPoint(weaponUiPaths[i]);

    /* --- 字体：Fusion Pixel 12px（SIL OFL 1.1）---
     * 四个语义字体句柄共享同一图集（拷贝同一个 Font 值），字号在绘制时按
     * 12 的整数倍给出（12 / 24 / 36 / 48 / 60 / 72 / 96…）。 */
    int glyphs[1024];
    int glyphCount = BuildGlyphList(glyphs, 1024);
    Font pixel = LoadUiFont("fonts/fusion-pixel-12px-proportional-zh_hans.ttf", 12, glyphs, glyphCount);
    g_fontHud = pixel;
    g_fontBig = pixel;
    g_fontHeading = pixel;
    g_fontTitle = pixel;

    /* --- 音效：SfxId → audio/*.wav（逐文件来源见 audio/SOURCES.md） --- */
    g_sfx[SFX_PISTOL] = LoadSfxFile("pistol.wav");
    g_sfx[SFX_SHOTGUN] = LoadSfxFile("shotgun.wav");
    g_sfx[SFX_SMG] = LoadSfxFile("smg.wav");
    g_sfx[SFX_ENEMY_SHOT] = LoadSfxFile("enemy_shot.wav");
    g_sfx[SFX_DRY_FIRE] = LoadSfxFile("dry_fire.wav");
    g_sfx[SFX_HITMARKER] = LoadSfxFile("hitmarker.wav");
    g_sfx[SFX_ENEMY_ALERT] = LoadSfxFile("enemy_alert.wav");
    g_sfx[SFX_ENEMY_PAIN] = LoadSfxFile("enemy_pain.wav");
    g_sfx[SFX_ENEMY_DEATH] = LoadSfxFile("enemy_death.wav");
    g_sfx[SFX_INQ_ALERT] = LoadSfxFile("inquisitor_alert.wav");
    g_sfx[SFX_PLAYER_HURT] = LoadSfxFile("player_hurt.wav");
    g_sfx[SFX_STEP_STONE1] = LoadSfxFile("step_stone1.wav");
    g_sfx[SFX_STEP_STONE2] = LoadSfxFile("step_stone2.wav");
    g_sfx[SFX_STEP_STONE3] = LoadSfxFile("step_stone3.wav");
    g_sfx[SFX_STEP_STONE4] = LoadSfxFile("step_stone4.wav");
    g_sfx[SFX_STEP_WOOD1] = LoadSfxFile("step_wood1.wav");
    g_sfx[SFX_STEP_WOOD2] = LoadSfxFile("step_wood2.wav");
    g_sfx[SFX_STEP_WOOD3] = LoadSfxFile("step_wood3.wav");
    g_sfx[SFX_STEP_WOOD4] = LoadSfxFile("step_wood4.wav");
    g_sfx[SFX_STEP_CARPET1] = LoadSfxFile("step_carpet1.wav");
    g_sfx[SFX_STEP_CARPET2] = LoadSfxFile("step_carpet2.wav");
    g_sfx[SFX_STEP_CARPET3] = LoadSfxFile("step_carpet3.wav");
    g_sfx[SFX_STEP_CARPET4] = LoadSfxFile("step_carpet4.wav");
    g_sfx[SFX_RELOAD] = LoadSfxFile("reload.wav");
    g_sfx[SFX_SWITCH] = LoadSfxFile("switch.wav");
    g_sfx[SFX_PICK_HEALTH] = LoadSfxFile("pickup_health.wav");
    g_sfx[SFX_PICK_AMMO] = LoadSfxFile("pickup_ammo.wav");
    g_sfx[SFX_PICK_ARMOR] = LoadSfxFile("pickup_armor.wav");
    g_sfx[SFX_PICK_SIGIL] = LoadSfxFile("pickup_sigil.wav");
    g_sfx[SFX_VICTORY] = LoadSfxFile("victory.wav");
    g_sfx[SFX_DOOR] = LoadSfxFile("door_open.wav");
    g_sfx[SFX_GATE] = LoadSfxFile("gate_open.wav");
    g_sfx[SFX_SECRET] = LoadSfxFile("secret_open.wav");
    g_sfx[SFX_UI_MOVE] = LoadSfxFile("ui_move.wav");
    g_sfx[SFX_UI_SELECT] = LoadSfxFile("ui_select.wav");
    g_sfx[SFX_IMPACT_STONE] = LoadSfxFile("fire_stone.wav");
    g_sfx[SFX_IMPACT_WOOD] = LoadSfxFile("fire_wood.wav");
    g_sfx[SFX_IMPACT_KILL] = LoadSfxFile("fire_kill.wav");
    g_sfx[SFX_SHELL] = LoadSfxFile("shell.wav");
    g_sfx[SFX_CRATE_BREAK] = LoadSfxFile("crate_break.wav");
    g_sfx[SFX_BARREL_BREAK] = LoadSfxFile("barrel_break.wav");

    /* 氛围 / 管风琴音乐流（当前版本标题与游玩未播放，保留供后续使用） */
    g_musicAmbient = LoadMusicStream("audio/ambience_dungeon.ogg");
    g_musicOrgan = LoadMusicStream("audio/music_organ.wav");
    g_musicAmbient.looping = true;
    g_musicOrgan.looping = true;

    /* --- 着色器：路径相对 resources/ ---
     * world.fs  静态世界 / 门：法线贴图 + 动态点光（漫反射 + 高光）+ 自发光 + 雾
     * prop.fs   道具：三向投影 UV + 同一套动态光照 + 法线贴图 + 雾
     * sprite.fs billboard：uvRect 子图采样 + alphaCut 镂空 + 雾
     * post.fs   放大 + 暗角 / 扫描线 / 受伤红闪 / 低血脉冲 / 枪口闪 */
    g_worldShader = LoadShader("shaders/world.vs", "shaders/world.fs");
    g_propShader = LoadShader("shaders/prop.vs", "shaders/prop.fs");
    g_spriteShader = LoadShader("shaders/sprite.vs", "shaders/sprite.fs");
    g_postShader = LoadShader("shaders/post.vs", "shaders/post.fs");

    g_sprLocFogColor = GetShaderLocation(g_spriteShader, "fogColor");
    g_sprLocFogStart = GetShaderLocation(g_spriteShader, "fogStart");
    g_sprLocFogEnd = GetShaderLocation(g_spriteShader, "fogEnd");
    g_sprLocFogDensity = GetShaderLocation(g_spriteShader, "fogDensity");
    g_sprLocTint = GetShaderLocation(g_spriteShader, "tint");
    g_sprLocUvRect = GetShaderLocation(g_spriteShader, "uvRect");
    g_sprLocAlphaCut = GetShaderLocation(g_spriteShader, "alphaCut");

    g_postTime = GetShaderLocation(g_postShader, "time");
    g_postDamage = GetShaderLocation(g_postShader, "damageFlash");
    g_postLowHealth = GetShaderLocation(g_postShader, "lowHealth");
    g_postMuzzle = GetShaderLocation(g_postShader, "muzzle");

    Assets_InitMeshes();

    /* 640×400 低分辨率渲染目标；点采样放大以保留复古颗粒感 */
    g_target = LoadRenderTexture(RENDER_W, RENDER_H);
    SetTextureFilter(g_target.texture, TEXTURE_FILTER_POINT);
    TraceLog(LOG_INFO, "Assets loaded (world tex=%d, glyphs=%d)", TEX_COUNT, glyphCount);
}

/*
 * Assets_Unload —— 逆序释放 Assets_Load 申请的全部资源。
 * 细节：
 *   - 字体四个句柄共用同一图集，只能 UnloadFont(g_fontHud) 一次；
 *   - g_texViewB[0..1] 指向 g_texView 的同一纹理，不能重复卸载，只卸 [2]；
 *   - g_quadMat 不调用 UnloadMaterial（它会再次卸载 diffuse 贴图），只 UnloadMesh。
 * 调用者：main() 退出前。
 */
void Assets_Unload(void)
{
    for (int i = 0; i < TEX_COUNT; i++) {
        UnloadTexture(g_texWorld[i]);
        if (g_texNormal[i].id > 0) UnloadTexture(g_texNormal[i]);
    }
    UnloadTexture(g_texEnemyGuard); UnloadTexture(g_texEnemyElite); UnloadTexture(g_texSky);
    for (int i = 0; i < 3; i++) { UnloadTexture(g_texView[i]); UnloadTexture(g_texViewFire[i]); UnloadTexture(g_texWeaponUI[i]); }
    UnloadTexture(g_texViewB[2]);
    for (int i = 0; i < PICKUP_KIND_COUNT; i++) UnloadTexture(g_texPickup[i]);
    for (int i = 0; i < ICON_COUNT; i++) UnloadTexture(g_texIcon[i]);
    UnloadTexture(g_texBanner); UnloadTexture(g_texFlame); UnloadTexture(g_texTorch);
    UnloadTexture(g_texPortal); UnloadTexture(g_texMuzzle); UnloadTexture(g_texMuzzleStar);
    UnloadTexture(g_texBulletHole); UnloadTexture(g_texBloodSplat); UnloadTexture(g_texSmoke); UnloadTexture(g_texCrosshair);
    UnloadTexture(g_texUiPanelA); UnloadTexture(g_texUiPanelC); UnloadTexture(g_texUiPanelE);
    UnloadTexture(g_texUiBtnA); UnloadTexture(g_texUiBtnC); UnloadTexture(g_texUiBtnD); UnloadTexture(g_texUiBtnE);
    UnloadTexture(g_texUiHeaderC); UnloadTexture(g_texUiHeaderE); UnloadTexture(g_texUiBar);
    Game_ReleaseUiFonts();
    UnloadFont(g_fontHud);   /* 四个 Font 句柄共享同一图集，只卸载一次 */
    for (int i = 0; i < SFX_COUNT; i++) UnloadSound(g_sfx[i]);
    UnloadMusicStream(g_musicAmbient); UnloadMusicStream(g_musicOrgan);
    UnloadShader(g_worldShader); UnloadShader(g_spriteShader); UnloadShader(g_propShader); UnloadShader(g_postShader);
    /* 贴图上面已经逐个释放，这里只释放共享 billboard 网格；
     * 不调用 UnloadMaterial(g_quadMat)，因为它会尝试把 diffuse 贴图再卸一次。 */
    UnloadMesh(g_quadMesh);
    UnloadRenderTexture(g_target);
}

/*
 * Assets_SetCursorVisible —— 切换系统鼠标指针可见性。
 * 游玩时 Game_SetState 会隐藏指针并锁定鼠标视角；菜单 / 面板 / 阵亡时显示。
 */
void Assets_SetCursorVisible(bool visible)
{
    if (visible) EnableCursor(); else DisableCursor();
}

/*
 * Assets_PlaySfx —— 以固定音高播放音效。
 * 参数：id 音效编号；volume 0..1 线性音量（内部 Clamp）。
 * 说明：raylib 同一 Sound 不能同时叠播；所有调用前都把音高重置为 1.0，
 *       避免上一次 PlaySfxPitch 设置的音高残留。
 */
void Assets_PlaySfx(SfxId id, float volume)
{
    if (id < 0 || id >= SFX_COUNT) return;
    if (g_sfx[id].frameCount <= 0) return;
    SetSoundPitch(g_sfx[id], 1.0f);
    SetSoundVolume(g_sfx[id], Clamp(volume, 0.0f, 1.0f));
    PlaySound(g_sfx[id]);
}

/*
 * Assets_PlaySfxPitch —— 带音高偏移播放音效（0.5–2.0 倍）。
 * 用途：脚步 / 破碎 / 受击等的随机音高（避免重复感），以及霰弹枪上膛等固定变调。
 * 注意：会修改该 Sound 的共享 pitch；后续用 Assets_PlaySfx 播放时会重置回 1.0。
 */
void Assets_PlaySfxPitch(SfxId id, float volume, float pitch)
{
    if (id < 0 || id >= SFX_COUNT) return;
    if (g_sfx[id].frameCount <= 0) return;
    SetSoundPitch(g_sfx[id], Clamp(pitch, 0.5f, 2.0f));
    SetSoundVolume(g_sfx[id], Clamp(volume, 0.0f, 1.0f));
    PlaySound(g_sfx[id]);
}

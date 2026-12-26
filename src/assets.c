#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Texture2D g_texWorld[TEX_COUNT];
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

int g_locFogColor, g_locFogStart, g_locFogEnd, g_locFogDensity, g_locTint, g_locUvRect, g_locAlphaCut;
int g_sprLocFogColor, g_sprLocFogStart, g_sprLocFogEnd, g_sprLocFogDensity;
int g_sprLocTint, g_sprLocUvRect, g_sprLocAlphaCut;
int g_postTime, g_postDamage, g_postLowHealth, g_postMuzzle;
int g_propLocFogColor, g_propLocFogStart, g_propLocFogEnd, g_propLocFogDensity, g_propLocTint, g_propLocSize, g_propLocLocal;

static Texture2D LoadTexPoint(const char *path)
{
    Texture2D t = LoadTexture(path);
    if (t.id == 0) TraceLog(LOG_WARNING, "Missing texture: %s", path);
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
    return t;
}

static Texture2D LoadTexSmooth(const char *path)
{
    Texture2D t = LoadTexture(path);
    if (t.id == 0) TraceLog(LOG_WARNING, "Missing texture: %s", path);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}

static Sound LoadSfxFile(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "audio/%s", name);
    Sound s = LoadSound(path);
    if (s.frameCount == 0) TraceLog(LOG_WARNING, "Missing sound: %s", path);
    return s;
}

/* UTF-8 decoder, used to build the glyph list for the pixel fonts. */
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

static int BuildGlyphList(int *out, int cap)
{
    static bool seen[65536];
    memset(seen, 0, sizeof(seen));
    int n = 0;
    for (int c = 32; c < 127 && n < cap; c++) { out[n++] = c; seen[c] = true; }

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
    /* A few always-needed punctuation marks in case the glyph file is stale. */
    const int extra[] = { 0x3002, 0xFF0C, 0xFF1A, 0xFF1B, 0xFF01, 0xFF1F, 0x00B7, 0x2014, 0x201C, 0x201D, 0x3001, 0xFF08, 0xFF09, 0x00D7 };
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]) && n < cap; i++) {
        if (!seen[extra[i]]) { seen[extra[i]] = true; out[n++] = extra[i]; }
    }
    return n;
}

static Font LoadUiFont(const char *path, int size, const int *cps, int count)
{
    Font f = LoadFontEx(path, size, (int *)cps, count);
    if (f.texture.id == 0) TraceLog(LOG_WARNING, "Font failed: %s", path);
    SetTextureFilter(f.texture, TEXTURE_FILTER_POINT);
    return f;
}

void Assets_InitMeshes(void)
{
    /* Unit billboard quad in the XY plane, facing +Z, pivot at the bottom centre. */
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

void Assets_Load(void)
{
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
    /* Every world texture is a photographed / scanned CC0 PBR albedo map
     * (ambientCG, see textures/SOURCES.md), so they are all loaded with
     * mipmaps + bilinear filtering and tile across walls and floors. */
    for (int i = 0; i < TEX_COUNT; i++) {
        g_texWorld[i] = LoadTexSmooth(worldPaths[i]);
        SetTextureWrap(g_texWorld[i], TEXTURE_WRAP_REPEAT);
    }

    g_texEnemyGuard = LoadTexPoint("sprites/enemy_guard.png");
    g_texEnemyElite = LoadTexPoint("sprites/enemy_elite.png");
    g_texSky = LoadTexPoint("sky/sky_pano.png");
    /* First-person weapon frames adapted from Freedoom (see weapon/README.md).
     * Point filtering keeps the hand-painted pixel art crisp at integer scales. */
    g_texView[0] = LoadTexPoint("sprites/view_pistol.png");
    g_texView[1] = LoadTexPoint("sprites/view_shotgun.png");
    g_texView[2] = LoadTexPoint("sprites/view_smg.png");
    g_texViewFire[0] = LoadTexPoint("sprites/view_pistol_fire.png");
    g_texViewFire[1] = LoadTexPoint("sprites/view_shotgun_fire.png");
    g_texViewFire[2] = LoadTexPoint("sprites/view_smg.png");
    g_texViewB[0] = g_texView[0];
    g_texViewB[1] = g_texView[1];
    g_texViewB[2] = LoadTexPoint("sprites/view_smg_b.png");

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

    g_texBanner = LoadTexPoint("sprites/banner.png");
    g_texFlame = LoadTexPoint("sprites/flame.png");
    g_texTorch = LoadTexPoint("sprites/torch_sconce.png");
    g_texPortal = LoadTexPoint("sprites/portal.png");
    g_texMuzzle = LoadTexSmooth("weapon/muzzle_bloom.png");
    g_texMuzzleStar = LoadTexSmooth("sprites/fx_muzzle_star.png");
    g_texBulletHole = LoadTexSmooth("sprites/decal_bullet_hole.png");
    g_texBloodSplat = LoadTexSmooth("sprites/fx_blood_splat.png");
    g_texSmoke = LoadTexSmooth("sprites/fx_smoke.png");
    g_texCrosshair = LoadTexPoint("sprites/crosshair.png");

    /* Pixel UI kit (Dark Dwellers GUI, CC0) */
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

    /* Fonts */
    int glyphs[1024];
    int glyphCount = BuildGlyphList(glyphs, 1024);
    /* Fusion Pixel 12px (SIL OFL 1.1): one 12 px atlas, drawn at integer multiples
     * (12 / 24 / 36 / 48 / 60 / 72 / 96 ...) with point filtering so glyphs stay crisp. */
    Font pixel = LoadUiFont("fonts/fusion-pixel-12px-proportional-zh_hans.ttf", 12, glyphs, glyphCount);
    g_fontHud = pixel;
    g_fontBig = pixel;
    g_fontHeading = pixel;
    g_fontTitle = pixel;

    /* Audio */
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

    g_musicAmbient = LoadMusicStream("audio/ambience_dungeon.ogg");
    g_musicOrgan = LoadMusicStream("audio/music_organ.wav");
    g_musicAmbient.looping = true;
    g_musicOrgan.looping = true;

    /* Shaders */
    g_worldShader = LoadShader("shaders/world.vs", "shaders/world.fs");
    g_propShader = LoadShader("shaders/prop.vs", "shaders/prop.fs");
    g_spriteShader = LoadShader("shaders/sprite.vs", "shaders/sprite.fs");
    g_postShader = LoadShader("shaders/post.vs", "shaders/post.fs");
    g_locFogColor = GetShaderLocation(g_worldShader, "fogColor");
    g_locFogStart = GetShaderLocation(g_worldShader, "fogStart");
    g_locFogEnd = GetShaderLocation(g_worldShader, "fogEnd");
    g_locFogDensity = GetShaderLocation(g_worldShader, "fogDensity");
    g_locTint = GetShaderLocation(g_worldShader, "tint");

    g_propLocFogColor = GetShaderLocation(g_propShader, "fogColor");
    g_propLocFogStart = GetShaderLocation(g_propShader, "fogStart");
    g_propLocFogEnd = GetShaderLocation(g_propShader, "fogEnd");
    g_propLocFogDensity = GetShaderLocation(g_propShader, "fogDensity");
    g_propLocTint = GetShaderLocation(g_propShader, "tint");
    g_propLocSize = GetShaderLocation(g_propShader, "propSize");
    g_propLocLocal = GetShaderLocation(g_propShader, "localMap");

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

    g_target = LoadRenderTexture(RENDER_W, RENDER_H);
    SetTextureFilter(g_target.texture, TEXTURE_FILTER_POINT);
    TraceLog(LOG_INFO, "Assets loaded (world tex=%d, glyphs=%d)", TEX_COUNT, glyphCount);
}

void Assets_Unload(void)
{
    for (int i = 0; i < TEX_COUNT; i++) UnloadTexture(g_texWorld[i]);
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
    UnloadFont(g_fontHud);   /* all four font handles share one atlas */
    for (int i = 0; i < SFX_COUNT; i++) UnloadSound(g_sfx[i]);
    UnloadMusicStream(g_musicAmbient); UnloadMusicStream(g_musicOrgan);
    UnloadShader(g_worldShader); UnloadShader(g_spriteShader); UnloadShader(g_propShader); UnloadShader(g_postShader);
    /* Textures were already released above, so only free the billboard mesh.
     * (UnloadMaterial would try to unload the diffuse texture a second time.) */
    UnloadMesh(g_quadMesh);
    UnloadRenderTexture(g_target);
}

void Assets_SetCursorVisible(bool visible)
{
    if (visible) EnableCursor(); else DisableCursor();
}

void Assets_PlaySfx(SfxId id, float volume)
{
    if (id < 0 || id >= SFX_COUNT) return;
    if (g_sfx[id].frameCount <= 0) return;
    SetSoundPitch(g_sfx[id], 1.0f);
    SetSoundVolume(g_sfx[id], Clamp(volume, 0.0f, 1.0f));
    PlaySound(g_sfx[id]);
}

void Assets_PlaySfxPitch(SfxId id, float volume, float pitch)
{
    if (id < 0 || id >= SFX_COUNT) return;
    if (g_sfx[id].frameCount <= 0) return;
    SetSoundPitch(g_sfx[id], Clamp(pitch, 0.5f, 2.0f));
    SetSoundVolume(g_sfx[id], Clamp(volume, 0.0f, 1.0f));
    PlaySound(g_sfx[id]);
}

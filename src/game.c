#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

GameGlobal g_game;

static GameState s_helpReturn = STATE_TITLE;

/* ------------------------------------------------------------------------- */
/* Shared helpers                                                            */
/* ------------------------------------------------------------------------- */
void Game_FormatTime(float seconds, char *out, size_t outSize)
{
    if (seconds < 0.0f) seconds = 0.0f;
    int total = (int)seconds;
    snprintf(out, outSize, "%02d:%02d", total / 60, total % 60);
}

void Game_SetState(GameState s)
{
    bool leavingDevFocus = g_devUI.open && s != STATE_PAUSED;
    g_game.state = s;
    g_game.stateTime = 0.0f;
    g_game.menuIndex = 0;
    Assets_SetCursorVisible(s != STATE_PLAYING);
    if (leavingDevFocus) { g_devUI.open = false; g_devUI.heldDir = 0; g_devUI.keyCount = 0; }
    if (s == STATE_VICTORY && !g_game.victorySoundPlayed) {
        g_game.victorySoundPlayed = true;
        Assets_PlaySfx(SFX_VICTORY, 0.85f);
    }
}

void Game_StartNew(void)
{
    Impacts_Reset();
    g_game.hitStop = 0.0f;
    if (!g_dev.used) g_game.cheatOrTest = false;
    Level_ReloadLayoutAndSpawn();
    Game_SetState(STATE_PLAYING);
}

const char *Game_ObjectiveText(void)
{
    static char buf[160];
    bool gateOpen = g_doorOpen[19][11] || g_doorOpen[20][11];
    bool frontDoorOpen = g_doorOpen[19][24] || g_doorOpen[20][24];
    if (gateOpen) return "目标：穿过铁闸，踏入黑曜圣所";
    if (!frontDoorOpen) return "目标：推开前庭北面的木门，进入古堡（走到门前按 E）";
    if (g_player.sigils >= 3) return "目标：圣印已集齐——沿大厅北侧石阶而上，开启铁闸";
    if (g_dev.allSigils) return "目标：沿大厅北侧石阶而上，开启铁闸（万能圣印）";
    if (g_dev.unlocked) return "目标：自由探索，用 1 / 2 / 3 切换手枪、霰弹枪、冲锋枪";
    snprintf(buf, sizeof(buf), "目标：搜集黑曜圣印（%d/3）——军械库、礼拜堂、大厅各藏一枚", g_player.sigils);
    return buf;
}

/* ------------------------------------------------------------------------- */
/* Menu widgets (update + draw are separated so both use identical rects)    */
/* ------------------------------------------------------------------------- */
/* Pixel UI palette sampled from resources/ui/dd (Dark Dwellers GUI, CC0). */
static const Color kUiDeep    = { 17, 19, 67, 255 };
static const Color kUiIndigo  = { 51, 35, 112, 255 };
static const Color kUiLight   = { 107, 105, 155, 255 };
static const Color kUiGold    = { 244, 161, 58, 255 };
static const Color kUiPaper   = { 250, 236, 204, 255 };
static const Color kUiMuted   = { 196, 190, 228, 255 };
static const Color kUiGreen   = { 150, 226, 190, 255 };

static Color ColA(Color c, float alpha)
{
    c.a = (unsigned char)(Clamp(alpha, 0.0f, 1.0f) * 255.0f);
    return c;
}

static Rectangle MenuRect(int i, const char *const *items, int topY)
{
    Vector2 ts = MeasureTextEx(g_fontBig, items[i], 24.0f, 2.0f);
    float w = ts.x + 128.0f;
    if (w < 384.0f) w = 384.0f;
    float h = 48.0f;
    return (Rectangle){ (SCREEN_W - w) * 0.5f, (float)(topY + i * 60), w, h };
}

static int MenuInput(const char *const *items, int count, int topY)
{
    if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) {
        g_game.menuIndex = (g_game.menuIndex + count - 1) % count;
        Assets_PlaySfx(SFX_UI_MOVE, 0.5f);
    }
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) {
        g_game.menuIndex = (g_game.menuIndex + 1) % count;
        Assets_PlaySfx(SFX_UI_MOVE, 0.5f);
    }
    static Vector2 lastMouse = { -1000.0f, -1000.0f };
    Vector2 m = GetMousePosition();
    bool moved = (fabsf(m.x - lastMouse.x) + fabsf(m.y - lastMouse.y)) > 0.5f;
    lastMouse = m;
    int clicked = -1;
    for (int i = 0; i < count; i++) {
        Rectangle r = MenuRect(i, items, topY);
        if (CheckCollisionPointRec(m, r)) {
            if (moved && g_game.menuIndex != i) {
                g_game.menuIndex = i;
                Assets_PlaySfx(SFX_UI_MOVE, 0.5f);
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) clicked = i;
        }
    }
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE)) return g_game.menuIndex;
    return clicked;
}

static void DrawMenuList(const char *const *items, int count, int topY, float alpha)
{
    for (int i = 0; i < count; i++) {
        Rectangle r = MenuRect(i, items, topY);
        bool sel = (g_game.menuIndex == i);
        unsigned char a = (unsigned char)(alpha * 255.0f);
        /* 4-state sheet, cell 96x24: rest / hover / pressed / disabled */
        Texture2D sheet = sel ? g_texUiBtnA : g_texUiBtnC;
        int cell = sel ? 1 : 0;
        Rectangle src = { (float)(cell * 96), 0.0f, 96.0f, 24.0f };
        DrawRectangle((int)r.x + 6, (int)r.y + 8, (int)r.width, (int)r.height, (Color){ 8, 6, 24, (unsigned char)(a * 0.55f) });
        UI_DrawThreeSlice(sheet, src, 10.0f, 10.0f, r, 2.0f, (Color){ 255, 255, 255, a });
        Vector2 ts = MeasureTextEx(g_fontBig, items[i], 24.0f, 2.0f);
        float tx = r.x + (r.width - ts.x) * 0.5f;
        float ty = r.y + (r.height - ts.y) * 0.5f;
        if (sel) {
            DrawTextEx(g_fontBig, items[i], (Vector2){ tx + 2.0f, ty + 2.0f }, 24.0f, 2.0f, (Color){ 120, 40, 12, (unsigned char)(a * 0.85f) });
            DrawTextEx(g_fontBig, items[i], (Vector2){ tx, ty }, 24.0f, 2.0f, (Color){ 26, 14, 30, a });
        } else {
            DrawTextEx(g_fontBig, items[i], (Vector2){ tx + 1.0f, ty + 2.0f }, 24.0f, 2.0f, (Color){ 10, 8, 32, (unsigned char)(a * 0.9f) });
            DrawTextEx(g_fontBig, items[i], (Vector2){ tx, ty }, 24.0f, 2.0f, ColA(kUiPaper, alpha));
        }
    }
}

static void DrawCentered(Font f, const char *text, float cx, float y, float size, float spacing, Color c)
{
    Vector2 sz = MeasureTextEx(f, text, size, spacing);
    Color sh = { 0, 0, 0, (unsigned char)(c.a * 190 / 255) };
    float off = size >= 60.0f ? 4.0f : (size >= 36.0f ? 3.0f : 2.0f);
    DrawTextEx(f, text, (Vector2){ cx - sz.x * 0.5f + off, y + off }, size, spacing, sh);
    DrawTextEx(f, text, (Vector2){ cx - sz.x * 0.5f, y }, size, spacing, c);
}

static void DrawKeyHint(const char *text, float y, float alpha)
{
    DrawCentered(g_fontHud, text, SCREEN_W * 0.5f, y, 24.0f, 1.0f, ColA(kUiMuted, alpha));
}

/* Stretched title ribbon with fixed end caps (24 source px each side). */
static void DrawRibbon(Texture2D tex, float cx, float y, float w, float scale, float alpha, Color tint)
{
    Rectangle dst = { cx - w * 0.5f, y, w, tex.height * scale };
    Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
    UI_DrawThreeSlice(tex, src, 24.0f, 24.0f, dst, scale, ColA(tint, alpha));
}

typedef struct StatRow {
    const char *label;
    char value[64];
} StatRow;

static void DrawStatsPanel(float x, float y, float w, const StatRow *rows, int n)
{
    float h = 26.0f + n * 42.0f + 26.0f;
    UI_DrawNineSlice(g_texUiPanelE, (Rectangle){ x, y, w, h }, 32.0f, 2.0f, (Color){ 170, 164, 208, 255 });
    for (int i = 0; i < n; i++) {
        float ry = y + 26.0f + (float)i * 42.0f;
        Vector2 vs = MeasureTextEx(g_fontHud, rows[i].value, 24.0f, 1.0f);
        DrawTextEx(g_fontHud, rows[i].label, (Vector2){ x + 62.0f, ry }, 24.0f, 1.0f, ColA(kUiMuted, 1.0f));
        DrawTextEx(g_fontHud, rows[i].value, (Vector2){ x + w - 60.0f - vs.x + 2.0f, ry + 2.0f }, 24.0f, 1.0f, (Color){ 10, 8, 32, 200 });
        DrawTextEx(g_fontHud, rows[i].value, (Vector2){ x + w - 62.0f - vs.x, ry }, 24.0f, 1.0f, ColA(kUiPaper, 1.0f));
        if (i < n - 1) DrawRectangle((int)x + 56, (int)ry + 34, (int)w - 112, 1, (Color){ 17, 19, 67, 190 });
    }
}

static void FillStats(StatRow *rows, int *n, bool includeTime)
{
    char buf[64];
    int k = 0;
    if (includeTime) {
        rows[k].label = "通关用时";
        Game_FormatTime(g_game.playTime, rows[k].value, sizeof(rows[k].value));
        k++;
    } else {
        rows[k].label = "存活时间";
        Game_FormatTime(g_game.playTime, rows[k].value, sizeof(rows[k].value));
        k++;
    }
    rows[k].label = "击杀敌人";
    snprintf(rows[k].value, sizeof(rows[k].value), "%d / %d", g_game.kills, g_game.totalEnemies);
    k++;
    if (g_game.cheatOrTest) rows[k - 1].label = "击杀敌人 · 开发者模式";
    if (g_game.state == STATE_VICTORY) {
        rows[k].label = "射击命中率";
        int acc = g_game.shotsFired > 0 ? (g_game.shotsHit * 100) / g_game.shotsFired : 0;
        snprintf(rows[k].value, sizeof(rows[k].value), "%d%%（%d / %d）", acc, g_game.shotsHit, g_game.shotsFired);
        k++;
        rows[k].label = "承受伤害";
        snprintf(rows[k].value, sizeof(rows[k].value), "%d", (int)(g_game.damageTaken + 0.5f));
        k++;
    } else {
        rows[k].label = "射击命中率";
        int acc = g_game.shotsFired > 0 ? (g_game.shotsHit * 100) / g_game.shotsFired : 0;
        snprintf(rows[k].value, sizeof(rows[k].value), "%d%%", acc);
        k++;
    }
    rows[k].label = g_game.state == STATE_VICTORY ? "最终得分" : "当前得分";
    snprintf(buf, sizeof(buf), "%d", g_game.score);
    snprintf(rows[k].value, sizeof(rows[k].value), "%s", buf);
    k++;
    *n = k;
}

/* ------------------------------------------------------------------------- */
/* State overlays                                                            */
/* ------------------------------------------------------------------------- */
static const char *const s_titleItems[] = { "开始游戏", "操作说明", "退出游戏" };
static const char *const s_pauseItems[] = { "继续游戏", "重新开始", "操作说明", "返回标题", "退出游戏" };
static const char *const s_deadItems[]  = { "重新开始", "返回标题", "退出游戏" };
static const char *const s_victoryItems[] = { "再来一局", "返回标题", "退出游戏" };
static const char *const s_helpItems[]  = { "返回" };

static void DrawDevOverlay(void)
{
    if (g_devUI.open) {
        const int count = DEV_CLOSE + 1;
        float x = 736.0f, y = 62.0f, w = 516.0f, h = 582.0f;
        UI_DrawNineSlice(g_texUiPanelA, (Rectangle){ x, y, w, h }, 24.0f, 2.0f, (Color){ 214, 208, 240, 255 });
        DrawRectangle((int)x + 54, (int)y + 28, 5, 34, ColA(kUiGold, 1.0f));
        DrawTextEx(g_fontHud, "开发者模式", (Vector2){ x + 68, y + 24 }, 36.0f, 1.0f, ColA(kUiPaper, 1.0f));
        DrawTextEx(g_fontHud, "OBSIDIAN / LOCAL SESSION", (Vector2){ x + 70, y + 68 }, 24.0f, 1.0f, ColA(kUiMuted, 0.9f));
        DrawRectangle((int)x + 56, (int)y + 102, (int)w - 112, 1, ColA(kUiDeep, 0.9f));
        for (int i = 0; i < count; i++) {
            bool sel = (i == g_devUI.selected);
            float ry = y + 116.0f + i * 42.0f;
            if (sel) {
                DrawRectangle((int)x + 48, (int)ry, (int)w - 96, 36, ColA(kUiLight, 0.42f));
                DrawRectangle((int)x + 48, (int)ry, 4, 36, ColA(kUiGold, 1.0f));
            }
            Color col = sel ? ColA(kUiPaper, 1.0f) : ColA(kUiMuted, 0.92f);
            DrawTextEx(g_fontHud, Dev_Options(i), (Vector2){ x + 66, ry + 4 }, 24.0f, 1.0f, (Color){ 10, 8, 32, sel ? (unsigned char)150 : (unsigned char)0 });
            DrawTextEx(g_fontHud, Dev_Options(i), (Vector2){ x + 64, ry + 4 }, 24.0f, 1.0f, col);
            const char *label = Dev_ToggleLabel(i);
            if (label) {
                bool on = Dev_IsToggleOn(i);
                Vector2 ls = MeasureTextEx(g_fontHud, label, 24.0f, 1.0f);
                Color lc = on ? ColA(kUiGreen, 1.0f) : (Color){ 160, 154, 190, 255 };
                DrawTextEx(g_fontHud, label, (Vector2){ x + w - 64.0f - ls.x, ry + 4 }, 24.0f, 1.0f, lc);
                DrawRectangle((int)(x + w - 72.0f - ls.x), (int)ry + 14, 6, 6, lc);
            } else if (i == DEV_REFILL_HEALTH || i == DEV_RESTOCK) {
                const char *go = "执行";
                Vector2 ls = MeasureTextEx(g_fontHud, go, 24.0f, 1.0f);
                DrawTextEx(g_fontHud, go, (Vector2){ x + w - 64.0f - ls.x, ry + 4 }, 24.0f, 1.0f, ColA(kUiGold, 1.0f));
            }
        }
        float footY = y + 116.0f + count * 42.0f + 6.0f;
        DrawRectangle((int)x + 56, (int)footY, (int)w - 112, 1, ColA(kUiDeep, 0.9f));
        DrawTextEx(g_fontHud, Dev_PanelHint(), (Vector2){ x + 58, footY + 12 }, 24.0f, 1.0f, ColA(kUiPaper, 0.95f));
        DrawTextEx(g_fontHud, "仅本次运行生效", (Vector2){ x + 58, footY + 44 }, 24.0f, 1.0f, ColA(kUiMuted, 0.85f));
        DrawTextEx(g_fontHud, "使用后本局不计正常战绩", (Vector2){ x + 58, footY + 74 }, 24.0f, 1.0f, ColA(kUiMuted, 0.85f));
    }
    if (g_devUI.notice > 0.0f && g_devUI.noticeText[0]) {
        float a = Clamp(g_devUI.notice / 0.42f, 0.0f, 1.0f);
        DrawRectangle(0, 648, SCREEN_W, 42, ColA(kUiDeep, a * 0.92f));
        DrawRectangle(0, 648, SCREEN_W, 2, ColA(kUiGold, a * 0.9f));
        DrawCentered(g_fontHud, g_devUI.noticeText, SCREEN_W * 0.5f, 655.0f, 24.0f, 1.0f, ColA(kUiGreen, a));
    }
}

static void DrawTitleOverlay(void)
{
    float t = g_game.time;
    float cx = SCREEN_W * 0.5f;
    DrawRectangleGradientV(0, 0, SCREEN_W, SCREEN_H, (Color){ 5, 6, 14, 70 }, (Color){ 6, 6, 20, 196 });

    float pulse = 0.5f + 0.5f * sinf(t * 1.3f);
    DrawCentered(g_fontTitle, "黑曜堡", cx, 56.0f, 96.0f, 20.0f, (Color){ 10, 8, 30, 240 });
    DrawCentered(g_fontTitle, "黑曜堡", cx, 50.0f, 96.0f, 20.0f, (Color){ 244, (unsigned char)(190 + 22 * pulse), (unsigned char)(96 + 26 * pulse), 255 });

    DrawRibbon(g_texUiHeaderC, cx, 192.0f, 660.0f, 2.0f, 1.0f, WHITE);
    DrawCentered(g_fontHeading, "OBSIDIAN  KEEP", cx, 204.0f, 36.0f, 8.0f, ColA(kUiPaper, 1.0f));
    DrawCentered(g_fontHud, "第一人称复古射击  ·  夜探黑曜圣所", cx, 272.0f, 24.0f, 2.0f, ColA(kUiMuted, 1.0f));

    DrawMenuList(s_titleItems, 3, 356, 1.0f);

    DrawKeyHint("W / S 或 方向键 选择      Enter 确认      也可用鼠标点击", 730.0f, 1.0f);
    DrawCentered(g_fontHud, "v1.1  ·  raylib 6.2  ·  素材 CC0 / OFL / BSD-3", cx, 768.0f, 24.0f, 1.0f, (Color){ 150, 146, 190, 255 });
}

static void DrawHelpOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, ColA(kUiDeep, 0.78f));
    float px = cx - 436.0f, py = 62.0f, pw = 872.0f, ph = 664.0f;
    UI_DrawNineSlice(g_texUiPanelE, (Rectangle){ px, py, pw, ph }, 32.0f, 2.0f, (Color){ 170, 164, 208, 255 });

    DrawCentered(g_fontTitle, "操作说明", cx, py + 24.0f, 60.0f, 10.0f, ColA(kUiPaper, 1.0f));
    DrawRectangle((int)px + 74, (int)py + 108, (int)pw - 148, 2, ColA(kUiGold, 0.85f));

    static const char *labels[9] = { "移动", "视角", "开火", "装填", "切换武器", "下蹲 / 跳跃", "冲刺", "互动", "暂停" };
    static const char *keys[9] = {
        "W  A  S  D",
        "鼠标 / 方向键",
        "鼠标左键",
        "R",
        "1 手枪   ·   2 霰弹枪   ·   3 冲锋枪",
        "Ctrl 或 C   /   空格",
        "Shift",
        "E（开门 · 开铁闸）",
        "Esc"
    };
    for (int i = 0; i < 9; i++) {
        float ry = py + 124.0f + (float)i * 44.0f;
        if (i & 1) DrawRectangle((int)px + 60, (int)ry - 6, (int)pw - 120, 38, ColA(kUiIndigo, 0.55f));
        DrawTextEx(g_fontHud, labels[i], (Vector2){ px + 88.0f, ry }, 24.0f, 1.0f, ColA(kUiMuted, 1.0f));
        Vector2 ks = MeasureTextEx(g_fontHud, keys[i], 24.0f, 1.0f);
        DrawTextEx(g_fontHud, keys[i], (Vector2){ px + pw - 88.0f - ks.x, ry }, 24.0f, 1.0f, ColA(kUiPaper, 1.0f));
    }
    DrawKeyHint("滚轮也可切枪；M3 武器 · M1 霰弹枪 · M2 冲锋枪。", 620.0f, 0.95f);
    DrawMenuList(s_helpItems, 1, 664, 1.0f);
    DrawKeyHint("提示：木门靠近后按 E 推开；铁闸需要三枚黑曜圣印；木箱与油桶可以打碎，里面常有补给。", 748.0f, 0.95f);
}

static void DrawPauseOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, ColA(kUiDeep, 0.74f));
    DrawCentered(g_fontTitle, "暂停", cx, 62.0f, 84.0f, 14.0f, ColA(kUiPaper, 1.0f));
    char buf[96];
    Game_FormatTime(g_game.playTime, buf, sizeof(buf));
    char line[160];
    snprintf(line, sizeof(line), "用时 %s   ·   击杀 %d / %d   ·   圣印 %d / 3", buf, g_game.kills, g_game.totalEnemies, g_player.sigils);
    DrawCentered(g_fontHud, line, cx, 178.0f, 24.0f, 1.0f, ColA(kUiMuted, 1.0f));
    DrawRectangle((int)cx - 220, 220, 440, 2, ColA(kUiGold, 0.75f));
    DrawMenuList(s_pauseItems, 5, 238, 1.0f);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, "本局使用开发者模式（未开启时不计入正常战绩）", cx, 596.0f, 24.0f, 1.0f, ColA(kUiGreen, 0.95f));
    DrawKeyHint("W / S 或 方向键 选择      Enter 确认      Esc 继续游戏", 668.0f, 1.0f);
}

static void DrawDeadOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    float a = Clamp((g_game.stateTime - 0.45f) / 0.55f, 0.0f, 1.0f);
    if (a <= 0.0f) return;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, ColA((Color){ 30, 6, 16, 255 }, a * 0.78f));
    DrawCentered(g_fontTitle, "你已阵亡", cx, 54.0f, 84.0f, 14.0f, ColA((Color){ 232, 84, 72, 255 }, a));
    DrawCentered(g_fontHud, "黑曜堡的阴影吞噬了又一位闯入者。", cx, 176.0f, 24.0f, 1.0f, ColA(kUiMuted, a));

    StatRow rows[6];
    int n = 0;
    FillStats(rows, &n, false);
    DrawStatsPanel(cx - 310.0f, 222.0f, 620.0f, rows, n);
    if (a >= 0.999f) DrawMenuList(s_deadItems, 3, 458, 1.0f);
    DrawKeyHint("W / S 或 方向键 选择      Enter 确认", 700.0f, a);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, "本局使用开发者模式，非正常通关", cx, 748.0f, 24.0f, 1.0f, ColA(kUiGreen, a));
}

static void DrawVictoryOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    float a = Clamp((g_game.stateTime - 0.9f) / 0.7f, 0.0f, 1.0f);
    if (a <= 0.0f) return;
    DrawRectangleGradientV(0, 0, SCREEN_W, SCREEN_H, ColA(kUiDeep, a * 0.88f), ColA((Color){ 26, 12, 36, 255 }, a * 0.92f));
    float pulse = 0.5f + 0.5f * sinf(g_game.time * 2.0f);
    DrawCentered(g_fontTitle, "圣所已净化", cx, 38.0f, 72.0f, 14.0f, ColA((Color){ 250, (unsigned char)(200 + 30 * pulse), 118, 255 }, a));
    DrawRibbon(g_texUiHeaderE, cx, 128.0f, 704.0f, 2.0f, a, WHITE);
    DrawCentered(g_fontHud, "黑曜圣所的光芒穿透了永夜，黑曜堡重归寂静。", cx, 146.0f, 24.0f, 1.0f, ColA(kUiPaper, a));

    StatRow rows[6];
    int n = 0;
    FillStats(rows, &n, true);
    DrawStatsPanel(cx - 320.0f, 208.0f, 640.0f, rows, n);
    if (a >= 0.999f) DrawMenuList(s_victoryItems, 3, 470, 1.0f);
    DrawKeyHint("W / S 或 方向键 选择      Enter 确认", 704.0f, a);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, "本局使用开发者模式，非正常通关", cx, 748.0f, 24.0f, 1.0f, ColA(kUiGreen, a));
}

void Game_DrawOverlay(void)
{
    if (g_devUI.open) {
        /* The developer panel replaces whatever screen was underneath it with
         * a quiet dim plate, so its labels never collide with menu entries. */
        DrawRectangle(0, 0, SCREEN_W, SCREEN_H, (Color){ 4, 5, 10, 190 });
        DrawDevOverlay();
        return;
    }
    switch (g_game.state) {
        case STATE_TITLE: DrawTitleOverlay(); break;
        case STATE_HELP: DrawHelpOverlay(); break;
        case STATE_PAUSED: DrawPauseOverlay(); break;
        case STATE_DEAD: DrawDeadOverlay(); break;
        case STATE_VICTORY: DrawVictoryOverlay(); break;
        default: break;
    }
    DrawDevOverlay();
}

/* ------------------------------------------------------------------------- */
/* Per-frame update (state machine, menus and input)                         */
/* ------------------------------------------------------------------------- */
void Game_Init(void)
{
    Dev_ResetSession();
    srand((unsigned int)time(NULL));
    PlayMusicStream(g_musicAmbient);
    PlayMusicStream(g_musicOrgan);
    SetMusicVolume(g_musicAmbient, 0.38f);
    SetMusicVolume(g_musicOrgan, 0.24f);
    /* Build the keep once so the title screen has a living backdrop. */
    Level_ReloadLayoutAndSpawn();
    Game_SetState(STATE_TITLE);
}

void Game_Update(float dt)
{
    g_game.time += dt;
    g_game.stateTime += dt;
    Dev_UpdateInput((int)g_game.state, dt);

    UpdateMusicStream(g_musicAmbient);
    UpdateMusicStream(g_musicOrgan);
    float musicScale = (g_game.state == STATE_PAUSED) ? 0.45f : 1.0f;
    SetMusicVolume(g_musicAmbient, 0.38f * musicScale);
    SetMusicVolume(g_musicOrgan, 0.24f * musicScale);

    if (g_devUI.open) {
        /* Simulation is frozen while the panel owns input; return to play via Esc. */
        if (g_game.state == STATE_PLAYING) Assets_SetCursorVisible(true);
        return;
    }
    switch (g_game.state) {
        case STATE_TITLE: {
            int choice = MenuInput(s_titleItems, 3, 368);
            if (choice >= 0) {
                Assets_PlaySfx(SFX_UI_SELECT, 0.7f);
                if (choice == 0) Game_StartNew();
                else if (choice == 1) { s_helpReturn = STATE_TITLE; Game_SetState(STATE_HELP); }
                else g_game.quitRequested = true;
            }
            break;
        }
        case STATE_HELP: {
            int choice = MenuInput(s_helpItems, 1, 678);
            if (choice == 0 || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE)) {
                Assets_PlaySfx(SFX_UI_SELECT, 0.6f);
                Game_SetState(s_helpReturn);
            }
            break;
        }
        case STATE_PLAYING: {
        if (IsKeyPressed(KEY_ESCAPE)) {
                Game_SetState(STATE_PAUSED);
                Assets_PlaySfx(SFX_UI_SELECT, 0.55f);
                break;
            }
            g_game.playTime += dt;
            float simDt = dt;
            if (g_game.hitStop > 0.0f) {
                g_game.hitStop -= dt;
                simDt = dt * 0.06f;
            }
            Player_Update(simDt);
            World_PruneProps(simDt);
            Enemy_UpdateAll(simDt);
            FX_Update(simDt);
            Pickup_UpdateAll(simDt);
            if (g_player.dead) Game_SetState(STATE_DEAD);
            break;
        }
        case STATE_PAUSED: {
            if (IsKeyPressed(KEY_ESCAPE)) {
                Game_SetState(STATE_PLAYING);
                break;
            }
            int choice = MenuInput(s_pauseItems, 5, 268);
            if (choice >= 0) {
                Assets_PlaySfx(SFX_UI_SELECT, 0.7f);
                if (choice == 0) Game_SetState(STATE_PLAYING);
                else if (choice == 1) Game_StartNew();
                else if (choice == 2) { s_helpReturn = STATE_PAUSED; Game_SetState(STATE_HELP); }
                else if (choice == 3) Game_SetState(STATE_TITLE);
                else g_game.quitRequested = true;
            }
            break;
        }
        case STATE_DEAD: {
            if (g_game.stateTime > 0.45f) {
                int choice = MenuInput(s_deadItems, 3, 470);
                if (choice >= 0) {
                    Assets_PlaySfx(SFX_UI_SELECT, 0.7f);
                    if (choice == 0) Game_StartNew();
                    else if (choice == 1) Game_SetState(STATE_TITLE);
                    else g_game.quitRequested = true;
                }
            }
            break;
        }
        case STATE_VICTORY: {
            if (g_game.stateTime > 0.9f) {
                int choice = MenuInput(s_victoryItems, 3, 498);
                if (choice >= 0) {
                    Assets_PlaySfx(SFX_UI_SELECT, 0.7f);
                    if (choice == 0) Game_StartNew();
                    else if (choice == 1) Game_SetState(STATE_TITLE);
                    else g_game.quitRequested = true;
                }
            }
            break;
        }
        default: break;
    }
}

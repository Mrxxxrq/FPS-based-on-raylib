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
    bool gateOpen = g_doorOpen[19][6] || g_doorOpen[20][6];
    bool frontDoorOpen = g_doorOpen[19][25] || g_doorOpen[20][25];
    if (gateOpen) return "目标：穿过铁闸，抵达黑曜圣所";
    if (!frontDoorOpen) return "目标：推开前庭北面的木门，进入古堡（走到门前按 E）";
    if (g_player.sigils >= 3) return "目标：圣印已集齐——前往地下墓穴最北端，开启铁闸";
    if (g_dev.allSigils) return "目标：直抵地下墓穴北侧，开启铁闸（万能圣印）";
    if (g_dev.unlocked) return "目标：自由探索，用 1 / 2 / 3 切换手枪、霰弹枪、冲锋枪";
    snprintf(buf, sizeof(buf), "目标：搜集黑曜圣印（%d/3）——军械库、礼拜堂、地下墓穴各藏一枚", g_player.sigils);
    return buf;
}

/* ------------------------------------------------------------------------- */
/* Menu widgets (update + draw are separated so both use identical rects)    */
/* ------------------------------------------------------------------------- */
static Rectangle MenuRect(int i, const char *const *items, int topY)
{
    Vector2 ts = MeasureTextEx(g_fontBig, items[i], 44.0f, 2.0f);
    float w = ts.x + 96.0f;
    if (w < 340.0f) w = 340.0f;
    float h = 58.0f;
    return (Rectangle){ (SCREEN_W - w) * 0.5f, (float)(topY + i * 74), w, h };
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
        Color border = sel ? (Color){ 236, 196, 120, a } : (Color){ 86, 80, 96, (unsigned char)(a * 0.85f) };
        Color bg = sel ? (Color){ 122, 36, 30, (unsigned char)(a * 0.92f) } : (Color){ 14, 14, 23, (unsigned char)(a * 0.78f) };
        DrawRectangleRounded((Rectangle){ r.x - 3, r.y - 3, r.width + 6, r.height + 6 }, 0.22f, 6, border);
        DrawRectangleRounded(r, 0.2f, 6, bg);
        if (sel) DrawRectangle((int)r.x + 18, (int)(r.y + r.height * 0.5f - 5), 10, 10, border);
        Vector2 ts = MeasureTextEx(g_fontBig, items[i], 44.0f, 2.0f);
        float tx = r.x + (r.width - ts.x) * 0.5f;
        float ty = r.y + (r.height - ts.y) * 0.5f;
        DrawTextEx(g_fontBig, items[i], (Vector2){ tx + 2.0f, ty + 2.0f }, 44.0f, 2.0f, (Color){ 0, 0, 0, (unsigned char)(a * 0.75f) });
        Color tc = sel ? (Color){ 255, 240, 204, a } : (Color){ 206, 198, 186, a };
        DrawTextEx(g_fontBig, items[i], (Vector2){ tx, ty }, 44.0f, 2.0f, tc);
    }
}

static void DrawCentered(Font f, const char *text, float cx, float y, float size, float spacing, Color c)
{
    Vector2 sz = MeasureTextEx(f, text, size, spacing);
    Color sh = { 0, 0, 0, (unsigned char)(c.a * 190 / 255) };
    DrawTextEx(f, text, (Vector2){ cx - sz.x * 0.5f + 3.0f, y + 3.0f }, size, spacing, sh);
    DrawTextEx(f, text, (Vector2){ cx - sz.x * 0.5f, y }, size, spacing, c);
}

static void DrawKeyHint(const char *text, float y, float alpha)
{
    unsigned char a = (unsigned char)(alpha * 255.0f);
    DrawCentered(g_fontHud, text, SCREEN_W * 0.5f, y, 22.0f, 1.0f, (Color){ 150, 144, 156, a });
}

typedef struct StatRow {
    const char *label;
    char value[64];
} StatRow;

static void DrawStatsPanel(float x, float y, float w, const StatRow *rows, int n)
{
    float h = 26.0f + n * 40.0f + 10.0f;
    DrawRectangleRounded((Rectangle){ x - 2, y - 2, w + 4, h + 4 }, 0.07f, 6, (Color){ 126, 104, 70, 150 });
    DrawRectangleRounded((Rectangle){ x, y, w, h }, 0.06f, 6, (Color){ 10, 11, 18, 220 });
    for (int i = 0; i < n; i++) {
        float ry = y + 15.0f + (float)i * 40.0f;
        Vector2 ls = MeasureTextEx(g_fontHud, rows[i].label, 26.0f, 1.0f);
        Vector2 vs = MeasureTextEx(g_fontHud, rows[i].value, 26.0f, 1.0f);
        DrawTextEx(g_fontHud, rows[i].label, (Vector2){ x + 34.0f, ry + 2.0f }, 26.0f, 1.0f, (Color){ 0, 0, 0, 170 });
        DrawTextEx(g_fontHud, rows[i].label, (Vector2){ x + 32.0f, ry }, 26.0f, 1.0f, (Color){ 176, 168, 154, 255 });
        DrawTextEx(g_fontHud, rows[i].value, (Vector2){ x + w - 32.0f - vs.x + 2.0f, ry + 2.0f }, 26.0f, 1.0f, (Color){ 0, 0, 0, 170 });
        DrawTextEx(g_fontHud, rows[i].value, (Vector2){ x + w - 34.0f - vs.x, ry }, 26.0f, 1.0f, (Color){ 244, 222, 168, 255 });
        if (i < n - 1) DrawRectangle((int)x + 26, (int)ry + 35, (int)w - 52, 1, (Color){ 66, 60, 54, 150 });
        (void)ls;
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
        float x = 826.0f, y = 84.0f, w = 434.0f, h = 202.0f + count * 43.0f;
        DrawRectangleRounded((Rectangle){ x - 3, y - 3, w + 6, h + 6 }, 0.045f, 6, (Color){ 145, 122, 91, 215 });
        DrawRectangleRounded((Rectangle){ x, y, w, h }, 0.04f, 6, (Color){ 11, 15, 22, 246 });
        DrawRectangle((int)x + 24, (int)y + 24, 4, 34, (Color){ 210, 176, 110, 255 });
        Font smallUi = Game_GetUiFont(1, 24);
        DrawTextEx(smallUi, "开发者模式", (Vector2){ x + 43, y + 20 }, 29, 1, (Color){ 244, 216, 160, 255 });
        DrawTextEx(g_fontHud, "OBSIDIAN / LOCAL SESSION", (Vector2){ x + 44, y + 60 }, 16, 2, (Color){ 138, 153, 166, 255 });
        DrawRectangle((int)x + 26, (int)y + 90, (int)w - 52, 1, (Color){ 64, 70, 83, 255 });
        for (int i = 0; i < count; i++) {
            bool sel = (i == g_devUI.selected);
            float ry = y + 104.0f + i * 43.0f;
            if (sel) {
                DrawRectangleRounded((Rectangle){ x + 17, ry - 2, w - 34, 39 }, 0.22f, 4, (Color){ 38, 48, 55, 255 });
                DrawRectangle((int)x + 17, (int)ry + 6, 3, 23, (Color){ 241, 194, 112, 255 });
            }
            Color col = sel ? (Color){ 252, 235, 200, 255 } : (Color){ 180, 188, 191, 255 };
            DrawTextEx(smallUi, Dev_Options(i), (Vector2){ x + 36, ry + 5 }, 21, 1, col);
            const char *label = Dev_ToggleLabel(i);
            if (label) {
                bool on = Dev_IsToggleOn(i);
                Vector2 ls = MeasureTextEx(g_fontHud, label, 21, 1);
                DrawTextEx(g_fontHud, label, (Vector2){ x + w - 24 - ls.x, ry + 6 }, 21, 1,
                           on ? (Color){ 145, 222, 190, 255 } : (Color){ 145, 149, 160, 255 });
                DrawCircle((int)(x + w - 42 - ls.x), (int)(ry + 17), 3, on ? (Color){ 140, 218, 184, 255 } : (Color){ 90, 96, 111, 255 });
            } else if (i == DEV_REFILL_HEALTH || i == DEV_RESTOCK) {
                const char *go = "执行";
                Vector2 ls = MeasureTextEx(g_fontHud, go, 21, 1);
                DrawTextEx(g_fontHud, go, (Vector2){ x + w - 24 - ls.x, ry + 6 }, 21, 1, (Color){ 206, 190, 152, 255 });
            }
        }
        float footY = y + 104.0f + count * 43.0f + 8.0f;
        DrawRectangle((int)x + 26, (int)footY, (int)w - 52, 1, (Color){ 64, 70, 83, 255 });
        DrawTextEx(g_fontHud, Dev_PanelHint(), (Vector2){ x + 30, footY + 11 }, 19, 1, (Color){ 211, 191, 156, 255 });
        DrawTextEx(g_fontHud, "仅本次运行生效 · 使用后本局不计正常战绩", (Vector2){ x + 30, footY + 40 }, 18, 1, (Color){ 138, 154, 168, 255 });
    }
    if (g_devUI.notice > 0.0f && g_devUI.noticeText[0]) {
        float a = Clamp(g_devUI.notice / 0.42f, 0.0f, 1.0f);
        unsigned char al = (unsigned char)(a * 255.0f);
        DrawRectangle(0, 648, SCREEN_W, 44, (Color){ 10, 16, 22, (unsigned char)(a * 228) });
        DrawRectangle(0, 648, SCREEN_W, 2, (Color){ 148, 177, 171, (unsigned char)(a * 170) });
        DrawCentered(g_fontHud, g_devUI.noticeText, SCREEN_W * 0.5f, 655.0f, 26, 1, (Color){ 194, 226, 205, al });
    }
}

static void DrawTitleOverlay(void)
{
    float t = g_game.time;
    float cx = SCREEN_W * 0.5f;
    DrawRectangleGradientV(0, 0, SCREEN_W, SCREEN_H, (Color){ 5, 6, 12, 60 }, (Color){ 5, 6, 12, 186 });

    Color gold = { 240, 204, 132, 255 };
    float pulse = 0.5f + 0.5f * sinf(t * 1.3f);
    /* soft dark plate behind the title */
    DrawRectangle(0, 56, SCREEN_W, 232, (Color){ 5, 6, 12, 78 });
    DrawRectangle(0, 56, SCREEN_W, 2, (Color){ 150, 120, 74, 120 });
    DrawRectangle(0, 286, SCREEN_W, 2, (Color){ 150, 120, 74, 120 });

    DrawCentered(g_fontTitle, "黑曜堡", cx, 70.0f, 96.0f, 14.0f, (Color){ 18, 8, 6, 230 });
    DrawCentered(g_fontTitle, "黑曜堡", cx, 66.0f, 96.0f, 14.0f, (Color){ 240, (unsigned char)(196 + 18 * pulse), (unsigned char)(120 + 20 * pulse), 255 });

    /* decorative lines + subtitle */
    float lineY = 222.0f;
    DrawRectangle((int)(cx - 388), (int)lineY, 150, 2, (Color){ 190, 154, 92, 220 });
    DrawRectangle((int)(cx + 238), (int)lineY, 150, 2, (Color){ 190, 154, 92, 220 });
    DrawRectangle((int)(cx - 396), (int)lineY - 3, 8, 8, gold);
    DrawRectangle((int)(cx + 388), (int)lineY - 3, 8, 8, gold);
    DrawCentered(g_fontHeading, "OBSIDIAN  KEEP", cx, 200.0f, 34.0f, 8.0f, (Color){ 218, 190, 128, 255 });
    DrawCentered(g_fontHud, "第一人称复古射击  ·  夜探黑曜圣所", cx, 250.0f, 24.0f, 2.0f, (Color){ 190, 186, 200, 255 });

    DrawMenuList(s_titleItems, 3, 368, 1.0f);

    DrawKeyHint("W / S 或 方向键 选择      Enter 确认      也可用鼠标点击", 738.0f, 1.0f);
    DrawCentered(g_fontHud, "v1.0  ·  raylib 6.2  ·  素材 CC0 / OFL / BSD-3", cx, 770.0f, 20.0f, 1.0f, (Color){ 122, 118, 132, 255 });
}

static void DrawHelpOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, (Color){ 4, 5, 10, 185 });
    float px = cx - 430.0f, py = 86.0f, pw = 860.0f, ph = 630.0f;
    DrawRectangleRounded((Rectangle){ px - 4, py - 4, pw + 8, ph + 8 }, 0.04f, 6, (Color){ 120, 98, 66, 180 });
    DrawRectangleRounded((Rectangle){ px - 1, py - 1, pw + 2, ph + 2 }, 0.04f, 6, (Color){ 34, 30, 38, 255 });
    DrawRectangleRounded((Rectangle){ px, py, pw, ph }, 0.04f, 6, (Color){ 11, 12, 20, 244 });

    DrawCentered(g_fontTitle, "操作说明", cx, py + 18.0f, 60.0f, 8.0f, (Color){ 240, 204, 132, 255 });
    DrawRectangle((int)px + 60, (int)py + 100, (int)pw - 120, 2, (Color){ 110, 92, 66, 180 });

    static const char *labels[9] = { "移动", "视角", "开火", "装填", "切换武器", "下蹲 / 跳跃", "冲刺", "互动", "暂停" };
    static const char *keys[9] = {
        "W  A  S  D",
        "鼠标 / 方向键",
        "鼠标左键",
        "R",
        "1 手枪   ·   2 霰弹枪   ·   3 冲锋枪",
        "Ctrl 或 C   /   空格",
        "Shift",
        "E（开门 · 开铁闸 · 推密墙）",
        "Esc"
    };
    for (int i = 0; i < 9; i++) {
        float ry = py + 118.0f + (float)i * 44.0f;
        if (i & 1) DrawRectangle((int)px + 40, (int)ry - 5, (int)pw - 80, 40, (Color){ 20, 21, 32, 190 });
        DrawTextEx(g_fontHud, labels[i], (Vector2){ px + 74.0f, ry }, 26.0f, 1.0f, (Color){ 196, 186, 168, 255 });
        Vector2 ks = MeasureTextEx(g_fontHud, keys[i], 26.0f, 1.0f);
        DrawTextEx(g_fontHud, keys[i], (Vector2){ px + pw - 74.0f - ks.x, ry }, 26.0f, 1.0f, (Color){ 246, 226, 178, 255 });
    }
    DrawMenuList(s_helpItems, 1, 678, 1.0f);
    DrawKeyHint("滚轮也可切枪；M3 武器 · M1 霰弹枪 · M2 冲锋枪。", 634.0f, 0.96f);
    DrawKeyHint("提示：木门靠近后按 E 推开；铁闸需要三枚黑曜圣印；留意松动的墙砖。", 754.0f, 0.92f);
}

static void DrawPauseOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, (Color){ 4, 5, 10, 168 });
    DrawCentered(g_fontTitle, "暂停", cx, 86.0f, 84.0f, 10.0f, (Color){ 240, 204, 132, 255 });
    char buf[96];
    Game_FormatTime(g_game.playTime, buf, sizeof(buf));
    char line[160];
    snprintf(line, sizeof(line), "用时 %s   ·   击杀 %d / %d   ·   圣印 %d / 3", buf, g_game.kills, g_game.totalEnemies, g_player.sigils);
    DrawCentered(g_fontHud, line, cx, 204.0f, 26.0f, 1.0f, (Color){ 206, 194, 172, 255 });
    DrawRectangle((int)cx - 220, 242, 440, 2, (Color){ 110, 92, 66, 170 });
    DrawMenuList(s_pauseItems, 5, 268, 1.0f);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, "本局使用开发者模式（未开启时不计入正常战绩）", cx, 640.0f, 21, 1, (Color){ 153, 209, 188, 255 });
    DrawKeyHint("W / S 或 方向键 选择      Enter 确认      Esc 继续游戏", 668.0f, 1.0f);
}

static void DrawDeadOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    float a = Clamp((g_game.stateTime - 0.45f) / 0.55f, 0.0f, 1.0f);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, "本局使用开发者模式，非正常通关", cx, 768.0f, 18.0f, 1.0f, (Color){ 153, 209, 188, (unsigned char)(255.0f * a) });
    if (a <= 0.0f) return;
    unsigned char aa = (unsigned char)(a * 255.0f);
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, (Color){ 26, 4, 6, (unsigned char)(a * 178.0f) });
    DrawCentered(g_fontTitle, "你已阵亡", cx, 84.0f, 84.0f, 12.0f, (Color){ 222, 74, 58, aa });
    DrawCentered(g_fontHud, "黑曜堡的阴影吞噬了又一位闯入者。", cx, 206.0f, 26.0f, 1.5f, (Color){ 214, 192, 182, aa });

    StatRow rows[6];
    int n = 0;
    FillStats(rows, &n, false);
    DrawStatsPanel(cx - 300.0f, 252.0f, 600.0f, rows, n);
    if (a >= 0.999f) DrawMenuList(s_deadItems, 3, 470, 1.0f);
    DrawKeyHint("W / S 或 方向键 选择      Enter 确认", 736.0f, a);
}

static void DrawVictoryOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    float a = Clamp((g_game.stateTime - 0.9f) / 0.7f, 0.0f, 1.0f);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, "本局使用开发者模式，非正常通关", cx, 768.0f, 18.0f, 1.0f, (Color){ 153, 209, 188, (unsigned char)(255.0f * a) });
    if (a <= 0.0f) return;
    unsigned char aa = (unsigned char)(a * 255.0f);
    DrawRectangleGradientV(0, 0, SCREEN_W, SCREEN_H, (Color){ 6, 8, 16, (unsigned char)(a * 196.0f) }, (Color){ 12, 8, 10, (unsigned char)(a * 214.0f) });
    float pulse = 0.5f + 0.5f * sinf(g_game.time * 2.0f);
    DrawCentered(g_fontTitle, "圣所已净化", cx, 62.0f, 82.0f, 12.0f, (Color){ 248, (unsigned char)(208 + 20 * pulse), 128, aa });
    DrawCentered(g_fontHud, "黑曜圣所的光芒穿透了永夜，黑曜堡重归寂静。", cx, 184.0f, 26.0f, 1.5f, (Color){ 224, 212, 190, aa });
    DrawRectangle((int)cx - 260, 222, 520, 2, (Color){ 150, 124, 80, (unsigned char)(a * 200.0f) });

    StatRow rows[6];
    int n = 0;
    FillStats(rows, &n, true);
    DrawStatsPanel(cx - 320.0f, 238.0f, 640.0f, rows, n);
    if (a >= 0.999f) DrawMenuList(s_victoryItems, 3, 498, 1.0f);
    DrawKeyHint("W / S 或 方向键 选择      Enter 确认", 754.0f, a);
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

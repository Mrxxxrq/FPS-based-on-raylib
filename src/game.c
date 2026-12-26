/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 状态机、菜单与覆盖层（src/game.c）
 * =============================================================================
 *
 *  本文件是游戏流程的"总调度"：
 *    · Game_Init()      进程启动时调用一次：清空开发者会话、设随机种子、开始播放音乐、
 *                       预载一次关卡（让标题界面有可环绕的场景）、进入 STATE_TITLE；
 *    · Game_Update(dt)  每帧逻辑入口：推进全局计时、调用 Dev_UpdateInput、更新音乐音量，
 *                       然后按状态分发：
 *                         TITLE   → 菜单（开始 / 说明 / 退出）
 *                         HELP    → 返回（Esc 或按钮）
 *                         PLAYING → Esc 暂停；应用 hitStop 顿帧系数；依次更新
 *                                   Player → World_PruneProps → Enemy → FX → Pickup；
 *                                   玩家死亡 → STATE_DEAD
 *                         PAUSED  → Esc 继续；菜单（继续 / 重开 / 说明 / 标题 / 退出）
 *                         DEAD    → 0.45s 后出现菜单（重开 / 标题 / 退出）
 *                         VICTORY → 0.9s 后出现菜单（再来一局 / 标题 / 退出）
 *                       开发者面板打开时冻结所有模拟，只允许 dev.c 处理导航；
 *    · Game_DrawOverlay()  在 Render_Frame() 之后绘制最顶层的 2D 界面：标题 / 帮助 /
 *                       暂停 / 阵亡 / 胜利覆盖层，以及开发者面板。HUD 本身由 render.c 画。
 *
 *  状态切换统一走 Game_SetState()：清零 stateTime / menuIndex，切换鼠标光标可见性
 *  （只有 STATE_PLAYING 隐藏并锁定鼠标），若离开时开发者面板还开着则强制收起，
 *  进入 VICTORY 时首次播放胜利音效。
 *
 *  UI 风格：Dark Dwellers 像素套件（resources/ui/dd，CC0）+ Fusion Pixel 12px 字体，
 *  所有元素都按 1280×800 屏幕坐标手摆；调色板常量 kUi* 取自该套件色板。
 *  菜单的"更新（命中测试）"和"绘制"共用 MenuRect() 计算的同一套矩形，避免视觉与
 *  点击区域对不上。
 *
 *  计分与统计（g_game）：
 *    击杀即时加分（Enemy_TakeDamage）；结算页填写用时 / 击杀 / 命中率（shotsHit /
 *    shotsFired）/ 承伤（damageTaken）/ 最终得分；用过开发者模式（g_game.cheatOrTest）
 *    的局会在页面标注"非正常通关"。
 *
 *  调用关系：
 *    main.c 主循环 → Game_Update / Render_Frame / Game_DrawOverlay
 *    Game_Update  → Dev_UpdateInput（dev.c）、各菜单、Player_Update、Enemy_UpdateAll、
 *                   FX_Update、Pickup_UpdateAll、World_PruneProps、Game_SetState
 *    Game_StartNew → Level_ReloadLayoutAndSpawn → Player_ResetForLevel 等
 *    其它模块     → Game_SetState（Player 胜利判定、Player 死亡、dev.c 开合面板）、
 *                   Game_ObjectiveText（HUD）、Game_FormatTime（HUD / 结算）
 * =============================================================================
 */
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
/* Game_FormatTime —— 把秒数格式化为 "mm:ss"（负值按 0 处理）；HUD / 暂停 / 结算页共用 */
void Game_FormatTime(float seconds, char *out, size_t outSize)
{
    if (seconds < 0.0f) seconds = 0.0f;
    int total = (int)seconds;
    snprintf(out, outSize, "%02d:%02d", total / 60, total % 60);
}

/*
 * Game_SetState —— 切换游戏状态并重置该状态的计时 / 菜单选中项 / 光标显示。
 * 细节：
 *   - 只有 STATE_PLAYING 会隐藏并锁定鼠标，其余状态显示光标供菜单点击；
 *   - 若正在显示开发者面板而目标状态不是 PAUSED（例如从面板直接回到标题），
 *     则顺便收起面板并清空秘钥输入进度；
 *   - 首次进入 STATE_VICTORY 时播放胜利音效（victorySoundPlayed 防重复）。
 * 调用者：Game_Init / Game_StartNew / Game_Update 各分支、Player_Update（胜利用）、
 *         dev.c 的 OpenPanel / ClosePanel。
 */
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

/*
 * Game_StartNew —— 开始新一局：清空弹孔 / 血花、归零顿帧，若本会话未用过开发者
 * 指令则清除 cheatOrTest 标记，重载整关（Level_ReloadLayoutAndSpawn 会重置统计、
 * 清空拾取物 / 敌人 / 特效并重置玩家），最后切到 STATE_PLAYING。
 * 调用者：各菜单的"开始 / 重新开始 / 再来一局"，以及测试 / 截图脚本。
 */
void Game_StartNew(void)
{
    Impacts_Reset();
    g_game.hitStop = 0.0f;
    if (!g_dev.used) g_game.cheatOrTest = false;
    Level_ReloadLayoutAndSpawn();
    Game_SetState(STATE_PLAYING);
}

/*
 * Game_ObjectiveText —— 根据当前进度返回 HUD 底部目标条文本（render.c DrawHud 调用）。
 * 判定顺序：
 *   1) 铁闸已开（g_doorOpen[19][11] 或 [20][11]）→ 穿过铁闸，踏入黑曜圣所；
 *   2) 前庭木门未开（g_doorOpen[19][24] / [20][24] 都为 false）→ 推开前庭北面的木门；
 *   3) 已集齐 3 枚圣印 → 沿石阶而上开启铁闸；
 *   4) 开发者万能圣印 → 开启铁闸（万能圣印）；
 *   5) 开发者解锁全部武器 → 自由探索提示；
 *   6) 其他 → 搜集圣印（x/3）及三处位置提示。
 * 返回值可能指向函数内 static 缓冲区（每次调用覆盖），调用方不要长期保存。
 */
const char *Game_ObjectiveText(void)
{
    /* 目标提示是内容（rules.json → objectives + locale 文案），引擎只按条件顺序匹配。 */
    return Content_ObjectiveText();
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

/* ColA —— 复制颜色并设置 alpha（0..1 浮点乘 255），UI 统一半透明用 */
static Color ColA(Color c, float alpha)
{
    c.a = (unsigned char)(Clamp(alpha, 0.0f, 1.0f) * 255.0f);
    return c;
}

/*
 * MenuRect —— 计算菜单第 i 项的矩形（与字符串宽度自适应，最小宽 384，高 48，行距 60）。
 * 更新时的鼠标命中测试（MenuInput）与绘制（DrawMenuList）都调用它，保证热区一致。
 */
static Rectangle MenuRect(int i, const char *const *items, int topY)
{
    Vector2 ts = MeasureTextEx(g_fontBig, items[i], 24.0f, 2.0f);
    float w = ts.x + 128.0f;
    if (w < 384.0f) w = 384.0f;
    float h = 48.0f;
    return (Rectangle){ (SCREEN_W - w) * 0.5f, (float)(topY + i * 60), w, h };
}

/*
 * MenuInput —— 通用菜单输入：W/S 或 ↑/↓ 循环切换（播 UI_MOVE），鼠标移动悬停选中，
 * 左键点击 / Enter / 小键盘 Enter / 空格 确认。返回被选中的索引，无操作返回 -1。
 * 调用者：Game_Update 的各状态菜单分支；依赖 items 与 topY 和绘制使用同一组参数。
 */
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

/* DrawMenuList —— 绘制菜单按钮列表：选中项用 9-slice 按钮的悬停帧（btn_a）并高亮，未选中用静息帧（btn_c） */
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

/* DrawCentered —— 居中带投影文字（按字号选 2~4px 投影偏移），菜单标题 / 说明用 */
static void DrawCentered(Font f, const char *text, float cx, float y, float size, float spacing, Color c)
{
    Vector2 sz = MeasureTextEx(f, text, size, spacing);
    Color sh = { 0, 0, 0, (unsigned char)(c.a * 190 / 255) };
    float off = size >= 60.0f ? 4.0f : (size >= 36.0f ? 3.0f : 2.0f);
    DrawTextEx(f, text, (Vector2){ cx - sz.x * 0.5f + off, y + off }, size, spacing, sh);
    DrawTextEx(f, text, (Vector2){ cx - sz.x * 0.5f, y }, size, spacing, c);
}

/* DrawKeyHint —— 菜单底部键位提示（居中、低对比度灰紫） */
static void DrawKeyHint(const char *text, float y, float alpha)
{
    DrawCentered(g_fontHud, text, SCREEN_W * 0.5f, y, 24.0f, 1.0f, ColA(kUiMuted, alpha));
}

/* Stretched title ribbon with fixed end caps (24 source px each side). */
/* DrawRibbon —— 标题横幅：用 UI_DrawThreeSlice 水平拉伸，两侧端盖固定 24 源像素 */
static void DrawRibbon(Texture2D tex, float cx, float y, float w, float scale, float alpha, Color tint)
{
    Rectangle dst = { cx - w * 0.5f, y, w, tex.height * scale };
    Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
    UI_DrawThreeSlice(tex, src, 24.0f, 24.0f, dst, scale, ColA(tint, alpha));
}

/* StatRow —— 结算面板的一行：左侧标签 + 右对齐数值（由 FillStats 填充） */
typedef struct StatRow {
    const char *label;
    char value[64];
} StatRow;

/* DrawStatsPanel —— 绘制统计面板（9-slice 面板 g_texUiPanelE + 逐行标签 / 右对齐数值 + 行间分隔线） */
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

/*
 * FillStats —— 按当前 g_game 统计填充结算行：
 *   阵亡页（includeTime=false）：存活时间 / 击杀敌人（开发者模式标注）/ 命中率 / 当前得分；
 *   胜利页（includeTime=true） ：通关用时 / 击杀敌人 / 命中率（含 x/y）/ 承受伤害 / 最终得分。
 * 调用者：DrawDeadOverlay / DrawVictoryOverlay。rows 容量至少 6 行。
 */
static void FillStats(StatRow *rows, int *n, bool includeTime)
{
    char buf[64];
    int k = 0;
    if (includeTime) {
        rows[k].label = Loc_Get("stats.time");
        Game_FormatTime(g_game.playTime, rows[k].value, sizeof(rows[k].value));
        k++;
    } else {
        rows[k].label = Loc_Get("stats.survived");
        Game_FormatTime(g_game.playTime, rows[k].value, sizeof(rows[k].value));
        k++;
    }
    rows[k].label = Loc_Get("stats.kills");
    snprintf(rows[k].value, sizeof(rows[k].value), "%d / %d", g_game.kills, g_game.totalEnemies);
    k++;
    if (g_game.cheatOrTest) rows[k - 1].label = Loc_Get("stats.kills_dev");
    if (g_game.state == STATE_VICTORY) {
        rows[k].label = Loc_Get("stats.accuracy");
        int acc = g_game.shotsFired > 0 ? (g_game.shotsHit * 100) / g_game.shotsFired : 0;
        snprintf(rows[k].value, sizeof(rows[k].value), "%d%%（%d / %d）", acc, g_game.shotsHit, g_game.shotsFired);
        k++;
        rows[k].label = Loc_Get("stats.damage");
        snprintf(rows[k].value, sizeof(rows[k].value), "%d", (int)(g_game.damageTaken + 0.5f));
        k++;
    } else {
        rows[k].label = Loc_Get("stats.accuracy");
        int acc = g_game.shotsFired > 0 ? (g_game.shotsHit * 100) / g_game.shotsFired : 0;
        snprintf(rows[k].value, sizeof(rows[k].value), "%d%%", acc);
        k++;
    }
    rows[k].label = g_game.state == STATE_VICTORY ? Loc_Get("stats.score_final") : Loc_Get("stats.score_current");
    snprintf(buf, sizeof(buf), "%d", g_game.score);
    snprintf(rows[k].value, sizeof(rows[k].value), "%s", buf);
    k++;
    *n = k;
}

/* ------------------------------------------------------------------------- */
/* State overlays                                                            */
/* ------------------------------------------------------------------------- */
/* 菜单文案全部来自 locale；Game_Init 时（Content_Load 之后）取一次。 */
static const char *s_titleItems[3];
static const char *s_pauseItems[5];
static const char *s_deadItems[3];
static const char *s_victoryItems[3];
static const char *s_helpItems[1];

static void InitUiStrings(void)
{
    s_titleItems[0] = Loc_Get("menu.start"); s_titleItems[1] = Loc_Get("menu.howto"); s_titleItems[2] = Loc_Get("menu.quit");
    s_pauseItems[0] = Loc_Get("menu.resume"); s_pauseItems[1] = Loc_Get("menu.restart"); s_pauseItems[2] = Loc_Get("menu.howto");
    s_pauseItems[3] = Loc_Get("menu.to_title"); s_pauseItems[4] = Loc_Get("menu.quit");
    s_deadItems[0] = Loc_Get("menu.restart"); s_deadItems[1] = Loc_Get("menu.to_title"); s_deadItems[2] = Loc_Get("menu.quit");
    s_victoryItems[0] = Loc_Get("menu.again"); s_victoryItems[1] = Loc_Get("menu.to_title"); s_victoryItems[2] = Loc_Get("menu.quit");
    s_helpItems[0] = Loc_Get("menu.back");
}

/*
 * DrawDevOverlay —— 开发者面板与操作提示条（由 Game_DrawOverlay 调用）：
 *   - 面板固定在右侧 736..1252 × 62..644：标题"开发者模式"、8 个选项（选中高亮 + 金色竖条）、
 *     右侧状态标签（已开启 / 已关闭 / 已解锁 / 未解锁 / 执行）、底部键位说明与两行提示；
 *   - 面板下方 y=648 的横条显示最近一次操作结果（g_devUI.notice 最后 0.42s 淡出）。
 */
static void DrawDevOverlay(void)
{
    if (g_devUI.open) {
        const int count = DEV_CLOSE + 1;
        float x = 736.0f, y = 62.0f, w = 516.0f, h = 582.0f;
        UI_DrawNineSlice(g_texUiPanelA, (Rectangle){ x, y, w, h }, 24.0f, 2.0f, (Color){ 214, 208, 240, 255 });
        DrawRectangle((int)x + 54, (int)y + 28, 5, 34, ColA(kUiGold, 1.0f));
        DrawTextEx(g_fontHud, Loc_Get("dev.title"), (Vector2){ x + 68, y + 24 }, 36.0f, 1.0f, ColA(kUiPaper, 1.0f));
        DrawTextEx(g_fontHud, Loc_Get("dev.session"), (Vector2){ x + 70, y + 68 }, 24.0f, 1.0f, ColA(kUiMuted, 0.9f));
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
                const char *go = Loc_Get("dev.execute");
                Vector2 ls = MeasureTextEx(g_fontHud, go, 24.0f, 1.0f);
                DrawTextEx(g_fontHud, go, (Vector2){ x + w - 64.0f - ls.x, ry + 4 }, 24.0f, 1.0f, ColA(kUiGold, 1.0f));
            }
        }
        float footY = y + 116.0f + count * 42.0f + 6.0f;
        DrawRectangle((int)x + 56, (int)footY, (int)w - 112, 1, ColA(kUiDeep, 0.9f));
        DrawTextEx(g_fontHud, Dev_PanelHint(), (Vector2){ x + 58, footY + 12 }, 24.0f, 1.0f, ColA(kUiPaper, 0.95f));
        DrawTextEx(g_fontHud, Loc_Get("dev.foot1"), (Vector2){ x + 58, footY + 44 }, 24.0f, 1.0f, ColA(kUiMuted, 0.85f));
        DrawTextEx(g_fontHud, Loc_Get("dev.foot2"), (Vector2){ x + 58, footY + 74 }, 24.0f, 1.0f, ColA(kUiMuted, 0.85f));
    }
    if (g_devUI.notice > 0.0f && g_devUI.noticeText[0]) {
        float a = Clamp(g_devUI.notice / 0.42f, 0.0f, 1.0f);
        DrawRectangle(0, 648, SCREEN_W, 42, ColA(kUiDeep, a * 0.92f));
        DrawRectangle(0, 648, SCREEN_W, 2, ColA(kUiGold, a * 0.9f));
        DrawCentered(g_fontHud, g_devUI.noticeText, SCREEN_W * 0.5f, 655.0f, 24.0f, 1.0f, ColA(kUiGreen, a));
    }
}

/* DrawTitleOverlay —— 标题界面：渐变暗角 + 脉动"黑曜堡"标题 + 英文横幅 + 菜单 + 键位提示 + 版本行 */
static void DrawTitleOverlay(void)
{
    float t = g_game.time;
    float cx = SCREEN_W * 0.5f;
    DrawRectangleGradientV(0, 0, SCREEN_W, SCREEN_H, (Color){ 5, 6, 14, 70 }, (Color){ 6, 6, 20, 196 });

    float pulse = 0.5f + 0.5f * sinf(t * 1.3f);
    DrawCentered(g_fontTitle, Loc_Get("game.title"), cx, 56.0f, 96.0f, 20.0f, (Color){ 10, 8, 30, 240 });
    DrawCentered(g_fontTitle, Loc_Get("game.title"), cx, 50.0f, 96.0f, 20.0f, (Color){ 244, (unsigned char)(190 + 22 * pulse), (unsigned char)(96 + 26 * pulse), 255 });

    DrawRibbon(g_texUiHeaderC, cx, 192.0f, 660.0f, 2.0f, 1.0f, WHITE);
    DrawCentered(g_fontHeading, Loc_Get("game.subtitle"), cx, 204.0f, 36.0f, 8.0f, ColA(kUiPaper, 1.0f));
    DrawCentered(g_fontHud, Loc_Get("game.tagline"), cx, 272.0f, 24.0f, 2.0f, ColA(kUiMuted, 1.0f));

    DrawMenuList(s_titleItems, 3, 356, 1.0f);

    DrawKeyHint(Loc_Get("game.keyhint.title"), 730.0f, 1.0f);
    DrawCentered(g_fontHud, Loc_Get("game.version"), cx, 768.0f, 24.0f, 1.0f, (Color){ 150, 146, 190, 255 });
}

/* DrawHelpOverlay —— 操作说明页：九行键位表 + 切枪补充说明 + 返回按钮 + 玩法提示 */
static void DrawHelpOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, ColA(kUiDeep, 0.78f));
    float px = cx - 436.0f, py = 62.0f, pw = 872.0f, ph = 664.0f;
    UI_DrawNineSlice(g_texUiPanelE, (Rectangle){ px, py, pw, ph }, 32.0f, 2.0f, (Color){ 170, 164, 208, 255 });

    DrawCentered(g_fontTitle, Loc_Get("game.help_title"), cx, py + 24.0f, 60.0f, 10.0f, ColA(kUiPaper, 1.0f));
    DrawRectangle((int)px + 74, (int)py + 108, (int)pw - 148, 2, ColA(kUiGold, 0.85f));

    const char *labels[9] = { Loc_Get("help.row.move"), Loc_Get("help.row.look"), Loc_Get("help.row.fire"), Loc_Get("help.row.reload"),
                              Loc_Get("help.row.weapon"), Loc_Get("help.row.crouchjump"), Loc_Get("help.row.sprint"), Loc_Get("help.row.interact"), Loc_Get("help.row.pause") };
    const char *keys[9] = { Loc_Get("help.key.move"), Loc_Get("help.key.look"), Loc_Get("help.key.fire"), Loc_Get("help.key.reload"),
                            Loc_Get("help.key.weapon"), Loc_Get("help.key.crouchjump"), Loc_Get("help.key.sprint"), Loc_Get("help.key.interact"), Loc_Get("help.key.pause") };
    for (int i = 0; i < 9; i++) {
        float ry = py + 124.0f + (float)i * 44.0f;
        if (i & 1) DrawRectangle((int)px + 60, (int)ry - 6, (int)pw - 120, 38, ColA(kUiIndigo, 0.55f));
        DrawTextEx(g_fontHud, labels[i], (Vector2){ px + 88.0f, ry }, 24.0f, 1.0f, ColA(kUiMuted, 1.0f));
        Vector2 ks = MeasureTextEx(g_fontHud, keys[i], 24.0f, 1.0f);
        DrawTextEx(g_fontHud, keys[i], (Vector2){ px + pw - 88.0f - ks.x, ry }, 24.0f, 1.0f, ColA(kUiPaper, 1.0f));
    }
    DrawKeyHint(Loc_Get("help.hint.cycle"), 620.0f, 0.95f);
    DrawMenuList(s_helpItems, 1, 664, 1.0f);
    DrawKeyHint(Loc_Get("help.hint.tips"), 748.0f, 0.95f);
}

/* DrawPauseOverlay —— 暂停界面：当前用时 / 击杀 / 圣印数 + 5 项菜单 + 开发者模式标注 */
static void DrawPauseOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, ColA(kUiDeep, 0.74f));
    DrawCentered(g_fontTitle, Loc_Get("game.pause_title"), cx, 62.0f, 84.0f, 14.0f, ColA(kUiPaper, 1.0f));
    char buf[96];
    Game_FormatTime(g_game.playTime, buf, sizeof(buf));
    char line[160];
    {
        char kb[16], tb[16], gb[16], nb[16];
        snprintf(kb, sizeof(kb), "%d", g_game.kills); snprintf(tb, sizeof(tb), "%d", g_game.totalEnemies);
        snprintf(gb, sizeof(gb), "%d", g_player.sigils); snprintf(nb, sizeof(nb), "%d", g_rules.relicRequired);
        snprintf(line, sizeof(line), "%s", Loc_Fmt("pause.stats", "time", buf, "kills", kb, "total", tb, "relic", g_rules.relicShort, "got", gb, "need", nb, NULL));
    }
    DrawCentered(g_fontHud, line, cx, 178.0f, 24.0f, 1.0f, ColA(kUiMuted, 1.0f));
    DrawRectangle((int)cx - 220, 220, 440, 2, ColA(kUiGold, 0.75f));
    DrawMenuList(s_pauseItems, 5, 238, 1.0f);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, Loc_Get("pause.devnote"), cx, 596.0f, 24.0f, 1.0f, ColA(kUiGreen, 0.95f));
    DrawKeyHint(Loc_Get("game.keyhint.pause"), 668.0f, 1.0f);
}

/* DrawDeadOverlay —— 阵亡结算页：0.45s 后淡入，显示统计面板与 3 项菜单（0.45s 后才可操作） */
static void DrawDeadOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    float a = Clamp((g_game.stateTime - 0.45f) / 0.55f, 0.0f, 1.0f);
    if (a <= 0.0f) return;
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, ColA((Color){ 30, 6, 16, 255 }, a * 0.78f));
    DrawCentered(g_fontTitle, Loc_Get("dead.title"), cx, 54.0f, 84.0f, 14.0f, ColA((Color){ 232, 84, 72, 255 }, a));
    DrawCentered(g_fontHud, Loc_Get("dead.subtitle"), cx, 176.0f, 24.0f, 1.0f, ColA(kUiMuted, a));

    StatRow rows[6];
    int n = 0;
    FillStats(rows, &n, false);
    DrawStatsPanel(cx - 310.0f, 222.0f, 620.0f, rows, n);
    if (a >= 0.999f) DrawMenuList(s_deadItems, 3, 458, 1.0f);
    DrawKeyHint(Loc_Get("game.keyhint.basic"), 700.0f, a);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, Loc_Get("common.cheat_note"), cx, 748.0f, 24.0f, 1.0f, ColA(kUiGreen, a));
}

/* DrawVictoryOverlay —— 通关结算页：0.9s 后淡入，显示"圣所已净化"、统计面板与 3 项菜单 */
static void DrawVictoryOverlay(void)
{
    float cx = SCREEN_W * 0.5f;
    float a = Clamp((g_game.stateTime - 0.9f) / 0.7f, 0.0f, 1.0f);
    if (a <= 0.0f) return;
    DrawRectangleGradientV(0, 0, SCREEN_W, SCREEN_H, ColA(kUiDeep, a * 0.88f), ColA((Color){ 26, 12, 36, 255 }, a * 0.92f));
    float pulse = 0.5f + 0.5f * sinf(g_game.time * 2.0f);
    DrawCentered(g_fontTitle, Loc_Get("victory.title"), cx, 38.0f, 72.0f, 14.0f, ColA((Color){ 250, (unsigned char)(200 + 30 * pulse), 118, 255 }, a));
    DrawRibbon(g_texUiHeaderE, cx, 128.0f, 704.0f, 2.0f, a, WHITE);
    DrawCentered(g_fontHud, Loc_Get("victory.subtitle"), cx, 146.0f, 24.0f, 1.0f, ColA(kUiPaper, a));

    StatRow rows[6];
    int n = 0;
    FillStats(rows, &n, true);
    DrawStatsPanel(cx - 320.0f, 208.0f, 640.0f, rows, n);
    if (a >= 0.999f) DrawMenuList(s_victoryItems, 3, 470, 1.0f);
    DrawKeyHint(Loc_Get("game.keyhint.basic"), 704.0f, a);
    if (g_game.cheatOrTest) DrawCentered(g_fontHud, Loc_Get("common.cheat_note"), cx, 748.0f, 24.0f, 1.0f, ColA(kUiGreen, a));
}

/*
 * Game_DrawOverlay —— 绘制所有 2D 覆盖层（在 Render_Frame 之后调用，位于最顶层）。
 * 开发者面板打开时先用深色遮罩盖住原界面再画面板并直接返回；否则按当前状态画
 * 对应覆盖层，最后再画 Dev 面板 / 提示条（面板关闭时仅可能显示提示条）。
 */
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
/*
 * Game_Init —— 进程启动时的一次性初始化（main 在 Assets_Load / Render_Init 之后调用）：
 *   Dev_ResetSession 清空开发者会话；随机种子取当前时间；启动两条音乐流并设音量；
 *   Level_ReloadLayoutAndSpawn 预载关卡（标题背景能看到大厅）；进入 STATE_TITLE。
 */
void Game_Init(void)
{
    InitUiStrings();   /* menus are content (locale) too */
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

/*
 * Game_Update —— 每帧逻辑总入口（main 主循环与各测试 harness 都调用它）。
 *
 * 流程：
 *   1) 全局计时 g_game.time / stateTime 推进；Dev_UpdateInput 处理秘钥与面板导航；
 *   2) 更新音乐流，暂停时音量降到 45%；
 *   3) 若开发者面板已打开：强制显示光标（即使底层是 PLAYING），冻结模拟并返回；
 *   4) 按状态分发菜单输入与状态切换（详细菜单项见文件头）；
 *   5) STATE_PLAYING 中：
 *        - Esc → 暂停（本帧不再推进）；
 *        - playTime += dt；
 *        - 顿帧：g_game.hitStop > 0 时把 simDt 缩到 6% 并递减计时（击杀 / 爆头的短暂停顿感）；
 *        - 依次更新：Player_Update → World_PruneProps → Enemy_UpdateAll → FX_Update
 *          → Pickup_UpdateAll；
 *        - 玩家阵亡 → Game_SetState(STATE_DEAD)。
 * 参数：dt 帧间隔（秒，main 已夹到 0~0.05）。
 */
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
    World_UpdateDoors(dt);   /* door swing / gate rise animations advance in every state */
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

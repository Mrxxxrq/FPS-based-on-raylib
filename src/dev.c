/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 开发者（作弊）模式（src/dev.c）
 * =============================================================================
 *
 *  设计原则：
 *    - 无命令行开关、无配置文件、无控制台、无网络：只在内存里的一次性会话状态；
 *    - 隐藏入口：在标题 / 游玩 / 暂停界面 1.6 秒内依次按 O → K → V 才打开面板；
 *    - 面板打开时若正在游玩会自动切到 STATE_PAUSED 并记录来源状态，关闭时回到
 *      原状态（openedFrom），避免在主循环之外维护第二套"暂停"变量；
 *    - 任何选项生效都会把 g_dev.used 与 g_game.cheatOrTest 置真，结算页据此不
 *      记录"满分通关"（见 game.c / render.c）。
 *
 *  选项与实现要点：
 *    生命不减 invulnerable → Player_Damage() 直接 return；同时 Player_CanPickup
 *                           允许满血 / 满甲拾取掉落物（否则永远捡不起来绷带）；
 *    无限弹药 infiniteAmmo → 开火不扣弹匣、装填不耗备弹、空备弹也能装填；
 *    一击必杀 oneShot      → FireWeapon() 中把伤害改为 99999（仍走爆头判定）；
 *    万能圣印 allSigils    → 开铁闸无需三枚圣印；并屏蔽圣印拾取（Player_CanPickup）；
 *    解锁全部武器           → GrantAllWeapons()：给三把武器 + 满弹匣满备弹，并置
 *                           g_dev.unlockedWeapons[0..2] = true（该标记跨重开保留，
 *                           Player_ResetForLevel 会据此在下一局开局直接发放武器）；
 *    补满生命与护甲 / 补满全部弹药 → 直接改 g_player 数值。
 *
 *  维护提示：
 *    - 新增选项时要同步：DevAction 枚举（game.h）、s_options[]、Dev_Select()、
 *      Dev_IsToggleOn() / Dev_ToggleLabel()，以及 fonts/ui_glyphs.txt 中的新汉字。
 *    - 玩家脚本 / 回归测试直接调用 Dev_Select(DEV_*)，无需走按键。
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>

DevMode g_dev;      /* 会话开关（玩家拾取 / 开火 / 受伤逻辑读取） */
DevState g_devUI;   /* 面板 UI 状态（render.c / game.c 绘制与输入使用） */

#define DEV_OPTION_COUNT (DEV_CLOSE + 1)

/* 面板选项文案，数组下标 = DevAction 枚举值 */
static const char *const s_optionKeys[DEV_OPTION_COUNT] = {
    "dev.opt.invulnerable", "dev.opt.infinite_ammo", "dev.opt.oneshot", "dev.opt.all_sigils",
    "dev.opt.unlock_weapons", "dev.opt.refill_health", "dev.opt.refill_ammo", "dev.opt.resume"
};

/* Dev_Options —— 返回第 index 项的中文名称（越界返回空串）。绘制面板时调用。 */
const char *Dev_Options(int index)
{
    if (index < 0 || index >= DEV_OPTION_COUNT) return "";
    return Loc_Get(s_optionKeys[index]);
}

/*
 * Dev_IsToggleOn —— 第 index 项是否为开关类且当前处于"开"。
 * 仅前 5 项（invulnerable / ammo / oneshot / sigils / unlocked）是开关；
 * 补满 / 返回游戏永远返回 false（绘制成普通按钮）。
 */
bool Dev_IsToggleOn(int index)
{
    switch ((DevAction)index) {
        case DEV_TOGGLE_INVULNERABLE: return g_dev.invulnerable;
        case DEV_TOGGLE_AMMO:         return g_dev.infiniteAmmo;
        case DEV_TOGGLE_ONESHOT:      return g_dev.oneShot;
        case DEV_TOGGLE_SIGILS:       return g_dev.allSigils;
        case DEV_UNLOCK_WEAPONS:      return g_dev.unlocked;
        default: return false;
    }
}

/*
 * Dev_ToggleLabel —— 面板右侧的状态标签：
 * 开关类返回 "已开启" / "已关闭"，解锁武器返回 "已解锁" / "未解锁"，
 * 一次性动作（补满 / 返回）返回 NULL 表示不显示状态标签。
 */
const char *Dev_ToggleLabel(int index)
{
    if (index < 0 || index > DEV_UNLOCK_WEAPONS) return NULL;
    if (index == DEV_UNLOCK_WEAPONS) return Loc_Get(g_dev.unlocked ? "dev.toggle.unlocked" : "dev.toggle.locked");
    return Loc_Get(Dev_IsToggleOn(index) ? "dev.toggle.on" : "dev.toggle.off");
}

/* Dev_IsActionEnabled —— 当前版本所有选项都可操作（为将来置灰预留的钩子）。 */
bool Dev_IsActionEnabled(int index)
{
    return index >= 0 && index <= DEV_CLOSE;
}

/* Dev_PanelHint —— 面板底部键位说明。 */
const char *Dev_PanelHint(void)
{
    return Loc_Get("dev.hint");
}

/*
 * Notice —— 在面板顶部显示一条 2.8 秒的操作反馈（如“无限弹药：已开启”）。
 * 同时被 Dev_Select() 与 render.c（绘制 g_devUI.noticeText）读取。
 */
static void Notice(const char *message)
{
    snprintf(g_devUI.noticeText, sizeof(g_devUI.noticeText), "%s", message);
    g_devUI.notice = 2.8f;
}

/*
 * Dev_ResetSession —— 清空整个开发者会话（等效于冷启动）。
 * 调用者：Game_Init()（每次进程启动一次）。注意 Game_StartNew() 不调用它：
 * 玩家在会话内重开一局时开关 / 已解锁武器保持生效（QA 用例覆盖这一点）。
 */
void Dev_ResetSession(void)
{
    memset(&g_dev, 0, sizeof(g_dev));
    memset(&g_devUI, 0, sizeof(g_devUI));
}

/*
 * OpenPanel —— 打开面板并记录来源状态。
 * 参数：fromState 打开时所在的 GameState。若在游玩中，切到暂停态；
 *       播放一次 UI 确认音。选中项归零、提示清空。
 */
static void OpenPanel(int fromState)
{
    g_devUI.open = true;
    g_devUI.selected = 0;
    g_devUI.notice = 0.0f;
    g_devUI.openedFrom = fromState;
    g_devUI.heldDir = 0;
    if (fromState == STATE_PLAYING) Game_SetState(STATE_PAUSED);
    Assets_PlaySfx(SFX_UI_SELECT, 0.32f);
}

/*
 * ClosePanel —— 关闭面板并回到打开前的状态。
 * 细节：若从游玩中打开，返回 STATE_PLAYING 时把 triggerLatched 设为当前左键
 *       是否按下，防止"点关闭面板"那一下被当成开火；若从标题 / 暂停打开，回到
 *       原状态并恢复菜单游标。
 * 调用者：Dev_Select(DEV_CLOSE) 与 PanelInput 的 Esc 分支。
 */
static void ClosePanel(void)
{
    int back = g_devUI.openedFrom;
    g_devUI.open = false;
    g_devUI.notice = 0.0f;
    g_devUI.heldDir = 0;
    if (back == STATE_PLAYING) {
        Game_SetState(STATE_PLAYING);
        g_player.triggerLatched = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    } else if (back == STATE_TITLE || back == STATE_PAUSED) {
        if (g_game.state != back) Game_SetState((GameState)back);
    }
}

/*
 * GrantAllWeapons —— 「解锁全部武器」的实现。
 * 给三个槽位置 owned = true 与 unlockedWeapons = true；除当前手持武器外都补满
 * 弹匣与备弹；当前武器若空弹匣则给满弹匣（不覆盖已有备弹）。
 * 副作用：之后每一局 Player_ResetForLevel() 看到 unlockedWeapons[] 都会直接发放
 *         对应武器与弹药（修复过"重开后幽灵武器 0 弹药且捡不了弹药"的 bug）。
 */
static void GrantAllWeapons(void)
{
    Player *p = &g_player;
    g_dev.unlocked = true;
    for (int i = 0; i < g_weaponCount; i++) {
        g_dev.unlockedWeapons[i] = true;
        p->owned[i] = true;
        if (i != p->weapon) {
            p->mag[i] = g_weaponDefs[i].magSize;
            p->reserve[i] = g_weaponDefs[i].maxReserve;
        }
    }
    if (p->mag[p->weapon] <= 0) p->mag[p->weapon] = g_weaponDefs[p->weapon].magSize;
}

/*
 * Dev_Select —— 执行面板第 index 项（UI 确认键、快捷键与自动化测试共用入口）。
 *
 * 开关类直接翻转 g_dev 布尔量并显示 Notice；补满类直接改 g_player；
 * DEV_CLOSE 关闭面板。任何非关闭操作都会标记 g_dev.used 与 g_game.cheatOrTest。
 * 调用者：PanelInput()（Enter / V 键）、测试 harness 直接调用。
 */
void Dev_Select(int index)
{
    if (index < 0 || index >= DEV_OPTION_COUNT) return;
    g_devUI.selected = index;
    if (index == DEV_CLOSE) { ClosePanel(); return; }

    Player *p = &g_player;
    switch ((DevAction)index) {
        case DEV_TOGGLE_INVULNERABLE:
            g_dev.invulnerable = !g_dev.invulnerable;
            Notice(Loc_Get(g_dev.invulnerable ? "dev.notice.invuln_on" : "dev.notice.invuln_off"));
            break;
        case DEV_TOGGLE_AMMO:
            g_dev.infiniteAmmo = !g_dev.infiniteAmmo;
            Notice(Loc_Get(g_dev.infiniteAmmo ? "dev.notice.ammo_on" : "dev.notice.ammo_off"));
            break;
        case DEV_TOGGLE_ONESHOT:
            g_dev.oneShot = !g_dev.oneShot;
            Notice(Loc_Get(g_dev.oneShot ? "dev.notice.oneshot_on" : "dev.notice.oneshot_off"));
            break;
        case DEV_TOGGLE_SIGILS:
            g_dev.allSigils = !g_dev.allSigils;
            Notice(Loc_Get(g_dev.allSigils ? "dev.notice.sigils_on" : "dev.notice.sigils_off"));
            break;
        case DEV_UNLOCK_WEAPONS:
            GrantAllWeapons();
            Notice(Loc_Get("dev.notice.unlocked"));
            break;
        case DEV_REFILL_HEALTH:
            p->health = g_rules.maxHealth;
            p->armor = g_rules.maxArmor;
            p->healthEcho = g_rules.maxHealth;
            p->armorEcho = g_rules.maxArmor;
            Notice(Loc_Get("dev.notice.healed"));
            break;
        case DEV_RESTOCK:
            for (int i = 0; i < g_weaponCount; i++) {
                if (!p->owned[i] && !g_dev.unlockedWeapons[i]) continue;
                p->mag[i] = g_weaponDefs[i].magSize;
                p->reserve[i] = g_weaponDefs[i].maxReserve;
            }
            p->reloading = false;
            p->reloadTimer = 0.0f;
            Notice(Loc_Get("dev.notice.refilled"));
            break;
        default:
            break;
    }
    g_dev.used = true;
    g_game.cheatOrTest = true;
    Assets_PlaySfx(SFX_UI_SELECT, 0.42f);
}

/*
 * PanelInput —— 面板打开时的键盘导航（每帧由 Dev_UpdateInput 调用）。
 *   W/↑、S/↓：移动选中项（循环），带长按屏蔽（heldDir 记录方向，松开才允许再次移动）；
 *   Enter / 小键盘 Enter / V：执行当前项（V 同时是秘钥第三键，但仅在面板未打开时生效）；
 *   Esc / Backspace：关闭面板；
 *   同时递减顶部提示计时 notice。
 */
static void PanelInput(float dt)
{
    if (g_devUI.notice > 0.0f) g_devUI.notice -= dt;

    int count = DEV_OPTION_COUNT;
    bool prevPressed = IsKeyPressed(KEY_W) || IsKeyPressed(KEY_UP);
    bool nextPressed = IsKeyPressed(KEY_S) || IsKeyPressed(KEY_DOWN);
    bool stillHeld = false;
    if (prevPressed) { g_devUI.selected = (g_devUI.selected + count - 1) % count; g_devUI.heldDir = -1; Assets_PlaySfx(SFX_UI_MOVE, 0.30f); }
    else if (nextPressed) { g_devUI.selected = (g_devUI.selected + 1) % count; g_devUI.heldDir = 1; Assets_PlaySfx(SFX_UI_MOVE, 0.30f); }
    if (g_devUI.heldDir == -1) stillHeld = IsKeyDown(KEY_W) || IsKeyDown(KEY_UP);
    else if (g_devUI.heldDir == 1) stillHeld = IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN);
    if (!stillHeld) g_devUI.heldDir = 0;

    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_V)) {
        Dev_Select(g_devUI.selected);
    } else if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE)) {
        ClosePanel();
    }
}

/*
 * Dev_UpdateInput —— 开发者模式的每帧输入入口（game.c 的 Game_Update 最先调用）。
 *
 * 分支：
 *   1) 面板已打开 → 交给 PanelInput 处理导航；
 *   2) 面板未打开 → 递减提示计时，并只有当 state 属于 TITLE / PLAYING / PAUSED 时
 *      才监听秘钥序列：按 O 开始（keyCount=1），1.6s 内按 K（=2），再按 V 打开面板；
 *      超过 1.6s 或按错键则计数清零。
 * 参数：state 当前 GameState；dt 帧间隔（秒）。
 */
void Dev_UpdateInput(int state, float dt)
{
    if (g_devUI.open) {
        PanelInput(dt);
        return;
    }
    if (g_devUI.notice > 0.0f) g_devUI.notice -= dt;

    bool allowed = (state == STATE_TITLE || state == STATE_PLAYING || state == STATE_PAUSED);
    if (!allowed) { g_devUI.keyCount = 0; g_devUI.keyTime = 0.0f; return; }

    g_devUI.keyTime += dt;
    if (g_devUI.keyTime > 1.6f) g_devUI.keyCount = 0;

    if (IsKeyPressed(KEY_O)) {
        g_devUI.keyCount = 1;
        g_devUI.keyTime = 0.0f;
    } else if (IsKeyPressed(KEY_K)) {
        if (g_devUI.keyCount == 1) g_devUI.keyCount = 2; else g_devUI.keyCount = 0;
    } else if (IsKeyPressed(KEY_V)) {
        if (g_devUI.keyCount == 2) {
            g_devUI.keyCount = 0;
            OpenPanel(state);
        } else {
            g_devUI.keyCount = 0;
        }
    }
}

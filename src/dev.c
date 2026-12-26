/*
 * Obsidian Keep - opt-in, local developer session.
 *
 * No command-line switches, config files, console, network or input hooks: the
 * panel only exists after typing the secret three-key sequence O -> K -> V
 * (within ~1.5 s) on the title, pause or in-game screen.  Everything is
 * session-local, nothing is written to disk.
 */
#include "game.h"
#include <stdio.h>
#include <string.h>

DevMode g_dev;
DevState g_devUI;

#define DEV_OPTION_COUNT (DEV_CLOSE + 1)

static const char *const s_options[DEV_OPTION_COUNT] = {
    "生命不减",
    "无限弹药",
    "一击必杀",
    "万能圣印",
    "解锁全部武器",
    "补满生命与护甲",
    "补满全部弹药",
    "返回游戏"
};

const char *Dev_Options(int index)
{
    if (index < 0 || index >= DEV_OPTION_COUNT) return "";
    return s_options[index];
}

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

const char *Dev_ToggleLabel(int index)
{
    if (index < 0 || index > DEV_UNLOCK_WEAPONS) return NULL;
    if (index == DEV_UNLOCK_WEAPONS) return g_dev.unlocked ? "已解锁" : "未解锁";
    return Dev_IsToggleOn(index) ? "已开启" : "已关闭";
}

bool Dev_IsActionEnabled(int index)
{
    return index >= 0 && index <= DEV_CLOSE;
}

const char *Dev_PanelHint(void)
{
    return "W / S 选择  ·  Enter 或 V 确认  ·  Esc 关闭";
}

static void Notice(const char *message)
{
    snprintf(g_devUI.noticeText, sizeof(g_devUI.noticeText), "%s", message);
    g_devUI.notice = 2.8f;
}

void Dev_ResetSession(void)
{
    memset(&g_dev, 0, sizeof(g_dev));
    memset(&g_devUI, 0, sizeof(g_devUI));
}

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

static void ClosePanel(void)
{
    int back = g_devUI.openedFrom;
    g_devUI.open = false;
    g_devUI.notice = 0.0f;
    g_devUI.heldDir = 0;
    if (back == STATE_PLAYING) {
        Game_SetState(STATE_PLAYING);
        /* Do not let the click that closed the panel fire a round. */
        g_player.triggerLatched = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    } else if (back == STATE_TITLE || back == STATE_PAUSED) {
        if (g_game.state != back) Game_SetState((GameState)back);
    }
}

static void GrantAllWeapons(void)
{
    Player *p = &g_player;
    g_dev.unlocked = true;
    for (int i = 0; i < 3; i++) {
        g_dev.unlockedWeapons[i] = true;
        p->owned[i] = true;
        if (i != p->weapon) {
            p->mag[i] = g_weaponDefs[i].magSize;
            p->reserve[i] = g_weaponDefs[i].maxReserve;
        }
    }
    if (p->mag[p->weapon] <= 0) p->mag[p->weapon] = g_weaponDefs[p->weapon].magSize;
}

void Dev_Select(int index)
{
    if (index < 0 || index >= DEV_OPTION_COUNT) return;
    g_devUI.selected = index;
    if (index == DEV_CLOSE) { ClosePanel(); return; }

    Player *p = &g_player;
    switch ((DevAction)index) {
        case DEV_TOGGLE_INVULNERABLE:
            g_dev.invulnerable = !g_dev.invulnerable;
            Notice(g_dev.invulnerable ? "生命不减：已开启（敌方伤害无效）" : "生命不减：已关闭");
            break;
        case DEV_TOGGLE_AMMO:
            g_dev.infiniteAmmo = !g_dev.infiniteAmmo;
            Notice(g_dev.infiniteAmmo ? "无限弹药：已开启（开火与装填不耗弹）" : "无限弹药：已关闭");
            break;
        case DEV_TOGGLE_ONESHOT:
            g_dev.oneShot = !g_dev.oneShot;
            Notice(g_dev.oneShot ? "一击必杀：已开启（保留爆头判定）" : "一击必杀：已关闭");
            break;
        case DEV_TOGGLE_SIGILS:
            g_dev.allSigils = !g_dev.allSigils;
            Notice(g_dev.allSigils ? "万能圣印：已开启（无需集齐即可开铁闸）" : "万能圣印：已关闭");
            break;
        case DEV_UNLOCK_WEAPONS:
            GrantAllWeapons();
            Notice("已解锁全部武器：按 1 / 2 / 3 或滚轮切换");
            break;
        case DEV_REFILL_HEALTH:
            p->health = 100.0f;
            p->armor = 100.0f;
            p->healthEcho = 100.0f;
            p->armorEcho = 100.0f;
            Notice("生命与护甲已补满");
            break;
        case DEV_RESTOCK:
            for (int i = 0; i < 3; i++) {
                if (!p->owned[i] && !g_dev.unlockedWeapons[i]) continue;
                p->mag[i] = g_weaponDefs[i].magSize;
                p->reserve[i] = g_weaponDefs[i].maxReserve;
            }
            p->reloading = false;
            p->reloadTimer = 0.0f;
            Notice("当前武器弹药已全部补满");
            break;
        default:
            break;
    }
    g_dev.used = true;
    g_game.cheatOrTest = true;
    Assets_PlaySfx(SFX_UI_SELECT, 0.42f);
}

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

/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 玩家：移动 / 武器 / 拾取 / 交互 / 第一人称表现（src/player.c）
 * =============================================================================
 *
 *  本文件是体量最大的模块，负责玩家一侧的全部玩法与手感：
 *
 *  1) 角色状态（g_player，详见 game.h 的 Player 结构）
 *     - 位置 pos 为"脚底中心"，相机高度 = eyeOffset（站立 1.65m / 下蹲 1.12m 平滑过渡）；
 *     - yaw 约定：0 = 朝北(-Z)，正 = 顺时针（右/东）；pitch 向上为正。
 *
 *  2) 移动与物理（Player_Update 的 movement 段）
 *     - WASD 相对朝向移动；Shift 冲刺（速度 5.56 → 仅前进有效）；Ctrl/C 下蹲（2.1m/s）；
 *     - 速度用指数平滑趋近目标，空中加速度更低；X/Z 分轴碰撞（World_BlockedAt）；
 *     - 空格跳跃（vy = 5.3），重力 15，落地时触发 landKick 镜头下沉与落地脚步声；
 *     - 按速度驱动 bobPhase（镜头与武器摆动）与 stepTimer（脚步节拍，按脚下地板材质选音效）。
 *
 *  3) 武器系统
 *     - g_weaponDefs[3] 是静态属性表（手枪 / 霰弹枪 / 冲锋枪），运行时状态在 Player 里；
 *     - 切枪：Player_RequestWeapon 只做"请求"，UpdateWeapon 用两段状态机表现：
 *       holstering（旧枪放下，equipPhase 1→0，到 0 时真正切换 weapon）→ equipPhase 0→1 举起；
 *       期间可随时改请求（最后请求获胜），点当前槽位可取消收枪；
 *     - 开火：FireWeapon 负责扣弹、后坐力、音效、枪口烟/光、对每颗弹丸调用 ResolveFiring；
 *       霰弹枪 = 8 颗弹丸，每颗独立射线与伤害；手枪 / 冲锋枪单弹丸；
 *     - ResolveFiring 优先级：Enemy_Raycast 命中敌人（且比场景更近）→ 敌人伤害 / 爆头 /
 *       击杀反馈 / 血雾；否则 World_RaycastEx 命中可破坏道具 → World_DamageProp；否则墙面
 *       火花 / 弹孔 / 烟尘；未命中给曳光。开发者一击必杀在此把伤害设为 99999；
 *     - 装填：StartReload / UpdateWeapon（整匣装填，霰弹枪逐发上膛 + 上膛音效）。
 *
 *  4) 拾取与交互
 *     - Player_CanPickup / Player_Pickup：拾取判定与效果（含开发者无敌下放宽满血拾取、
 *       开发者解锁武器在重开时发放——见 Player_ResetForLevel）；
 *     - UpdateInteraction：沿视线 1.95m 探门 / 铁闸 / 密墙，写 interactPrompt；
 *       E 键或测试调用 Player_Interact 执行 World_OpenArea 并播对应音效 / 提示 / 落尘。
 *
 *  5) 反馈与表现
 *     - Player_Damage：护甲吸收 50%，g_dev.invulnerable 时直接忽略；阵亡触发 STATE_DEAD；
 *     - Player_GetCamera：叠加后坐力弹簧（kickPitch/kickYaw）、受伤 / 射击抖动、呼吸、
 *       落地与 FOV 冲击（fovKick）；
 *     - Player_DrawViewModel：在 1280×800 屏幕坐标上以底边中心为锚点绘制武器帧，叠加
 *       摇摆 / 惯性 / 后坐 / 收枪 / 举枪 / 装填姿态、枪口火光（加色）与星形闪光；
 *     - Player_DrawShotFeedback：准星（随散布张合）、命中 / 爆头 / 击杀标记、连击与文字提示；
 *     - Player_DrawHitmarker 是独立的命中 X 标记。
 *
 *  调用关系：
 *    Game_Update → Player_Update（STATE_PLAYING）
 *    Game_StartNew → Level_ReloadLayoutAndSpawn → Player_ResetForLevel
 *    Enemy_UpdateAll / EnemyFireShot → Player_Damage
 *    Pickup_UpdateAll → Player_CanPickup → Player_Pickup
 *    Render_Frame → Player_GetCamera / Player_DrawViewModel / Player_DrawShotFeedback / Player_DrawHitmarker
 *    Game_DrawOverlay → Player_CurrentInteractPrompt / Player_DrawHitmarker（HUD 层）
 *    dev.c → 直接读写 g_dev；QA / capture → Player_TestFire / Dev_TestReload / Player_Interact 等
 *
 *  维护提示：
 *    - 武器数值改 g_weaponDefs 即可；新增武器需同步 game.h 的 SfxId / assets.c 的贴图与
 *      音效表、render.c 的 HUD 布局以及字体 glyph 表。
 *    - 任何新增中文文案都要更新 resources/fonts/ui_glyphs.txt。
 * =============================================================================
 */
#include "game.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Player g_player;

/*
 * g_weaponDefs —— 三把武器的静态属性表（下标即 Player.weapon 槽位）：
 *   0 手枪   12/96  单发 22   散布 1.3°  间隔 0.33s  装填 1.05s 半自动  爆头 ×2.6
 *   1 霰弹枪  6/36  8×11     散布 5.2°  间隔 0.80s  装填 1.60s 半自动  爆头 ×1.7（带距离衰减）
 *   2 冲锋枪 32/160 单发 13   散布 2.7°  间隔 0.085s 装填 1.45s 全自动  爆头 ×2.0
 * 字段含义见 game.h 的 WeaponDef 注释。
 */
/* 武器属性表现在由 resources/defs/weapons.json 加载（见 content.c 的 g_weaponDefs[]）。 */

/* 空仓提示节流计时：避免连续扣空扳机时每帧弹"弹药耗尽！" */
static float s_emptyMsgTimer = 0.0f;

/* RandF —— [a,b) 随机浮点（武器后坐力 / 散布 / 脚步音高用） */
static float RandF(float a, float b)
{
    return a + (b - a) * ((float)rand() / (float)RAND_MAX);
}

/* ClampF —— 浮点夹取 */
static float ClampF(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Player_CurrentWeapon —— 返回当前手持武器槽位（HUD / 测试用） */
int Player_CurrentWeapon(void)
{
    return g_player.weapon;
}

/*
 * Player_ResetForLevel —— 新开局 / 重开时重置玩家状态（由 Level_ReloadLayoutAndSpawn 调用）。
 *
 * 默认重置：出生在 (19.5, 32.2) 格（黑曜前庭），面朝北，生命 100 / 护甲 0，
 *           仅手枪（12/48），无圣印，站立状态。
 * 开发者解锁保留：若 g_dev.unlockedWeapons[i] 为真（本会话内用过"解锁全部武器"），
 *   直接给予 owned[i] = true、满弹匣与满备弹 —— 这样重开后不会出现"能切出武器但
 *   0 弹药、且拾取物因 unlockedWeapons 判断失效"的幽灵武器问题（见修复记录）。
 * 注意：普通流程下 Player_Pickup 不写入 unlockedWeapons，所以捡过的武器重开会正常重置。
 */
void Player_ResetForLevel(void)
{
    Player *p = &g_player;
    memset(p, 0, sizeof(*p));
    memset(&p->shot, 0, sizeof(p->shot));
    p->pos = World_SpawnPos();
    {
        bool found = false;
        float gy = World_GroundY(p->pos.x, p->pos.z, p->pos.y + 0.5f, &found);
        if (found) p->pos.y = gy;
    }
    p->yaw = World_SpawnYaw();
    p->pitch = g_rules.startPitch;
    p->health = g_rules.startHealth;
    p->armor = g_rules.startArmor;
    /* 开局武器 / 弹匣 / 备弹来自 rules.json 的 startLoadout[]。 */
    for (int i = 0; i < g_rules.startLoadoutCount; i++) {
        int wi = g_rules.startLoadout[i].weapon;
        if (wi < 0 || wi >= g_weaponCount) continue;
        p->owned[wi] = true;
        p->mag[wi] = g_rules.startLoadout[i].mag;
        p->reserve[wi] = g_rules.startLoadout[i].reserve;
    }
    /* 开发者会话解锁的武器跨重开保留（满弹匣 + 满备弹）。 */
    for (int i = 0; i < g_weaponCount; i++) {
        if (g_dev.unlockedWeapons[i]) {
            p->owned[i] = true;
            p->mag[i] = g_weaponDefs[i].magSize;
            p->reserve[i] = g_weaponDefs[i].maxReserve;
        }
    }
    p->weapon = g_rules.startWeapon;
    if (p->weapon < 0 || p->weapon >= g_weaponCount || !p->owned[p->weapon]) {
        p->weapon = 0;
        for (int i = 0; i < g_weaponCount; i++) if (p->owned[i]) { p->weapon = i; break; }
    }
    p->onGround = true;
    p->eyeOffset = PLAYER_EYE;
    p->stepTimer = 0.4f;
    p->switchTimer = 0.0f;
    p->equipPhase = 1.0f;
    p->switchTarget = p->weapon;
    s_emptyMsgTimer = 0.0f;
}

/* Player_AddShake —— 叠加镜头抖动强度（上限 1.6），供武器 / 受伤 / 铁闸开启调用 */
void Player_AddShake(float amount)
{
    g_player.shake = ClampF(g_player.shake + amount, 0.0f, 1.6f);
}

/*
 * Player_Damage —— 玩家受伤入口（敌人子弹命中调用）。
 *
 * 规则：
 *   - 已阵亡 / 非正伤害直接返回；
 *   - g_dev.invulnerable（生命不减）时直接忽略，不扣血也不计受伤统计；
 *   - 护甲先吸收 50% 伤害（最多等于剩余护甲），剩余扣生命；
 *   - 累加 g_game.damageTaken（含护甲吸收部分）、触发 hurtFlash / shake / 音效；
 *   - 生命 <= 0：置 dead、停止装填、清空竖直速度，弹出阵亡消息（状态切换由 game.c 检测 dead 后做）。
 * 参数：from 伤害来源位置（目前只用于接口保留）。
 */
void Player_Damage(float dmg, Vector3 from)
{
    (void)from;
    Player *p = &g_player;
    if (p->dead || dmg <= 0.0f) return;
    if (g_dev.invulnerable) return;
    float absorbed = 0.0f;
    if (p->armor > 0.0f) {
        absorbed = fminf(p->armor, dmg * 0.5f);
        p->armor -= absorbed;
        dmg -= absorbed;
    }
    p->health -= dmg;
    g_game.damageTaken += dmg + absorbed;
    p->hurtFlash = fminf(1.0f, p->hurtFlash + 0.5f + dmg * 0.02f);
    p->shake = ClampF(p->shake + 0.30f + dmg * 0.014f, 0.0f, 1.6f);
    p->lastDamageTime = g_game.time;
    Assets_PlaySfx(SFX_PLAYER_HURT, 0.75f);
    if (p->health <= 0.0f) {
        p->health = 0.0f;
        p->dead = true;
        p->reloading = false;
        p->vy = 0.0f;
        FX_Message(Loc_Get("msg.player_dead"), (Color){ 210, 56, 48, 255 }, 4.0f);
    }
}

/* ------------------------------------------------------------------------- */
/* Pickups                                                                   */
/* ------------------------------------------------------------------------- */
/*
 * Player_CanPickup —— 判断当前状态下能否拾取指定类型的拾取物（Pickup_UpdateAll 先调它）。
 *
 * 规则：
 *   - 死亡 / g_dev.allSigils（万能圣印）下不可拾圣印；
 *   - 绷带 / 药剂：生命 < 99.5；锁子甲：护甲 < 99.5；
 *     ★ g_dev.invulnerable 时放宽为永远可拾（否则无敌玩家始终满血满甲，
 *       木箱 / 油桶 / 长椅掉出的补给永远捡不起来）；
 *   - 弹药：对应武器已拥有（owned）且备弹未达上限；
 *   - 武器：尚未拥有该武器（开发者解锁的武器在开局即 owned，所以不会再被拾取）；
 *   - 圣印：sigils < 3。
 * 调用者：Pickup_UpdateAll（fx.c）、Player_Pickup、QA / capture 测试。
 */
bool Player_CanPickup(PickupKind kind)
{
    Player *p = &g_player;
    if (p->dead || kind < 0 || kind >= g_pickupTypeCount) return false;
    const PickupTypeDef *d = &g_pickupTypes[kind];
    switch (d->effect) {
        case PICKUP_EFFECT_HEALTH:
            return p->health < g_rules.maxHealth - 0.5f || g_dev.invulnerable;
        case PICKUP_EFFECT_ARMOR:
            return p->armor < g_rules.maxArmor - 0.5f || g_dev.invulnerable;
        case PICKUP_EFFECT_AMMO:
            return d->weaponIndex >= 0 && d->weaponIndex < g_weaponCount &&
                   p->owned[d->weaponIndex] && p->reserve[d->weaponIndex] < g_weaponDefs[d->weaponIndex].maxReserve;
        case PICKUP_EFFECT_WEAPON:
            return d->weaponIndex >= 0 && d->weaponIndex < g_weaponCount && !p->owned[d->weaponIndex];
        case PICKUP_EFFECT_SIGIL:
            return !g_dev.allSigils && p->sigils < g_rules.relicRequired;
        default:
            return false;
    }
}

/*
 * Player_Pickup —— 按 pickups.json 的 effect 字段执行通用拾取效果：
 *   health / armor：回复 amount（封顶 rules.maxHealth / maxArmor）
 *   ammo：给 weaponIndex 对应的武器加备弹，封顶 maxReserve
 *   weapon：获得 weaponIndex 对应武器（满弹匣、备弹至少 reserveMin），自动切到该武器
 *   sigil：遗物计数 +1，达到 rules.relicRequired 时播报 allRelicsMessageKey
 * 提示文本、颜色、音效、音量全部来自该拾取物原型与 locale 文案。
 */
bool Player_Pickup(PickupKind kind)
{
    Player *p = &g_player;
    if (!Player_CanPickup(kind)) return false;
    const PickupTypeDef *d = &g_pickupTypes[kind];
    Color col = { (unsigned char)(d->msgColor[0] * 255.0f), (unsigned char)(d->msgColor[1] * 255.0f), (unsigned char)(d->msgColor[2] * 255.0f), 255 };
    char nbuf[24], got[16], need[16], keybuf[16];
    switch (d->effect) {
        case PICKUP_EFFECT_HEALTH: {
            float before = p->health;
            p->health = fminf(g_rules.maxHealth, p->health + d->amount);
            snprintf(nbuf, sizeof(nbuf), "%d", (int)(p->health - before + 0.5f));
            FX_Message(Loc_Fmt(d->messageKey, "name", d->name, "n", nbuf, NULL), col, 2.2f);
            Assets_PlaySfx(d->sound, d->volume);
            break;
        }
        case PICKUP_EFFECT_ARMOR: {
            float before = p->armor;
            p->armor = fminf(g_rules.maxArmor, p->armor + d->amount);
            snprintf(nbuf, sizeof(nbuf), "%d", (int)(p->armor - before + 0.5f));
            FX_Message(Loc_Fmt(d->messageKey, "name", d->name, "n", nbuf, NULL), col, 2.2f);
            Assets_PlaySfx(d->sound, d->volume);
            break;
        }
        case PICKUP_EFFECT_AMMO: {
            int wi = d->weaponIndex;
            if (wi < 0 || wi >= g_weaponCount) return false;
            int before = p->reserve[wi];
            int after = before + (int)d->amount;
            if (after > g_weaponDefs[wi].maxReserve) after = g_weaponDefs[wi].maxReserve;
            p->reserve[wi] = after;
            snprintf(nbuf, sizeof(nbuf), "%d", after - before);
            FX_Message(Loc_Fmt(d->messageKey, "name", d->name, "n", nbuf, NULL), col, 2.0f);
            Assets_PlaySfx(d->sound, d->volume);
            break;
        }
        case PICKUP_EFFECT_WEAPON: {
            int wi = d->weaponIndex;
            if (wi < 0 || wi >= g_weaponCount) return false;
            p->owned[wi] = true;
            p->mag[wi] = g_weaponDefs[wi].magSize;
            if (p->reserve[wi] < d->reserveMin) p->reserve[wi] = d->reserveMin;
            snprintf(keybuf, sizeof(keybuf), "%d", wi + 1);
            FX_Message(Loc_Fmt(d->messageKey, "name", d->name, "key", keybuf, NULL), col, 3.0f);
            Assets_PlaySfx(d->sound, d->volume);
            Player_RequestWeapon(wi);
            break;
        }
        case PICKUP_EFFECT_SIGIL: {
            p->sigils++;
            snprintf(got, sizeof(got), "%d", p->sigils);
            snprintf(need, sizeof(need), "%d", g_rules.relicRequired);
            FX_Message(Loc_Fmt(d->messageKey, "name", d->name, "got", got, "need", need, NULL), col, 3.0f);
            Assets_PlaySfx(d->sound, d->volume);
            if (p->sigils == g_rules.relicRequired) {
                FX_Message(Loc_Fmt(g_rules.allRelicsMessageKey, "need", need, "relic", g_rules.relicName, NULL),
                           (Color){ 255, 214, 130, 255 }, 4.0f);
            }
            break;
        }
        default:
            return false;
    }
    return true;
}

/*
 * Player_RequestWeapon —— 发起切枪请求（按键 1/2/3、滚轮、拾取新武器、测试调用）。
 *
 * 设计：请求与动画解耦——任何时刻只记录 switchTarget，由 UpdateWeapon 的收枪 / 举枪
 * 状态机执行。规则：
 *   - 死亡 / 槽位非法 / 未拥有（且非开发者解锁）→ 忽略；
 *   - 正在收枪（holstering）时再按当前槽位 → 取消收枪（重新举起原武器）；
 *   - 收枪途中请求别的槽位 → 直接改 switchTarget（最后请求获胜），并取消装填 / 上膛计时；
 *   - 请求当前已举起的槽位 → 忽略；
 *   - 否则进入 holstering（equipPhase 从当前值下落），同时取消装填与枪口火光、衰减 viewKick、
 *     锁存扳机避免误开火。
 * 调用者：Player_Update（按键 / 滚轮）、EquipWeapon（拾取新武器）。
 */
void Player_RequestWeapon(int slot)
{
    Player *p = &g_player;
    if (p->dead || slot < 0 || slot >= g_weaponCount) return;
    if (!p->owned[slot] && !g_dev.unlockedWeapons[slot]) return;

    if (p->holstering) {
        if (slot == p->weapon) {
            /* Cancel an in-flight holster: raise the current weapon again. */
            p->holstering = false;
            p->switchTarget = p->weapon;
            p->triggerLatched = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
            return;
        }
        /* Last request wins while the old weapon is still lowering. */
        p->switchTarget = slot;
        p->reloading = false;
        p->reloadTimer = 0.0f;
        p->shellTimer = 0.0f;
        p->pumpTimer = 0.0f;
        return;
    }
    if (slot == p->weapon) return;   /* already held (or already rising) */

    p->switchTarget = slot;
    p->holstering = true;
    p->reloading = false;
    p->reloadTimer = 0.0f;
    p->shellTimer = 0.0f;
    p->pumpTimer = 0.0f;
    p->muzzleTimer = 0.0f;
    p->triggerLatched = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    p->viewKick *= 0.2f;
}

/* EquipWeapon —— Player_Pickup 拾取新武器后的自动切枪：直接委托给 Player_RequestWeapon */
static void EquipWeapon(Player *p, int w)
{
    Player_RequestWeapon(w);
}

/* ------------------------------------------------------------------------- */
/* Weapon helpers                                                            */
/* ------------------------------------------------------------------------- */
/*
 * StartReload —— 开始装填（R 键、空弹匣自动装填、扣空扳机时调用）。
 * 条件：未在装填 / 未在收枪 / 武器已举起（equipPhase >= 0.98）、弹匣未满，
 *       且备弹 > 0 或开发者无限弹药（g_dev.infiniteAmmo）。
 * 设置 reloading 与 reloadTimer = 武器 reloadTime，并播放装填起始音。
 * 实际补弹在 UpdateWeapon 中 reloadTimer 归零时结算。
 */
static void StartReload(void)
{
    Player *p = &g_player;
    int w = p->weapon;
    const WeaponDef *d = &g_weaponDefs[w];
    if (p->reloading || p->holstering || p->equipPhase < 0.98f) return;
    if (p->mag[w] >= d->magSize || (p->reserve[w] <= 0 && !g_dev.infiniteAmmo)) return;
    p->reloading = true;
    p->reloadTimer = d->reloadTime;
    p->shellTimer = 0.0f;
    Assets_PlaySfx(SFX_RELOAD, 0.7f);
}

static void FireWeapon(void);
/* 测试钩子：QA harness 用来直接触发装填 / 开火，绕过按键输入 */
void Dev_TestReload(void) { StartReload(); }
void Player_TestFire(void) { FireWeapon(); }

/*
 * ResolveFiring —— 解算"一颗弹丸"的命中结果（FireWeapon 对每颗弹丸各调一次）。
 *
 * 参数：d 武器定义；w 槽位；eye 射线起点（相机位置）；dir 单位方向（已含散布）；
 *       muzzle 枪口位置（曳光起点）；p 玩家。
 * 优先级与分支：
 *   A) Enemy_Raycast 命中敌人且比场景命中更近（!rayHit || edist < tw）：
 *        - 计算伤害：霰弹枪按距离线性衰减（1.05 - 0.55*(d/range)，夹在 0.40..1.0）；
 *        - g_dev.oneShot 时伤害直接 99999；head 时乘 d->headMult；
 *        - Enemy_TakeDamage 结算；判断是否本次造成击杀；
 *        - 血雾 / 血花（爆头 / 击杀更多）、命中 / 击杀 / 爆头标记、击杀或爆头触顿帧与镜头震动；
 *        - 曳光（霰弹仅部分弹丸画线）。
 *   B) 场景命中（World_RaycastEx 的 outHit）：
 *        - 命中的是可破坏道具（propIdx 有效且 hp > 0）：火花 / 碎屑 / 弹孔贴花（金属与否），
 *          并调用 World_DamageProp 扣血（伤害用 d->damage，不乘爆头）；
 *        - 否则是墙 / 地板 / 天花板：火花、弹孔贴花（floorHit 决定木/石外观）、烟尘。
 *   C) 什么都没打到：单弹丸武器画一条 0.8 倍射程的曳光。
 * 说明：rightAlign 是命中点相对屏幕右方向的投影，用来避免霰弹 8 颗弹丸同时画 8 条曳光。
 */
static void ResolveFiring(const WeaponDef *d, int w, Vector3 eye, Vector3 dir, Vector3 muzzle, Player *p)
{
    bool rayHit = false, wall = false;
    Vector3 n = { 0.0f, 0.0f, 0.0f };
    int propIdx = -1;
    float tw = World_RaycastEx(eye, dir, d->range, &rayHit, &wall, &n, &propIdx);
    float edist = 0.0f;
    bool head = false;
    Vector3 ep = { 0.0f, 0.0f, 0.0f };
    Enemy *e = Enemy_Raycast(eye, dir, d->range, &edist, &head, &ep);
    ShotFeedback *f = &p->shot;
    float rightAlign = 0.0f;
    if (e && (!rayHit || edist < tw)) {
        float dmg = d->damage;
        if (d->pellets > 1) dmg *= ClampF(1.05f - (edist / d->range) * 0.55f, 0.40f, 1.0f);
        if (g_dev.oneShot) dmg = 99999.0f;
        if (head) dmg *= d->headMult;
        bool wasAlive = e->state != EST_DYING && e->state != EST_DEAD;
        Enemy_TakeDamage(e, dmg, head, dir);
        bool killed = wasAlive && (e->state == EST_DYING || e->state == EST_DEAD);
        Vector3 hdir = Vector3Normalize(dir);
        /* Layered gore: fine particle spray, heavier chunks and a short-lived
         * camera-facing blood burst all pushed along the bullet direction. */
        FX_SpawnBlood(ep, hdir, head ? (killed ? 9 : 6) : (killed ? 5 : 3));
        FX_SpawnGore(ep, hdir, d->pellets > 1 ? (head ? 6 : 4) : (head ? 4 : 2), head, killed);
        if (d->pellets == 1 || killed || head) {
            FX_SpawnGoreSplat(ep, hdir, head ? 0.64f : (killed ? 0.56f : 0.38f), head, killed);
        }
        f->hit = true;
        f->killed |= killed;
        if (head) { f->head = true; p->headshotLock = 1.0f; }
        if (killed) {
            f->kill = 1.0f;
            f->hitStrength = 1.0f;
            g_game.hitStop = fmaxf(g_game.hitStop, head ? 0.07f : 0.05f);
            Player_AddShake(head ? 0.34f : 0.24f);
        } else {
            f->hitStrength = fminf(1.0f, fmaxf(f->hitStrength, dmg / e->maxHp + 0.24f));
            if (head) g_game.hitStop = fmaxf(g_game.hitStop, 0.028f);
        }
        rightAlign = Vector3DotProduct(Vector3Normalize(Vector3Subtract(ep, eye)), Vector3Normalize(Vector3CrossProduct(dir, (Vector3){0,1,0})));
        if (d->pellets == 1 || rightAlign > 0.07f || head) FX_AddTracer(muzzle, ep, head ? (Color){255,232,166,255} : (Color){255,214,149,255}, 0.065f);
    } else if (rayHit) {
        Vector3 hit = Vector3Add(eye, Vector3Scale(dir, tw));
        Vector3 nrm = n;
        if (nrm.x == 0.0f && nrm.y == 0.0f && nrm.z == 0.0f) nrm = Vector3Negate(dir);
        bool floorHit = nrm.y > 0.25f;
        if (propIdx >= 0 && propIdx < g_propCount && g_props[propIdx].hp > 0.0f) {
            /* Destructible prop (crate / barrel / pew): chips fly, the shot
             * leaves a mark and eats into the prop's hit points. */
            bool metal = g_props[propIdx].mat == PROP_MAT_METAL;
            FX_SpawnSparks(hit, nrm, d->pellets > 1 ? 4 : 3, (Color){ 255, 190, 96, 255 }, false);
            FX_SpawnDebris(hit, nrm, metal ? PROP_MAT_METAL : PROP_MAT_WOOD, d->pellets > 1 ? 4 : 3, false);
            FX_SpawnImpact(hit, nrm, !metal, metal);
            if (d->pellets == 1 || rightAlign > 0.04f) FX_AddTracer(muzzle, hit, (Color){ 251, 208, 143, 255 }, 0.055f);
            World_DamageProp(propIdx, d->damage, hit, dir);
        } else {
            FX_SpawnSparks(hit, nrm, d->pellets > 1 ? 8 : 5, (Color){ 255, 190, 96, 255 }, false);
            FX_SpawnImpact(hit, nrm, floorHit, false);
            FX_SpawnImpactSmoke(hit, nrm, floorHit);
            if (d->pellets == 1 || rightAlign > 0.04f) FX_AddTracer(muzzle, hit, (Color){ 251, 208, 143, 255 }, 0.055f);
        }
    } else if (d->pellets == 1) {
        Vector3 farPoint = Vector3Add(eye, Vector3Scale(dir, d->range * 0.8f));
        FX_AddTracer(muzzle, farPoint, (Color){237,195,128,255}, 0.045f);
    }
}

/*
 * FireWeapon —— 开一枪（玩家侧的"扳机"实现）。
 *
 * 步骤：
 *   1) 扣 1 发弹匣（无限弹药不扣）；shotsFired++；设置开火冷却、枪口火光计时、viewKick、
 *      fovKick、smgCycle（冲锋枪两帧交替）、命中 / 连击状态复位；
 *   2) 按脚下地板（'_' / 'w' 为木）选择"环境冲击声"（SFX_IMPACT_WOOD / STONE），
 *      叠加武器枪声（音量与音高随机 ±3.5%）；
 *   3) 后坐力写入 kickVelPitch / kickVelYaw（由 UpdateWeapon / Player_GetCamera 的弹簧回正）；
 *   4) Enemy_AlertNoise 惊醒附近敌人（霰弹枪 19m / 手枪 15m / 冲锋枪 13m）；
 *   5) 在枪口位置生成硝烟（霰弹枪三层叠加），叠加镜头震动；
 *   6) 计算散布：三角分布随机偏移（霰弹略放大、其他略收紧），对每颗弹丸调用 ResolveFiring；
 *   7) 结算命中：shotsHit++、命中标记、连击 / 伤害弹出、命中与击杀音效；未命中则清空连击。
 * 调用者：Player_Update（扳机 + 条件判断）、Player_TestFire（测试）。
 */
static void FireWeapon(void)
{
    Player *p = &g_player;
    int w = p->weapon;
    const WeaponDef *d = &g_weaponDefs[w];

    if (!g_dev.infiniteAmmo) p->mag[w]--;
    g_game.shotsFired++;
    p->fireCooldown = d->fireDelay;
    p->muzzleTimer = d->muzzleTime;
    p->hitAge = 0.0f;
    p->muzzlePitch = p->pitch + p->kickPitch * 0.20f;
    p->muzzleSide = (rand() & 1) ? 1.0f : -1.0f;
    p->viewKick = fminf(1.45f, p->viewKick + d->viewKick);
    p->flashFade = 1.0f;
    p->fovKick = fminf(9.0f, p->fovKick + d->fovKick);
    if (d->hasFireB) p->smgCycle ^= 1;   /* weapons with an alternating fire frame */
    p->shot.recoil = 1.0f;
    p->shot.damagePop = 0.0f;
    p->hitMarker = 0.0f;
    p->hitMarkerKill = false;
    p->hitMarkerHead = false;
    p->shot.hit = p->shot.killed = p->shot.headshot = false;
    p->shot.kill = p->shot.head = p->shot.hitStrength = 0.0f;
    p->shot.left = p->muzzleSide > 0.0f;
    p->shot.hitSide = p->muzzleSide;
    p->shot.shakeAmount = d->shake;
    p->shot.muzzleLight = d->muzzleLight;
    p->shot.muzzleSize = d->muzzleSize;
    p->shot.aimSpread = d->aimSpread;
    /* surface under the player's feet: 1 = wood, otherwise stone */
    int noiseKind = World_SurfaceKindAt(p->pos.x, p->pos.z, p->pos.y) == 1 ? 1 : 0;
    Assets_PlaySfxPitch(d->sound, d->fireVolume, RandF(0.965f, 1.035f));
    Assets_PlaySfxPitch((noiseKind == 0) ? SFX_IMPACT_STONE : SFX_IMPACT_WOOD, d->impactVolume, RandF(0.93f, 1.06f));
    p->kickVelPitch += d->recoilPitch * DEG2RAD * 17.0f;
    p->kickVelYaw += RandF(-1.0f, 1.0f) * d->recoilYaw * DEG2RAD * 9.5f;

    Enemy_AlertNoise(p->pos, d->noiseRadius);

    /* 瞄准相机不含本枪 / 连发累积的开火画面抖动，保证「画面震、弹道不随机」；
     * 之前一枪注入的后坐力（kickPitch / kickYaw）仍在相机里，所以弹道依旧随压枪上抬。 */
    Camera3D cam = Player_GetAimCamera();
    Vector3 eye = cam.position;
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, eye));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up));
    Vector3 muz = Vector3Add(Vector3Add(eye, Vector3Scale(right, d->gunOffset[0])), Vector3Add(Vector3Scale(cam.up, d->gunOffset[1]), Vector3Scale(fwd, d->gunOffset[2])));
    FX_SpawnMuzzleSmoke(muz, fwd, d->viewProfile == 1 ? (Color){168,160,150,190} : (Color){158,158,164,120});
    if (d->viewProfile == 1) {
        FX_SpawnMuzzleSmoke(Vector3Add(muz, Vector3Scale(fwd, .17f)), fwd, (Color){168,160,150,150});
        FX_SpawnMuzzleSmoke(Vector3Add(Vector3Add(muz, Vector3Scale(fwd, .34f)), Vector3Scale(right, RandF(-.08f, .08f))), fwd, (Color){150,144,136,115});
    }
    /* v2.3 开火画面抖动：单独累计到 fireShake，不再混入受伤 / 击杀 / 铁闸用的通用 shake。
     * 每枪注入 weapons.json 的 shake 冲量：霰弹 1.35 > 冲锋枪 0.44 > 手枪 0.40；冲锋枪靠
     * 0.085s 的连发间隔把冲量叠成持续晃动（稳态峰值 ≈ 0.89），霰弹是单发最重的一记。
     * 只作用于展示相机（Player_GetCamera）；瞄准用的 Player_GetAimCamera 不含它，弹道不受影响。 */
    p->fireShake = ClampF(p->fireShake + d->shake, 0.0f, 2.0f);
    p->shot.left = p->muzzleSide > 0.0f;
    float baseSpread = d->spreadDeg * DEG2RAD * (1.0f + sinf(p->bobPhase * 2.0f) * p->bobAmount * 0.10f);
    if (w != 1) baseSpread = d->spreadDeg * DEG2RAD;
    float sp = baseSpread * (d->pellets > 1 ? 1.04f : 0.82f);
    if (d->viewProfile == 1) p->pumpTimer = d->pumpTime;

    for (int i = 0; i < d->pellets; i++) {
        // True camera direction with signed triangular jitter for shotguns; tight recoil-recovering cone for pistols/SMG.
        float a = RandF(0.0f, 1.0f) + RandF(0.0f, 1.0f) - 1.0f;
        float b = RandF(0.0f, 1.0f) + RandF(0.0f, 1.0f) - 1.0f;
        Vector3 dir = Vector3Normalize(Vector3Add(fwd, Vector3Add(Vector3Scale(right, a * sp), Vector3Scale(cam.up, b * sp * 0.94f))));
        ResolveFiring(d, w, eye, dir, muz, p);
    }

    if (p->shot.hit) {
        g_game.shotsHit++;
        p->hitMarkerKill = p->shot.killed;
        p->hitMarkerHead = p->shot.head;
        p->hitMarker = p->shot.killed ? p->headMarker : 0.22f;
        p->shot.combo++;
        p->shot.comboTime = p->shot.killed ? 2.35f : g_weaponDefs[p->weapon].comboTime;
        p->shot.damagePop = p->shot.killed ? 1.0f : 0.78f;
        Assets_PlaySfxPitch(SFX_HITMARKER, p->shot.killed ? 0.36f : 0.22f, p->shot.killed ? 0.85f : (p->shot.head ? 1.17f : 1.0f));
        Assets_PlaySfx(SFX_IMPACT_KILL, p->shot.killed ? 0.29f : 0.12f);
    } else if (p->shot.comboTime > 0.0f) {
        p->shot.combo = 0;
        p->shot.comboTime = 0.0f;
    }
}

/* ------------------------------------------------------------------------- */
/* Interaction (doors, gate, secret wall)                                    */
/* ------------------------------------------------------------------------- */
/*
 * UpdateInteraction —— 每帧探测准星（视线）1.95m 内是否有可交互的门 / 铁闸 / 密墙。
 *
 * 实现：从眼睛下方 1.25m 高度沿水平前向调用 World_Raycast（只碰到阻挡格才算），
 *       命中后取命中点再往前 0.05m 的格子（t + eps 落入门格内部，t - eps 仍是玩家所在格），
 *       按格字符分类并写入 interactKind / interactPrompt / interactCx,Cy：
 *         'D' → kind 1「按 E 推开木门」
 *         'S' → kind 4「按 E 推动密墙」（旧地图遗留，新地图无 S 格）
 *         'X' → 集齐三圣印或万能圣印：kind 3「按 E 开启铁闸」；否则 kind 2 锁定提示（显示 x/3）
 *       若此刻按下 E 键则立即调用 Player_Interact()。
 * 调用者：Player_Update（每次移动 / 视角更新之后）。
 */
static void UpdateInteraction(Player *p)
{
    p->interactKind = 0;
    p->interactPrompt[0] = 0;
    p->interactDoor = -1;

    Vector3 org = { p->pos.x, p->pos.y + 1.25f, p->pos.z };
    Vector3 hd = { sinf(p->yaw), 0.0f, -cosf(p->yaw) };
    WorldHit h;
    World_RaycastFull(org, hd, 1.95f, &h);
    if (!h.hit || h.doorIndex < 0 || h.dist < 0.15f) return;
    int di = h.doorIndex;
    p->interactDoor = di;

    if (!World_DoorIsGate(di)) {
        p->interactKind = 1;
        snprintf(p->interactPrompt, sizeof(p->interactPrompt), "%s", Loc_Get("prompt.door"));
    } else {
        int need = g_rules.gateRequiresRelics;
        if (p->sigils >= need || g_dev.allSigils) {
            p->interactKind = 3;
            snprintf(p->interactPrompt, sizeof(p->interactPrompt), "%s", Loc_Get("prompt.gate"));
        } else {
            char haveBuf[16], needBuf[16];
            snprintf(haveBuf, sizeof(haveBuf), "%d", p->sigils);
            snprintf(needBuf, sizeof(needBuf), "%d", need);
            p->interactKind = 2;
            snprintf(p->interactPrompt, sizeof(p->interactPrompt), "%s",
                     Loc_Fmt("prompt.gate_locked", "need", needBuf, "relic", g_rules.relicName, "have", haveBuf, NULL));
        }
    }

    if (IsKeyPressed(KEY_E)) Player_Interact();
}

/* Execute the interaction currently under the crosshair.  Triggered by E above
 * and called directly by the AutoShot regression test. */
/*
 * Player_Interact —— 执行准星当前指向的交互（E 键或测试脚本直接调用）。
 *
 * 行为：
 *   kind 1 木门   ：World_OpenArea(目标格) + SFX_DOOR + 消息「木门吱呀着打开了」+ 落尘；
 *   kind 3 铁闸   ：World_OpenArea + SFX_GATE + 消息「铁闸缓缓升起——黑曜圣所就在前方！」+
 *                   更大落尘 + 镜头震动 0.45；
 *   kind 2 锁定   ：SFX_DRY_FIRE + 提示「铁闸纹丝不动——还缺 N 枚圣印」；
 *   kind 4 密墙   ：World_OpenArea + SFX_SECRET + 消息 + 落尘 + 震动 0.3（旧地图功能保留）。
 * 成功后清空 interactKind / prompt，避免重复触发。
 */
void Player_Interact(void)
{
    Player *p = &g_player;
    if (p->interactKind == 0 || p->interactDoor < 0) return;
    int di = p->interactDoor;
    Vector3 c = World_DoorCenter(di);
    bool found = false;
    float gy = World_GroundY(c.x, c.z, c.y + 2.0f, &found);
    if (!found) gy = p->pos.y;
    if (p->interactKind == 1) {
        World_OpenDoor(di);
        Assets_PlaySfx(SFX_DOOR, 0.8f);
        FX_Message(Loc_Get("msg.door_open"), (Color){ 232, 212, 170, 255 }, 2.2f);
        FX_SpawnDust((Vector3){ c.x, gy + 0.2f, c.z }, 8, (Color){ 170, 160, 140, 120 });
        p->interactKind = 0; p->interactPrompt[0] = 0; p->interactDoor = -1;
    } else if (p->interactKind == 3) {
        World_OpenDoor(di);
        Assets_PlaySfx(SFX_GATE, 0.9f);
        FX_Message(Loc_Get("msg.gate_open"), (Color){ 255, 214, 130, 255 }, 3.6f);
        FX_SpawnDust((Vector3){ c.x, gy + 0.3f, c.z }, 14, (Color){ 170, 160, 150, 130 });
        Player_AddShake(0.45f);
        p->interactKind = 0; p->interactPrompt[0] = 0; p->interactDoor = -1;
    } else if (p->interactKind == 2) {
        Assets_PlaySfx(SFX_DRY_FIRE, 0.45f);
        char missBuf[16];
        int missing = g_rules.gateRequiresRelics - p->sigils;
        snprintf(missBuf, sizeof(missBuf), "%d", missing > 0 ? missing : 0);
        snprintf(p->interactPrompt, sizeof(p->interactPrompt), "%s",
                 Loc_Fmt("msg.gate_locked", "missing", missBuf, "relic", g_rules.relicName, NULL));
    }
}

/* Re-run the interaction probe without pressing E (used by AutoShot to check
 * that a door in front of the player is detected). */
/* Player_ProbeInteraction —— 不按 E 只刷新交互提示（AutoShot 回归测试用） */
void Player_ProbeInteraction(void)
{
    UpdateInteraction(&g_player);
}

/*
 * UpdateWeapon —— 每帧推进武器状态机（切枪动画、装填、霰弹枪上膛），由 Player_Update 调用。
 *
 * 三阶段：
 *   1) holstering：equipPhase 以 1/0.115 秒速率下落，到 0 时把 p->weapon 换成 switchTarget、
 *      清零 viewKick / 部分 landKick，并播放切枪音（三把枪不同音高）；此阶段直接返回；
 *   2) equipPhase < 1：以 1/0.155 秒速率上举到 1；此阶段直接返回，期间不能开火 / 装填；
 *   3) 完全举起后：
 *        · reloading：reloadTimer 递减；按进度 u 触发装填过程音（冲锋枪多次插匣声、
 *          手枪 / 霰弹枪一次到位声）；归零时结算补弹（无限弹药直接满匣，否则从备弹转移）；
 *          霰弹枪装完置 pumpTimer 触发上膛音效（两次 SFX_SHELL：后拉 0.74 音高 + 推回 0.91）；
 *        · 霰弹枪开枪后的自动上膛音同样由 pumpTimer 驱动（recoil > 0.025 判定）。
 */
static void UpdateWeapon(Player *p, float dt)
{
    if (p->holstering) {
        /* Lowering the old weapon: when it is fully off-screen swap the slot. */
        p->equipPhase -= dt / 0.115f;
        if (p->equipPhase <= 0.0f) {
            p->equipPhase = 0.0f;
            p->weapon = p->switchTarget;
            p->holstering = false;
            p->viewKick = 0.0f;
            p->landKick *= 0.35f;
            Assets_PlaySfxPitch(SFX_SWITCH, 0.42f, (float[]){ 0.92f, 1.05f, 0.82f }[p->weapon]);
        }
        return;
    }
    if (p->equipPhase < 1.0f) {
        /* Raising the freshly selected weapon. */
        p->equipPhase += dt / 0.155f;
        if (p->equipPhase >= 1.0f) p->equipPhase = 1.0f;
        return;
    }
    const WeaponDef *d = &g_weaponDefs[p->weapon];
    if (p->reloading) {
        p->reloadTimer -= dt;
        // Action timings: eject magazine / lift breech, insert a new charge, rack slide / pump. Keep the sound tied to the contact.
        float u = 1.0f - ClampF(p->reloadTimer / d->reloadTime, 0.0f, 1.0f);
        if (d->viewProfile == 2) {
            if (p->shellTimer <= 0.0f && u >= 0.27f && u < 0.84f) {
                p->shellTimer = 0.088f;
                Assets_PlaySfxPitch(SFX_RELOAD, 0.18f, 1.15f + u * 0.16f);
            }
            p->shellTimer -= dt;
        } else if (p->shellTimer <= 0.0f && u >= 0.46f) {
            p->shellTimer = 10.0f;
            Assets_PlaySfxPitch(SFX_RELOAD, 0.32f, d->viewProfile == 1 ? 0.87f : 1.07f);
        }
        if (p->reloadTimer <= 0.0f) {
            p->reloading = false;
            int need = d->magSize - p->mag[p->weapon];
            if (g_dev.infiniteAmmo) p->mag[p->weapon] = d->magSize;
            else {
                int take = need < p->reserve[p->weapon] ? need : p->reserve[p->weapon];
                p->mag[p->weapon] += take;
                p->reserve[p->weapon] -= take;
            }
            p->pumpTimer = d->viewProfile == 1 ? 0.22f : 0.0f;
        }
    }
    if (d->viewProfile == 1 && p->shot.recoil > 0.025f) {
        static bool s_pumpChambered = false;
        if (p->pumpTimer > 0.0f) {
            if (p->pumpTimer > 0.16f) Assets_PlaySfxPitch(SFX_SHELL, 0.25f, 0.74f);
            p->pumpTimer -= dt;
            if (!s_pumpChambered && p->pumpTimer <= 0.12f) {
                Assets_PlaySfxPitch(SFX_SHELL, 0.27f, 0.91f);
                s_pumpChambered = true;
            }
            if (p->pumpTimer <= 0.0f) { s_pumpChambered = false; p->pumpTimer = 0.0f; }
        }
    }
}

/* Player_CurrentInteractPrompt —— 返回当前准星交互提示文本（空串表示不显示；HUD 绘制用） */
const char *Player_CurrentInteractPrompt(void)
{
    return g_player.interactPrompt;
}

/* Footsteps are surface-aware: plank floors, the red carpet and bare stone
 * each have their own four-shot CC0 set (see audio/SOURCES.md). */
/*
 * StepSoundAt —— 按玩家脚下地板格字符选择脚步音效组（variant 0..3 选组内变体）：
 *   '_' / 'w'（木地板）→ SFX_STEP_WOOD1..4
 *   'r'（红地毯）      → SFX_STEP_CARPET1..4
 *   其余（石 / 石板 / 石阶等）→ SFX_STEP_STONE1..4
 * 调用者：Player_Update（行走 / 冲刺 / 蹲行 / 跳跃 / 落地）。
 */
static SfxId StepSoundAt(const Player *p, int variant)
{
    int kind = World_SurfaceKindAt(p->pos.x, p->pos.z, p->pos.y);
    if (kind == 1) return (SfxId)(SFX_STEP_WOOD1 + (variant & 3));
    if (kind == 2) return (SfxId)(SFX_STEP_CARPET1 + (variant & 3));
    return (SfxId)(SFX_STEP_STONE1 + (variant & 3));
}

/* ------------------------------------------------------------------------- */
/* Per-frame update                                                          */
/* ------------------------------------------------------------------------- */
/*
 * Player_Update —— 玩家每帧逻辑总入口（仅 STATE_PLAYING 调用；顿帧时 dt 可能为 0）。
 *
 * 结构（自上而下）：
 *   0) 已阵亡：仅衰减受伤闪屏与抖动后返回；
 *   1) 计时器衰减：枪口火光、命中标记、受伤闪、射击冷却、fovKick、flashFade、连击、
 *      爆头锁定、视角弹簧（kickPitch/kickYaw 为欠阻尼弹簧，由 FireWeapon 注入速度）、
 *      healthEcho / armorEcho（HUD 血条残影）；然后调用 UpdateWeapon；
 *   2) 视角：鼠标增量（开局 0.12s 内忽略以防误触；单帧夹 ±90px）× 0.0025 转 yaw/pitch，
 *      方向键也可转视角，pitch 夹 ±1.25rad，yaw 折回 (-PI, PI]；
 *   3) 移动：蹲（Ctrl/C）、WASD 归一化、Shift 冲刺（前进 / 未蹲 / 在地面）、
 *      速度插值、X/Z 分轴碰撞、水平移动；空格跳跃（不蹲、在地面）、重力与落地判定
 *      （落地触发 landKick 与落地脚步声）；
 *   4) 脚步与镜头摆动：按水平速度推进 stepTimer / bobPhase；每 0.48s（按速度缩放）触发一次
 *      StepSoundAt 脚步（蹲 0.22 / 走 0.42 / 冲刺 0.56；地毯 ×0.78；音高 ±7%），
 *      冲刺时每步还会以 6.5m 半径惊动敌人（Enemy_AlertNoise）；
 *   5) 后坐力弹簧积分；
 *   6) 切枪输入：1/2/3（含小键盘）与滚轮（只跳过未拥有且非开发者解锁的槽位）；
 *      举起且空弹匣时自动装填；R 手动装填；
 *   7) 交互探测（UpdateInteraction，内部处理 E 键）；
 *   8) 开火：全自动按住 / 半自动按下；triggerLatched 防止关面板 / 切枪后误触；
 *      弹匣空且有备弹则自动装填，否则空枪音 + 节流提示「弹药耗尽！」；
 *   9) 胜利判定：走进圣所传送门 (20.0, 1.95) 格半径 1.05m 内 → Game_SetState(STATE_VICTORY)。
 */
void Player_Update(float dt)
{
    Player *p = &g_player;
    if (p->dead) {
        if (p->hurtFlash > 0.0f) p->hurtFlash -= dt * 1.2f;
        if (p->shake > 0.0f) p->shake *= expf(-5.0f * dt);
        if (p->fireShake > 0.0f) p->fireShake *= expf(-8.0f * dt);
        return;
    }

    /* ---- timers ---- */
    if (p->muzzleTimer > 0.0f) p->muzzleTimer -= dt;
    if (p->hitMarker > 0.0f) p->hitMarker -= dt;
    if (p->hurtFlash > 0.0f) p->hurtFlash -= dt * 1.9f;
    if (p->fireCooldown > 0.0f) p->fireCooldown -= dt;
    p->fovKick *= expf(-11.0f * dt);
    p->flashFade *= expf(-15.0f * dt);
    if (p->shot.comboTime > 0.0f) { p->shot.comboTime -= dt; if (p->shot.comboTime <= 0.0f) p->shot.combo = 0; }
    if (p->headMarker > 0.0f) p->headMarker -= dt;
    if (p->headshotLock > 0.0f) p->headshotLock -= dt;
    p->hitAge += dt;
    p->shot.recoil *= expf(-13.5f * dt);
    p->shot.kill *= expf(-7.0f * dt);
    p->shot.head *= expf(-12.0f * dt);
    p->shot.hitStrength *= expf(-7.0f * dt);
    p->shot.aimSpread *= expf(-8.0f * dt);
    p->shot.damagePop *= expf(-5.5f * dt);
    p->healthEcho += (p->health - p->healthEcho) * fminf(1.0f, dt * 3.5f);
    p->armorEcho += (p->armor - p->armorEcho) * fminf(1.0f, dt * 3.5f);
    if (s_emptyMsgTimer > 0.0f) s_emptyMsgTimer -= dt;
    p->viewKick *= expf(-13.0f * dt);
    p->landKick *= expf(-9.0f * dt);
    p->stepOffsetY *= expf(-14.0f * dt);
    if (fabsf(p->stepOffsetY) < 0.0005f) p->stepOffsetY = 0.0f;
    p->shake *= expf(-4.2f * dt);
    if (p->shake < 0.002f) p->shake = 0.0f;
    /* 开火抖动衰减得比受伤抖动快：单发是短促的一记「顿」；连发的冲锋枪在
     * 0.085s 的射击间隔内只来得及衰减到约 0.51，会稳定在一个持续的小幅晃动上。 */
    p->fireShake *= expf(-8.0f * dt);
    if (p->fireShake < 0.002f) p->fireShake = 0.0f;

    UpdateWeapon(p, dt);

    /* ---- look ---- */
    Vector2 md = GetMouseDelta();
    p->aimSwayX += (md.x - p->aimSwayX) * fminf(1.0f, dt * 10.0f);
    p->aimSwayY += (md.y - p->aimSwayY) * fminf(1.0f, dt * 10.0f);
    if (g_game.stateTime > 0.12f) {
        md.x = ClampF(md.x, -90.0f, 90.0f);
        md.y = ClampF(md.y, -90.0f, 90.0f);
        p->yaw += md.x * 0.0025f;
        p->pitch -= md.y * 0.0025f;
    }
    p->yaw += ((IsKeyDown(KEY_RIGHT) ? 1.0f : 0.0f) - (IsKeyDown(KEY_LEFT) ? 1.0f : 0.0f)) * 2.3f * dt;
    p->pitch += ((IsKeyDown(KEY_UP) ? 1.0f : 0.0f) - (IsKeyDown(KEY_DOWN) ? 1.0f : 0.0f)) * 1.7f * dt;
    p->pitch = ClampF(p->pitch, -1.25f, 1.25f);
    while (p->yaw > PI_F) p->yaw -= TAU;
    while (p->yaw < -PI_F) p->yaw += TAU;

    /* ---- movement ---- */
    p->crouch = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_C);
    float eyeTarget = p->crouch ? PLAYER_CROUCH_EYE : PLAYER_EYE;
    p->eyeOffset += (eyeTarget - p->eyeOffset) * fminf(1.0f, dt * 11.0f);

    float mf = (IsKeyDown(KEY_W) ? 1.0f : 0.0f) - (IsKeyDown(KEY_S) ? 1.0f : 0.0f);
    float ms = (IsKeyDown(KEY_D) ? 1.0f : 0.0f) - (IsKeyDown(KEY_A) ? 1.0f : 0.0f);
    if (mf != 0.0f || ms != 0.0f) {
        float l = sqrtf(mf * mf + ms * ms);
        mf /= l; ms /= l;
    }
    bool sprint = IsKeyDown(KEY_LEFT_SHIFT) && mf > 0.1f && !p->crouch && p->onGround;
    /* v2.3：水平速度全部来自 rules.json → movement{}（步行 4.8 / 冲刺 7.6 / 蹲行 2.8 m/s）。 */
    float speed = p->crouch ? g_rules.crouchSpeed : (sprint ? g_rules.sprintSpeed : g_rules.walkSpeed);
    float fx = sinf(p->yaw), fz = -cosf(p->yaw);
    float rx = cosf(p->yaw), rz = sinf(p->yaw);
    float wx = (fx * mf + rx * ms) * speed;
    float wz = (fz * mf + rz * ms) * speed;
    float accel = p->onGround ? g_rules.groundAccel : g_rules.airAccel;
    float k = 1.0f - expf(-accel * dt);
    p->vx += (wx - p->vx) * k;
    p->vz += (wz - p->vz) * k;

    /* X/Z 分轴移动。在地面：World_TryStepMove 允许迈上 ≤0.36 m 的台阶并贴地
     * （楼梯坡面因此能平滑走上去）；在空中：World_AirMove 只做身体区间阻挡。 */
    if (p->onGround) {
        float yBeforeStep = p->pos.y;
        if (fabsf(p->vx) > 1e-5f) {
            if (!World_TryStepMove(&p->pos, p->vx * dt, 0.0f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT)) p->vx = 0.0f;
        }
        if (fabsf(p->vz) > 1e-5f) {
            if (!World_TryStepMove(&p->pos, 0.0f, p->vz * dt, PLAYER_RADIUS, PLAYER_BODY_HEIGHT, PLAYER_STEP_HEIGHT)) p->vz = 0.0f;
        }
        p->stepOffsetY = ClampF(p->stepOffsetY - (p->pos.y - yBeforeStep), -0.45f, 0.45f);
    } else {
        if (fabsf(p->vx) > 1e-5f) {
            if (!World_AirMove(&p->pos, p->vx * dt, 0.0f, PLAYER_RADIUS, PLAYER_BODY_HEIGHT)) p->vx = 0.0f;
        }
        if (fabsf(p->vz) > 1e-5f) {
            if (!World_AirMove(&p->pos, 0.0f, p->vz * dt, PLAYER_RADIUS, PLAYER_BODY_HEIGHT)) p->vz = 0.0f;
        }
    }
    p->landImpact += (ClampF(p->vy * 0.041f, -0.19f, 0.19f) - p->landImpact) * fminf(1.0f, dt * 16.0f);

    if (p->onGround && IsKeyPressed(KEY_SPACE) && !p->crouch) {
        /* 起跳初速度（竖直 Y 轴）同样来自 rules.json → movement.jumpVelocity。 */
        p->vy = g_rules.jumpVelocity;
        p->onGround = false;
        Assets_PlaySfxPitch(StepSoundAt(p, rand() % 4), 0.42f, 0.84f);
    }

    /* 竖直方向（通用支撑查询 World_StandY：地板 / 楼梯坡面 / 实心盒顶 / 实心道具顶）：
     *   · 在地面：脚底圆仍有支撑就贴合它（下矮台 / 下小台阶）；
     *             支撑消失且落差较大（如走下木箱 / 长椅）→ 转为下落，由重力接管；
     *   · 在空中：上升时检查头顶（World_CeilingHit），下落时脚底圆碰到任何支撑面即落地。 */
    if (p->onGround) {
        bool gf = false;
        float gy = World_StandY(p->pos.x, p->pos.z, p->pos.y + PLAYER_STEP_HEIGHT + 0.01f, PLAYER_RADIUS + 0.02f, &gf);
        if (gf && gy <= p->pos.y + 0.012f && p->pos.y - gy <= PLAYER_STEP_HEIGHT + 0.04f) {
            /* follow small drops / slopes; never climb while standing still — stepping UP is
             * only done by World_TryStepMove, so touching a 0.22 m dais edge with your
             * collision circle does not lift you unless you actually move onto it. */
            p->stepOffsetY = ClampF(p->stepOffsetY - (gy - p->pos.y), -0.45f, 0.45f);
            p->pos.y = gy;
            p->vy = 0.0f;
        } else if (gf && gy > p->pos.y + 0.012f) {
            p->vy = 0.0f;   /* remain at current ground level; TryStepMove handles step-up */
        } else {
            p->onGround = false;   /* stepped off a ledge: start falling */
        }
    }
    if (!p->onGround) {
        p->vy -= g_rules.gravity * dt;
        float ny = p->pos.y + p->vy * dt;
        if (p->vy > 0.0f) {
            float ceilY = 0.0f;
            float oldHead = p->pos.y + PLAYER_BODY_HEIGHT;
            float newHead = ny + PLAYER_BODY_HEIGHT;
            if (World_CeilingHit(p->pos.x, p->pos.z, PLAYER_RADIUS, oldHead, newHead, &ceilY)) {
                if (ceilY - PLAYER_BODY_HEIGHT > p->pos.y) ny = ceilY - PLAYER_BODY_HEIGHT;
                else ny = p->pos.y;
                p->vy = 0.0f;   /* head bump: stop rising, gravity takes over next frame */
            }
        }
        bool gf = false;
        float gy = World_StandY(p->pos.x, p->pos.z, p->pos.y + 0.05f, PLAYER_RADIUS, &gf);
        if (p->vy <= 0.0f && gf && ny <= gy) {
            p->landKick = ClampF(fabsf(p->vy) * 0.022f, 0.03f, 0.20f) + 0.04f;
            Assets_PlaySfxPitch(StepSoundAt(p, rand() % 4), 0.55f, 0.84f);
            p->pos.y = gy;
            p->vy = 0.0f;
            p->onGround = true;
        } else {
            p->pos.y = ny;
        }
    }

    float hs = sqrtf(p->vx * p->vx + p->vz * p->vz);
    p->sprintBlend += ((sprint && hs > 1.8f ? 1.0f : 0.0f) - p->sprintBlend) * fminf(1.0f, dt * 7.0f);
    if (p->onGround && hs > 0.6f) {
        /* 脚步节拍以「步行速度」为基准：提速后步频依然跟得上，但不会成倍抽风。 */
        p->stepTimer -= dt * (hs / g_rules.walkSpeed);
        if (p->stepTimer <= 0.0f) {
            p->stepTimer = 0.48f;
            SfxId st = StepSoundAt(p, rand() % 4);
            bool soft = (st >= SFX_STEP_CARPET1 && st <= SFX_STEP_CARPET4);
            float vol = p->crouch ? 0.22f : (sprint ? 0.56f : 0.42f);
            if (soft) vol *= 0.78f;
            Assets_PlaySfxPitch(st, vol, RandF(0.93f, 1.07f));
            if (sprint) Enemy_AlertNoise(p->pos, 6.5f);
        }
        p->bobPhase += dt * hs * 1.9f;
        p->bobAmount += (1.0f - p->bobAmount) * fminf(1.0f, dt * 8.0f);
    } else {
        p->bobAmount += (0.0f - p->bobAmount) * fminf(1.0f, dt * 8.0f);
    }

    /* ---- recoil spring ---- */
    p->kickVelPitch += (-p->kickPitch * 130.0f - p->kickVelPitch * 15.0f) * dt;
    p->kickVelYaw += (-p->kickYaw * 130.0f - p->kickVelYaw * 15.0f) * dt;
    p->kickPitch += p->kickVelPitch * dt;
    p->kickYaw += p->kickVelYaw * dt;

    /* ---- weapon selection ---- */
    // Selection is decoupled from the raise/lower animation: the latest valid
    // request always wins, and pressing the current slot cancels a holster.
    static const int slotKeys[MAX_WEAPONS] = { KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR, KEY_FIVE, KEY_SIX, KEY_SEVEN, KEY_EIGHT };
    static const int padSlots[MAX_WEAPONS] = { KEY_KP_1, KEY_KP_2, KEY_KP_3, KEY_KP_4, KEY_KP_5, KEY_KP_6, KEY_KP_7, KEY_KP_8 };
    for (int i = 0; i < g_weaponCount && i < MAX_WEAPONS; i++) if (IsKeyPressed(slotKeys[i]) || IsKeyPressed(padSlots[i])) Player_RequestWeapon(i);
    int wheel = (int)GetMouseWheelMove();
    if (wheel != 0) {
        int base = p->holstering ? p->switchTarget : p->weapon;
        for (int n = 1; n <= g_weaponCount; n++) {
            int slot = (base + (wheel > 0 ? n : g_weaponCount - n)) % g_weaponCount;
            if (p->owned[slot] || g_dev.unlockedWeapons[slot]) { Player_RequestWeapon(slot); break; }
        }
    }
    if (!p->holstering && p->equipPhase >= 1.0f && !p->reloading && p->mag[p->weapon] == 0 &&
        (p->reserve[p->weapon] > 0 || g_dev.infiniteAmmo)) {
        StartReload();   /* empty magazine after a swap reloads as soon as it is raised */
    }
    if (IsKeyPressed(KEY_R)) StartReload();

    /* ---- interaction prompt & E key ---- */
    UpdateInteraction(p);

    /* ---- firing ---- */
    const WeaponDef *wd = &g_weaponDefs[p->weapon];
    bool wantFire = wd->autoFire ? IsMouseButtonDown(MOUSE_BUTTON_LEFT) : IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) p->triggerLatched = false;
    if (wantFire && !p->triggerLatched && !p->holstering && p->equipPhase >= 1.0f && !p->reloading && p->fireCooldown <= 0.0f) {
        if (p->mag[p->weapon] > 0) {
            FireWeapon();
        } else if (p->reserve[p->weapon] > 0 || g_dev.infiniteAmmo) {
            StartReload();
        } else {
            p->fireCooldown = 0.30f;
            Assets_PlaySfx(SFX_DRY_FIRE, 0.5f);
            if (s_emptyMsgTimer <= 0.0f) {
                s_emptyMsgTimer = 2.5f;
                FX_Message(Loc_Get("msg.no_ammo"), (Color){ 230, 150, 90, 255 }, 1.6f);
            }
        }
    }

    /* ---- victory: step into the shrine portal (landmark from level JSON) ---- */
    if (g_game.state == STATE_PLAYING) {
        for (int i = 0; i < World_LandmarkCount(); i++) {
            const LandmarkDef *l = World_LandmarkAt(i);
            if (!l || l->kind != LANDMARK_PORTAL) continue;
            float dx = p->pos.x - l->trigger.x, dz = p->pos.z - l->trigger.z;
            if (fabsf(p->pos.y - l->trigger.y) < 1.6f && dx * dx + dz * dz < l->triggerRadius * l->triggerRadius) {
                Game_SetState(STATE_VICTORY);
                break;
            }
        }
    }
}

/*
 * BuildPlayerCamera —— 第一人称相机内部构造（withFireShake 决定是否叠加开火画面抖动）。
 * 叠加：走路上下摆动（bobY）、落地下沉（landKick）、受伤 / 击杀抖动（中频正弦 × shake）、
 *       后坐力偏移（kickPitch/kickYaw，弹簧回正）、滚转（roll）、FOV = 64 + fovKick。
 *       withFireShake=true 时再叠加开火专用抖动（高频正弦 × fireShake）：
 *         · 朝向：yaw / pitch / roll 三轴零均值高频抖动（14–42 Hz），让准星与地平线一起震；
 *         · 位置：相机 X / Y 小幅位移，给霰弹这种大冲量增加「往上一顶」的实体感。
 *       幅度：yaw 0.055 rad/单位、pitch 0.045 rad/单位、roll 0.020 rad/单位、
 *             相机 X 0.010 m/单位、Y 0.014 m/单位。单发峰值 = 上述幅度 × weapons.json 的 shake。
 * 相机位置 = 脚底 + eyeOffset + 摆动（+ 开火位置抖动）；朝向由 yaw / pitch 决定（0 朝 -Z）。
 */
static Camera3D BuildPlayerCamera(bool withFireShake)
{
    Player *p = &g_player;
    float bobY = sinf(p->bobPhase * 2.0f) * 0.030f * p->bobAmount;
    float eye = p->eyeOffset + bobY - p->landKick;
    float t = g_game.time;
    float sh = p->shake;
    float syaw = (sinf(t * 51.0f) * 0.65f + sinf(t * 29.0f + 1.7f) * 0.35f) * sh * 0.045f;
    float spitch = (sinf(t * 43.0f + 0.9f) * 0.7f + sinf(t * 67.0f) * 0.3f) * sh * 0.040f;
    float roll = (sinf(t * 37.0f) * 0.72f + sinf(t * 53.0f + 0.6f) * 0.28f) * sh * 0.016f + p->kickYaw * 0.55f;

    float jitterX = 0.0f, jitterY = 0.0f;
    if (withFireShake && p->fireShake > 0.0f) {
        float fs = p->fireShake;
        /* 开火抖动：比受伤抖动高一个频段（154–263 rad/s），相位互不相同，读起来是「震」不是「晃」。 */
        syaw   += (sinf(t * 154.0f + 0.7f) * 0.62f + sinf(t * 231.0f + 2.1f) * 0.38f) * fs * 0.055f;
        spitch += (sinf(t * 181.0f + 1.3f) * 0.60f + sinf(t * 263.0f + 0.2f) * 0.40f) * fs * 0.045f;
        roll   += sinf(t * 203.0f + 0.4f) * fs * 0.020f;
        jitterX = sinf(t * 167.0f + 0.9f) * fs * 0.010f;
        jitterY = sinf(t * 191.0f + 0.2f) * fs * 0.014f;
    }

    float yaw = p->yaw + p->kickYaw + syaw;
    float pitch = ClampF(p->pitch + p->kickPitch + spitch, -1.40f, 1.40f);

    Camera3D cam;
    memset(&cam, 0, sizeof(cam));
    cam.position = (Vector3){ p->pos.x + jitterX, p->pos.y + eye + p->stepOffsetY + jitterY, p->pos.z };
    cam.target = (Vector3){
        cam.position.x + sinf(yaw) * cosf(pitch),
        cam.position.y + sinf(pitch),
        cam.position.z - cosf(yaw) * cosf(pitch)
    };
    cam.up = (Vector3){ sinf(roll) * cosf(yaw), cosf(roll), sinf(roll) * sinf(yaw) };
    cam.fovy = 64.0f + p->fovKick;
    cam.projection = CAMERA_PERSPECTIVE;
    return cam;
}

/*
 * Player_GetCamera —— 展示用相机（render.c / fx.c）：含开火画面抖动，这就是玩家在屏幕上看到的画面。
 */
Camera3D Player_GetCamera(void)
{
    return BuildPlayerCamera(true);
}

/*
 * Player_GetAimCamera —— 瞄准用相机（FireWeapon 的射线起点 / 方向）：不含开火画面抖动，
 * 否则冲锋枪连发会靠抖动随机改变弹道。后坐力（kickPitch / kickYaw）与受伤抖动照旧保留。
 */
Camera3D Player_GetAimCamera(void)
{
    return BuildPlayerCamera(false);
}

/* ------------------------------------------------------------------------- */
/* HUD: first-person viewmodel + hit marker                                  */
/* ------------------------------------------------------------------------- */
/* ------------------------------------------------------------------------- */
/* First-person viewmodel                                                    */
/*                                                                           */
/* Hand-painted frames adapted from Freedoom (pistol / shotgun / chaingun).  */
/* Each frame is anchored at its bottom-centre; every pose offset (bob, aim  */
/* inertia, recoil, reload, holster, landing) is layered in window pixels so */
/* the 1280x800 window keeps the sprites pixel-crisp (nearest filtering).    */
/* ------------------------------------------------------------------------- */
/*
 * 第一人称武器绘制常量（1280×800 屏幕像素）：
 *   kAnchorX / kAnchorY   各武器贴图底边中心的锚点（枪会从屏幕下方伸出来）；
 *   kMuzzleIdleX / Y      待机帧枪口相对锚点的偏移；kMuzzleFireX / Y 为开火帧枪口偏移；
 *   kFlashSize            各武器枪口火光贴图的绘制边长。
 * 注：贴图本身来自 Freedoom（见 weapon/README.md），这里只做坐标适配。
 */
/* 各武器的锚点 / 枪口偏移 / 火光尺寸全部在 resources/defs/weapons.json 里逐把配置。 */

/* DrawViewFrame —— 以底边中心 (px,py) 为锚点绘制一张武器帧（可旋转 / 染色），点采样保持像素锐利 */
static void DrawViewFrame(Texture2D tex, float px, float py, float rotDeg, Color tint)
{
    float w = (float)tex.width, h = (float)tex.height;
    DrawTexturePro(tex, (Rectangle){ 0.0f, 0.0f, w, h }, (Rectangle){ px, py, w, h },
                   (Vector2){ w * 0.5f, h }, rotDeg, tint);
}

/*
 * Player_DrawViewModel —— 绘制第一人称武器视图（HUD 阶段调用，1280×800 屏幕坐标）。
 *
 * 逻辑：
 *   - 阵亡或收枪到底（equipPhase <= 0.015）时不画；
 *   - 举枪过程中若玩家已按住左键则锁存扳机（防止举枪完成瞬间走火）；
 *   - 选帧：待机 g_texView[w]；开火且举稳：手枪 / 霰弹枪用 g_texViewFire，冲锋枪在
 *     g_texViewFire / g_texViewB 间按 smgCycle 交替；
 *   - 位置 = 锚点 + 待机摇摆（呼吸正弦 + 鼠标惯性 aimSway + 移动惯性 + bob）+ 后坐位移
 *     + 收枪 / 举枪 / 装填 / 冲刺姿态偏移；旋转 = 后坐滚转 + 冲刺倾斜；
 *   - 开火后数帧给武器贴图加一层暖色加色（flashFade），模拟枪口照亮枪身；
 *   - 开火中在枪口位置（旋转坐标系下的 muzzle 偏移）用加色绘制 g_texMuzzle 火光，
 *     霰弹枪再叠一个旋转的 g_texMuzzleStar 六角星。
 * 调用者：Render_Frame（HUD 阶段的 Render_DrawViewModelLayer / Render_DrawViewModelInHud）。
 */
void Player_DrawViewModel(void)
{
    Player *p = &g_player;
    if (p->dead || p->equipPhase <= 0.015f) return;
    if (p->equipPhase < 1.0f && !p->holstering && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) p->triggerLatched = true;

    /* p->weapon is always the frame on screen: it stays on the old slot while
     * lowering and flips to the new slot the instant the swap completes. */
    int w = p->weapon;
    bool raised = !p->holstering && p->equipPhase >= 0.985f && !p->reloading;
    bool firing = raised && p->muzzleTimer > 0.0f;
    if (w < 0 || w >= g_weaponCount) w = 0;
    const WeaponDef *wd = &g_weaponDefs[w];

    Texture2D tex = wd->texIdle;
    float mdx = wd->muzzleIdleX, mdy = wd->muzzleIdleY;
    if (firing) {
        if (wd->hasFireB) {
            tex = p->smgCycle ? wd->texFireB : wd->texFire;
            mdx = p->smgCycle ? wd->muzzleFireBX : wd->muzzleFireX;
            mdy = p->smgCycle ? wd->muzzleFireBY : wd->muzzleFireY;
        } else if (wd->texFire.id > 0) {
            tex = wd->texFire;
            mdx = wd->muzzleFireX;
            mdy = wd->muzzleFireY;
        }
    }

    float t = g_game.time;
    float bob = p->bobAmount;
    float swayX = sinf(p->bobPhase) * 9.0f * bob - sinf(p->bobPhase * 2.0f) * 3.0f * bob;
    float swayY = fabsf(cosf(p->bobPhase)) * 7.0f * bob;
    swayX += sinf(t * 0.9f + 0.4f) * 2.2f;
    swayY += sinf(t * 1.6f) * 1.8f + bob * fabsf(sinf(t * 3.2f)) * 2.2f;
    swayX += ClampF(p->aimSwayX * 0.55f, -16.0f, 16.0f);
    swayY += ClampF(p->aimSwayY * 0.45f, -12.0f, 12.0f);
    swayY += p->landImpact * 85.0f;
    swayX += (p->vx * cosf(p->yaw) + p->vz * sinf(p->yaw)) * 1.15f;

    float kick = p->viewKick;
    float side = p->shot.hitSide >= 0.0f ? 1.0f : -1.0f;
    if (p->muzzleSide != 0.0f) side = p->muzzleSide;
    float kickX = wd->kickX * kick * side;
    float kickY = wd->kickY * kick;
    float roll = wd->roll * kick * side;
    roll += -8.5f * p->sprintBlend;

    float drop = 0.0f, extraRoll = 0.0f, extraX = 0.0f;
    if (p->holstering) {
        float e = 1.0f - p->equipPhase;
        float k = e * e * (3.0f - 2.0f * e);
        drop += 190.0f * k;
        extraRoll += -7.0f * k;
        extraX += 26.0f * k;
    } else if (p->equipPhase < 1.0f) {
        float e = 1.0f - p->equipPhase;
        drop += 172.0f * e * e;
        extraRoll += wd->equipRoll * e;
        extraX += 18.0f * e;
    } else if (p->reloading) {
        float u = 1.0f - ClampF(p->reloadTimer / wd->reloadTime, 0.0f, 1.0f);
        float lift = sinf(ClampF(u, 0.0f, 1.0f) * PI_F);
        float sm = lift * lift * (3.0f - 2.0f * lift);
        drop += sm * wd->reloadDrop;
        if (wd->viewProfile == 0) {
            float th = sinf(ClampF((u - 0.18f) / 0.62f, 0.0f, 1.0f) * PI_F);
            extraX -= th * 34.0f;
            extraRoll -= 9.0f * sm + 2.2f * sinf(u * 40.0f) * th;
            drop += 8.0f * sinf(u * 36.0f) * th;
        } else if (wd->viewProfile == 1) {
            float load = sinf(ClampF((u - 0.20f) / 0.34f, 0.0f, 1.0f) * PI_F);
            float pump = sinf(ClampF((u - 0.66f) / 0.26f, 0.0f, 1.0f) * PI_F);
            extraX -= load * 20.0f;
            drop += load * 26.0f + pump * 34.0f;
            extraRoll += 5.0f * sm + load * 7.0f - pump * 4.0f;
        } else {
            float mag = sinf(ClampF((u - 0.15f) / 0.48f, 0.0f, 1.0f) * PI_F);
            float bolt = sinf(ClampF((u - 0.74f) / 0.20f, 0.0f, 1.0f) * PI_F);
            extraX -= mag * 14.0f + bolt * 6.0f;
            drop += mag * 60.0f + bolt * 10.0f;
            extraRoll -= mag * 5.0f;
        }
        drop += sinf(u * 6.0f) * 3.0f * sm;
    }

    float px = wd->anchorX + swayX + kickX + extraX;
    float py = wd->anchorY + swayY + kickY + drop;
    float rot = roll + extraRoll;

    /* The muzzle light warms the metal for a couple of frames after a shot. */
    float flash = ClampF(p->flashFade, 0.0f, 1.0f);
    Color tint = { 255, (unsigned char)(255 - 18.0f * flash), (unsigned char)(255 - 44.0f * flash), 255 };
    DrawViewFrame(tex, px, py, rot, tint);
    if (flash > 0.04f) {
        BeginBlendMode(BLEND_ADDITIVE);
        Color add = { 110, 76, 40, (unsigned char)(150.0f * flash) };
        DrawViewFrame(tex, px, py, rot, add);
        EndBlendMode();
    }

    if (firing) {
        float rad = rot * DEG2RAD, cs = cosf(rad), sn = sinf(rad);
        float mx = px + cs * mdx - sn * mdy;
        float my = py + sn * mdx + cs * mdy;
        float a = ClampF(p->muzzleTimer / wd->muzzleTime, 0.0f, 1.0f);
        float pulse = 0.86f + 0.30f * (1.0f - a);
        float fs = wd->flashSize * pulse;
        BeginBlendMode(BLEND_ADDITIVE);
        Color c1 = { 255, (unsigned char)(222.0f + 18.0f * kick), (unsigned char)(162.0f + 42.0f * kick), (unsigned char)(235.0f * a) };
        DrawTexturePro(g_texMuzzle, (Rectangle){ 0, 0, 128, 128 }, (Rectangle){ mx, my, fs, fs },
                       (Vector2){ fs * 0.5f, fs * 0.5f }, side * 13.0f, c1);
        if (wd->viewProfile == 1) {
            float fs2 = fs * 0.72f;
            Color c2 = { 255, 240, 205, (unsigned char)(235.0f * a) };
            DrawTexturePro(g_texMuzzleStar, (Rectangle){ 0, 0, 128, 128 }, (Rectangle){ mx, my, fs2, fs2 },
                           (Vector2){ fs2 * 0.5f, fs2 * 0.5f }, side * 29.0f + 12.0f, c2);
        }
        EndBlendMode();
    }
}

/*
 * Player_DrawHitmarker —— 屏幕中心绘制命中 X 标记（HUD 阶段由 Render_Frame 调用）。
 * 颜色 / 尺寸：普通命中白色细线；爆头金橙色加粗；击杀红橙色更粗更长并带外扩圆环；
 * 四个斜向线段的 gap 随剩余时间扩散，整体按 hitMarker 剩余寿命淡出。
 */
void Player_DrawHitmarker(void)
{
    Player *p = &g_player;
    if (p->hitMarker <= 0.0f) return;
    float len = p->hitMarkerKill ? 15.0f : 9.0f;
    float a = ClampF(p->hitMarker / (p->hitMarkerKill ? 0.32f : 0.22f), 0.0f, 1.0f);
    float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f;
    float gap = 8.0f + (1.0f - a) * (p->hitMarkerKill ? 11.0f : 4.6f);
    Color c;
    if (p->hitMarkerKill) c = (Color){ 255, 122, 90, (unsigned char)(255.0f * a) };
    else if (p->hitMarkerHead) c = (Color){ 255, 221, 127, (unsigned char)(255.0f * a) };
    else c = (Color){ 242, 242, 229, (unsigned char)(235.0f * a) };
    // Diagonal X with soft-rim separation; red for kills, warm gold for a head hit.
    for (int i = 0; i < 4; i++) {
        float sx = (i & 1) ? 1.0f : -1.0f;
        float sy = (i & 2) ? 1.6f : -1.6f;
        Vector2 v0 = { cx + sx * gap, cy + sy * gap };
        Vector2 v1 = { cx + sx * (gap + len), cy + sy * (gap + len) };
        float th = p->hitMarkerKill ? 3.3f : (p->hitMarkerHead ? 2.8f : 2.1f);
        DrawLineEx(v0, v1, th + 2.0f, (Color){ 16, 10, 11, (unsigned char)(157.0f * a) });
        DrawLineEx(v0, v1, th, c);
    }
    if (p->hitMarkerKill) {
        Color rim = c; rim.a = (unsigned char)(a * 88.0f);
        DrawCircleLines(cx, cy, gap * .74f + 18.0f * (1.0f - a), rim);
    }
}

/*
 * Player_DrawShotFeedback —— 绘制准星与各类战斗文字反馈（HUD 阶段，Render_Frame 调用）。
 *
 * 内容：
 *   1) 准星：四向刻度 + 中心点 + 深色描边，gap 随 aimSpread（开火后扩散、随后回缩）变化；
 *      霰弹枪最宽、冲锋枪次之、手枪最紧；装填 / 举枪时中心下方显示小竖条指示；
 *   2) 爆头徽标：headshotLock > 0 时在准星上方显示"爆头"；
 *   3) 连击：combo > 1 时显示"N 连击"（4 连击以上变金色，伤害弹出时字号放大）；
 *   4) 击杀 / 爆头标签："击杀" / "爆头击杀" / "爆头" 在准星下方弹出并上浮淡出。
 * 只在 STATE_PLAYING 且开发者面板未打开时绘制准星与击杀标签。
 */
void Player_DrawShotFeedback(void)
{
    Player *p = &g_player;
    const ShotFeedback *f = &p->shot;
    const float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f;
    bool alive = g_game.state == STATE_PLAYING && !g_devUI.open;
    // Per-weapon reticle: a crosshair that blooms with recoil.
    if (alive && p->equipPhase > .8f && !p->holstering) {
        float openness = 1.0f - p->equipPhase;
        float sc = f->aimSpread;
        const WeaponDef *wd = &g_weaponDefs[p->weapon];
        float gap = wd->reticleGap + sc * wd->reticleSpread;
        Color c = wd->reticleColor;
        Color rim = { 5, 6, 16, 215 };
        float arm = wd->reticleArm;
        float th = 2.2f;
        static const float kDirX[4] = { -1.0f, 1.0f, 0.0f, 0.0f };
        static const float kDirY[4] = { 0.0f, 0.0f, -1.0f, 1.0f };
        for (int i = 0; i < 4; i++) {
            /* Four ticks around the true screen centre (cx, cy). */
            Vector2 a = { cx + kDirX[i] * gap, cy + kDirY[i] * gap };
            Vector2 b = { cx + kDirX[i] * (gap + arm), cy + kDirY[i] * (gap + arm) };
            DrawLineEx(a, b, th + 1.65f, rim);
            DrawLineEx(a, b, th, c);
        }
        /* Centre pip keeps the aim point readable for the wide shotgun spread. */
        DrawCircle((int)cx, (int)cy, 2.5f, rim);
        DrawCircle((int)cx, (int)cy, 1.5f, c);
        if (p->reloading || openness > 0.0f) DrawRectangle((int)cx - 3, (int)cy + 25, 6, 16, (Color){ 188, 164, 112, 135 });
    }
    if (p->headshotLock > 0.0f && f->comboTime > 0.0f && (p->shot.hit || f->damagePop > .018f)) {
        float a = ClampF(p->headshotLock / .22f, 0.0f, 1.04f);
        Font font = Game_GetUiFont(0, 48);
        const char *hsText = Loc_Get("feedback.headshot");
        Vector2 hs = MeasureTextEx(font, hsText, 24.0f, 2.5f);
        float hx = cx - hs.x * .5f, hy = cy - 122.0f - (1.0f - a) * 6.0f;
        DrawTextEx(font, hsText, (Vector2){ hx + 1.7f, hy + 1.3f }, 24.0f, 2.5f, (Color){ 23, 14, 12, (unsigned char)(a * 225.0f) });
        DrawTextEx(font, hsText, (Vector2){ hx, hy }, 24.0f, 2.5f, (Color){ 255, 214, 138, (unsigned char)(a * 255.0f) });
        DrawRectangle((int)(cx - 10), (int)(hy + 32), (int)Clamp(a * 14.0f, 0.0f, 20.0f), 2, (Color){ 242, 186, 106, (unsigned char)(215.0f * a) });
    }
    if (f->combo > 1 && f->comboTime > 0.0f) {
        char nbuf[16];
        snprintf(nbuf, sizeof(nbuf), "%d", f->combo);
        const char *buf = Loc_Fmt("feedback.combo", "n", nbuf, NULL);
        float a = ClampF(f->comboTime / .35f, 0.0f, 1.0f);
        float pop = ClampF(f->damagePop, 0.0f, 1.0f);
        Font font = Game_GetUiFont(0, 38);
        float x = cx + 59.0f, y = cy - 105.0f;
        float csz = pop > 0.35f ? 36.0f : 24.0f;
        DrawTextEx(font, buf, (Vector2){ x + 2, y + 2 }, csz, 1.2f, (Color){ 15, 8, 12, (unsigned char)(225.0f * a) });
        DrawTextEx(font, buf, (Vector2){ x, y }, csz, 1.2f, f->combo >= 4 ? (Color){ 244, 178, 100, (unsigned char)(255.0f * a) } : (Color){ 232, 220, 196, (unsigned char)(235.0f * a) });
    }
    int w = p->weapon;
    if (alive && (f->killed || f->head) && p->hitAge < .34f) {
        Font tag = Game_GetUiFont(0, 52);
        const char *text = f->killed ? (f->head ? Loc_Get("feedback.headshot_kill") : Loc_Get("feedback.kill")) : Loc_Get("feedback.headshot");
        float pop = ClampF(1.0f - p->hitAge / .34f, 0.0f, 1.0f);
        float x = cx - 55.0f * (w == 1 ? -1.0f : 1.0f), y = cy + 31.0f + p->hitAge * 15.0f;
        float sz = 24.0f;
        Vector2 ts = MeasureTextEx(tag, text, sz, 2.0f);
        Color col = f->killed ? (Color){ 255, 139, 105, (unsigned char)(255.0f * pop) } : (Color){ 255, 216, 153, (unsigned char)(255.0f * pop) };
        DrawRectangle((int)(x - 4), (int)(y + 1), (int)ts.x + 8, (int)ts.y + 1, (Color){ 12, 8, 13, (unsigned char)(136.0f * pop) });
        DrawTextEx(tag, text, (Vector2){ x + 1.5f, y + 1.5f }, sz, 2.0f, (Color){ 20, 10, 10, (unsigned char)(225.0f * pop) });
        DrawTextEx(tag, text, (Vector2){ x, y }, sz, 2.0f, col);
    }
}

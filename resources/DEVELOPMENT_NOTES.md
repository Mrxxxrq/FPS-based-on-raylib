# 黑曜堡 · 开发交付说明

本轮只改动 `src/` 与 `resources/`，根目录构建文件（`Makefile`、`FPS.make`、`raylib.make`、`build-*.bat`、`.gitignore` 等）保持原样。原地图、敌人 AI、爆头倍率、计分与所有伤害公式保留。

## 一、开发者（作弊）模式

**开启方式**：在标题界面、游戏中或暂停界面，1.6 秒内依次按 `O → K → V` 三次独立按键（面板内不要输入这三个字母）。游戏中开启会先进入暂停并弹出面板。仅 `STATE_TITLE` 与 `STATE_PLAYING`（转 `STATE_PAUSED`）响应，帮助 / 阵亡 / 通关界面不响应。

| 面板选项 | 行为 |
|---|---|
| 生命不减 | `Player_Damage` 直接忽略敌方伤害，不自动回血、不改动画 |
| 无限弹药 | 开火不扣弹匣，装填不扣备弹，空弹匣装填瞬间补满；关闭立即恢复真实扣除 |
| 一击必杀 | 任何命中（含 BOSS）伤害提升到 99999 |
| 万能圣印 | 无需真实拾取三枚圣印即可开启铁闸 |
| 解锁全部武器 | 三把枪入库并给满弹匣与备弹 |
| 补满生命与护甲 | 生命、护甲回满 |
| 补满全部弹药 | 现有武器弹匣与备弹补满 |
| 返回游戏 | 回到原状态（游戏中开启的回到暂停，再按 `Esc` 继续） |

面板操作：`W / S` 或方向键选择，`Enter` 或 `V` 确认切换，`Esc` 关闭。打开面板时模拟冻结，关闭时刷新扳机锁避免误开火。轻量提示条显示在画面底部。

- **跨重开保留**：同一进程内重新开始（`Game_StartNew`）不会关闭已开启的开关；`Dev_ResetSession()` 只在 `Game_Init()` 调用。
- **战绩标记**：用过作弊后 `g_game.cheatOrTest = true` 且 `g_dev.used = true`，HUD 顶部显示“开发者 · 生命不减 · 无限弹药…”，结算标记为非正常战绩；HUD 弹药数旁显示 `∞`。不涉及存档、网络或后台进程。
- 代码位置：`src/dev.c`（面板与开关）、`src/game.c`（`DrawDevOverlay`、`Game_DrawOverlay`）、`src/render.c`（状态条与 `∞`）、`src/player.c`（伤害/弹药/一击必杀判定）。

## 二、武器美术：改用现成第三方素材

上一轮用 Python 程序化绘制的 PBR 武器贴图 / 法线 / 假 3D 视图模型已全部删除（`resources/weapon` 内旧的 `pbr-*`、`plates`、`legacy`、`drafts`、`impact`、`assets` 及所有 `render_*.py`、`build_*.py` 脚本，以及 `resources/textures/armory` 相关引用）。本轮**不做任何程序化绘制**，只对现成免费素材做裁剪、缩放、打包：

| 游戏内贴图 | 来源 | 处理方式 |
|---|---|---|
| `sprites/view_pistol(_fire).png` | Freedoom `pisga0` / `pisgb0` | 6× 最近邻放大（336×408 / 360×456） |
| `sprites/view_shotgun(_fire).png` | Freedoom `shtgb0` / `shtga0` | 5× 最近邻放大（440×640 / 335×310） |
| `sprites/view_smg(_b).png` | Freedoom `chgga0` / `chggb0` | 5× 最近邻放大（530×255 / 530×235），两帧交替模拟连发 |
| `ui/weapon_*.png` | Freedoom 对应帧整图 | 等比缩放放入 112×56 HUD 槽 |
| `sprites/decal_bullet_hole.png` | OpenGameArt musdasch `bullet_hole.png` | 512→256 缩放 |
| `sprites/fx_blood_splat.png` | OpenGameArt TobiasM `blood_splat.png` | 256×256 |
| `sprites/fx_muzzle_star.png` | OpenGameArt leftshoe18 `muzzleFlash0.png` | 取第 2 格星形，亮度转 alpha，白色 RGB |
| `sprites/fx_smoke.png` | Kenney Particle Pack `smoke_05.png` | 128×128，白色 RGB + 提亮 alpha |

- 生成脚本：`python resources/weapon/tools/prepare_assets.py`（源文件在 `resources/weapon/freedoom_src/` 与 `resources/weapon/fx_src/`，均为原样下载）。
- `src/assets.c` 全部用 nearest 过滤加载像素风视图，`Player_DrawViewModel` 按武器槽取锚点、枪口偏移与闪光尺寸；霰弹枪额外叠加 `fx_muzzle_star` 星形闪光。枪身不再走屏幕空间 PBR shader（`g_viewShader`、法线贴图加载已移除）。
- 视图模型绘制层级移到后处理之后、HUD 之前；`Render_DrawViewModelLayer` 只负责 `Player_DrawShotFeedback()`。

## 三、切枪 bug 修复

- **根因**：旧代码中 `EquipWeapon` 会把 `switchTimer` 设为 0.36 秒且没有任何递减逻辑，而开火/切枪输入要求 `switchTimer ≤ 0.05`，导致拾取后切枪基本无法触发。
- **新方案**：三阶段状态机 —— 收枪 `holstering`（约 0.115s，`equipPhase` 递减到 0）→ `p->weapon = p->switchTarget` → 举枪（`equipPhase` 用约 0.155s 升到 1）。输入与动画解耦，收枪过程中再次请求以最后一次为准（last request wins）；按当前武器槽可取消收枪；未持有武器直接忽略。
- 切枪会取消进行中的装填且不补弹；切到空弹匣的武器在举枪完成后自动开始装填；`R` 手动装填；滚轮按当前槽循环选择。`triggerLatched` 保证举枪完成瞬间不会因按住鼠标而误开火。
- 视图模型在收枪阶段始终绘制旧枪（`p->weapon` 直到收枪结束才切换）。

## 四、射击手感与特效

- **命中顿帧**：击杀（爆头 0.07s / 普通 0.05s）与爆头命中（+0.028s）设置 `g_game.hitStop`，`Game_Update` 按 `simDt` 缩放到 6% 速度一瞬。
- **后坐与视角冲击**：`FireWeapon` 提升 `viewKick`、`kickVelPitch/Yaw`（17.0 / 9.5）、`fovKick`、相机 `roll`（`kickYaw * 0.55`），开火 `cam.fovy = 64 + fovKick`；震屏幅度提高（手枪 0.34、霰弹 1.15、SMG 0.12），击杀时额外震屏。
- **枪口表现**：更亮的枪口火球（`muzzleSize` 提升）、2D 枪身暖色加色、多层枪口烟，霰弹枪叠加 6 角星形闪光；后处理 `post.fs` 枪口提亮按武器区分（霰弹 0.80 / 手枪 0.58 / SMG 0.40）。
- **命中特效**：新增 `GoreSprite` 血花精灵（血贴图主血花 + 两片飞溅血滴，带重力/旋转/淡出），叠加红色血雾粒子；墙面/木面弹孔由凸面三角改为 `DrawBillboardPro` 旋转贴图贴花并带入深度测试；火花数量提升到 5 / 8。
- 相关文件：`src/player.c`、`src/fx.c`、`src/render.c`、`src/game.c`、`src/game.h`。

## 五、其他改动

- `src/hud.c` 简化为复用现有字体（移除按 CJK 范围动态重建字库的实现，消除字体缺字告警），`resources/fonts/ui_glyphs.txt` 已按脚本重新生成（285 字）。
- `src/fx.c` 烟雾粒子（枪口烟 / 命中烟 / 尘土）改用 `fx_smoke.png` 贴图绘制，不再是硬边方块。
- `src/qa_final.c`、`src/qa_harness.c`、`src/qa_isolated.c` 为最小占位（仅满足 `FPS.make` 的源文件列表）；旧内容移至 `resources/dev_archive/`。

## 六、第三方素材与许可

| 来源 | 实际用途 | 许可 |
|---|---|---|
| [Freedoom](https://github.com/freedoom/freedoom) 武器精灵 `pisga0/pisgb0/shtga0/shtgb0/chgga0/chggb0` | 第一人称视图模型与 HUD 武器图标 | BSD-3-Clause（`resources/weapon/freedoom_src/COPYING.md`） |
| [Bullet Decal](https://opengameart.org/content/bullet-decal)（musdasch） | 弹孔贴花 | CC0 |
| [Muzzle Flash particle sheet](https://opengameart.org/content/muzzle-flash-particle-sheet)（leftshoe18） | 枪口星形闪光 | CC0 |
| [Blood splat](https://opengameart.org/content/blood-splat)（TobiasM） | 命中血花精灵贴图 | CC0 |
| [Kenney Particle Pack](https://kenney.nl/assets/particle-pack) | 枪口烟 / 尘土烟雾贴图 | CC0（`resources/weapon/fx_src/kenney/LICENSE.txt`） |
| 原项目字体 ZCOOL KuaiLe / ZCOOL XiaoWei 等 | UI 与 HUD 字体 | 见根目录 `README.md` / `CREDITS.md`（只读） |

每个文件的原始文件名、作者、来源链接与处理方式见 `resources/weapon/fx_src/SOURCES.md`。

## 七、构建与验证

- 正式构建：`mingw32-make config=release_x64` → `bin/Release/FPS.exe`（本轮最后一次构建通过）。
- 逻辑回归（项目外临时 harness）：切枪各场景（收枪/取消/后到优先/未持有拒绝/取消装填/空弹匣自动装填）、dev 各开关、解锁与补满、一击必杀、重开保留开关，共 26 项全部通过。
- 截图回归：`AutoShot` 25 张全流程截图正常；额外 harness 截取三把武器开火/命中、弹孔贴花、dev 面板与 HUD 标记，确认画面无误。

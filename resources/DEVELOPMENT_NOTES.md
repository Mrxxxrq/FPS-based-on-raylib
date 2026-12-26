# 黑曜堡 · 开发交付说明

本项目只改动 `src/` 与 `resources/`，根目录构建文件（`Makefile`、`FPS.make`、`raylib.make`、`build-*.bat`、`.gitignore` 等）保持原样。原地图、敌人 AI、爆头倍率、计分与所有伤害公式保留。所有第三方素材均为现成免费资源，只做裁剪、最近邻缩放、透明通道整理或 9-slice 拉伸，**不做任何程序化绘制**。

---

## 最新一轮：准星、霰弹枪视图、像素风 UI 与字体

### 1. 准星消失修复（`src/player.c` · `Player_DrawShotFeedback`）

- **根因**：旧代码把四段准星线段的坐标直接以 `(0, 0)` 为原点计算（如 `Vector2 a = { i < 2 ? -gap - arm : gap, ... }`），漏加了屏幕中心 `(cx, cy)`，于是准星被画到了屏幕左上角/画面外。霰弹枪的 `gap` 更大，偏移更远，所以看起来“完全没有准星”。
- **修复**：改为方向向量 `kDirX/kDirY` 乘以 `gap` / `gap + arm` 后统一加上 `(cx, cy)`，并在四向刻度之外补上中心点，三把武器都能看到完整准星：
  - 间隙 `gap`：霰弹 11 px（开火散布会继续外扩）、手枪 6 px、冲锋枪 7 px；
  - 臂长 `arm`：霰弹 9 px、手枪 7 px、冲锋枪 6 px；线宽 2.2 px，带 1 px 深色描边 `{5,6,16,215}`；
  - 霰弹用暖金色 `{255,236,196,240}` 区分，手枪/冲锋枪用象牙白 `{242,246,236,232}`；
  - 命中时仍由同一函数绘制 X 形命中标记与击杀标记。

### 2. 霰弹枪第一人称视图（`resources/sprites/view_shotgun*.png`）

- 旧图 `shtga0/shtgb0` 是竖起 / 升降机角度，看起来“枪口朝上”，与第一人称视角不符。
- 改用 Freedoom 的**超级霰弹枪**双管正面帧：待机 `sht2a0.png`（78×56）→ 7× 最近邻放大为 546×392，开火 `sht2b0.png`（90×56）→ 630×392；锚点居中偏下（`kAnchorX[1]=648`、`kAnchorY[1]=826`），枪口偏移与闪光尺寸同步调整（`kMuzzleIdleY[1]=-346`、`kMuzzleFireY[1]=-356`、`kFlashSize[1]=330`）。
- 冲锋枪 `chgga0/chggb0` 放大倍数改为 6×；`pisga0/pisgb0` 保持 6×。生成脚本 `resources/weapon/tools/prepare_assets.py` 同步更新，未使用的旧源帧已删除。

### 3. 像素风 UI（OpenGameArt · Tiny RPG - Dark Dwellers GUI，CC0）

- 新增 10 张像素 UI 贴图（`resources/ui/dd/`，来源与切片边距见同目录 `SOURCES.md`）：9-slice 面板 `panel_a/c/e`、四态按钮条 `btn_a/c/d/e`（每态 96×24）、标题横幅 `header_c/e`、进度条 `bar_a`。
- `src/render.c` 新增两个通用绘制函数：
  - `UI_DrawNineSlice(tex, dst, srcMargin, scale, tint)`：四角原像素不拉伸，四边平铺、中心填充，用于面板；
  - `UI_DrawThreeSlice(tex, src, capL, capR, dst, scale, tint)`：左右端帽保持原样、中段平铺，用于按钮条与横幅。
- 统一调色板（从素材采样）：`kUiDeep{17,19,67}`、`kUiIndigo{51,35,112}`、`kUiLight{107,105,155}`、`kUiGold{244,161,58}`、`kUiPaper{250,236,204}`、`kUiMuted{196,190,228}`、`kUiGreen{150,226,190}`，配合 `ColA(c, alpha)` 控透明度。
- 改造范围：
  - HUD：底部 690..800 深靛蓝底 + 9-slice 面板 + 顶部金色 2px 线；生命/护甲/弹药数值 48px、标签 24px；武器缩略图槽 112×56；低血量脉冲变色；开发者模式下弹药旁用「不限」两字代替旧 `∞`（字体无该字形）。
  - 区域名左侧金色竖条、目标条深靛蓝底 + 金边、交互提示直角框（锁定暗红 / 普通金色）、装填进度条改为金条。
  - 标题 / 帮助 / 暂停 / 阵亡 / 胜利 / 开发者面板全部重排为像素面板 + 按钮条 + 横幅；菜单项用 `btn_a` 第 2 格（高亮橙）或 `btn_c` 第 1 格（常态靛蓝）做 3-slice。
  - 浮动消息、连击与击杀提示字号统一为 24 / 36 / 48 等整数倍。

### 4. 像素字体（Fusion Pixel Font，SIL OFL 1.1）

- 移除旧圆润字体 `ZCOOLKuaiLe-Regular.ttf`、`ZCOOLXiaoWei-Regular.ttf` 及其许可文件，以及尝试过的 Ark Pixel。
- 采用 **Fusion Pixel Font 12px proportional zh_hans**（`resources/fonts/fusion-pixel-12px-proportional-zh_hans.ttf`，TakWolf，SIL OFL 1.1），许可文本 `OFL-FusionPixel.txt` 与 `licenses-fusion/` 的子字体许可一并保留。
- 以 12px 基号加载，`TEXTURE_FILTER_POINT` 采样，`g_fontHud/g_fontBig/g_fontHeading/g_fontTitle` 共用同一图集（`UnloadFont` 只调一次），绘制尺寸全部取 12 的整数倍（24 / 36 / 48 / 60 / 72 / 84 / 96），保持像素锐利。
- `resources/fonts/ui_glyphs.txt` 按 `src/*.c`、`src/*.h` 中出现的非 ASCII 字符重新生成（281 字）。字体加载日志显示 379/380 字形命中，唯一缺失字形为已不再使用的 `∞`。
- HUD 武器图标不再截取 Freedoom 整帧，改用 **Tiny gun icons (16x16)**（congusbongus，CC0，`resources/ui/icons_src/`）：`desert_hawk/seven-seven/mg5000` 镜像后 4× 最近邻放大，居中放入 112×56 画布，脚本仍为 `resources/weapon/tools/prepare_assets.py`。

---

## 一、开发者（作弊）模式

**开启方式**：在标题界面、游戏中或暂停界面，1.6 秒内依次按 `O → K → V` 三次独立按键。游戏中开启会先进入暂停并弹出面板。仅 `STATE_TITLE` 与 `STATE_PLAYING`（转 `STATE_PAUSED`）响应，帮助 / 阵亡 / 通关界面不响应。

| 面板选项 | 行为 |
|---|---|
| 生命不减 | `Player_Damage` 直接忽略敌方伤害 |
| 无限弹药 | 开火不扣弹匣，装填不扣备弹，空弹匣装填瞬间补满；关闭立即恢复真实扣除 |
| 一击必杀 | 任何命中（含 BOSS）伤害提升到 99999 |
| 万能圣印 | 无需真实拾取三枚圣印即可开启铁闸 |
| 解锁全部武器 | 三把枪入库并给满弹匣与备弹 |
| 补满生命与护甲 | 生命、护甲回满 |
| 补满全部弹药 | 现有武器弹匣与备弹补满 |
| 返回游戏 | 回到原状态（游戏中开启的回到暂停，再按 `Esc` 继续） |

- 面板操作：`W / S` 或方向键选择，`Enter` 或 `V` 确认，`Esc` 关闭；打开时模拟冻结，关闭时刷新扳机锁避免误开火。
- 跨重开保留：`Dev_ResetSession()` 只在 `Game_Init()` 调用；重新开始不清开关，退出程序才重置。
- 战绩标记：用过作弊后 `g_game.cheatOrTest = true`，HUD 顶部显示「开发者 · 生命不减 · 无限弹药…」，弹药旁显示「不限」，阵亡 / 胜利界面底部标注「本局使用开发者模式，非正常通关」。纯本地内存状态，无存档、网络或后台。
- 代码位置：`src/dev.c`、`src/game.c`（`DrawDevOverlay`、`Game_DrawOverlay`）、`src/render.c`（状态条）、`src/player.c`（判定）。

## 二、武器美术（上一轮）

上一轮用 Python 程序化绘制的 PBR 武器贴图 / 法线已全部删除，本轮继续只使用现成素材：

| 游戏内贴图 | 来源 | 处理方式 |
|---|---|---|
| `sprites/view_pistol(_fire).png` | Freedoom `pisga0` / `pisgb0` | 6× 最近邻放大 |
| `sprites/view_shotgun(_fire).png` | Freedoom `sht2a0` / `sht2b0` | 7× 最近邻放大（546×392 / 630×392） |
| `sprites/view_smg(_b).png` | Freedoom `chgga0` / `chggb0` | 6× 最近邻放大，两帧交替模拟连发 |
| `ui/weapon_*.png` | Tiny gun icons 16×16 | 镜像 + 4× 放大，居中放入 112×56 |
| `sprites/decal_bullet_hole.png` | OpenGameArt musdasch `bullet_hole.png` | 512→256 缩放 |
| `sprites/fx_blood_splat.png` | OpenGameArt TobiasM `blood_splat.png` | 256×256 |
| `sprites/fx_muzzle_star.png` | OpenGameArt leftshoe18 `muzzleFlash0.png` | 取第 2 格星形，亮度转 alpha |
| `sprites/fx_smoke.png` | Kenney Particle Pack `smoke_05.png` | 128×128 |

- 生成脚本：`python resources/weapon/tools/prepare_assets.py`；源文件在 `resources/weapon/freedoom_src/`、`resources/weapon/fx_src/`、`resources/ui/icons_src/`，均为原样下载。
- `src/assets.c` 以 nearest 过滤加载像素视图；`Player_DrawViewModel` 按武器槽取锚点、枪口偏移与闪光尺寸；视图模型在后处理之后、HUD 之前绘制。

## 三、切枪 bug 修复（上一轮）

- **根因**：旧 `EquipWeapon` 把 `switchTimer` 设为 0.36 秒且永不递减，而开火/切枪要求 `switchTimer ≤ 0.05`，导致切枪几乎无法触发。
- **方案**：三阶段状态机 —— 收枪 `holstering`（约 0.115s）→ 切换 `p->weapon` → 举枪（约 0.155s）；收枪中再次请求以最后一次为准；按当前槽可取消；未持有直接忽略。
- 切枪取消进行中的装填且不补弹；切到空弹匣会在举枪完成后自动装填；滚轮循环切枪；`triggerLatched` 防止举枪完成瞬间误开火。

## 四、射击手感与特效（上一轮）

- 命中顿帧（击杀爆头 0.07s / 普通 0.05s，爆头命中 +0.028s）；后坐力、FOV / 滚转冲击、震屏。
- 枪口火球、2D 加色、多层烟雾，霰弹枪叠加 6 角星形闪光；`post.fs` 枪口提亮按武器区分。
- 血花精灵（`GoreSprite`）+ 血雾粒子；弹孔改为 `DrawBillboardPro` 旋转贴花并参与深度测试。

## 五、第三方素材与许可

| 来源 | 实际用途 | 许可 |
|---|---|---|
| [Freedoom](https://github.com/freedoom/freedoom) `pisga0/pisgb0/sht2a0/sht2b0/chgga0/chggb0` | 第一人称武器视图（待机 / 开火） | BSD-3-Clause（`resources/weapon/freedoom_src/COPYING.md`） |
| [Tiny RPG - Dark Dwellers GUI](https://opengameart.org/content/tiny-rpg-dark-dwellers-gui)（tiopalada） | 像素面板 / 按钮 / 横幅 / 进度条 | CC0（`resources/ui/dd/SOURCES.md`） |
| [Tiny gun icons (16x16)](https://opengameart.org/content/tiny-gun-icons-16x16)（congusbongus） | HUD 武器图标 | CC0（`resources/ui/icons_src/SOURCES.md`） |
| [Bullet Decal](https://opengameart.org/content/bullet-decal)（musdasch） | 弹孔贴花 | CC0 |
| [Muzzle Flash particle sheet](https://opengameart.org/content/muzzle-flash-particle-sheet)（leftshoe18） | 枪口星形闪光 | CC0 |
| [Blood splat](https://opengameart.org/content/blood-splat)（TobiasM） | 血花贴图 | CC0 |
| [Kenney Particle Pack](https://kenney.nl/assets/particle-pack) | 枪口烟 / 尘土烟雾 | CC0（`resources/weapon/fx_src/kenney/LICENSE.txt`） |
| [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)（TakWolf） | 界面 / HUD 字体 | SIL OFL 1.1（`resources/fonts/OFL-FusionPixel.txt`、`licenses-fusion/`） |
| 原项目素材（墙面、敌人、音频等） | 场景与音效 | 见根目录 `CREDITS.md` |

## 六、构建与验证

- 正式构建：`mingw32-make config=release_x64` → `bin/Release/FPS.exe`。
- 逻辑回归（项目外临时 harness）：切枪各场景、dev 各开关、解锁与补满、一击必杀、重开保留开关，共 26 项。
- 截图回归：`-DDEV_CAPTURE` 覆盖三把武器待机 / 开火 / 命中、另两把枪待机、标题 / 帮助 / 暂停 / 阵亡 / 胜利、开发者面板与 HUD 标记等画面；`-DAUTOSHOT` 走完整个关卡流程。

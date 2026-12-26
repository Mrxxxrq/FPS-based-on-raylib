# 黑曜堡 · OBSIDIAN KEEP

一个用 **C99 + raylib 6.2** 写的复古第一人称射击游戏：世界先渲染到 640×400 的低分辨率画布，再经 Bayer 抖动、扫描线、暗角与胶片颗粒后处理放大到 1280×800。玩法节奏向早期 3D 时代靠拢——找钥匙、清房间、捡枪、爆头、闯过铁闸踏入圣所。

> 开发基于 [raylib-quickstart](https://github.com/raylib-extras/raylib-quickstart) 模板，保留其 premake 构建体系与 `resource_dir.h`。

界面与 HUD 统一为像素风：使用 OpenGameArt 的 Dark Dwellers 9-slice 面板 / 四态按钮 / 横幅，搭配 Fusion Pixel 12px 中文像素字体（按 12 的整数倍点采样绘制），与 640×400 低分辨率画面保持一致。

## 玩法一览

- **目标**：夜闯黑曜堡。推开前庭北面的木门进入古堡，在军械库、沉钟礼拜堂、地下墓穴各取得一枚 **黑曜圣印**，再到墓穴最北端按 `E` 升起铁闸，穿过铁闸踏入「黑曜圣所」的传送门即通关。HUD 底部目标条会随进度提示下一步。
- **敌人**：守卫、精锐守卫与审判官（BOSS）共 17 名。会听枪声警觉、按 BFS 距离场寻路、有视线才停下点射；爆头有额外伤害倍率。
- **武器**：手枪、霰弹枪、冲锋枪，各自拥有独立弹匣 / 备弹、后坐力、装填时间与第一人称视图模型。
- **反馈**：命中顿帧、屏幕震动、FOV / 滚转冲击、枪口火球与星形闪光、旋转弹孔贴花、血花精灵与血雾粒子、连击与爆头提示。
- **状态**：标题 → 游戏 → 暂停 / 帮助 / 阵亡 / 胜利；按击杀、命中率、用时与承伤结算得分。

### 操作

| 动作 | 按键 |
|---|---|
| 移动 | `W` `A` `S` `D` |
| 视角 | 鼠标 / 方向键 |
| 开火 | 鼠标左键 |
| 装填 | `R` |
| 切换武器 | `1` 手枪 · `2` 霰弹枪 · `3` 冲锋枪（滚轮也可切换） |
| 下蹲 / 跳跃 | `Ctrl` 或 `C` / `空格` |
| 冲刺 | `Shift` |
| 互动 | `E`（开木门 · 开铁闸 · 推密墙；准星对准时出现提示） |
| 暂停 | `Esc` |
| 截图 | `F12` → `screenshots/obsidian_keep_XX.png` |

### 武器

| 武器 | 弹匣 / 备弹 | 伤害 | 射速 | 弹药 | 特性 |
|---|---|---|---|---|---|
| 手枪 | 12 / 96 | 22 | 0.33 s 半自动 | 子弹 | 爆头 ×2.6，中距离最稳，开局自带 |
| 霰弹枪 | 6 / 36 | 11 × 8 弹丸 | 0.80 s | 霰弹 | 近距离爆发，爆头 ×1.7，军械库拾取 |
| 冲锋枪 | 32 / 160 | 13 | 0.085 s 全自动 | 子弹 | 弹道散布大，压制用，爆头 ×2.0，密室拾取 |

### 敌人

| 敌人 | 生命 | 伤害 | 点射 | 得分 | 备注 |
|---|---|---|---|---|---|
| 守卫 | 48 | 15 | 2 发 / 1.55 s | 100 | 灰蓝制服，数量最多 |
| 精锐守卫 | 84 | 19 | 3 发 / 1.30 s | 250 | 暗红制服，反应更快 |
| 审判官（BOSS） | 380 | 23 | 5 发 / 1.10 s | 1000 | 礼拜堂，体型 1.72×，近距离压制力最强 |

### 关卡区域

一张 40×36 的手工网格地图（`resources/maps/castle.map`，一格 = 2.2 m），按所在格自动显示区域名：

| 区域 | 位置 | 内容 |
|---|---|---|
| 黑曜前庭 | 南侧出生点 | 起点、火盆、长椅、3 名守卫；北面木门通往大厅 |
| 军械库 | 西翼 | 霰弹枪、护甲、第 1 枚圣印；最西端密墙后可推开密室（冲锋枪） |
| 古堡大厅 | 中部 | 柱厅 + 高台，2 守卫 + 1 精锐 |
| 沉钟礼拜堂 | 东翼 | 彩色花窗与烛台，审判官 BOSS + 2 守卫 + 1 精锐，祭坛旁第 2 枚圣印 |
| 地下墓穴 | 北侧 | 石棺、立柱，2 精锐 + 3 守卫，第 3 枚圣印；最北端铁闸 |
| 黑曜圣所 | 最北 | 铁闸后的终点房间，传送门触发胜利 |

## 开发者（作弊）模式

在标题界面、游戏中或暂停界面 **1.6 秒内依次按 `O → K → V`** 打开开发者面板（游戏中开启会先暂停）。`W / S` 或方向键选择，`Enter` 或 `V` 确认，`Esc` 关闭。

| 选项 | 效果 |
|---|---|
| 生命不减 | 忽略全部敌方伤害 |
| 无限弹药 | 开火不扣弹匣，装填不耗备弹，空弹匣直接补满 |
| 一击必杀 | 任意命中造成 99999 伤害（对 BOSS 同样生效） |
| 万能圣印 | 不拾取圣印也可升起铁闸 |
| 解锁全部武器 | 三把枪入库并补满满弹匣与备弹 |
| 补满生命与护甲 | 生命、护甲回满 |
| 补满全部弹药 | 现有武器弹匣与备弹回满 |
| 返回游戏 | 关闭面板回到原状态 |

- 开关在同一进程内重开游戏后保留，重新启动程序后重置。
- 使用过作弊的对局会在 HUD 顶部显示绿色状态条（如「开发者 · 无限弹药」），弹药旁显示「不限」，结算标记为「非正常通关」。
- 实现位于 `src/dev.c`、`src/game.c`、`src/player.c`、`src/render.c`，纯本地内存状态，无网络与后台行为。

## 构建

需要 MinGW-w64 GCC（推荐 [w64devkit](https://github.com/skeeto/w64devkit/releases)）或 Visual Studio 2022/2026，以及随模板附带的 raylib 6.2。

**MinGW-w64（已带生成好的 makefile，可直接构建）**

```bash
mingw32-make config=release_x64
# 产物：bin/Release/FPS.exe
```

**Visual Studio 2022 / 2026**

```bat
build-VisualStudio2022.bat
:: 之后打开 build/ 下生成的 .sln 编译运行
```

**重新生成工程文件（可选）**

```bat
build-MinGW-W64.bat
:: 会在 build/ 重新生成 makefile 并清理，随后再执行 mingw32-make config=release_x64
```

运行时 `SearchAndSetResourceDir("resources")` 会把工作目录切到 `resources/`，所以从仓库根目录或 `bin/Release/` 启动均可。

## 目录结构

```
FPS/
├─ src/                     C99 源码
│  ├─ main.c                入口：建窗口 → 定位资源 → 主循环
│  ├─ resource_dir.h        raylib-quickstart 模板自带
│  ├─ game.h                共享头：常量、枚举、结构体、全局与函数原型
│  ├─ assets.c              贴图 / 字体 / 音效 / 音乐 / 着色器加载
│  ├─ world.c               地图解析、网格批处理、碰撞、射线、距离场、烘焙光照
│  ├─ level.c               火把、道具、拾取物、敌人布点与关卡重建
│  ├─ player.c              移动 / 武器 / 拾取 / 互动 / 视图模型 / 准星与命中反馈
│  ├─ enemy.c               三种敌人 AI、BFS 寻路、帧选择、射击与硬直
│  ├─ fx.c                  粒子、曳光、血花、弹孔、消息、拾取物
│  ├─ render.c              世界与精灵渲染、后处理、HUD
│  ├─ game.c                状态机、菜单与叠加层、计分、开发者面板
│  ├─ dev.c                 开发者模式开关与输入
│  ├─ hud.c                 字体辅助
│  └─ autoshot.c            仅 -DAUTOSHOT 编译的自动截图脚本
├─ resources/               运行时素材
│  ├─ textures/ sprites/ ui/ sky/ shaders/ maps/ fonts/ audio/
│  ├─ weapon/               武器与特效素材源（Freedoom / OpenGameArt / Kenney）及适配脚本
│  └─ DEVELOPMENT_NOTES.md  本轮开发说明、素材来源与许可
├─ screenshots/             F12 与自动截图输出（未纳入版本库）
├─ build/ bin/ obj/         premake 工程与编译产物
└─ Makefile / FPS.make / raylib.make / build-*.bat
```

## 素材与许可

世界贴图、敌人精灵、音效、地图、着色器与全部代码均为项目原创或 CC0 素材；武器第一人称视图、HUD 图标与战斗特效来自现成第三方免费素材（只做裁剪、缩放、透明通道整理，不做程序化绘制）：

| 来源 | 用途 | 许可 |
|---|---|---|
| [Freedoom](https://github.com/freedoom/freedoom) 武器精灵 `pisga0/pisgb0/sht2a0/sht2b0/chgga0/chggb0` | 第一人称视图模型（手枪、双管霰弹枪、冲锋枪及开火帧） | BSD-3-Clause |
| [Tiny RPG - Dark Dwellers GUI](https://opengameart.org/content/tiny-rpg-dark-dwellers-gui)（tiopalada） | 像素风 9-slice 面板、四态按钮、标题横幅、进度条（`resources/ui/dd/`） | CC0 |
| [Tiny gun icons (16x16)](https://opengameart.org/content/tiny-gun-icons-16x16)（congusbongus） | HUD 武器图标（`resources/ui/icons_src/`） | CC0 |
| [Bullet Decal](https://opengameart.org/content/bullet-decal)（musdasch） | 弹孔贴花 | CC0 |
| [Muzzle Flash particle sheet](https://opengameart.org/content/muzzle-flash-particle-sheet)（leftshoe18） | 枪口星形闪光 | CC0 |
| [Blood splat](https://opengameart.org/content/blood-splat)（TobiasM） | 血花精灵贴图 | CC0 |
| [Kenney Particle Pack](https://kenney.nl/assets/particle-pack) | 枪口烟 / 尘土烟雾 | CC0 |
| [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)（缝合像素字体 12px 比例版，TakWolf） | 界面与 HUD 字体（中文 + 拉丁全字集，`resources/fonts/`） | SIL OFL 1.1 |
| 原项目素材（墙面、敌人、音频等） | 场景与音效 | 见 `resources/DEVELOPMENT_NOTES.md` |

素材源文件与适配脚本在 `resources/weapon/` 与 `resources/ui/`，逐项许可与加工方式见 `resources/weapon/fx_src/SOURCES.md`、`resources/weapon/freedoom_src/COPYING.md`、`resources/ui/dd/SOURCES.md`、`resources/ui/icons_src/SOURCES.md` 与 `resources/DEVELOPMENT_NOTES.md`。所有第三方素材只做裁剪、最近邻缩放、透明通道整理或 9-slice 拉伸，不进行程序化绘制。

## 致谢

- [raylib](https://github.com/raysan5/raylib) — 简单好用的游戏编程库
- [raylib-quickstart](https://github.com/raylib-extras/raylib-quickstart) — 项目模板与 `resource_dir.h`
- [Freedoom](https://freedoom.github.io/) — 开源 Doom 风格素材
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) — 中文像素字体
- OpenGameArt 与 Kenney 的素材作者们（tiopalada、congusbongus、musdasch、leftshoe18、TobiasM 等）

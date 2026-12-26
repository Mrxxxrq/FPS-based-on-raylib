# 黑曜堡 · OBSIDIAN KEEP

一个用 **C99 + raylib 6.2** 写的复古第一人称射击游戏：世界先渲染到 640×400 的低分辨率画布，再经 Bayer 抖动、扫描线、暗角与胶片颗粒后处理放大到 1280×800。玩法节奏向早期 3D 时代靠拢——找钥匙、清房间、捡枪、爆头、闯过铁闸踏入圣所。

> 开发基于 [raylib-quickstart](https://github.com/raylib-extras/raylib-quickstart) 模板，保留其 premake 构建体系与 `resource_dir.h`。

界面与 HUD 统一为像素风：使用 OpenGameArt 的 Dark Dwellers 9-slice 面板 / 四态按钮 / 横幅，搭配 Fusion Pixel 12px 中文像素字体（按 12 的整数倍点采样绘制），与 640×400 低分辨率画面保持一致。

场景材质取自 ambientCG 的 1K CC0 写实材质（砖石、石板、木地板、金属板、地毯等，经过 mipmap + 双线性采样），并以 40×36 手工地图重建为「前庭 → 大厅 → 军械库 / 礼拜堂 → 石阶 → 圣所」的连贯关卡；箱子、油桶、长椅均可打碎并掉落补给。音效全部换成 OpenGameArt 的现成素材（枪声、按地面材质区分的脚步、敌人受击 / 惨叫 / 死亡声等）。

## 玩法一览

- **目标**：夜闯黑曜堡。从黑曜前庭沿走廊推开木门进入圆厅，在军械库、沉钟礼拜堂、大厅西南高台各取得一枚 **黑曜圣印**，再到大厅北侧石阶顶按 `E` 升起铁闸，穿过铁闸踏入「黑曜圣所」的传送门即通关。HUD 底部目标条会随进度提示下一步。
- **敌人**：守卫、精锐守卫与审判官（BOSS）共 14 名，分布在大厅、军械库、礼拜堂与圣所。会听枪声警觉、按 BFS 距离场寻路、有视线才停下点射；爆头有额外伤害倍率。
- **武器**：手枪（开局自带）、霰弹枪（礼拜堂祭坛前）、冲锋枪（军械库西侧枪架）；各自拥有独立弹匣 / 备弹、后坐力、装填时间与第一人称视图模型。
- **可破坏场景**：木箱（40 HP）、油桶（32 HP）、教堂长椅（70 HP）被子弹击中会震颤，打碎后溅出对应材质的碎片（木屑 / 金属火花 / 石渣）并在地上掉落补给；叠放的木箱底层被打碎时，上层会落到地面。
- **反馈**：命中顿帧、屏幕震动、FOV / 滚转冲击、枪口火球与星形闪光、旋转弹孔贴花、血花精灵与血雾粒子、连击与爆头提示。
- **音效**：手枪 / 霰弹枪 / 冲锋枪 / 敌人枪声各不相同；脚步按脚下材质分为石质、木质、地毯三组各 4 个变体；敌人警觉、受击、死亡与审判官低吼均有独立音效。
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
| 互动 | `E`（开木门 · 开铁闸；准星对准时出现提示） |
| 暂停 | `Esc` |
| 截图 | `F12` → `screenshots/obsidian_keep_XX.png` |

### 武器

| 武器 | 弹匣 / 备弹 | 伤害 | 射速 | 弹药 | 特性 |
|---|---|---|---|---|---|
| 手枪 | 12 / 96 | 22 | 0.33 s 半自动 | 子弹 | 爆头 ×2.6，中距离最稳，开局自带 |
| 霰弹枪 | 6 / 36 | 11 × 8 弹丸 | 0.80 s | 霰弹 | 近距离爆发，爆头 ×1.7，礼拜堂祭坛前拾取 |
| 冲锋枪 | 32 / 160 | 13 | 0.085 s 全自动 | 子弹 | 弹道散布大，压制用，爆头 ×2.0，军械库西侧拾取 |

### 敌人

| 敌人 | 生命 | 伤害 | 点射 | 得分 | 备注 |
|---|---|---|---|---|---|
| 守卫 | 48 | 15 | 2 发 / 1.55 s | 100 | 灰蓝制服，数量最多 |
| 精锐守卫 | 84 | 19 | 3 发 / 1.30 s | 250 | 暗红制服，反应更快 |
| 审判官（BOSS） | 380 | 23 | 5 发 / 1.10 s | 1000 | 黑曜圣所，体型 1.72×，近距离压制力最强 |

### 关卡区域

一张 40×36 的手工网格地图（`resources/maps/castle.map`，一格 = 2.2 m），按所在格自动显示区域名：

| 区域 | 位置 | 内容 |
|---|---|---|
| 黑曜前庭 | 南侧出生房（木地板） | 起点、壁灯、木箱 / 油桶、少量补给；北面走廊尽头是通往大厅的木门 |
| 前庭走廊 | 前庭与大厅之间 | 2 格宽石砖走廊，两侧火把 |
| 古堡大厅 | 中央圆厅（石板地 + 红地毯） | 4 根石柱、4 座火盆、8 面壁灯，5 名敌人（含 1 精锐）；西南高台放第 3 枚圣印；西、东、南三面通向各翼，北面是通往石阶的开口 |
| 军械库 | 西翼（西走廊，木地板） | 枪匠工作台、圣印台（第 2 枚圣印）、**冲锋枪枪架**与冲锋枪弹药、护甲、木箱堆、油桶，2 名守卫 |
| 沉钟礼拜堂 | 东翼（东走廊，石砖地） | 北墙两扇彩窗 + 冷色月光、祭坛（第 1 枚圣印）、4 张可破坏长椅、霰弹枪、2 名精锐 + 2 名守卫 |
| 圣所石阶 | 大厅正北 | 2 格宽石阶（`=` 台阶材质）通向铁闸，两侧火把 |
| 黑曜圣所 | 最北（深色岩壁） | 铁闸后的终点竞技场：4 座火盆 / 壁灯、2 根暗岩柱、审判官 + 2 精锐，传送门触发胜利 |

### 破坏与掉落

- 准星对准木箱 / 油桶 / 长椅开火即可削减其耐久，受击时物体会短暂抖动；耐久归零后物体会碎成对应材质的粒子并留下烟尘。
- 木箱掉落：子弹、绷带、霰弹（已拥有霰弹枪时）、冲锋枪弹药（已拥有冲锋枪时），或护甲 / 治疗药剂。
- 油桶掉落：子弹、绷带或护甲；教堂长椅掉落护甲或治疗药剂。
- 掉落物直接落在被破坏物所在位置，会自动避开墙体；只有存活（未被破坏）的物件才会阻挡移动、子弹与寻路。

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
│  ├─ textures/SOURCES.md   世界材质的 ambientCG assetId、来源与许可
│  ├─ audio/SOURCES.md      全部音效的 OpenGameArt 来源、作者、许可与截取范围
│  ├─ DEVELOPMENT_GUIDE.md  开发与交接文档：架构、每帧调用链、全部函数索引、数值与扩展指南
│  └─ DEVELOPMENT_NOTES.md  各轮开发说明、素材来源与许可
├─ screenshots/             F12 与自动截图输出（未纳入版本库）
├─ build/ bin/ obj/         premake 工程与编译产物
└─ Makefile / FPS.make / raylib.make / build-*.bat
```

## 素材与许可

全部素材均来自现成免费资源（CC0 为主，个别为 CC-BY 3.0 / OGA-BY / BSD-3-Clause / SIL OFL），只做裁剪、缩放、转码、透明通道整理或 9-slice 拉伸，**没有任何程序化绘制或 AI 生成内容**：

| 来源 | 用途 | 许可 |
|---|---|---|
| [ambientCG](https://ambientcg.com) 1K-JPG 材质（Bricks108A、Bricks068、Bricks094、Bricks061、Rock030、Planks037A、MetalPlates006、PavingStones046/047/050/125A/128、WoodFloor041/043、Carpet013） | 墙面、地板、石阶、天花板、木箱、油桶、长椅等世界材质（`resources/textures/`，逐项对应见 `resources/textures/SOURCES.md`） | CC0 |
| [Weathered Wood Door](https://opengameart.org/content/weathered-wood-door)（leeornet） | 木门 `door_wood.png`（实拍古木门，缩放转 PNG） | **CC-BY 3.0**（署名见 `resources/textures/SOURCES.md`） |
| [Medieval Wooden Door](https://opengameart.org/content/medieval-wooden-door)（saroman） | 铁闸巨门 `door_gate.png`（实拍铁箍木门，裁切缩放并压暗） | **CC-BY 3.0**（署名见 `resources/textures/SOURCES.md`） |
| [Gothic Window Tileset](https://opengameart.org/content/gothic-window-tileset)（shoehorn） | 礼拜堂北墙彩窗 `window_gothic.png` | CC0 |
| [Gunshot Sounds](https://opengameart.org/content/gunshot-sounds)（tabasco） | 手枪 / 霰弹枪 / 冲锋枪枪声 | CC0 |
| [The Free Firearm Sound Library](https://opengameart.org/content/the-free-firearm-sound-library)（bart） | 敌人步枪声 | CC0 |
| [100 CC0 SFX #2](https://opengameart.org/content/100-cc0-sfx-2)（rubberduck） | 木地板脚步、开门 / 铁闸、命中、拾取、切枪等界面音效 | CC0 |
| [75 CC0 breaking / falling / hit SFX](https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx)（rubberduck） | 木箱 / 油桶破碎、子弹打墙材质声 | CC0 |
| [Monster Sound Effects Pack](https://opengameart.org/content/monster-sound-effects-pack)（ogrebane） | 敌人警觉 / 受击 / 死亡 / 审判官低吼 | CC0 |
| [Grunts of male death and pain](https://opengameart.org/content/grunts-male-death-and-pain)（thebardofblasphemy） | 玩家受伤声 | CC0 |
| [Gun reload sounds](https://opengameart.org/content/gun-reload-sounds)（springyspringo） | 装填 / 霰弹枪上膛 | CC0 |
| [Door Lock Sounds](https://opengameart.org/content/door-lock-sounds)（cough-e） | 木门开启 | CC0 |
| [Footsteps Leather, Cloth, Armor](https://opengameart.org/content/footsteps-leather-cloth-armor)（haeldb） | 红地毯脚步 `step_carpet1..4` | OGA-BY 3.0 / CC0 双许可 |
| [Footsteps on different surfaces](https://opengameart.org/content/footsteps-on-different-surfaces)（congusbongus；音频源于 freesound 的 swuing 与 ceberation） | 石质脚步 `step_stone1..4` | **CC-BY 3.0**（署名见 `resources/audio/SOURCES.md`） |
| [Freedoom](https://github.com/freedoom/freedoom) 武器精灵 `pisga0/pisgb0/sht2a0/sht2b0/chgga0/chggb0` | 第一人称视图模型（手枪、双管霰弹枪、冲锋枪及开火帧） | BSD-3-Clause |
| [Tiny RPG - Dark Dwellers GUI](https://opengameart.org/content/tiny-rpg-dark-dwellers-gui)（tiopalada） | 像素风 9-slice 面板、四态按钮、标题横幅、进度条（`resources/ui/dd/`） | CC0 |
| [Tiny gun icons (16x16)](https://opengameart.org/content/tiny-gun-icons-16x16)（congusbongus） | HUD 武器图标（`resources/ui/icons_src/`） | CC0 |
| [Bullet Decal](https://opengameart.org/content/bullet-decal)（musdasch） | 弹孔贴花 | CC0 |
| [Muzzle Flash particle sheet](https://opengameart.org/content/muzzle-flash-particle-sheet)（leftshoe18） | 枪口星形闪光 | CC0 |
| [Blood splat](https://opengameart.org/content/blood-splat)（TobiasM） | 血花精灵贴图 | CC0 |
| [Kenney Particle Pack](https://kenney.nl/assets/particle-pack) | 枪口烟 / 尘土烟雾 | CC0 |
| [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)（缝合像素字体 12px 比例版，TakWolf） | 界面与 HUD 字体（中文 + 拉丁全字集，`resources/fonts/`） | SIL OFL 1.1 |
| 原项目素材（部分氛围与界面音效、天空等） | 场景与音效（本轮未改动部分） | 见 `resources/DEVELOPMENT_NOTES.md` |

逐项映射、加工方式与完整署名见 `resources/textures/SOURCES.md`、`resources/audio/SOURCES.md`、`resources/weapon/fx_src/SOURCES.md`、`resources/weapon/freedoom_src/COPYING.md`、`resources/ui/dd/SOURCES.md`、`resources/ui/icons_src/SOURCES.md` 与 `resources/DEVELOPMENT_NOTES.md`。

## 致谢

- [raylib](https://github.com/raysan5/raylib) — 简单好用的游戏编程库
- [raylib-quickstart](https://github.com/raylib-extras/raylib-quickstart) — 项目模板与 `resource_dir.h`
- [ambientCG](https://ambientcg.com) — CC0 写实材质库
- [Freedoom](https://freedoom.github.io/) — 开源 Doom 风格素材
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) — 中文像素字体
- OpenGameArt 与 Kenney 的素材作者们（tiopalada、congusbongus、musdasch、leftshoe18、TobiasM、tabasco、bart、rubberduck、ogrebane、thebardofblasphemy、springyspringo、cough-e、haeldb、swuing、ceberation、shoehorn 等）

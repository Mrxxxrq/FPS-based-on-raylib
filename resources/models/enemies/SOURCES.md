# 3D 僵尸模型来源与许可（v2.4）

本目录的 5 个 GLB 全部来自 **vinish.dev** 的免费 3D 模型库《Free Zombie 3D Models》：

- 来源页面：https://vinish.dev/free-3d-models/zombies
- 作者 / 版权：**vinish.dev**（https://vinish.dev/free-3d-models/）
- 许可：**Creative Commons Attribution 4.0 International（CC BY 4.0）** — https://creativecommons.org/licenses/by/4.0/
- 页面说明：可免费用于个人 / 商业游戏，可修改、可再分发；唯一条件是署名。页面每张模型卡提供标准署名行（见下）。

| 本目录文件 | 原模型 / 原始下载 | 标准署名（Credit） |
|---|---|---|
| `walker.glb` | Zombie Walker — https://vinish-models.pages.dev/zombies/zombie-walker.glb | `"Zombie Walker" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0` |
| `runner.glb` | Zombie Runner — https://vinish-models.pages.dev/zombies/zombie-runner.glb | `"Zombie Runner" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0` |
| `brute.glb` | Zombie Brute — https://vinish-models.pages.dev/zombies/zombie-brute.glb | `"Zombie Brute" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0` |
| `bloated.glb` | Bloated Zombie — https://vinish-models.pages.dev/zombies/zombie-bloated.glb | `"Bloated Zombie" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0` |
| `rotten.glb` | Rotten Zombie — https://vinish-models.pages.dev/zombies/zombie-rotten.glb | `"Rotten Zombie" by vinish.dev (https://vinish.dev/free-3d-models/), CC BY 4.0` |

游戏里的 `abomination`（腐潮暴君，BOSS）复用 `brute.glb`（游戏内放大 1.65 倍、改 tints），署名同 Zombie Brute。

## 我们做过的修改（按 CC BY 4.0 需要说明）

1. **贴图格式重编码**：原 GLB 的贴图是内嵌 JPEG（9 张，rotten 为 7 张）。本仓库随附的 raylib 构建默认关闭了 JPG 解码（`SUPPORT_FILEFORMAT_JPG 0`），直接 `LoadModel` 会报 `IMAGE: Data format not supported`、模型无贴图。因此用 `enemy_assets_review/tools/glb_jpeg_to_png.py` 把每张内嵌 JPEG 无损解码后存为 PNG，并重写 GLB 的 `images / bufferViews / buffers.byteLength`；**几何、UV、骨骼、蒙皮权重、动画关键帧未改动**。
2. **未修改**：网格、骨骼、8 条动画（`Idle / Walk / Run / Attack / Bite / Hit / Death / Scream`，60 fps 采样）与 UV 均保持原样。模型朝 +Z、脚底在 y=0、单位为米（与原始 GLB 一致）。
3. 游戏内只选择使用其中的 `Idle / Walk / Run / Attack / Bite / Hit / Death`（`Scream` 暂未触发）；缩放 / 色调在 `resources/defs/enemies.json` 与引擎里做乘法，不改模型文件。
4. 原始 JPEG 版下载保留在 `enemy_assets_review/vinish/`（用于溯源，不参与运行时）。

## 许可原文位置

- 页面许可说明：https://vinish.dev/free-3d-models/zombies （“All assets are made by vinish.dev and released under Creative Commons Attribution 4.0.”；页面底部的 licence / credit 段）
- 版权汇总：https://vinish.dev/free-3d-game-assets
- CC BY 4.0 法条：https://creativecommons.org/licenses/by/4.0/legalcode

> 使用 / 分发游戏时请保留以上署名（README 的「素材与许可」表与游戏结尾的致谢文本里也列出）。

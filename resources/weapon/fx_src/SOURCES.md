# 第三方特效素材来源（原样下载，仅做裁剪 / 缩放 / 透明通道整理）

| 本地文件 | 原始文件 | 作者 | 来源 | 许可 | 游戏内用途 |
|---|---|---|---|---|---|
| `bullet_hole.png` | `bullet_hole.png`（512×512） | musdasch | https://opengameart.org/content/bullet-decal | CC0 | 墙面/木面弹孔贴花 → `sprites/decal_bullet_hole.png`（256×256） |
| `muzzleFlash0.png` | `muzzleFlash0.png`（512×128，4 格） | leftshoe18 | https://opengameart.org/content/muzzle-flash-particle-sheet | CC0 | 取第 2 格 128×128 星形，亮度转 alpha，白色 RGB → `sprites/fx_muzzle_star.png` |
| `blood_splat.png` | `blood_splat.png` | TobiasM（twitter.com/TobiasM_Dev） | https://opengameart.org/content/blood-splat | CC0 | 命中/击杀血花贴图 → `sprites/fx_blood_splat.png`（256×256） |
| `kenney/smoke_05.png` | Particle Pack `smoke_05.png`（512×512） | Kenney Vleugels (kenney.nl) | https://kenney.nl/assets/particle-pack | CC0（见 `kenney/LICENSE.txt`） | 枪口烟 / 尘土 / 命中烟，白色 RGB + 提亮 alpha → `sprites/fx_smoke.png`（128×128） |

武器第一人称视图与 HUD 图标的来源（Freedoom，BSD-3-Clause）见 `../freedoom_src/COPYING.md`。

以上文件全部原样保存，未重绘。运行 `python resources/weapon/tools/prepare_assets.py` 可从这些源文件重建所有运行时贴图。

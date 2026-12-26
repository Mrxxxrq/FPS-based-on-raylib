# HUD 武器图标来源

| 本地文件 | 原始名称 | 用途 |
|---|---|---|
| `desert_hawk.png` | `desert_hawk.png`（13×10） | 手枪 HUD 图标 |
| `seven-seven.png` | `seven-seven.png`（13×9） | 霰弹枪 HUD 图标 |
| `mg5000.png` | `mg5000.png`（17×8） | 冲锋枪 HUD 图标 |

- **来源**：Tiny gun icons (16x16)，作者 congusbongus — <https://opengameart.org/content/tiny-gun-icons-16x16>
- **许可**：CC0 1.0
- **加工方式**：`resources/weapon/tools/prepare_assets.py` 将三个图标水平镜像后按 4× 最近邻放大，居中放入 112×56 透明画布，输出为 `resources/ui/weapon_pistol.png`、`weapon_shotgun.png`、`weapon_smg.png`；未重绘。

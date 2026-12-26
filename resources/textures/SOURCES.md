# 世界贴图来源与许可（textures/）

本目录下的世界材质全部来自 **ambientCG**（https://ambientcg.com）的 CC0 1K-JPG 材质包，以及 OpenGameArt 的一张彩色玻璃花窗贴图。只做 Lanczos 缩放、裁切、JPEG→PNG 转码与上下堆叠平铺，**不做任何程序化绘制**。

ambientCG 素材均为 **CC0 1.0 Universal（公有领域奉献）**，无需署名；此处仍列出 assetId 方便溯源与复现。

| 游戏内文件 | ambientCG assetId | 尺寸 | 处理 |
|---|---|---|---|
| `wall_stone.png` | Bricks108A | 512×512 | Lanczos 缩放 |
| `wall_stone_rough.png` | Bricks068 | 512×512 | Lanczos 缩放 |
| `wall_brick.png` | Bricks094 | 512×512 | Lanczos 缩放 |
| `wall_dark.png` | Bricks061 | 512×512 | Lanczos 缩放 |
| `wall_cursed.png` | Rock030 | 512×512 | Lanczos 缩放 |
| `wall_secret.png` | Bricks094 | 512×512 | Lanczos 缩放 |
| `door_wood.png` | Planks037A | 512×1024 | 缩放为 512×512 后上下堆叠两次（门格 2 段墙高） |
| `door_gate.png` | MetalPlates006 | 512×1024 | 同上 |
| `floor_cobble.png` | PavingStones050 | 512×512 | Lanczos 缩放 |
| `floor_flag.png` | PavingStones047 | 512×512 | Lanczos 缩放 |
| `floor_step.png` | PavingStones046 | 512×512 | Lanczos 缩放（石阶 `=` 专用） |
| `floor_wood.png` | WoodFloor043 | 512×512 | Lanczos 缩放 |
| `floor_wood_dark.png` | WoodFloor041 | 512×512 | Lanczos 缩放 |
| `floor_tile.png` | PavingStones128 | 512×512 | Lanczos 缩放 |
| `floor_crypt.png` | PavingStones050 | 512×512 | Lanczos 缩放 |
| `floor_carpet.png` | Carpet013 | 512×512 | Lanczos 缩放 |
| `ceil_wood.png` | WoodFloor041 | 512×512 | Lanczos 缩放 |
| `ceil_stone.png` | PavingStones125A | 512×512 | Lanczos 缩放 |
| `crate.png` | Planks037A | 256×256 | Lanczos 缩放 |
| `barrel.png` | MetalPlates006 | 256×256 | Lanczos 缩放 |

非 ambientCG 素材：

| 游戏内文件 | 来源 | 作者 | 许可 | 处理 |
|---|---|---|---|---|
| `window_gothic.png` | [Gothic Window Tileset](https://opengameart.org/content/gothic-window-tileset)（OpenGameArt，`example_image.png`） | shoehorn | CC0 | 裁切两块尖拱花窗（`688,10–1350,604` 与 `1420,662–2074,1266`）后并排缩放到 512×1024 |

其余贴图（敌人精灵、拾取物、手部 / 武器、UI、天空等）来源见 `resources/sprites/`、`resources/ui/`、`resources/weapon/` 与 `resources/DEVELOPMENT_NOTES.md`；本轮的素材不来自任何 AI 生成或自绘。

运行时 `src/assets.c` 用 mipmap + 双线性过滤加载这些 512 贴图，并设置 `TEXTURE_WRAP_REPEAT` 以便平铺。

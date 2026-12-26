# 世界贴图来源与许可（textures/）

本目录下的世界材质来自 **ambientCG**（https://ambientcg.com）的 CC0 1K-JPG 材质包，以及 OpenGameArt 的彩色玻璃花窗与两张实拍古门照片（CC0 / CC-BY 3.0，已署名）。只做 Lanczos 缩放、裁切、调色、JPEG→PNG 转码，**不做任何程序化绘制**。

ambientCG 素材均为 **CC0 1.0 Universal（公有领域奉献）**，无需署名；此处仍列出 assetId 方便溯源与复现。

| 游戏内文件 | ambientCG assetId | 尺寸 | 处理 |
|---|---|---|---|
| `wall_stone.png` | Bricks108A | 512×512 | Lanczos 缩放 |
| `wall_stone_rough.png` | Bricks068 | 512×512 | Lanczos 缩放 |
| `wall_brick.png` | Bricks094 | 512×512 | Lanczos 缩放 |
| `wall_dark.png` | Bricks061 | 512×512 | Lanczos 缩放 |
| `wall_cursed.png` | Rock030 | 512×512 | Lanczos 缩放 |
| `wall_secret.png` | Bricks094 | 512×512 | Lanczos 缩放 |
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
| `door_wood.png` | [Weathered Wood Door](https://opengameart.org/content/weathered-wood-door)（OpenGameArt，`wood_door_01.png`） | leeornet | **CC-BY 3.0** | 原图 512×1024（恰好 1:2，对应门格 2.2 m × 4.4 m 墙面），Lanczos 缩放转 PNG |
| `door_gate.png` | [Medieval Wooden Door](https://opengameart.org/content/medieval-wooden-door)（OpenGameArt，`WoodenDoor.jpg`） | saroman | **CC-BY 3.0** | 裁切整扇带铁箍石门板（`425,470–1775,3170`）→ 512×1024；压暗并略偏冷色，作为铁闸后方古老巨门 |

> 署名要求（CC-BY 3.0）：`door_wood.png` 原作 © leeornet，`door_gate.png` 原作 © saroman，均来自 OpenGameArt.org，已按许可裁剪 / 缩放 / 调色后用于本项目。

其余贴图（敌人精灵、拾取物、手部 / 武器、UI、天空等）来源见 `resources/sprites/`、`resources/ui/`、`resources/weapon/` 与 `resources/DEVELOPMENT_NOTES.md`；本轮的素材不来自任何 AI 生成或自绘。

运行时 `src/assets.c` 用 mipmap + 双线性过滤加载这些 512 贴图，并设置 `TEXTURE_WRAP_REPEAT` 以便平铺。

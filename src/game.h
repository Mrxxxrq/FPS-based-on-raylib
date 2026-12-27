/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 全局公共头文件（game.h）
 * =============================================================================
 *
 *  本文件是整个工程的唯一公共接口：所有常量、枚举、全局数据结构以及各模块
 *  对外暴露的函数原型都在这里声明。整个游戏是单线程的 C99 + raylib 程序，
 *  模块之间不通过回调 / 虚表解耦，而是通过这里的全局变量（g_*）与函数直接
 *  协作，因此只要顺着本文件的声明即可找到任何功能的实现位置。
 *
 *  数据流总览（每帧）：
 *
 *    main.c 的帧循环
 *      └─ Game_Update(dt)                     game.c  状态机 / 输入 / 各系统更新
 *           ├─ 按 g_game.state 分支：标题 / 帮助 / 暂停 / 阵亡 / 胜利菜单
 *           └─ STATE_PLAYING 时：
 *                Player_Update(dt)             player.c  移动 / 跳跃 / 下蹲 / 开火 / 交互
 *                  ├─ World_MoveActor / World_BlockedAt    world.c 碰撞与滑动
 *                  ├─ FireWeapon → World_RaycastEx        命中（墙 / 地板 / 道具）
 *                  │                 ├─ Enemy_Raycast     命中敌人
 *                  │                 └─ World_DamageProp  破坏道具并掉落
 *                  ├─ Player_ProbeInteraction / Player_Interact（E 开门 / 开铁闸）
 *                  └─ StepSoundAt → Assets_PlaySfxPitch   按地面材质播放脚步
 *                Enemy_UpdateAll(dt)           enemy.c   警觉 / 寻路 / 攻击结算 / 酸液弹 / 死亡
 *                   └─ Enemy3D_DrawAll()       enemy3d.c 3D 蒙皮僵尸剪影与绘制
 *                Pickup_UpdateAll(dt)          fx.c      拾取物磁吸与入包
 *                FX_Update(dt) / FX_UpdateMarks(dt)  fx.c 粒子 / 弹孔 / 血花
 *                World_PruneProps(dt)          world.c   清理已销毁道具并重建寻路
 *                UpdateAudio / 目标提示等
 *      └─ Render_Frame()                       render.c 低分辨率世界 → post.fs 放大 → HUD
 *      └─ Game_DrawOverlay()                   game.c   菜单 / 暂停 / 结算 / 开发者面板
 *
 *  渲染资源与全局变量在 assets.c、world.c、fx.c、dev.c 里定义，这里只做 extern。
 * =============================================================================
 */
#ifndef OBSIDIAN_KEEP_GAME_H
#define OBSIDIAN_KEEP_GAME_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include "raylib.h"
#include "raymath.h"
#include "assets3d.h"   /* 3D 模型资产导入接口（resources/defs/models.json） */

/* ------------------------------------------------------------------------- */
/* 常量与全局尺寸                                                             */
/* ------------------------------------------------------------------------- */

/* 窗口分辨率（逻辑分辨率 2 倍），实际 3D 画面先渲染到 RENDER_W×RENDER_H 的
 * 低分辨率 RenderTexture（g_target），再由 post.fs 放大，得到复古像素颗粒感。 */
#define SCREEN_W 1280
#define SCREEN_H 800
#define RENDER_W 640
#define RENDER_H 400

/* 关卡 v2：数据驱动 + 真实 3D 几何（resources/levels/obsidian_keep.json，单位米）。
 * CELL / MAP_W / MAP_H 现在只用于「敌人寻路格子」与区域换算（一格 2.2 m）。
 * 世界本身不再由字符网格描述：墙体 / 地板 / 天花板是任意尺寸的盒体，阶梯是
 * 参数化楼梯（坡面碰撞 + 台阶渲染），每个房间可以有自己的层高。 */
#define CELL 2.2f
#define MAP_W 40
#define MAP_H 36
#define TAU 6.28318530718f
#define PI_F 3.14159265359f

/* 各类对象池的固定容量（全部是静态数组，不做动态分配，满了就丢弃/跳过） */
#define MAX_ENEMIES 40        /* 敌人上限（当前关卡 14 个） */
#define MAX_PICKUPS 72        /* 地图上同时存在的拾取物上限（含掉落） */
#define MAX_PARTICLES 320     /* 粒子池 */
#define MAX_FX_MARKS 24       /* 弹孔 / 命中贴花（Impact）池 */
#define MAX_GORE_SPRITES 24   /* 血花 billboard 池 */
#define MAX_TRACERS 40        /* 子弹曳光池 */
#define MAX_TORCHES 64        /* 火把 / 火盆精灵池 */
#define MAX_PROPS 128         /* 道具（箱 / 桶 / 柱 / 长椅 …）池 */
#define MAX_MESSAGES 5        /* 屏幕中央浮动消息条数 */
#define MAX_WORLD_LIGHTS 96   /* 关卡光源上限（火把 / 火盆 / 补光） */
#define MAX_GPU_LIGHTS 64     /* 一次提交到着色器的光源数量（与 shader 中 MAX_LIGHTS 一致） */
#define MAX_LEVEL_MATERIALS 40
#define MAX_BRUSHES 384
#define MAX_DOORS 16
#define MAX_ZONES 16
#define MAX_LANDMARKS 12
#define MAX_PROP_DEFS 160
#define MAX_PICKUP_DEFS 80
#define MAX_ENEMY_SPAWNS 32
#define MAX_DOOR_NAV_CELLS 8
/* ---- 内容包（resources/game.json → defs/*.json）容量上限：引擎只定义“最多支持多少”，
 *      实际有多少种、叫什么、数值多少全部来自资源。 ---- */
#define MAX_WEAPONS 8
#define MAX_ENEMY_TYPES 8
#define MAX_PICKUP_TYPES 24
#define MAX_PROP_TYPES 32
#define MAX_LOOT_TABLES 16
#define MAX_LOOT_ENTRIES 16
#define MAX_OBJECTIVES 16

/* 玩家碰撞与视高 */
#define PLAYER_RADIUS 0.30f       /* 圆柱碰撞半径（米） */
#define PLAYER_EYE 1.65f          /* 站立视点高度（米） */
#define PLAYER_CROUCH_EYE 1.12f   /* 下蹲视点高度（米） */
#define PLAYER_BODY_HEIGHT 1.80f  /* 站立碰撞高度（米） */
#define PLAYER_STEP_HEIGHT 0.36f  /* 可直接迈上的最大台阶高度（米） */

/* 资源路径约定（模板 resource_dir.h）：
 *   main() 在启动时调用 SearchAndSetResourceDir("resources")，它会把进程
 *   工作目录切进 resources/，之后所有素材路径都是相对 resources/ 的路径，
 *   例如 "textures/wall_stone.png"、"shaders/world.vs"、"audio/pistol.wav"。
 *   整个游戏的素材树都在这一个 resources/ 目录下。
 *   截图则写到工程根目录下与 resources/ 平级的 screenshots/ 文件夹；因为
 *   raylib 的相对导出路径会拼到当前工作目录上，main() 会把它解析成绝对
 *   路径存进 g_screenshotDir。 */
#define SHOT_DIR_MAX 512

/* ------------------------------------------------------------------------- */
/* 枚举                                                                       */
/* ------------------------------------------------------------------------- */

/* 游戏状态机的状态。切换统一走 Game_SetState()（game.c），它会重置计时、
 * 菜单选中项并同步光标显示。 */
typedef enum GameState {
    STATE_TITLE = 0,   /* 标题画面 */
    STATE_HELP,        /* 玩法 / 键位说明 */
    STATE_PLAYING,     /* 正常游玩 */
    STATE_PAUSED,      /* 暂停菜单（按 Esc）；开发者面板也从这里"借用"暂停态 */
    STATE_DEAD,        /* 阵亡结算 */
    STATE_VICTORY      /* 通关结算 */
} GameState;

/* 世界贴图编号：g_texWorld[] 与 world.c 中的材质批次（Batch）都按这个序号索引。
 * 新增贴图时要同步修改：本枚举、assets.c 的 worldPaths[]、textures/SOURCES.md。 */
typedef enum WorldTexId {
    TEX_WALL_STONE = 0,   /* '#' 普通石砖墙 */
    TEX_WALL_STONE_ROUGH, /* 'H' 粗石墙（前庭 / 礼拜堂） */
    TEX_WALL_BRICK,       /* 'B' 红砖墙（军械库） */
    TEX_WALL_DARK,        /* 'C' 深色墙（石阶夹墙 / 圣所外墙） */
    TEX_WALL_CURSED,      /* 'K' 黑曜岩墙（圣所内墙） */
    TEX_WALL_SECRET,      /* 'S' 密墙（历史遗留字符，新地图未使用） */
    TEX_WALL_WINDOW,      /* 'W' 礼拜堂彩窗 */
    TEX_DOOR_WOOD,        /* 'D' 木门（可被 E 推开） */
    TEX_DOOR_GATE,        /* 'X' 铁闸（需三枚圣印或万能圣印开启） */
    TEX_FLOOR_COBBLE,     /* '.' 户外 / 旧版鹅卵石地面（唯一被判定为"露天"的地板字符） */
    TEX_FLOOR_FLAG,       /* ',' 大厅石板地 */
    TEX_FLOOR_WOOD,       /* '_' 木地板（前庭 / 军械库） */
    TEX_FLOOR_WOOD_DARK,  /* 'w' 深色木地板 */
    TEX_FLOOR_TILE,       /* ';' 礼拜堂彩色石砖地 */
    TEX_FLOOR_CRYPT,      /* ':' 圣所深色铺地 */
    TEX_FLOOR_CARPET,     /* 'r' 大厅红地毯 */
    TEX_FLOOR_STEP,       /* '=' 圣所石阶（新增字符，见 world.c） */
    TEX_CEIL_WOOD,        /* 木地板房间的木质天花板 */
    TEX_CEIL_STONE,       /* 其余室内房间的石质天花板 */
    TEX_CRATE,            /* 木箱道具贴图（非墙面批次，供 Prop.tex 引用） */
    TEX_BARREL,           /* 油桶道具贴图 */
    TEX_COUNT             /* 贴图数量哨兵 */
} WorldTexId;

/* 拾取物 / 敌人的“种类”现在是内容包里的定义下标：
 *   PickupKind → resources/defs/pickups.json 的数组顺序
 *   EnemyType  → resources/defs/enemies.json 的数组顺序
 * 引擎代码只按字段/特性（effect、boss、viewProfile …）工作，不再认识具体名字。 */
typedef int PickupKind;
typedef int EnemyType;

/* 敌人 AI 状态。IDLE → (听到枪声 / 看见玩家) → CHASE → ATTACK → DEAD；
 * 受击短暂进入 PAIN，死亡先播 DYING 动画再转 DEAD。 */
typedef enum EnemyState {
    EST_IDLE = 0,
    EST_CHASE,
    EST_ATTACK,
    EST_PAIN,
    EST_DYING,
    EST_DEAD
} EnemyState;

/* 音效编号：g_sfx[] 的索引，与 assets.c 中文件名一一对应（见 SfxId -> 文件表）。
 * 脚步按地面材质分三组各 4 个变体（石 / 木 / 地毯），由 player.c 的 StepSoundAt 选择。 */
typedef enum SfxId {
    SFX_PISTOL = 0,
    SFX_SHOTGUN,
    SFX_SMG,
    SFX_ENEMY_SHOT,
    SFX_DRY_FIRE,
    SFX_HITMARKER,
    SFX_ENEMY_ALERT,       /* 僵尸警觉低吼（各原型用 alertPitch 调音高） */
    SFX_ENEMY_PAIN,        /* 敌人受击 */
    SFX_ENEMY_DEATH,       /* 敌人死亡 */
    SFX_INQ_ALERT,         /* 暴君级特殊低吼（abomination 的警觉 / 攻击） */
    SFX_PLAYER_HURT,
    SFX_STEP_STONE1,       /* 石质地面脚步 ×4 */
    SFX_STEP_STONE2,
    SFX_STEP_STONE3,
    SFX_STEP_STONE4,
    SFX_STEP_WOOD1,        /* 木质地面脚步 ×4 */
    SFX_STEP_WOOD2,
    SFX_STEP_WOOD3,
    SFX_STEP_WOOD4,
    SFX_STEP_CARPET1,      /* 地毯脚步 ×4 */
    SFX_STEP_CARPET2,
    SFX_STEP_CARPET3,
    SFX_STEP_CARPET4,
    SFX_RELOAD,
    SFX_SWITCH,
    SFX_PICK_HEALTH,
    SFX_PICK_AMMO,
    SFX_PICK_ARMOR,
    SFX_PICK_SIGIL,
    SFX_VICTORY,
    SFX_DOOR,              /* 木门开启 */
    SFX_GATE,              /* 铁闸开启 */
    SFX_SECRET,            /* 推开密墙（旧功能，保留） */
    SFX_UI_MOVE,
    SFX_UI_SELECT,
    SFX_IMPACT_STONE,      /* 子弹打墙 / 地面（石质） */
    SFX_IMPACT_WOOD,       /* 子弹打木箱 / 射击时脚下为木板 */
    SFX_IMPACT_KILL,       /* 击杀提示音 */
    SFX_SHELL,             /* 霰弹枪上膛 */
    SFX_CRATE_BREAK,       /* 木箱破碎（新增） */
    SFX_BARREL_BREAK,      /* 油桶破碎（新增） */
    SFX_COUNT
} SfxId;

/* HUD 图标编号，对应 resources/sprites/icon_*.png。 */
typedef enum IconId {
    ICON_HEALTH = 0,
    ICON_ARMOR,
    ICON_AMMO,
    ICON_SIGIL,
    ICON_SKULL,
    ICON_COUNT
} IconId;

/* ------------------------------------------------------------------------- */
/* 全局状态                                                                   */
/* ------------------------------------------------------------------------- */

/* 单局 / 全局统计：HUD、结算页、目标提示与测试断言都会读取它。
 * 生命周期：Game_Init() 清零；Game_StartNew() 重置本局统计（kills / shots / 得分等）。 */
typedef struct GameGlobal {
    GameState state;        /* 当前状态（见 GameState） */
    float time;             /* 启动以来的总秒数（暂停时也走） */
    float stateTime;        /* 进入当前状态后的秒数（菜单淡入 / 动画用） */
    float playTime;         /* 本局有效游玩时间，暂停不计 */
    int menuIndex;          /* 当前菜单选中项 */
    int totalEnemies;       /* 本关敌人总数（HUD 击杀 x / y） */
    int kills;              /* 已击杀数 */
    int score;              /* 当前得分（结算时按击杀 / 命中率 / 时间 / 承伤结算） */
    int shotsFired;         /* 开火次数（每次扣扳机记 1） */
    int shotsHit;           /* 命中次数（含霰弹任一弹丸命中） */
    float damageTaken;      /* 本局累计承受伤害（护甲吸收也计入） */
    bool victorySoundPlayed;
    float clearDelay;       /* 通关后的过场延迟计时 */
    bool quitRequested;     /* main.c 每帧检查：菜单选择"退出"时置真 */
    bool cheatOrTest;       /* 用过开发者指令或测试模式，结算页不记录满分 */
    float hitStop;          /* 重击顿帧：>0 时本帧游戏模拟冻结（秒） */
} GameGlobal;

extern GameGlobal g_game;

/* F12 / 自动截图输出目录的绝对路径（main.c 启动时设置）。 */
extern char g_screenshotDir[SHOT_DIR_MAX];

/* ------------------------------------------------------------------------- */
/* 关卡数据                                                                   */
/* ------------------------------------------------------------------------- */

/* 动态点光源（火把 / 火盆 / 彩窗冷光 / 传送门辉光）。
 * 由 world.c 每帧把颜色 × 当前强度提交给 world/prop 着色器，片元逐像素做
 * 距离衰减的漫反射 + 高光；不再烘焙到顶点色。 */
typedef struct WorldLight {
    Vector3 pos;          /* 世界坐标（米） */
    Vector3 color;        /* 线性光色 0..1 */
    float radius;         /* 影响半径（米） */
    float intensity;      /* 强度 */
    float flicker;        /* 火焰闪烁幅度 0..1 */
    float seed;           /* 闪烁相位 */
    float current;        /* 本帧实际强度（含闪烁） */
} WorldLight;

/* 火把 / 火盆的精灵锚点（真正的光照在 g_worldLights 里；这里驱动火焰 billboard）。 */
typedef struct Torch {
    Vector3 pos;          /* 托架 / 火盆底端锚点（世界坐标） */
    float scale;
    bool brazier;
    float seed;
} Torch;

/* ---- 关卡 v2 的几何与数据定义（由 resources/levels/*.json 解析而来） ---- */
typedef enum BrushKind { BRUSH_BOX = 0, BRUSH_STAIRS } BrushKind;
/* SOLID：墙 / 柱等阻挡盒；FLOOR：可行走平台，顶面参与「地面高度」查询；
 * CEILING：只挡视线 / 子弹的天花板；TRIM：纯装饰（梁、线脚），不参与碰撞。 */
typedef enum BrushRole { ROLE_SOLID = 0, ROLE_FLOOR, ROLE_CEILING, ROLE_TRIM } BrushRole;
typedef enum BrushHighSide { HIGH_NORTH = 0, HIGH_SOUTH, HIGH_WEST, HIGH_EAST } BrushHighSide;

typedef struct Brush {
    int kind;             /* BrushKind */
    int role;             /* BrushRole */
    Vector3 min, max;     /* 包围盒（楼梯：min.y = 低端高度，max.y = 高端高度） */
    int material;         /* 关卡材质下标 */
    bool collide;         /* 是否参与射线 / 移动碰撞 */
    int steps;            /* 楼梯：渲染的台阶数 */
    int highSide;         /* 楼梯：高端朝向 HIGH_* */
    char group[24];       /* 来源分组（文档 / 调试） */
} Brush;

typedef struct LevelMaterial {
    char name[32];
    int tex;              /* WorldTexId（g_texWorld / g_texNormal 下标） */
    float roughness;
    float metalness;
    float normalStrength; /* 法线贴图强度（0 = 关闭） */
    float uvMeters;       /* 世界坐标平铺：多少米对应一次贴图重复 */
    float emissive;       /* 自发光强度 */
    bool uvFit;           /* true：每个面把贴图 0..1 贴满（彩窗 / 门） */
    float tint[3];        /* 材质基色（线性乘数） */
} LevelMaterial;

typedef struct ZoneDef { char name[32]; float minX, minZ, maxX, maxZ; } ZoneDef;
typedef enum LandmarkKind { LANDMARK_BANNER = 0, LANDMARK_PORTAL } LandmarkKind;
typedef struct LandmarkDef {
    int kind;
    Vector3 pos;          /* 精灵底边锚点 */
    float w, h;           /* 尺寸（米） */
    float yawDeg;         /* 朝向（度，仅 portal 使用）：0 = 固定面向 +Z，不再随相机旋转 */
    Vector3 trigger;      /* 传送门：胜利判定中心 */
    float triggerRadius;
} LandmarkDef;

/* 大气 / 后处理基准参数（来自 JSON atmosphere） */
typedef struct Atmosphere {
    float ambientSky[3];
    float ambientGround[3];
    float keyDir[3];          /* 指向主光方向的方向光（冷色“天窗/月光”补光，给背光面塑形） */
    float keyColor[3];
    float fogColor[3];
    float fogStart, fogEnd, fogDensity, exposure;
} Atmosphere;

/* 道具模板（JSON → 每次重新开局实例化到 g_props[]） */
typedef struct PropDef {
    int type;             /* g_propTypes[] 下标（来自关卡 JSON 的 type 名） */
    Vector3 pos, size;
    int material;         /* LevelMaterial 下标 */
    bool solid, round;
    Color tint;
    float hp;
    int mat;              /* PROP_MAT_* */
    int lootTable;        /* g_lootTables[] 下标，-1 无 */
} PropDef;
typedef struct PickupDef { PickupKind kind; Vector3 pos; } PickupDef;
typedef struct EnemySpawnDef { EnemyType type; Vector3 pos; float yawDeg; } EnemySpawnDef;

/* 射线完整命中信息（交互 / 未来弹道系统用） */
typedef struct WorldHit {
    bool hit;
    float dist;
    Vector3 normal;
    bool wall;            /* 墙 / 道具等实体表面（非地板 / 天花） */
    int propIndex;        /* >=0：命中实心道具 */
    int doorIndex;        /* >=0：命中关闭的门 */
} WorldHit;

/* 道具表面材质：影响子弹命中火花 / 碎片颜色 / 破坏音效的分类。 */
enum { PROP_MAT_STONE = 0, PROP_MAT_WOOD, PROP_MAT_METAL };

/* 道具（wood crate / oil barrel / 石柱 / 长椅 / 祭坛 / 木台 …）。
 * 统一用「中心 XZ + 底部 Y」描述位置，保证所有物件都落在地面或下方物体上。
 * 可破坏规则：hp > 0 为可破坏（木箱 40 / 油桶 32 / 长椅 70），
 *            hp == 0 表示本帧已被打碎等待 World_PruneProps 回收，
 *            hp < 0 为不可破坏的固定布景。 */
typedef struct Prop {
    int type;             /* PropTypeDef 下标（来自关卡 props[].type） */
    Vector3 pos;          /* 中心 XZ + 底部 Y（世界米；始终贴在支撑面上） */
    Vector3 size;         /* 完整长宽高（米） */
    int material;         /* LevelMaterial 下标 */
    bool solid;           /* 是否阻挡移动与子弹（false = 纯装饰，如地毯块？当前摆件都为 true） */
    bool round;           /* true = 用圆柱网格（油桶），false = 立方体 */
    Color tint;           /* 乘到贴图上的基色（调色用） */
    float hp;             /* 剩余耐久：>0 可破坏，0 已销毁，<0 不可破坏 */
    float maxHp;          /* 最大耐久（HUD / 进度条 / 测试用，0 表示不可破坏） */
    unsigned char mat;    /* PROP_MAT_*：受击特效与碎屑颜色分类 */
    int lootTable;        /* g_lootTables[] 下标（-1 无掉落），在 Level_OnPropDestroyed 里查表 */
    float shake;          /* 受击抖动计时（纯视觉，World_DrawProps 按此偏移 XZ） */
} Prop;

/* 拾取物实例（地图固定刷新或敌人 / 道具掉落）。拾取判定只在水平面测距。 */
typedef struct Pickup {
    bool active;
    PickupKind kind;
    Vector3 pos;          /* x, baseY, z（baseY 用于悬浮在台面上的圣印） */
    float phase;          /* 浮动动画相位 */
    float age;            /* 存活秒数（出生 0.2s 内不可拾取，避免瞬间吸走） */
} Pickup;

/* 粒子：火花、血雾、尘土、碎片（重力 + 生命周期 + 尺寸衰减）。 */
typedef struct Particle {
    Vector3 pos;
    Vector3 vel;
    float life;           /* 剩余寿命 */
    float maxLife;        /* 初始寿命（用于插值透明度 / 大小） */
    float size;           /* 粒子边长（米） */
    float gravity;        /* 重力加速度（>0 下坠，<0 上飘） */
    Color color;
    bool ember;           /* true = 自发光加色混合（火花 / 火星）；false = 普通半透明 */
} Particle;

/* 曳光：子弹轨迹线段，短暂显示后淡出。 */
typedef struct Tracer {
    Vector3 a;
    Vector3 b;
    float life;
    float maxLife;
    Color color;
} Tracer;

/* 屏幕消息：FX_Message 写入，HUD/overlay 居中显示，带淡入淡出。 */
typedef struct Message {
    char text[160];
    Color color;
    float life;
    float maxLife;
} Message;

/* 开发者模式会话状态（dev.c）：只在内存，不落盘，启动新进程即清空。
 * 注意 unlockedWeapons[] 表示"通过开发者面板解锁"的武器槽位，跨 Game_StartNew()
 * 保留；普通拾取只改 Player.owned[]，不得写入这里（否则重开会变幽灵武器）。 */
typedef struct DevMode {
    bool used;             /* 本会话内是否使用过任意开发者指令 */
    bool invulnerable;     /* 生命不减 */
    bool infiniteAmmo;     /* 无限弹药 */
    bool oneShot;          /* 一击必杀 */
    bool allSigils;        /* 万能圣印（无需集齐即可开铁闸；并屏蔽圣印拾取） */
    bool unlocked;         /* 本次会话解锁过全部武器（用于 HUD 标记） */
 bool unlockedWeapons[MAX_WEAPONS];
} DevMode;

/* 开发者面板的选项编号（与 dev.c 的 s_options[] 顺序一致）。 */
typedef enum DevAction {
    DEV_TOGGLE_INVULNERABLE = 0,
    DEV_TOGGLE_AMMO,
    DEV_TOGGLE_ONESHOT,
    DEV_TOGGLE_SIGILS,
    DEV_UNLOCK_WEAPONS,
    DEV_REFILL_HEALTH,
    DEV_RESTOCK,
    DEV_CLOSE
} DevAction;

/* 开发者面板 UI 状态（dev.c）：开关面板、光标选中项、顶部提示、秘钥输入进度等。 */
typedef struct DevState {
    bool open;
    int selected;
    float notice;          /* 顶部提示剩余显示时间 */
    char noticeText[128];
    int openedFrom;        /* 打开面板时所在的 GameState（关闭后返回该状态） */
    int keyBuf[3];         /* 预留：旧版秘钥缓冲，当前用 keyCount 状态机 */
    int keyCount;          /* 已输对几个秘钥字符（O → K → V） */
    float keyTime;         /* 首个秘钥键按下后的秒数（超过 1.6s 重新计） */
    int heldDir;           /* 方向键长按重复控制：-1 上 / +1 下 */
} DevState;

/* 弹孔 / 命中贴花（Impact 池）。附在墙面或地面上，缓慢淡出。 */
typedef struct Impact {
    bool active;
    Vector3 pos, normal;
    float age, life;
    Color color;
    int surface;           /* 0 石 / 1 木 / 2 金属（决定残留颜色与贴图） */
    float size;
    float rot;             /* 随机旋转角 */
} Impact;

/* 面片式血花 / 血雾（在粒子系统之外再叠一层大尺寸 billboard）。 */
typedef struct GoreSprite {
    bool active;
    Vector3 pos, vel;
    float age, life;
    float size, grow;
    float rot, rotVel;
    Color color;
} GoreSprite;

/* 单次开火的反馈状态：由 FireWeapon 写入，Player_Update 衰减，
 * Player_DrawHitmarker / Player_DrawShotFeedback 读取绘制。 */
typedef struct ShotFeedback {
    float recoil;          /* 后坐力强度 */
    float hitSide;         /* 命中方向指示（左 / 右） */
    float hitStrength;
    float kill;            /* 击杀提示计时 */
    float head;            /* 爆头爆星计时 */
    bool hit;
    bool killed;
    bool headshot;
    float muzzleLight;     /* 枪口照亮世界的强度（传给 post.fs 的 muzzle） */
    float muzzleSize;
    float shakeAmount;
    float aimSpread;       /* 当前准星扩散（用于准星绘制） */
    int combo;             /* 连击数 */
    float comboTime;
    float damagePop;       /* 伤害数字弹出 */
    bool left;
} ShotFeedback;

/* 玩家全部运行时状态（player.c）。位置以"脚底中心"为准，相机位置 = 脚 + eyeOffset。 */
typedef struct Player {
    Vector3 pos;          /* 脚底中心（世界米） */
    float yaw;            /* 偏航（0 = 朝北 -Z，正值向右/东） */
    float pitch;          /* 俯仰（向上为正，弧度） */
    float vx, vy, vz;     /* 速度（米/秒），vy 为竖直速度 */
    bool onGround;
    bool crouch;
    float eyeOffset;      /* 当前视点高度（站立 1.65 / 下蹲 1.12，平滑过渡） */
    float bobPhase;       /* 走路镜头摆动相位 */
    float bobAmount;
    float stepTimer;      /* 距离下一步的时间（脚步节拍器） */
    float landKick;       /* 落地时的镜头下沉量 */
    float stepOffsetY;    /* 台阶镜头平滑：脚底瞬时抬升/下降时反向偏移，再指数衰减回 0 */

    float health;         /* 0..100 */
    float armor;          /* 0..100，吸收 50% 伤害 */
    bool dead;

    int weapon;           /* 当前武器槽位 0 手枪 / 1 霰弹枪 / 2 冲锋枪 */
 bool owned[MAX_WEAPONS];        /* 本局是否拥有该武器（新开局重置） */
 int mag[MAX_WEAPONS];           /* 弹匣内子弹 */
 int reserve[MAX_WEAPONS];       /* 备弹 */
    float fireCooldown;   /* 距下次可开火的冷却 */
    float reloadTimer;    /* 装填剩余时间（冲锋枪 / 手枪整匣装；霰弹枪逐发装） */
    bool reloading;
    float switchTimer;    /* 旧版切枪计时遗留字段，当前逻辑改用 equipPhase */
    float kickPitch, kickYaw;       /* 后坐力造成的镜头上偏（弹簧回正） */
    float kickVelPitch, kickVelYaw; /* 后坐力弹簧速度 */
    float muzzleTimer;    /* 枪口火光计时 */
    float muzzleSide;
    float viewKick;       /* 武器贴图向后/上顶的位移量 */
    float hitMarker;      /* 命中标记显示计时 */
    float headMarker;     /* 爆头标记计时 */
    bool hitMarkerKill;
    bool hitMarkerHead;
    float hurtFlash;      /* 受伤红屏闪计 */
    float shake;          /* 通用镜头抖动强度（受伤 / 击杀 / 铁闸等） */
    float fireShake;      /* 开火专用镜头抖动强度（每枪注入、快速衰减，与受伤抖动分开累计） */
    float lastDamageTime; /* 上次受伤时刻（HUD 低血预警 / 回血用） */

    int sigils;           /* 已收集的黑曜圣印数（0..3） */
    int interactKind;     /* 准星指向的可交互物：0 无，1 木门，2 铁闸未解锁，3 铁闸可开 */
    int interactDoor;     /* 交互目标：门的下标（-1 无） */
    char interactPrompt[128];       /* 准星下方提示文本 */
    float adrPitch;       /* 遗留字段（枪械摇摆），当前未使用 */
    int switchTarget;     /* 切枪目标槽位 */
    float equipPhase;     /* 切枪进度：0 = 完全收起，1 = 完全举起 */
    bool holstering;      /* true = 正在放下当前枪（随后换成 switchTarget） */
    bool triggerLatched;  /* 扳机锁存：按住开火时切枪/关菜单不误触 */
    float muzzlePitch;
    float shellTimer;     /* 霰弹枪逐发装填节拍 */
    float pumpTimer;      /* 霰弹枪上膛计时（SFX_SHELL） */
    float sprintBlend;    /* 冲刺姿态混合（0..1，武器下沉 + 视野变化） */
    float landImpact;     /* 落地冲击强度（残余镜头抖动） */
 float weaponHistory[MAX_WEAPONS];         /* 各武器槽切换历史（HUD 切换动画用） */
    float hitAge;         /* 距离上次命中的秒数 */
    float healthEcho;     /* HUD 血条"残影"（延迟下降，突出刚损失的生命） */
    float armorEcho;
    float aimSwayX, aimSwayY;       /* 准星 / 武器呼吸摇摆偏移 */
    float inertiaX, inertiaY;       /* 鼠标惯性（镜头平滑） */
    float bobBlendX, bobBlendY;     /* 走路摆动混合 */
    float headshotLock;   /* 命中徽章锁定：爆头与击杀同时出现时优先显示爆头 */
    float fovKick;        /* 开火瞬间的 FOV 冲击（post / 相机用） */
    int smgCycle;         /* 冲锋枪两帧开火贴图交替索引 */
    float flashFade;      /* 武器贴图上的残余枪口亮光淡出 */
    ShotFeedback shot;
} Player;

/* 武器定义：全部字段由 resources/defs/weapons.json 加载（下标 = 槽位）。
 * 引擎只认识字段的通用含义；viewProfile 选择引擎内置的三套持枪动作档案
 * （pistol / shotgun / smg），新武器可复用任一档案并给出自己的贴图与锚点。 */
typedef struct WeaponDef {
    char id[24];
    char nameCN[32];
    char nameEN[32];
    int magSize, maxReserve, pellets;
    float damage, spreadDeg, fireDelay, reloadTime;
    bool autoFire;
    float range, recoilPitch, recoilYaw, headMult;
    SfxId sound;
    int viewProfile;          /* 0 = pistol, 1 = shotgun, 2 = smg */
    Texture2D texIdle, texFire, texFireB, texUI;
    bool hasFireB;
    float anchorX, anchorY;
    float muzzleIdleX, muzzleIdleY;
    float muzzleFireX, muzzleFireY;
    float muzzleFireBX, muzzleFireBY;
    float flashSize;
    float muzzleTime, muzzlePower, shake, muzzleSize, muzzleLight, aimSpread, pumpTime;
    float viewKick, fovKick, noiseRadius, fireVolume, impactVolume, comboTime;
    float kickX, kickY, roll, equipRoll, reloadDrop;
    float gunOffset[3];
    float reticleGap, reticleSpread, reticleArm;
    Color reticleColor;
} WeaponDef;
extern WeaponDef g_weaponDefs[MAX_WEAPONS];
extern int g_weaponCount;

/* 敌人攻击类型（enemies.json → attackType，v2.4 起 3D 僵尸使用）：
 *   melee 近身挥击（只判定面前的玩家）；slam 砸地 AOE；spit 喷吐酸液弹（命中 / 落地溅射）。
 * 通用机制，不绑定任何敌人名字；后续新敌人可自由组合模型 + 这几种攻击。 */
typedef enum EnemyAttackType {
    ENEMY_ATTACK_MELEE = 0,
    ENEMY_ATTACK_SLAM,
    ENEMY_ATTACK_SPIT
} EnemyAttackType;

/* 敌人原型（resources/defs/enemies.json）：数值 / 3D 模型与动画 clip / 攻击方式 / 掉落表。
 * boss 与 painSound 等是引擎解释的通用特性，不按名字或固定下标特判。
 * 3D 模型相关字段（modelPath / anim* / clip* / dur*）由 content.c 读取路径与 clip 名，
 * Enemy3D_LoadAll 在加载后解析模型下标、clip 下标与时长。 */
typedef struct EnemyDef {
    char id[32];
    char nameCN[32];
    float hp, speed, scale, radius, height;
    float attackRange, sightRange, damage, cooldown, alertVol;
    int score;
    bool boss;
    float tint[3];
    SfxId alertSfx;
    float alertPitch, deathPitch;
    SfxId attackSfx;          /* 攻击瞬间的音效；< 0 表示不出声 */
    float attackPitch, attackVol;
    bool painSound;
    float staggerNormal, staggerHead;
    float staggerThreshold;   /* 单发伤害 ≥ 该值必定受击硬直（爆头不受此限制） */
    int staggerChance;        /* 不足阈值时进入硬直的概率（百分比） */
    char deathMessageKey[32];
    float deathMessageColor[3];
    int lootTable;
    /* ---- 3D 模型 / 骨骼动画（v2.4） ---- */
    char modelPath[96];       /* 相对 resources/ 的 GLB 路径，如 models/enemies/walker.glb */
    int modelIndex;           /* Enemy3D 资产下标；-1 = 未加载 */
    char animIdle[24], animMove[24], animAttack[24], animHit[24], animDeath[24];
    int clipIdle, clipMove, clipAttack, clipHit, clipDeath;   /* 解析后的动画下标（-1 无效） */
    float durIdle, durMove, durAttack, durHit, durDeath;      /* 对应动画原始时长（秒） */
    int attackType;           /* EnemyAttackType */
    float hitTime;            /* 进入 ATTACK 后经过多少秒结算伤害 / 生成投射物 */
    float attackAnimSpeed;    /* 攻击动画播放倍率（实际攻击持续 = durAttack / attackAnimSpeed） */
    float hitAnimSpeed;       /* 受击动画播放倍率 */
    float moveAnimSpeed;      /* 移动动画播放倍率 */
    float lungeSpeed;         /* ATTACK 前冲速度（m/s，0 = 原地攻击） */
    float slamRadius;         /* SLAM：落点 AOE 半径（米） */
    float projectileSpeed;    /* SPIT：酸液弹初速度（m/s） */
    float splashRadius;       /* SPIT：命中 / 落地溅射半径（米） */
} EnemyDef;
extern EnemyDef g_enemyDefs[MAX_ENEMY_TYPES];
extern int g_enemyTypeCount;

/* 拾取物原型：effect 是引擎内置的通用效果类型（治疗 / 护甲 / 弹药 / 武器 / 遗物计数）。 */
typedef enum PickupEffect {
    PICKUP_EFFECT_HEALTH = 0, PICKUP_EFFECT_ARMOR, PICKUP_EFFECT_AMMO,
    PICKUP_EFFECT_WEAPON, PICKUP_EFFECT_SIGIL
} PickupEffect;
typedef struct PickupTypeDef {
    char id[24];
    char name[32];
    int effect;
    float amount;
    int weaponIndex;          /* effect=ammo / weapon 时指向武器槽位 */
    int reserveMin;           /* effect=weapon：拾取后至少保证的备弹 */
    char texturePath[64];
    Texture2D tex;
    float size, radius, bobAmp, bobSpeed;
    bool pulse;
    Color tint;
    char messageKey[32];
    SfxId sound;
    float volume;
    float msgColor[3];
} PickupTypeDef;
extern PickupTypeDef g_pickupTypes[MAX_PICKUP_TYPES];
extern int g_pickupTypeCount;

/* 道具原型：关卡只写 type + 位置 +（可选）size；属性在 resources/defs/props.json。 */
typedef struct PropTypeDef {
    char id[24];
    int shape;                /* 0 = box, 1 = cylinder */
    char materialName[32];
    float size[3];
    float tint[3];
    bool solid;
    float hp;                 /* >0 可破坏 */
    int damageClass;          /* PROP_MAT_STONE / WOOD / METAL */
    int lootTable;            /* -1 无 */
    int material;             /* 解析关卡时按 materialName 绑定到材质下标 */
    char modelId[32];         /* 可选：用导入的 3D 模型替换方块 / 圆柱外观（models.json 的 id） */
    int modelIndex;           /* 解析后的模型资产下标；-1 表示使用内置方块 / 圆柱 */
    float modelYawDeg;        /* 模型朝向（绕 Y，度） */
    float modelScale;         /* 模型附加缩放（与 assets3d 的 importScale 相乘） */
} PropTypeDef;
extern PropTypeDef g_propTypes[MAX_PROP_TYPES];
extern int g_propTypeCount;

/* 掉落表：weight>0 的条目按权重抽取一条；weight==0 的条目全部掉落。 */
typedef struct LootEntry {
    int weight;
    bool always;
    int pickup;
    bool conditional;
    int ifOwnedWeapon;
    int thenPickup;
    int elsePickup;
    float offset[3];
} LootEntry;
typedef struct LootTable {
    char id[24];
    int count;
    LootEntry entries[MAX_LOOT_ENTRIES];
} LootTable;
extern LootTable g_lootTables[MAX_LOOT_TABLES];
extern int g_lootTableCount;

/* 玩法规则 / 开局配置 / 目标提示（resources/defs/rules.json）。 */
typedef struct ContentRules {
    float maxHealth, maxArmor, startHealth, startArmor, startPitch;
    char relicName[32];
    char relicShort[32];
    int relicRequired;
    int gateRequiresRelics;
    int startWeapon;
    int startLoadoutCount;
    struct { int weapon; int mag; int reserve; } startLoadout[MAX_WEAPONS];
    char allRelicsMessageKey[40];
    /* 玩家移动手感（rules.json → movement{}，v2.3 起由内容驱动；默认值见 content.c LoadRules） */
    float walkSpeed;      /* 地面步行速度（X/Z 水平，m/s） */
    float sprintSpeed;    /* 按住 Shift 前进的冲刺速度（X/Z 水平，m/s） */
    float crouchSpeed;    /* 下蹲移动速度（X/Z 水平，m/s） */
    float jumpVelocity;   /* 起跳瞬间的竖直速度（Y，m/s） */
    float gravity;        /* 重力加速度（m/s²） */
    float groundAccel;    /* 地面速度趋近速率（越大起步 / 停步越干脆） */
    float airAccel;       /* 空中速度趋近速率（空中转向响应） */
} ContentRules;
extern ContentRules g_rules;

/* 敌人运行时状态（enemy.c）。位置同样以脚底中心为准。
 * v2.4：不再有精灵帧字段；动画姿态由 3D 资产模块按 state / moving / actionTime 推导。 */
typedef struct Enemy {
    bool active;
    EnemyType type;
    EnemyState state;
    Vector3 pos;             /* 脚底中心 */
    float facingYaw;         /* 朝向（弧度）：0 = 北（-Z），顺时针/东为正 */
    float hp, maxHp;
    float speed, radius, height, scale;
    float attackRange, damage;
    float fireCooldown;      /* 攻击后的冷却计时（沿用旧字段名） */
    float stateTimer;        /* PAIN 剩余硬直时间（秒） */
    float animTime;          /* 存活累计时间：待机 / 移动循环动画的相位来源 */
    float actionTime;        /* 进入当前 ATTACK / PAIN / DYING 后经过的时间（秒） */
    bool attackHitDone;      /* 本次 ATTACK 的伤害 / 投射物是否已结算 */
    bool moving;             /* 本帧 CHASE 是否真的在移动（选择移动 / 待机动画） */
    float hurtFlash;         /* 受击闪红计时（>0 时 3D 模型的 G/B 压暗） */
    float homeYaw;           /* 出生朝向（待机时左右小幅张望） */
    float idleYawOffset;
    float alertSoundTimer;   /* 延迟播放警觉音（防止同时刷屏） */
    bool didAlertSound;
    bool countedKill;        /* 是否已计入 kills（防止重复计分） */
    float distanceToPlayer;
    bool hasLOS;             /* 本帧到玩家是否有视线 */
} Enemy;

/* 敌人投射物（呕吐物 / 酸液弹，v2.4）：EnemyAttackType=spit 的敌人在攻击命中帧生成。
 * 体积小、存活短；撞墙 / 撞玩家后按 splashRadius 做一次范围伤害。数组在 enemy.c 内部。 */
typedef struct EnemyProjectile {
    bool active;
    Vector3 pos;
    Vector3 vel;
    float radius;             /* 视觉 / 直击判定半径（米） */
    float splashRadius;       /* 命中 / 落地后的溅射半径（米） */
    float damage;
    float age;
    float maxAge;
    float trailTimer;
    Color color;
} EnemyProjectile;

/* ------------------------------------------------------------------------- */
/* 跨模块共享的全局变量（定义在各自所属的 .c 中）                              */
/* ------------------------------------------------------------------------- */

extern Player g_player;                     /* player.c */
extern Enemy g_enemies[MAX_ENEMIES];        /* enemy.c */
extern int g_enemyCount;                    /* enemy.c：g_enemies 中已激活数量（可能含阵亡） */
extern Torch g_torches[MAX_TORCHES];        /* world.c：火把 / 火盆精灵表 */
extern int g_torchCount;                    /* world.c */
extern WorldLight g_worldLights[MAX_WORLD_LIGHTS]; /* world.c：动态光源 */
extern int g_worldLightCount;               /* world.c */
extern Prop g_props[MAX_PROPS];             /* level.c / world.c 共用：道具数组 */
extern int g_propCount;                     /* 当前道具数量（World_PruneProps 会压缩） */
extern Pickup g_pickups[MAX_PICKUPS];       /* fx.c */
extern Particle g_particles[MAX_PARTICLES]; /* fx.c */
extern Tracer g_tracers[MAX_TRACERS];       /* fx.c */
extern Message g_messages[MAX_MESSAGES];    /* fx.c */

/* ------------------------------------------------------------------------- */
/* assets.c —— 贴图 / 字体 / 音效 / 着色器 / 共享网格的加载与播放接口          */
/* ------------------------------------------------------------------------- */

extern Texture2D g_texWorld[TEX_COUNT];      /* 21 张世界贴图（按 WorldTexId 索引） */
extern Texture2D g_texNormal[TEX_COUNT];     /* 由上面每张漫反射贴图的亮度生成的法线贴图 */
extern Texture2D g_texSky;                   /* 天空全景（旧版户外场景遗留，当前室内居多） */
extern Texture2D g_texBanner;                /* 大厅旗帜（可被子弹穿透的装饰） */
extern Texture2D g_texFlame;                 /* 火焰 billboard */
extern Texture2D g_texTorch;                 /* 壁挂火把托架 */
extern Texture2D g_texPortal;                /* 黑曜圣所传送门 */
extern Texture2D g_texMuzzle;                /* 枪口火光贴图（加色） */
extern Texture2D g_texMuzzleStar;            /* 六角星形闪光 */
extern Texture2D g_texBulletHole;            /* 弹孔贴花 */
extern Texture2D g_texBloodSplat;            /* 血花贴图 */
extern Texture2D g_texSmoke;                 /* 烟雾 */
extern Texture2D g_texCrosshair;             /* 准星贴图（实际准星多为代码绘制，贴图备用） */
extern Texture2D g_texIcon[ICON_COUNT];
/* 像素 UI 套件：Dark Dwellers GUI（CC0, tiopalada） */
extern Texture2D g_texUiPanelA, g_texUiPanelC, g_texUiPanelE;     /* 9-slice 面板 */
extern Texture2D g_texUiBtnA, g_texUiBtnC, g_texUiBtnD, g_texUiBtnE; /* 按钮四态 */
extern Texture2D g_texUiHeaderC, g_texUiHeaderE;                 /* 标题横幅 */
extern Texture2D g_texUiBar;                                     /* 进度条底图 */
extern Font g_fontHud;                       /* 全部字号共用同一 Fusion Pixel 12px 字体图集 */
extern Font g_fontBig;
extern Font g_fontTitle;
extern Font g_fontHeading;
extern Sound g_sfx[SFX_COUNT];
extern Music g_musicAmbient;                 /* 环境氛围循环（当前未在主循环播放） */
extern Music g_musicOrgan;                   /* 管风琴 BGM（当前未在主循环播放） */
extern Shader g_worldShader;                 /* 世界静态网格 / 门：法线贴图 + 动态点光 + 雾 */
extern Shader g_spriteShader;                /* billboard 精灵：雾 + uvRect + alphaCut */
extern Shader g_propShader;                  /* 道具：三向投影 UV + 动态点光 + 法线贴图 + 雾 */
extern Shader g_postShader;                  /* 后处理：低分辨率放大 + 暗角 / 受伤 / 低血 / 枪口闪 */
extern Shader g_shadowShader;                /* 接地软阴影（角色 / 道具脚下的径向渐变 alpha） */
extern RenderTexture2D g_target;             /* 640×400 低分辨率渲染目标 */
extern Camera3D g_renderCam;                 /* 当前帧的渲染相机（render.c 设置，各 Draw 函数共享） */
extern Mesh g_quadMesh;                      /* 单位 billboard 四边形（底边中心为原点） */
extern Material g_quadMat;                   /* billboard 材质（绑定 g_spriteShader） */
/* 着色器 uniform 句柄（GetShaderLocation 缓存，避免每帧按名字查询）
 * world / prop 的 uniform 句柄由 world.c 按 shader.id 内部缓存（World_SetupShader）。 */
extern int g_sprLocFogColor, g_sprLocFogStart, g_sprLocFogEnd, g_sprLocFogDensity; /* sprite.fs */
extern int g_sprLocTint, g_sprLocUvRect, g_sprLocAlphaCut;                         /* sprite.fs */
extern int g_postTime, g_postDamage, g_postLowHealth, g_postMuzzle;                /* post.fs */
extern float g_spriteViewYaw;                /* 当前相机 yaw（billboard 精灵用；v2.4 起敌人 3D 模型不再用它） */
extern DevMode g_dev;                        /* dev.c：开发者会话开关 */
extern DevState g_devUI;                     /* dev.c：开发者面板 UI 状态 */
extern Impact g_impacts[MAX_FX_MARKS];       /* fx.c：弹孔贴花池 */
extern GoreSprite g_gore[MAX_GORE_SPRITES];  /* fx.c：血花池 */

/* 加载 / 卸载全部资源（Assets_Load 末尾会调用 Assets_InitMeshes 与 Render 前置资源） */
void Assets_Load(void);
void Assets_Unload(void);
/* 建立单位 billboard 网格与共享材质（Assets_Load 内部调用） */
void Assets_InitMeshes(void);
void Assets_SetCursorVisible(bool visible);
/* 播放音效：PlaySfx 固定音高；PlaySfxPitch 带随机音高（脚步 / 破碎 / 受击等） */
void Assets_PlaySfx(SfxId id, float volume);
void Assets_PlaySfxPitch(SfxId id, float volume, float pitch);

/* ------------------------------------------------------------------------- */
/* content.c —— 内容包加载（入口 resources/game.json）：把“游戏设定”与引擎机制分离 */
/* ------------------------------------------------------------------------- */

/* 读取资源清单并加载武器 / 敌人 / 拾取物 / 道具原型 / 掉落表 / 规则 / 文案。
 * 必须在 Assets_Load 最前面调用（它还会加载武器视图、敌人与拾取物贴图）。 */
int Content_Load(const char *manifestPath);
void Content_Unload(void);
const char *Content_LevelPath(void);
/* 文案：Loc_Get 取模板（缺失时返回 key 本身）；Loc_Fmt 用成对的 "{name}", value ... 替换占位符，
 * 以 NULL 结束。返回值指向轮转的静态缓冲区。 */
const char *Loc_Get(const char *key);
const char *Loc_Fmt(const char *key, ...);
int Content_FindWeapon(const char *id);
int Content_FindEnemy(const char *id);
int Content_FindPickup(const char *id);
int Content_FindPropType(const char *id);
int Content_FindLootTable(const char *id);
/* 按 rules.json 的 objectives 规则计算当前目标文案（Game_ObjectiveText 内部调用）。 */
const char *Content_ObjectiveText(void);

/* ------------------------------------------------------------------------- */
/* world.c —— 数据驱动关卡加载、3D 碰撞与高度、射线、动态门、寻路、动态光照、网格 */
/* ------------------------------------------------------------------------- */

/* 读取 resources/levels/*.json，重建材质 / 静态网格 / 门 / 光源 / 寻路表。
 * 每次 Level_ReloadLayoutAndSpawn 都会调用（重新开局会复位所有门的状态）。 */
bool World_LoadLevel(const char *path);
bool World_InBounds(int cx, int cy);
bool World_NavBlocked(int cx, int cy);   /* 敌人寻路用：墙 / 关闭的门 / 实心道具均不可走 */
void World_RebuildNav(void);

/* ---- 高度 / 碰撞（真实 Y 轴；CELL/MAP 只用于寻路与区域） ---- */
/* 查询 (x,z) 处不高于 maxY 的最高可行走面（FLOOR 盒体顶面 / 楼梯坡面）。
 * outFound 可为 NULL；找不到返回 -1000。 */
float World_GroundY(float x, float z, float maxY, bool *outFound);
/* 脚底圆柱半径范围内（footprint）的最高支撑面：地板 / 楼梯 / 实心盒顶 / 实心道具顶。
 * 用于玩家 / 敌人的移动、贴地与落地（World_GroundY 仅地面，供出生点 / 掉落 / 阴影）。 */
float World_StandY(float x, float z, float maxY, float radius, bool *outFound);
/* 圆柱 (x,z,radius) 在竖直区间 [y0,y1] 内是否撞到静态实体 / 关闭的门 / 实心道具。 */
bool World_BlockedAt3D(float x, float z, float radius, float y0, float y1);
/* 头部从 oldHead 升到 newHead 是否撞到某个碰撞体 / 实心道具的底面；outBottom 为最低阻挡底面。 */
bool World_CeilingHit(float x, float z, float radius, float oldHead, float newHead, float *outBottom);
/* 地面移动（玩家）：分轴尝试，允许迈上不超过 stepUp 的台阶/楼梯并贴地。 */
bool World_TryStepMove(Vector3 *pos, float dx, float dz, float radius, float bodyHeight, float stepUp);
/* 空中移动（玩家跳跃时）：只看身体区间的阻挡，不改 pos->y。 */
bool World_AirMove(Vector3 *pos, float dx, float dz, float radius, float bodyHeight);
/* 敌人 / 测试行走：分轴滑动并随时贴合脚下地面高度（含楼梯）。参数是脚底中心位置。 */
bool World_MoveActor(Vector3 *pos, float dx, float dz, float radius);
/* 脚下表面的脚步分类：0 = 石，1 = 木，2 = 地毯（玩家脚步 / 开火环境音按它选音效）。 */
int World_SurfaceKindAt(float x, float z, float feetY);

/* ---- 动态门 ---- */
void World_UpdateDoors(float dt);         /* 每帧推进开门动画（木门旋转 / 铁闸上升） */
int World_DoorCount(void);
int World_FindDoor(const char *id);
bool World_DoorIsOpen(int idx);           /* 已开始打开或已完全打开（不再阻挡） */
bool World_DoorIsFullyOpen(int idx);
bool World_DoorIsClosed(int idx);
bool World_DoorIsGate(int idx);
const char *World_DoorId(int idx);
const char *World_DoorLabel(int idx);
Vector3 World_DoorCenter(int idx);
void World_OpenDoor(int idx);             /* 开始开门动画并刷新寻路 */

/* ---- 射线 ---- */
/* 完整命中信息（静态几何 / 关闭的门 / 实心道具），返回最近命中距离（未命中返回 maxDist）。 */
float World_RaycastFull(Vector3 origin, Vector3 dir, float maxDist, WorldHit *out);
float World_Raycast(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal);
float World_RaycastEx(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal, int *outProp);
float World_RaycastWalls(Vector3 origin, Vector3 dir, float maxDist, bool *outHit);
bool World_HasLOS(Vector3 a, Vector3 b);

/* ---- 道具 ---- */
void World_DamageProp(int idx, float dmg, Vector3 hitPos, Vector3 dir);
void World_PruneProps(float dt);
void World_DrawProps(void);
/* 内置基本体道具的「实际绘制」世界 Y 范围（网格包围盒 + 平移量），回归测试用：
 * 圆柱 / 方块道具的最低点都必须等于逻辑脚底 p->pos.y。 */
bool World_PropVisualYRange(const Prop *p, float *outMinY, float *outMaxY);

/* ---- 渲染 ---- */
void World_DrawBatches(void);             /* 静态世界（按材质分批的 Mesh） */
void World_DrawDoors(void);               /* 动态门（旋转木门 / 上升铁闸） */
void World_DrawGroundShadows(void);       /* 道具与敌人脚下的接触阴影（在道具/角色之前绘制） */
void World_SetupShader(Shader sh, const Camera3D *cam, float time);
void World_SetShaderFogDensity(Shader sh, float density);

/* ---- 关卡数据访问（level.c / player.c / render.c 用） ---- */
const Atmosphere *World_Atmosphere(void);
Vector3 World_SpawnPos(void);
float World_SpawnYaw(void);
int World_PropDefCount(void);
const PropDef *World_PropDefAt(int i);
int World_PickupDefCount(void);
const PickupDef *World_PickupDefAt(int i);
int World_EnemySpawnCount(void);
const EnemySpawnDef *World_EnemySpawnAt(int i);
int World_LandmarkCount(void);
const LandmarkDef *World_LandmarkAt(int i);
/* 世界坐标 → 中文区域名（HUD 左上角显示）；按 JSON zones 顺序匹配。 */
const char *World_ZoneName(Vector3 pos);

/* ------------------------------------------------------------------------- */
/* fx.c —— 粒子 / 曳光 / 弹孔 / 血花 / 屏幕消息 / 拾取物                        */
/* ------------------------------------------------------------------------- */

void FX_Reset(void);                                   /* 清空粒子、曳光、消息、血花（新开局） */
void FX_Update(float dt);                              /* 每帧推进所有特效寿命 */
void FX_SpawnBlood(Vector3 pos, Vector3 dir, int count); /* 敌人中弹血雾粒子 */
void FX_SpawnSparks(Vector3 pos, Vector3 dir, int count, Color base, bool cool); /* 火花（金属 / 破坏） */
void FX_SpawnDust(Vector3 pos, int count, Color color); /* 尘土 / 木屑烟尘 */
void FX_AddTracer(Vector3 a, Vector3 b, Color color, float life); /* 添加曳光 */
void FX_DrawTracers(void);                             /* 世界空间绘制曳光线 */
void FX_DrawParticles(Camera3D cam);                   /* 面向相机的粒子 billboard */
void FX_Message(const char *text, Color color, float duration); /* 中央顶部消息 */
void FX_DrawMessages(void);                            /* 2D 层绘制消息（HUD 阶段） */
void FX_SpawnMuzzleSmoke(Vector3 pos, Vector3 dir, Color color); /* 枪口烟雾粒子 */
void FX_DrawImpacts(void);                             /* 绘制弹孔贴花 */
/* 生成弹孔（带贴图旋转）；wood / metal 决定残留色与声音分类 */
void FX_SpawnImpact(Vector3 pos, Vector3 normal, bool wood, bool metal);
void FX_SpawnImpactSmoke(Vector3 pos, Vector3 normal, bool wood); /* 命中时短促烟尘 */
/* 敌人被击中 / 爆头 / 击杀时的血花与血雾（头爆 / 击杀更大量） */
void FX_SpawnGore(Vector3 pos, Vector3 dir, int count, bool head, bool killed);
void FX_SpawnGoreSplat(Vector3 pos, Vector3 dir, float size, bool head, bool killed);
/* 道具破碎碎片：material 取 PROP_MAT_*；heavy 时碎片更大更多（并伴随金属火花） */
void FX_SpawnDebris(Vector3 pos, Vector3 dir, int material, int count, bool heavy);
/* 仅推进弹孔 / 血花贴花寿命（比 FX_Update 慢一拍，供暂停时也淡出？实际由 FX_Update 调用） */
void FX_UpdateMarks(float dt);
void Impacts_Reset(void);                              /* 清空弹孔 / 贴花（新开局） */

void Pickups_Reset(void);                              /* 清空拾取物（重载关卡时） */
/* 按世界坐标（x, 底部高度, z）生成拾取物（关卡固定布置用）。 */
bool Pickup_Spawn(PickupKind kind, Vector3 pos);
/* 按世界坐标生成掉落拾取物：自动贴到脚下地面，并把卡进墙里的落点推到 0.6m 外的空地 */
void Pickup_SpawnWorld(PickupKind kind, Vector3 pos);
/* 按敌人类型掉落（enemies.json → lootTable 的加权掉落表） */
void Pickup_DropLoot(Vector3 pos, EnemyType type);
/* 每帧检测玩家与拾取物的水平距离（1.15m / 圣印 1.45m），可拾取则调用 Player_Pickup */
void Pickup_UpdateAll(float dt);
void Pickup_DrawAll(Camera3D cam, Vector3 camPos, float time);

/* ------------------------------------------------------------------------- */
/* enemy.c —— 敌人 AI 状态机、近战 / 砸地 / 吐酸攻击、酸液弹、视线与寻路        */
/* ------------------------------------------------------------------------- */

void Enemy_ResetAll(void);                              /* 清空敌人表（重载关卡时） */
/* 生成敌人：type 类型、脚底世界坐标 pos、初始朝向 yawDeg（度） */
bool Enemy_Spawn(EnemyType type, Vector3 pos, float yawDeg);
/* 每帧驱动所有敌人与酸液弹：状态机、移动、攻击结算、投射物、死亡过渡 */
void Enemy_UpdateAll(float dt);
/* 对敌人造成伤害（玩家子弹调用）：head 是否爆头（乘 g_weaponDefs 的倍率 + 判定），
 * 会处理受击硬直 / 闪白 / 血花 / 死亡与击杀计分（g_game.kills / score）。 */
void Enemy_TakeDamage(Enemy *e, float dmg, bool head, Vector3 dir);
/* 射线检测敌人（敌人用竖直胶囊 / 包围盒 + 头部区域；返回值指向命中的敌人，
 * outDist / outHead / outPoint 可选）。 */
Enemy *Enemy_Raycast(Vector3 origin, Vector3 dir, float maxDist, float *outDist, bool *outHead, Vector3 *outPoint);
/* 枪声 / 爆炸等噪声：radius 内的 IDLE 敌人会被惊动并开始追击（玩家开火调用） */
void Enemy_AlertNoise(Vector3 pos, float radius);
/* 用目标位置重建 BFS 距离场（供敌人朝玩家寻路）；dist 为 [y][x] 数组 */
void Enemy_RebuildField(Vector3 target, int dist[MAP_H][MAP_W]);
Enemy *Enemy_GetBoss(void);                             /* 找到仍存活的 boss 原型敌人（测试 / HUD 用） */
/* 绘制当前所有酸液弹（球体，绿浊色；由 Render_Frame 在 3D 阶段调用） */
void Enemy_DrawProjectiles(void);
/* 投射物只读访问（测试 / 调试）：当前数量与第 i 个（active 才有效） */
int Enemy_ProjectileCount(void);
const EnemyProjectile *Enemy_ProjectileAt(int i);

/* ------------------------------------------------------------------------- */
/* enemy3d.c —— 敌人的 3D 模型 / 骨骼动画（v2.4，见 resources/models/enemies）   */
/* ------------------------------------------------------------------------- */

/* 读取 g_enemyDefs[] 的 modelPath，LoadModel + LoadModelAnimations，按 clip 名解析
 * idle/move/attack/hit/death 下标与时长并写回 EnemyDef；返回 false 表示有原型缺失 /
 * 加载失败（进程不崩，坏掉的敌人不会绘制）。调用者：Content_Load（GL 已就绪）。 */
bool Enemy3D_LoadAll(void);
void Enemy3D_UnloadAll(void);                           /* UnloadModelAnimations + UnloadModel（Content_Unload） */
void Enemy3D_DrawAll(void);                             /* 按敌人状态设姿态并 DrawModelEx（Render_Frame） */
int Enemy3D_LoadedModelCount(void);                     /* 实际加载的 GLB 资产数（brute 被两个原型复用只算 1） */
int Enemy3D_LoadedClipCount(int assetIndex);            /* 某资产的动画总数（测试用） */

/* ------------------------------------------------------------------------- */
/* level.c —— 关卡布置（火把 / 道具 / 拾取物 / 敌人）与掉落表                   */
/* ------------------------------------------------------------------------- */

void Level_ResetDynamic(void);                          /* 清空动态对象（拾取物 / 特效 / 敌人） */
/* 重载地图并布置整关：开门状态清零、重建网格与寻路、摆火把 / 道具 / 拾取物 / 敌人，
 * 并调用 Player_ResetForLevel()。Game_StartNew() 会调用它。 */
void Level_ReloadLayoutAndSpawn(void);
/* 道具被打碎时按 p->loot 查掉落表，在 at 处生成补给（木箱 / 油桶 / 长椅各有表） */
void Level_OnPropDestroyed(const Prop *p, Vector3 at);
/* 通用加权掉落表（g_lootTables[]）：weight>0 抽一项、weight==0 必掉、支持条件与偏移。 */
void Level_DropLootTable(int tableIdx, Vector3 pos);

/* ------------------------------------------------------------------------- */
/* player.c —— 玩家移动 / 武器 / 拾取 / 交互 / 第一人称绘制                      */
/* ------------------------------------------------------------------------- */

void Player_ResetForLevel(void);                        /* 新开局 / 重开：重置玩家并恢复开发者解锁的武器 */
void Player_Update(float dt);                           /* 每帧更新（输入、移动、武器、交互、镜头） */
Camera3D Player_GetCamera(void);                        /* 当前玩家视角相机（render.c / fx.c 使用，含开火画面抖动） */
Camera3D Player_GetAimCamera(void);                     /* 瞄准用相机：不含开火抖动，保证画面抖但不影响弹道 */
void Player_Damage(float dmg, Vector3 from);            /* 受伤（护甲吸收 50%；invulnerable 时忽略） */
void Player_AddShake(float amount);
bool Player_CanPickup(PickupKind kind);                 /* 是否可拾取（满血 / 满甲 / 已拥有 / 弹药上限等） */
bool Player_Pickup(PickupKind kind);                    /* 执行拾取：加数值 / 给武器 / 圣印，写提示与音效 */
void Player_DrawViewModel(void);                        /* 绘制第一人称武器（在低分辨率目标内） */
void Player_DrawHitmarker(void);                        /* 绘制准星 / 命中 / 爆头标记（HUD 空间） */
const char *Player_CurrentInteractPrompt(void);         /* 准星下方交互提示（NULL 表示不显示） */
void Player_Interact(void);                             /* 按 E：开门 / 开铁闸 / 推密墙（Player_Update 内调用） */
void Player_ProbeInteraction(void);                     /* 每帧探测准星指向的可交互格并生成提示 */
void Player_TestFire(void);                             /* 测试用：绕过扳机状态直接开一枪（走完整 FireWeapon 流程） */
int Player_CurrentWeapon(void);
void Player_RequestWeapon(int slot);                    /* 请求切枪：处理收枪 / 举枪 / 取消 / 最后请求优先 */
void Player_DrawShotFeedback(void);                     /* 命中火花等 2D 反馈（HUD 空间） */

/* dev.c：可选开启的本地开发者会话，无命令行参数、不写磁盘、不联网。
 * 在标题 / 暂停 / 游玩界面 1.6s 内依次按 O → K → V 打开面板。 */
void Dev_ResetSession(void);
void Dev_UpdateInput(int state, float dt);              /* 每帧处理秘钥序列与面板导航 */
void Dev_Select(int index);                             /* 执行面板第 index 项（开关 / 解锁 / 补满） */
const char *Dev_Options(int index);                     /* 第 index 项的中文名 */
bool Dev_IsToggleOn(int index);                         /* 该项开关当前是否开启 */
bool Dev_IsActionEnabled(int index);
const char *Dev_ToggleLabel(int index);                 /* 开关状态文本：已开启 / 已关闭 / 已解锁 / 未解锁 */
const char *Dev_PanelHint(void);                        /* 面板底部操作提示 */

/* hud.c：界面字体辅助（全部共用 assets.c 的像素字体内存）。 */
Font Game_GetUiFont(int kind, int size);
void Game_ReleaseUiFonts(void);

/* ------------------------------------------------------------------------- */
/* render.c —— 低分辨率场景 / billboard / 屏幕空间武器 / 后处理 / HUD / UI 绘制   */
/* ------------------------------------------------------------------------- */

void Render_Init(void);                                 /* 初始化（依赖 Assets_Load 之后；建立尺寸相关状态） */
void Render_Shutdown(void);
void Render_Frame(void);                                /* 绘制整帧：3D 世界 + 精灵 + 视图武器 → post 后处理 → HUD */
/* 画一个朝向相机的 billboard（世界空间）：uv 为图集子矩形 (x,y,w,h)，tint 为颜色 */
void Render_DrawBillboard(Texture2D tex, Vector4 uv, Vector3 pos, float w, float h, Color tint);
/* 场景 landmark 本帧的绘制朝向（弧度）：portal 用数据里的固定 yawDeg（与相机无关，
 * 0 = 面向 +Z）；banner 仍面向相机。绘制与回归测试共用，保证测的就是实际画法。 */
float Render_LandmarkYawRad(const LandmarkDef *l, Vector3 camPos);
void Render_DrawViewModelLayer(void);                   /* 低分辨率目标内绘制武器视图（渲染顺序需要可单独调用） */
/* 9-slice 面板（四角/边保持，中心拉伸）与水平 3-slice（按钮 / 横幅）绘制 */
void UI_DrawNineSlice(Texture2D tex, Rectangle dst, float srcMargin, float scale, Color tint);
void UI_DrawThreeSlice(Texture2D tex, Rectangle src, float capL, float capR, Rectangle dst, float scale, Color tint);
Camera3D TitleCameraForFx(void);                        /* 标题界面的环绕相机 */
void Render_DrawViewModelInHud(void);                   /* 内部辅助：HUD 阶段补画武器（保证遮挡顺序） */
bool Game_IsPlaying(void);                              /* 状态 == STATE_PLAYING */

/* ------------------------------------------------------------------------- */
/* game.c（状态机、菜单、覆盖层）与 main.c                                       */
/* ------------------------------------------------------------------------- */

void Game_Init(void);                                   /* 载入关卡、初始化状态（Assets_Load 之后调用） */
void Game_Update(float dt);                             /* 每帧逻辑入口：菜单输入 / 游玩更新 / 状态切换 */
void Game_DrawOverlay(void);                            /* 绘制覆盖层：HUD、菜单、暂停、帮助、结算、开发者面板 */
void Game_SetState(GameState s);                        /* 统一切换状态并重置计时 / 光标 */
void Game_StartNew(void);                               /* 开始新一局：重置统计与关卡，进入 STATE_PLAYING */
const char *Game_ObjectiveText(void);                   /* HUD 底部目标提示文本（随进度变化） */
void Game_FormatTime(float seconds, char *out, size_t outSize); /* 秒 → "mm:ss" */

/* autoshot.c（仅 -DAUTOSHOT 构建时使用）：自动截图 + 交互 / 流程回归 */
void AutoShot_Run(void);

#endif /* OBSIDIAN_KEEP_GAME_H */

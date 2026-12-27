/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 程序入口（src/main.c）
 * =============================================================================
 *
 *  main.c 只负责三件事：
 *    1. 初始化窗口 / 音频 / 帧率，并把工作目录切进 resources/（SetupPaths）；
 *    2. 调用 Assets_Load() 载入全部贴图 / 字体 / 音效 / 着色器；
 *    3. 运行主循环：Game_Update(dt) → Render_Frame() → Game_DrawOverlay()。
 *
 *  其余所有逻辑都拆在各自模块里，模块之间通过 game.h 中的声明互相调用：
 *
 *    assets.c   贴图、字体、音效、着色器、共享 billboard 网格
 *    world.c    地图字符网格、碰撞、射线检测、烘焙光照、世界静态网格、道具绘制
 *    level.c    火炬 / 道具 / 拾取物 / 敌人的关卡布置与掉落表
 *    player.c   移动、武器、拾取、交互、第一人称武器绘制
 *    enemy.c / enemy3d.c  3D 僵尸 AI（近战 / 砸地 / 吐酸）与蒙皮动画 / 绘制
 *    fx.c       粒子、曳光、弹孔、血花、屏幕消息、拾取物
 *    render.c   低分辨率 3D 场景 → 后处理放大 → HUD / UI
 *    game.c     状态机、菜单、覆盖层、计分
 *    dev.c      开发者面板（O→K→V 开启的会话内作弊选项）
 *    autoshot.c 可选自动截图 / 回归脚本（仅 -DAUTOSHOT 编译时链接）
 *
 *  条件编译开关：
 *    DEV_CAPTURE  由外部测试 harness 提供 DevCapture_Run()，直接跑截图脚本后退出
 *    AUTOSHOT     链接 src/autoshot.c，调用 AutoShot_Run() 走完整流程回归
 * =============================================================================
 */
#include "game.h"
#include "resource_dir.h"   /* raylib-quickstart 模板提供：SearchAndSetResourceDir() */
#include <stdio.h>
#include <string.h>

/* 截图输出目录的绝对路径，main() 启动时由 SetupPaths() 解析；F12 与测试脚本共用。 */
char g_screenshotDir[SHOT_DIR_MAX] = "screenshots";

/*
 * SetupPaths —— 定位并切换资源目录，同时解析截图目录。
 *
 * 1. SearchAndSetResourceDir("resources") 会在当前目录、exe 所在目录及上级目录里
 *    寻找 resources/，找到后把进程工作目录切进去；这样后续所有素材路径都可以写成
 *    "textures/xxx.png" 这样的相对路径。
 * 2. 截图目录取「resources 的上级目录 / screenshots」的绝对路径：先把当前目录
 *    末尾的 "resources" 去掉，再拼上 "/screenshots"，并确保目录存在。
 */
static void SetupPaths(void)
{
    if (!SearchAndSetResourceDir("resources"))
        TraceLog(LOG_WARNING, "RESOURCE: resources/ not found next to \"%s\"", GetWorkingDirectory());

    /* 截图目录：从 resources/ 的绝对路径回退一级，再追加 screenshots。
     * raylib 的 TakeScreenshot 相对路径会拼到当前目录上，所以必须用绝对路径。 */
    snprintf(g_screenshotDir, sizeof(g_screenshotDir), "%s", GetWorkingDirectory());
    size_t len = strlen(g_screenshotDir);
    while (len > 0 && (g_screenshotDir[len - 1] == '/' || g_screenshotDir[len - 1] == '\\'))
        g_screenshotDir[--len] = '\0';
    if (len >= 9 && strcmp(g_screenshotDir + len - 9, "resources") == 0)
        g_screenshotDir[len - 9] = '\0';
    strncat(g_screenshotDir, "/screenshots", sizeof(g_screenshotDir) - strlen(g_screenshotDir) - 1);
    MakeDirectory(g_screenshotDir);
}

/*
 * main —— 启动窗口、加载资源、进入主循环。
 *
 * 帧循环顺序：
 *   Game_Update(dt)   先跑逻辑（可能切换状态 / 触发开火 / 更新玩家相机）
 *   Render_Frame()    渲染 3D 世界 + HUD 到 640×400 目标，再经 post.fs 放大到窗口
 *   Game_DrawOverlay() 画菜单 / 暂停 / 结算 / 开发者面板等 2D 覆盖层
 *   F12               在 screenshots/ 下保存当前整帧截图
 *
 * 返回值：0 表示正常退出。
 */
int main(void)
{
    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(SCREEN_W, SCREEN_H, "FPS");   /* real title comes from locale once the content pack is loaded */
    SetExitKey(KEY_NULL);           /* 禁用 Esc 直接关窗口：Esc 在游戏里是暂停键 */
    InitAudioDevice();
    SetTargetFPS(60);

    SetupPaths();       /* -> 工作目录 = resources/；g_screenshotDir = <project>/screenshots */

    Assets_Load();      /* 全部素材 + 着色器 + billboard 网格 + 低分辨率渲染目标 */
#ifdef DEV_CAPTURE
    /* 外部截图脚本（不属于仓库）：在 InitWindow / Assets_Load 之后接管，跑完直接返回 */
    extern int DevCapture_Run(void);
    return DevCapture_Run();
#endif
    Render_Init();      /* 初始化 render.c 内部状态（依赖 g_target 等已加载资源） */
    Game_Init();        /* 第一次载入关卡并进入标题状态 */

#ifdef AUTOSHOT
    /* 自动回归：不进入交互循环，由 autoshot.c 驱动整套画面与交互测试 */
    AutoShot_Run();
#else
    while (!WindowShouldClose() && !g_game.quitRequested) {
        /* dt 夹在 [0, 0.05] 秒：避免切到后台回来时出现超大时间步长把物理算穿 */
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;
        if (dt < 0.0f) dt = 0.0f;

        Game_Update(dt);

        BeginDrawing();
        ClearBackground(BLACK);
        Render_Frame();       /* 场景 + HUD（低分辨率世界 → 后处理放大 → 2D HUD） */
        Game_DrawOverlay();   /* 菜单 / 覆盖层（最高层 2D，含开发者面板） */
        EndDrawing();

        if (IsKeyPressed(KEY_F12)) {
            /* 按 F12 保存整帧到 screenshots/obsidian_keep_XX.png，序号递增 */
            static int shotIndex = 0;
            char path[SHOT_DIR_MAX + 32];
            snprintf(path, sizeof(path), "%s/obsidian_keep_%02d.png", g_screenshotDir, shotIndex++);
            TakeScreenshot(path);
        }
    }
#endif

    /* 逆序释放：先卸素材（含着色器 / 网格 / 渲染目标），再关音频与窗口 */
    Assets_Unload();
    Render_Shutdown();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}

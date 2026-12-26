/*
 * =============================================================================
 *  黑曜堡 · OBSIDIAN KEEP —— 界面字体辅助（src/hud.c）
 * =============================================================================
 *
 *  工程里所有 UI（菜单、HUD、开发者面板、结算页）都使用同一套 Fusion Pixel 12px
 *  像素字体（resources/fonts/fusion-pixel-12px-proportional-zh_hans.ttf）。
 *  assets.c 在启动时根据 resources/fonts/ui_glyphs.txt 一次性构造出包含全部中文
 *  字符的字体图集，并让 g_fontHud / g_fontBig / g_fontTitle / g_fontHeading 四个
 *  句柄共享这一份内存（同一个 Font 结构体值的拷贝）。因此这里不需要也不应该在
 *  运行时再构造额外图集，只需按调用方需要返回对应句柄即可。
 *
 *  注意：修改 src/ 中任何"会被绘制到屏幕上的"中文字符串后，需要把新出现的汉字补充
 *  到 resources/fonts/ui_glyphs.txt（该文件是传给 LoadFontEx 的字符清单，只影响
 *  字体图集包含哪些字；注释里的汉字不需要加入）。否则新字符会显示为缺字方框。
 * =============================================================================
 */
#include "game.h"

/*
 * Game_GetUiFont —— 按用途返回界面字体。
 * 参数：kind 0 = 大号标题字体（g_fontBig），非 0 = HUD 字体（g_fontHud）；
 *       size 仅为兼容旧调用保留（实际字号由绘制时的 fontSize 参数决定）。
 * 说明：四个 Font 句柄底层是同一图集，区别只在调用方的语义命名。
 */
Font Game_GetUiFont(int kind, int size)
{
    (void)size;
    return kind ? g_fontHud : g_fontBig;
}

/*
 * Game_ReleaseUiFonts —— 释放 UI 字体的钩子。
 * 目前字体所有权完全归 assets.c（Assets_Unload 中统一 UnloadFont），这里无操作，
 * 仅保留调用点以便未来若引入独立字体资源时有释放位置。
 */
void Game_ReleaseUiFonts(void)
{
    /* 无需释放：字体由 assets.c 的 Assets_Unload 统一卸载。 */
}

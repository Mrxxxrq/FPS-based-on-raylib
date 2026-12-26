/*
 * UI typography helper.  The four shipped fonts already include every glyph
 * collected in resources/fonts/ui_glyphs.txt (refreshed from src/ when copy
 * changes), so the overlay simply borrows them instead of building extra
 * atlases at runtime.
 */
#include "game.h"

Font Game_GetUiFont(int kind, int size)
{
    (void)size;
    return kind ? g_fontHud : g_fontBig;
}

void Game_ReleaseUiFonts(void)
{
    /* Nothing owned here: the fonts belong to assets.c. */
}

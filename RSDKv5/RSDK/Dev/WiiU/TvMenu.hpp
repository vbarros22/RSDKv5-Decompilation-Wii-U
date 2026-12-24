#ifndef TV_MENU_WIIU_HPP
#define TV_MENU_WIIU_HPP
// SELECT's menu on the TV (the GamePad's - button): the pause menu of tinaut1986's Sonic Mania Vita port (VitaUi.cpp
// there), widescreen, over the game's picture, worked with the buttons. While it is open the game stands still.
// Drawn by the CPU into a 960x544 canvas, a texture of it on each renderer that shows it (the TV's, and the GamePad's
// while it mirrors the game). See TvMenu.cpp.
#if RETRO_USE_GAMEPAD_UI
#include <SDL.h>
#include <stdint.h>
namespace TvMenu
{
// The buttons it reads (TestHold), as SDL's game controllers name them
enum : unsigned {
    PAD_UP     = 1u << 0,
    PAD_DOWN   = 1u << 1,
    PAD_LEFT   = 1u << 2,
    PAD_RIGHT  = 1u << 3,
    PAD_OK     = 1u << 4, // A
    PAD_BACK   = 1u << 5, // B
    PAD_X      = 1u << 6,
    PAD_Y      = 1u << 7,
    PAD_L      = 1u << 8,
    PAD_R      = 1u << 9,
    PAD_SELECT = 1u << 10, // -
    PAD_START  = 1u << 11, // +
};
// After the TV's renderer: the console's font (Init with no arguments) or the TrueType file given (tests).
bool Init();
bool Init(const void *ttf, unsigned ttfSize);
void Shutdown();
// Once the game config is loaded, before the first scene: the game's art (HUD, letters, buttons) from its own sprites.
void LoadArtAtBoot();
// Once an engine pass, before it: SELECT opens the menu, the menu's input. True while it is open: the pass is skipped
// (the game stands still) and the last picture is shown again under it.
bool Frame();
bool IsOpen();
// Once a picture is shown (the FPS counter).
void FrameShown();
// The canvas over what `renderer` has drawn, as large as its logical size (the game's picture): before its present.
void DrawOverlay(SDL_Renderer *renderer);
// The game's small letters (UI/SmallFont.bin, copied at boot) for the GamePad screen with OPTIONS > FONT on GAME: the
// character's pixels (RGBA, R in the low byte; NULL for a space), size and its top from the line's middle. False: none.
bool GameLetter(int c, const uint32_t **pix, int *w, int *h, int *py);
// Tests: buttons held (PAD_*), and the canvas as it is now (RGBA, R in the low byte).
void TestHold(unsigned buttons);
const uint32_t *TestCanvas(int *w, int *h);
int TestRedrawUs(); // a redraw now, its time

} // namespace TvMenu
#endif
#endif

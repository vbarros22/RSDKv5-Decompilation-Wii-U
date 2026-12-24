#ifndef GAMEPAD_UI_WIIU_HPP
#define GAMEPAD_UI_WIIU_HPP

// The GamePad's own screen while the game plays on the TV: the second-screen UI of tinaut1986's Sonic Mania 3DS port
// (its bottom screen, BottomUi.cpp there) brought to the Wii U. Tabs: GAME (time, rings, score and lives in the game's
// own HUD art, the save's emeralds, the item boxes just opened), ACHIEVEMENTS, OPTIONS and EXTRAS (immortal, air jump,
// stage select). OPTIONS > GAMEPAD > MIRROR gives the GamePad back to the game (off-TV play); holding a finger on the
// touch screen for a second brings this screen back.
//
// How it reaches the GamePad: a second SDL window (SDL_WINDOW_WIIU_GAMEPAD_ONLY) with its own renderer. While it shows
// this screen, SDL_HINT_WIIU_DRC_WINDOW tells the Wii U renderer that the TV window is the TV's only (no copy to the
// GamePad, no swap) and that the GamePad window's present swaps both screens, once a frame, so the game stays at 60.

#if RETRO_USE_GAMEPAD_UI

#include <SDL.h>
#include <stdint.h>

namespace GamepadUi
{

// Before the TV window is made (the window made last gets the focus): the GamePad window. False: no GamePad screen.
bool MakeWindow();
// After the TV window's renderer: the GamePad renderer, the font, the options.
bool Init();
// The drawing on a renderer of the caller's (tests): `ttf` the font file in memory, or NULL.
bool InitWith(SDL_Renderer *renderer, const void *ttf, unsigned ttfSize);
void Shutdown();

// The GamePad shows this screen now (not mirroring the game, and up).
bool ShowsUi();

// Once the game config is loaded, before the first scene: the HUD art from the game's own sprites.
void LoadArtAtBoot();

// An SDL event: true when the GamePad screen took it (a touch on it), so the game must not see it.
bool TakeEvent(const SDL_Event &event);

// Once a frame, right after the TV's picture is presented: the options handed to the game, the touches, the drawing
// and the GamePad's present (which swaps both screens).
void Frame();

// OPTIONS > GAMEPAD: 0 this screen, 1 mirror, 2 off (saved; R3 goes to the next).
void SetMode(int mode);
// For SELECT's menu on the TV (TvMenu.cpp): an achievement's date ("" unknown), the item boxes' row as this screen shows
// it (the types, oldest first; returns how many), and an option it changed (this screen is drawn again).
void AchDate(int i, char *out, unsigned cap);
int RecentItems(int *types, int max);
void Changed();
// Tests: a touch at (x, y) in the 320x240 screen's pixels, held or not.
void TestTouch(int x, int y, bool held);
void TestSetTab(int tab);

} // namespace GamepadUi

#endif

#endif

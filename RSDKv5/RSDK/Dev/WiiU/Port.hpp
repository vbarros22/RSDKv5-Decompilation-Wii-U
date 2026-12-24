#ifndef PORT_WIIU_HPP
#define PORT_WIIU_HPP

// The GamePad screen's options (GamepadUi.cpp), saved in gamepad-screen.ini next to the game's Settings.ini, and what
// they do to the game: the TV's HUD hidden while the GAME tab shows it, the EXTRAS switches, the camera, a scene loaded
// from the stage list. After tinaut1986's 3DS port (Port.cpp there), keeping what the Wii U has use for.

#if RETRO_USE_GAMEPAD_UI

namespace RSDK
{
namespace Port
{

extern int gamepad;      // OPTIONS > GAMEPAD: 0 the second screen (this UI), 1 mirror (the game on the GamePad too), 2 off
extern int hud;          // OPTIONS > TV HUD: 0 shown, 1 auto (hidden while the GAME tab is open), 2 hidden
extern int tab;          // the open tab
extern int theme;        // OPTIONS > THEME
extern int achNotice;    // ACHIEVEMENTS > NOTICE: 0 off, 2 on the GamePad (1, the game's own, is off on the Wii U)
extern bool achSound;    // ACHIEVEMENTS > SOUND: a sparkle when one unlocks
extern bool extras;      // OPTIONS > EXTRAS: shows the EXTRAS tab
extern bool immortal;    // EXTRAS > IMMORTAL (PortGame_Immortal)
extern bool airJump;     // EXTRAS > AIR JUMP (PortGame_AirJump): hold the jump button the game calls X in the air
extern bool cameraAhead; // OPTIONS > CAMERA: AHEAD moves the view ahead of the player at speed
// SELECT's menu on the TV (TvMenu.cpp)
extern int tvTheme;      // its OPTIONS > THEME: 0 CLASSIC, 1 MANIA, 2 PAUSE, 3 MAIN MENU
extern bool gameFont;    // its OPTIONS > FONT: the game's own letters instead of the console's
extern int padFilter;    // its OPTIONS > GAMEPAD FILTER, the mirror's: 0 as the TV, 1 none, 2 clean, 3 CRT light, 4 CRT strong
extern int fps;          // its OPTIONS > SHOW FPS: 0 off, 1 top left, 2 top right, 3 bottom left, 4 bottom right

void Load();
void Save();

void SetExtras(bool on);
// Every frame: IMMORTAL, AIR JUMP and CAMERA handed to the game (GameInfo.c).
void ApplyExtras();
// EXTRAS > STAGES: load that scene of the scene list (category, index in it).
void LoadScene(int category, int scene);
// EXTRAS > STAGES > Videos: the intro, as the title screen plays it.
void PlayIntro(bool altMusic);

// True when entities of this (stage) class must not be drawn: the game's HUD under TV HUD hidden / auto.
bool HideHud(uint16 classID);

} // namespace Port
} // namespace RSDK

#endif

#endif

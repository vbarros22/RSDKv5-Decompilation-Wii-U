# The GamePad screen (Wii U)

While the game plays on the TV, the GamePad shows a screen of its own: the second-screen UI of
[tinaut1986's Sonic Mania 3DS port](https://github.com/tinaut1986/RSDKv5-Decompilation) (its bottom
screen, `RSDKv5/RSDK/Dev/CTR/BottomUi.cpp` there), brought to the Wii U.

| Tab | What |
|---|---|
| GAME | Zone, mode, characters, save slot; TIME, RINGS, SCORE and LIVES drawn with the game's own HUD art (Encore: the team); the save's Chaos Emeralds; the item boxes just opened |
| ACHIEVEMENTS | The 18 achievements, unlock dates, a notice on the GamePad when one unlocks (the game's own pop-up is off on the Wii U) and its sound |
| OPTIONS | GAMEPAD (second screen / mirror), TV HUD (shown / auto / hidden), THEME, CAMERA (classic / ahead), EXTRAS |
| EXTRAS | IMMORTAL, AIR JUMP, STAGES (any scene of the game, the intro) |

**OPTIONS > GAMEPAD > MIRROR** gives the GamePad back to the game, as before (off-TV play). Holding a
finger still on the touch screen for a second brings the GamePad screen back.

The options are saved in `sd:/RSDK/v5/gamepad-screen.ini`, the unlock dates in `achievement-dates.txt`.
The text follows the game's language (English, French, Italian, German, Spanish, Japanese).

## How it works

| File | What |
|---|---|
| `GamepadUi.cpp` | The screen: tabs, touches, the frame. Kept close to the 3DS `BottomUi.cpp`, so changes there carry over. |
| `UiDraw.cpp` | citro2d's calls on an SDL_Renderer: rectangles, triangles, pictures and text in the console's own font (`OSGetSharedData`, rasterised with stb_truetype; a 5x7 bitmap font if it cannot be read), batched into a few `SDL_RenderGeometry` calls. The 320x240 layout is drawn at twice its size into a 854x480 texture. |
| `Port.cpp` | The options and what they do to the game (TV HUD hidden, EXTRAS, camera, scene loading). |
| `PortText.cpp` | The translations, from the 3DS port. |
| `GameInfo.c` | The run in progress, read from the game's state. Built with the game: the game's `wiiu/CMakeLists.txt` adds it. |

The GamePad has its own SDL window (`SDL_WINDOW_WIIU_GAMEPAD_ONLY`) and renderer, made before the TV's
window. Two windows would mean two swaps a frame, each waiting for V-sync (30 fps), so the SDL fork
(`dependencies/wiiu/SDL`) has `SDL_HINT_WIIU_DRC_WINDOW`: while it is on, the TV's window draws on the TV
only and does not swap, and the GamePad's window, presented right after it (`GamepadUi::Frame`, called
at the end of `RenderDevice::FlipScreen`), swaps both screens.

Built when `RETRO_USE_GAMEPAD_UI` is 1: `wiiu/CMakeLists.txt` sets it (option `RSDKv5_WIIU_GAMEPAD_UI`).

## SELECT's menu on the TV (TvMenu.cpp)

The GamePad's - button opens a widescreen menu over the game on the TV, worked with the buttons: the pause menu of
tinaut1986's Vita port (`VitaUi.cpp` there), with the GamePad screen's tabs (GAME, ACHIEVEMENTS, OPTIONS, EXTRAS) and the
Vita's looks CLASSIC, MANIA and PAUSE (its MAIN MENU look was too slow for the Wii U's CPU). While it is open the game stands still: `RetroEngine.cpp` skips the
engine's pass and `FlipScreen` shows the last picture again with the menu over it.

- **Canvas:** the CPU draws into a 960x544 RGBA canvas, as on the Vita, only when something changed. Each renderer that
  shows it (the TV's, and the GamePad's while it mirrors the game) has a texture of it that gets only the rows it lacks,
  drawn over the game's picture at the renderer's logical size (424x240, the same shape).
- **Text:** the console's shared font through stb_truetype, the bold sizes a pixel wider; the game's own letters with
  OPTIONS > FONT. The 8x8 debug glyphs stand in when the font cannot be read.
- **Buttons:** read from every SDL game controller by label: A accepts, B goes back, L / R change the tab, - closes it.
  Drawn as the Wii U's, the game's own Nintendo icons in the styled looks.
- **Shared with the GamePad screen:** the options file (`tvtheme`, `gamefont`, `fps` are this menu's), the achievement
  dates, the item boxes' row, OPTIONS > GAMEPAD (R3 switches between the GamePad screen and MIRROR; OFF only from the menus).
- **Not brought over:** the Vita's updater, DEBUG tab, loading box, picture options, accept button choice, trophy
  pictures (the game's ring stands in) and touch.

#ifndef UI_DRAW_WIIU_HPP
#define UI_DRAW_WIIU_HPP

// The 2D drawing the GamePad screen (GamepadUi.cpp) is made of, on an SDL_Renderer: solid rectangles and triangles,
// pictures cut from textures of ours, and text in the console's own font.
//
// The calls take the 3DS bottom screen's coordinates (320x240) and its citro2d colours (R in the low byte, then G, B,
// A: UiColor32), so the screen's code reads as it did on the 3DS (BottomUi.cpp in tinaut1986's 3DS port). Here they
// draw into a 854x480 texture at twice the size: the 320x240 screen in the middle (UI_OX logical pixels in from the
// left) and the rest for the backdrop. Everything is batched into as few SDL_RenderGeometry calls as possible; the
// depth argument of the 3DS calls is gone: what is drawn later is on top.

#if RETRO_USE_GAMEPAD_UI

#include <SDL.h>
#include <stdint.h>

namespace UiDraw
{

enum {
    W     = 320, // the screen the UI is laid out for
    H     = 240,
    K     = 2,   // texture pixels per UI pixel
    OUT_W = 854, // the GamePad
    OUT_H = 480,
};
// The UI's left edge in UI pixels: the 320 wide screen in the middle of the GamePad's 427
static const float UI_OX = (OUT_W / (float)K - W) / 2.0f;

static inline uint32_t UiColor32(int r, int g, int b, int a)
{
    return (uint32_t)(uint8_t)r | ((uint32_t)(uint8_t)g << 8) | ((uint32_t)(uint8_t)b << 16) | ((uint32_t)(uint8_t)a << 24);
}

// A picture: a rectangle of one of our textures (MakeImage), its pixels in UiColor32 colours, 0 transparent.
struct Image {
    int tex; // our texture's number, -1: none
    int x, y, w, h;
};

// Text flags, as citro2d's
enum { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2, WORD_WRAP = 4 };

// The renderer to draw with (the GamePad window's) and the font: the TrueType file in memory (the console's shared
// font), or NULL for the 5x7 bitmap font. False when the drawing cannot work.
bool Init(SDL_Renderer *renderer, const void *ttf, unsigned ttfSize);
void Shutdown();

// The UI's target texture: Begin clears it to `clear` and starts the drawing, End finishes it. Present copies the last
// finished picture to the window (every frame).
bool Begin(uint32_t clear);
void End();
void Present();

// The batch outside the 320x240 screen (backdrop across the whole GamePad): coordinates from the GamePad's left edge.
void SetOrigin(float x);
void ResetOrigin();

void Rect(float x, float y, float w, float h, uint32_t color);
void Triangle(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2, uint32_t c2);

// A texture of ours, w x h, from UiColor32 pixels (copied): its number, -1 on failure. Made at once if the renderer is
// up, else when the first frame is drawn.
int MakeTexture(const uint32_t *pixels, int w, int h);
// `img` at (x, y), `sx` x `sy` times its size.
void DrawImage(const Image &img, float x, float y, float sx, float sy);

// Text as citro2d draws it with the system font: `scale` 1 is a 30 pixel line; (x, y) the top of the first line, left
// edge, centre or right edge by `flags`; WORD_WRAP breaks lines at `wrapW` pixels.
void Text(const char *s, float x, float y, float scale, uint32_t color, unsigned flags = 0, float wrapW = 0);
// The size `s` takes (the widest line, the lines' height); with WORD_WRAP as wrapped at wrapW.
void TextSize(const char *s, float scale, float *w, float *h, unsigned flags = 0, float wrapW = 0);
float LineHeight(float scale);
// OPTIONS > FONT: the game's own letters where it has them (TvMenu::GameLetter), from the next text drawn.
void UseGameFont(bool on);

} // namespace UiDraw

#endif

#endif

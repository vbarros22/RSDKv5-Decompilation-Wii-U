#include "RSDK/Core/RetroEngine.hpp"
#include "RSDK/Dev/WiiU/TvMenu.hpp"

#if RETRO_USE_GAMEPAD_UI

#include "RSDK/Dev/WiiU/GameInfo.h"
#include "RSDK/Dev/WiiU/GamepadUi.hpp"
#include "RSDK/Dev/WiiU/Port.hpp"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if RETRO_PLATFORM == RETRO_WIIU
#include <coreinit/memory.h>
#endif

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_vorbis/stb_truetype.h"

extern uint8 devTextStencil[]; // Dev/DevFont.hpp (in Drawing.cpp): 8x8 glyphs, a byte a pixel, 0x40 bytes a character

using namespace RSDK;
using namespace TvMenu;

// SELECT's menu on the TV: the pause menu of tinaut1986's Sonic Mania Vita port (VitaUi.cpp there) brought to the Wii U.
// Drawn by the CPU into a 960x544 canvas, as on the Vita, laid over the game's picture (the picture is 424x240, the
// same shape) on the TV and on the GamePad while it mirrors the game. Its tabs are the GamePad screen's: GAME (time,
// rings, score and lives in the game's own HUD art, the save's emeralds, the item boxes just opened), ACHIEVEMENTS,
// OPTIONS and EXTRAS; its four looks are the Vita's: CLASSIC (the 3DS screen's cut panels), MANIA (the game's OPTIONS
// menu), PAUSE (the game's pause menu) and MAIN MENU. The text is the console's own font (the shared system font,
// through stb_truetype), the buttons are the Wii U's (the game's own Nintendo icons in the styled looks). While it is
// open the game stands still: RetroEngine.cpp skips the engine's pass and shows the last picture under it.
//
// What the Vita's has and this does not: the release updater, the DEBUG tab, the loading box, the Vita's picture
// options (scaling, wide view, frame skip), the accept button choice (A accepts on the Wii U, as in the game's menus),
// the trophies' pictures (the game's ring stands in for them) and the touch screen (the GamePad's is its own screen's).

namespace
{

#define DEV_LOG(...) PrintLog(PRINT_NORMAL, __VA_ARGS__)

int64_t NowUs() { return (int64_t)((double)SDL_GetPerformanceCounter() * 1000000.0 / (double)SDL_GetPerformanceFrequency()); }
bool Flash() { return (NowUs() / (1000000 * 8 / 60)) & 1; } // the HUD's 8-frame blink

// The looks (OPTIONS > THEME, Port::tvTheme)
// (The Vita's fourth, MAIN MENU, is left out: on the Wii U's CPU it took ~30 ms a picture and its animations could not
// keep up. Its code stays, unreachable, THEME_MENU past the count.)
enum { THEME_CLASSIC, THEME_MANIA, THEME_PAUSE, THEME_COUNT, THEME_MENU = THEME_COUNT };

// ---------------------------------------------------------------- the canvas

enum { W = 960, H = 544, M = 24, HEADER_H = 60, FOOTER_Y = 500 };

uint32 sCanvas[W * H]; // RGBA (R in the low byte), straight alpha: SDL_PIXELFORMAT_ABGR8888
bool sReady;

// The canvas on a renderer (the TV's, the GamePad's while it mirrors): two textures each, with the rows each lacks. A
// change goes to the one the GPU is not drawing from (the Wii U renderer's SDL_UpdateTexture waits for the GPU to be
// done with a texture: one texture, brought up to date every redraw, held the menu back in MAIN MENU's animations).
struct Copy {
    SDL_Renderer *renderer;
    SDL_Texture *tex[2];
    int32 lo[2], hi[2];
    int cur;
};
Copy sCopy[2];
uint32 sShown[W * H]; // the canvas as the textures were last given it: a redraw sends only the rows that differ
int32 sDrawnLo = H, sDrawnHi = 0; // rows the last redraw put something on (cleared by the next)
bool sDirty    = true;            // the canvas must be redrawn
bool sVisible;                    // something is on it
inline uint32 Rgba(int r, int g, int b, int a = 255) { return (uint32)a << 24 | (uint32)b << 16 | (uint32)g << 8 | (uint32)r; }
inline uint32 Hex(uint32 rgb, int a = 255) { return Rgba(rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF, a); }
inline int R(uint32 c) { return c & 0xFF; }
inline int G(uint32 c) { return (c >> 8) & 0xFF; }
inline int B(uint32 c) { return (c >> 16) & 0xFF; }
inline int A(uint32 c) { return c >> 24; }
uint32 Mix(uint32 a, uint32 b, float t) // canvas colours, t of the way from a to b (alpha of a)
{
    return Rgba((int)(R(a) + (R(b) - R(a)) * t), (int)(G(a) + (G(b) - G(a)) * t), (int)(B(a) + (B(b) - B(a)) * t), A(a));
}
uint32 WithAlpha(uint32 c, int a) { return (c & 0xFFFFFF) | (uint32)a << 24; }

// The 3DS screen's MANIA theme
const uint32 kNavy     = 0x0A1438;
const uint32 kMania[4] = { 0x2A6CF0, 0xE8333C, 0xF8C820, 0x34B24A }; // blue, red, yellow, green
uint32 CellEdge(int i) { return Hex(kMania[i & 3]); }
uint32 CellFill(int i) { return Mix(Hex(kMania[i & 3]), Hex(kNavy), 0.8f); }
uint32 CellLine(int i) { return Mix(Hex(kMania[i & 3]), Hex(0xFFFFFF), 0.4f); }
const uint32 kBg       = Hex(kNavy);
const uint32 kTabOffE  = Hex(0x2A3C78);
const uint32 kTabOffF  = Hex(0x101C48);
const uint32 kTabIcon  = Hex(0xB4C0E6);
const uint32 kText     = Hex(0xFFFFFF);
const uint32 kLabel    = Hex(0xE6ECFF);
const uint32 kDim      = Hex(0xC8D2F0);
const uint32 kFooter   = Hex(0x8CA0D8);
const uint32 kAccent   = Hex(0xFFE45C);
const uint32 kPopEdge  = Hex(0xF8C820);
const uint32 kPopFill  = Hex(0x12245C);
const uint32 kNoteEdge = Hex(0x2A6CF0);
const uint32 kNoteFill = Hex(0x070E28);
const uint32 kCyan     = Rgba(100, 220, 255);
const uint32 kGreen    = Rgba(110, 220, 130);
const uint32 kRed      = Rgba(240, 100, 100);
const uint32 kGold     = Rgba(255, 215, 0);

void Mark(int32 y, int32 h)
{
    if (h <= 0)
        return;
    if (y < sDrawnLo)
        sDrawnLo = y < 0 ? 0 : y;
    if (y + h > sDrawnHi)
        sDrawnHi = y + h > H ? H : y + h;
}

// ---- the shear of a slanted box's contents (THEME MANIA and PAUSE): what is drawn in a 45-degree box moves right the
// higher it is, so that its lines follow the box's edges. Each element (a run of text, a sprite, a button, a shape)
// moves as one by the shear at its middle, so the letters stay upright. ShearBox / ShearEnd around a box's contents.

struct {
    bool on;
    int32 mid; // the line that does not move
    float k;   // pixels right per pixel up
} sShear;
int32 sShearLock, sShearDx; // inside an element: its move, fixed

inline int32 ShearAt(int32 y) { return sShear.on ? (int32)lroundf((sShear.mid - y) * sShear.k) : 0; }
struct ShearElem {
    explicit ShearElem(int32 cy)
    {
        if (!sShearLock++)
            sShearDx = ShearAt(cy);
    }
    ~ShearElem()
    {
        if (!--sShearLock)
            sShearDx = 0;
    }
};
struct ShearNone { // the boxes themselves: not moved
    int32 lock, dx;
    ShearNone() : lock(sShearLock), dx(sShearDx) { sShearLock = 1, sShearDx = 0; }
    ~ShearNone() { sShearLock = lock, sShearDx = dx; }
};
void ShearBox(int32 y, int32 h, int32 lean)
{
    sShear.on  = lean > 0;
    sShear.mid = y + h / 2;
    sShear.k   = h > 1 ? (float)lean / (h - 1) : 0;
}
void ShearEnd() { sShear.on = false; }

int32 sClipTop = 0, sClipBot = H; // the rows drawn on (THEME MAIN MENU's list: between the tabs and the info label)

// `c` over the canvas pixel (straight alpha)
// x / 255 for 0 <= x < 65536, and x / d as a multiply (the blend below ran four divisions a pixel: the CLASSIC theme's
// translucent panels over its backdrop took 150 ms a redraw)
inline int32 Div255(int32 x) { return (x + 1 + (x >> 8)) >> 8; }
struct Recip {
    uint32 v[256];
    Recip()
    {
        v[0] = 0;
        for (int32 i = 1; i < 256; ++i) v[i] = (65536 + i - 1) / i;
    }
};
const Recip kRecip;
inline void PlotRaw(int32 x, int32 y, uint32 c)
{
    if ((unsigned)x >= W || y < sClipTop || y >= sClipBot)
        return;
    uint32 &d    = sCanvas[y * W + x];
    const int sa = A(c);
    if (sa >= 255 || !A(d)) {
        d = c;
        return;
    }
    if (!sa)
        return;
    const int da = Div255(A(d) * (255 - sa)), oa = sa + da;
    const uint32 r = kRecip.v[oa];
    d = Rgba(((R(c) * sa + R(d) * da) * r) >> 16, ((G(c) * sa + G(d) * da) * r) >> 16, ((B(c) * sa + B(d) * da) * r) >> 16, oa);
}
inline void Plot(int32 x, int32 y, uint32 c) { PlotRaw(x + (sShearLock ? sShearDx : ShearAt(y)), y, c); }

void Fill(int32 x, int32 y, int32 w, int32 h, uint32 c)
{
    ShearElem shear(y + h / 2);
    x += sShearDx;
    if (x < 0)
        w += x, x = 0;
    if (y < sClipTop)
        h -= sClipTop - y, y = sClipTop;
    if (x + w > W)
        w = W - x;
    if (y + h > sClipBot)
        h = sClipBot - y;
    if (w <= 0 || h <= 0)
        return;
    Mark(y, h);
    if (A(c) == 255) { // opaque: written as is
        for (int32 j = 0; j < h; ++j) {
            uint32 *row = sCanvas + (y + j) * W + x;
            for (int32 i = 0; i < w; ++i) row[i] = c;
        }
        return;
    }
    // translucent: PlotRaw's blend with the colour's terms worked out once
    const int32 sa = A(c);
    if (!sa)
        return;
    // (what is under a panel is mostly the backdrop's two colours: the last pixel's result is kept)
    const int32 cr = R(c) * sa, cg = G(c) * sa, cb = B(c) * sa;
    uint32 lastIn = 0, lastOut = c;
    for (int32 j = 0; j < h; ++j) {
        uint32 *row = sCanvas + (y + j) * W + x;
        for (int32 i = 0; i < w; ++i) {
            const uint32 d = row[i];
            if (d == lastIn) {
                row[i] = lastOut;
                continue;
            }
            uint32 out = c;
            if (A(d)) {
                const int32 da = Div255(A(d) * (255 - sa)), oa = sa + da;
                const uint32 r = kRecip.v[oa];
                out = Rgba(((cr + R(d) * da) * r) >> 16, ((cg + G(d) * da) * r) >> 16, ((cb + B(d) * da) * r) >> 16, oa);
            }
            lastIn = d, lastOut = out;
            row[i] = out;
        }
    }
}

// A filled triangle (pixel centres inside the edges)
void Tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32 c)
{
    const int32 minX = (int32)floorf(fminf(x0, fminf(x1, x2))), maxX = (int32)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    const int32 minY = (int32)floorf(fminf(y0, fminf(y1, y2))), maxY = (int32)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (area == 0)
        return;
    ShearElem shear((minY + maxY) / 2);
    Mark(minY, maxY - minY + 1);
    for (int32 y = minY; y <= maxY; ++y)
        for (int32 x = minX; x <= maxX; ++x) {
            const float px = x + 0.5f, py = y + 0.5f;
            float e0 = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
            float e1 = (x2 - x1) * (py - y1) - (y2 - y1) * (px - x1);
            float e2 = (x0 - x2) * (py - y2) - (y0 - y2) * (px - x2);
            if (area < 0)
                e0 = -e0, e1 = -e1, e2 = -e2;
            if (e0 >= 0 && e1 >= 0 && e2 >= 0)
                Plot(x, y, c);
        }
}

// A disc or a ring (inner > 0), with a soft edge
void Ring(float cx, float cy, float outer, float inner, uint32 c)
{
    ShearElem shear((int32)cy);
    const int32 x0 = (int32)(cx - outer - 1), x1 = (int32)(cx + outer + 1), y0 = (int32)(cy - outer - 1), y1 = (int32)(cy + outer + 1);
    Mark(y0, y1 - y0 + 1);
    for (int32 y = y0; y <= y1; ++y)
        for (int32 x = x0; x <= x1; ++x) {
            const float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            float cov     = fminf(1.0f, fmaxf(0.0f, outer + 0.5f - d));
            if (inner > 0)
                cov = fminf(cov, fminf(1.0f, fmaxf(0.0f, d - inner + 0.5f)));
            if (cov > 0)
                Plot(x, y, WithAlpha(c, (int)(A(c) * cov)));
        }
}

// A line `t` pixels thick with soft edges
void Line(float ax, float ay, float bx, float by, float t, uint32 c)
{
    const int32 x0 = (int32)(fminf(ax, bx) - t - 1), x1 = (int32)(fmaxf(ax, bx) + t + 1);
    const int32 y0 = (int32)(fminf(ay, by) - t - 1), y1 = (int32)(fmaxf(ay, by) + t + 1);
    const float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    ShearElem shear((y0 + y1) / 2);
    Mark(y0, y1 - y0 + 1);
    for (int32 y = y0; y <= y1; ++y)
        for (int32 x = x0; x <= x1; ++x) {
            const float px  = x + 0.5f - ax, py = y + 0.5f - ay;
            float k         = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
            k               = fminf(1, fmaxf(0, k));
            const float ex  = px - k * dx, ey = py - k * dy;
            const float cov = fminf(1.0f, fmaxf(0.0f, t / 2 + 0.5f - sqrtf(ex * ex + ey * ey)));
            if (cov > 0)
                Plot(x, y, WithAlpha(c, (int)(A(c) * cov)));
        }
}

// ---- text: the console's font (the system's shared font, through stb_truetype), each size's glyphs rendered once into
// a cache of coverage bitmaps; the bold sizes a pixel wider. Without the font the 8x8 debug glyphs stand in, scaled.
enum Font { F_SMALL, F_BODY, F_BOLD, F_HEAD, F_TITLE, F_LABEL, F_BANNER, F_INFO, F_COUNT }; // the last three: THEME MANIA's
struct FontSpec {
    float cap; // capital letters' height in pixels
    bool bold;
};
const FontSpec kFontSpec[F_COUNT] = { { 9, false }, { 11, false }, { 11, true }, { 14, true }, { 20, true }, { 30, true }, { 34, true }, { 15, false } };

enum { GLYPH_FIRST = 32, GLYPH_COUNT = 95 };
struct Glyph {
    int16 w, h;     // the bitmap
    int16 left, top; // from the pen: the bitmap's left edge, its top above the baseline
    int16 adv;
    uint8 *a; // w x h coverage
};
struct FontCache {
    int16 cap;
    Glyph g[GLYPH_COUNT];
};
FontCache sFont[F_COUNT];
bool sTtf;

void StencilFont(FontCache &f, float cap, bool bold)
{
    // The 8x8 glyphs' capitals are 7 rows high
    const int k = cap / 7 < 1.5f ? 1 : (int)(cap / 7 + 0.5f);
    f.cap       = (int16)(7 * k);
    for (int i = 0; i < GLYPH_COUNT; ++i) {
        const uint8 *src = devTextStencil + (GLYPH_FIRST + i) * 0x40;
        int l = 8, r = -1;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                if (src[y * 8 + x]) {
                    l = x < l ? x : l;
                    r = x > r ? x : r;
                }
        Glyph &g = f.g[i];
        if (r < 0) {
            g = { 0, 0, 0, 0, (int16)(4 * k), NULL };
            continue;
        }
        const int gw = (r - l + 1) * k + (bold ? 1 : 0);
        g.w = (int16)gw, g.h = (int16)(8 * k), g.left = 0, g.top = (int16)(7 * k), g.adv = (int16)(gw + k);
        g.a = (uint8 *)calloc((size_t)g.w * g.h, 1);
        if (!g.a)
            continue;
        for (int y = 0; y < 8; ++y)
            for (int x = l; x <= r; ++x)
                if (src[y * 8 + x])
                    for (int sy = 0; sy < k; ++sy)
                        for (int sx = 0; sx < k + (bold ? 1 : 0); ++sx) g.a[(y * k + sy) * g.w + (x - l) * k + sx] = 255;
    }
}

void InitFonts(const void *ttf, unsigned size)
{
    stbtt_fontinfo font;
    const unsigned char *data = (const unsigned char *)ttf;
    sTtf = data && size && stbtt_InitFont(&font, data, stbtt_GetFontOffsetForIndex(data, 0));
    if (!sTtf)
        DEV_LOG("TV menu: no system font, the debug glyphs instead");

    for (int f = 0; f < F_COUNT; ++f) {
        FontCache &fc = sFont[f];
        if (!sTtf) {
            StencilFont(fc, kFontSpec[f].cap, kFontSpec[f].bold);
            continue;
        }
        const bool bold = kFontSpec[f].bold;
        // the scale that gives the capitals their height: measured on an H
        float scale = stbtt_ScaleForPixelHeight(&font, 2 * kFontSpec[f].cap);
        int x0, y0, x1, y1;
        if (stbtt_GetCodepointBox(&font, 'H', &x0, &y0, &x1, &y1) && y1 > y0)
            scale = kFontSpec[f].cap / (float)(y1 - y0);
        fc.cap = (int16)(kFontSpec[f].cap + 0.5f);
        for (int i = 0; i < GLYPH_COUNT; ++i) {
            Glyph &g = fc.g[i];
            memset(&g, 0, sizeof(g));
            const int code = GLYPH_FIRST + i;
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&font, code, &adv, &lsb);
            g.adv = (int16)(adv * scale + 0.5f + (bold ? 1 : 0));
            int bx0, by0, bx1, by1;
            stbtt_GetCodepointBitmapBox(&font, code, scale, scale, &bx0, &by0, &bx1, &by1);
            const int bw = bx1 - bx0, bh = by1 - by0, gw = bw + (bold ? 1 : 0);
            if (bw <= 0 || bh <= 0)
                continue;
            g.a = (uint8 *)calloc((size_t)gw * bh, 1);
            if (!g.a)
                continue;
            stbtt_MakeCodepointBitmap(&font, g.a, bw, bh, gw, scale, scale, code);
            if (bold) // a pixel wider: each pixel the stronger of itself and the one at its left
                for (int y = 0; y < bh; ++y)
                    for (int x = gw - 1; x > 0; --x) {
                        uint8 &p      = g.a[y * gw + x];
                        const uint8 l = g.a[y * gw + x - 1];
                        p             = p > l ? p : l;
                    }
            g.w = (int16)gw, g.h = (int16)bh, g.left = (int16)bx0, g.top = (int16)-by0;
        }
    }
}

inline const Glyph &GlyphOf(int font, char c)
{
    const unsigned char u = (unsigned char)c;
    return sFont[font].g[(u >= GLYPH_FIRST && u < GLYPH_FIRST + GLYPH_COUNT ? u : '?') - GLYPH_FIRST];
}

// ---- text: the game's own letters (OPTIONS > FONT), copied out of its sprite sheets at boot (LoadArtAtBoot): the small
// font of its menus' info labels (UI/SmallFont.bin, every case), and UI/UIElements.bin's small and medium capitals.
// Drawn as the game draws them, white with their dark edge, the white tinted to the text's colour. Sizes: the small font
// for the small and body text, the small capitals for the bold, the same twice as large for the headings, the medium
// capitals for the titles; a letter one set lacks comes from the next.
enum GameSet { GS_SMALLFONT, GS_LETTERS, GS_MEDIUM, GS_SLIM, GS_COUNT };
struct GameGlyph {
    int16 w, h, px, py;
    uint32 *pix; // w x h RGBA, NULL: not in the set
    bool has;    // the set has it (a space has no pixels)
};
GameGlyph sGame[GS_COUNT][GLYPH_COUNT];
bool sGameFont; // the sets were copied

bool GameText() { return Port::gameFont && sGameFont; }

struct GameRef {
    const GameGlyph *g;
    int32 s, gap;
    bool space;
};
GameRef GameGlyphOf(int font, char c)
{
    int set = GS_SMALLFONT;
    int32 s = 1;
    switch (font) {
        case F_BOLD: set = GS_LETTERS; break;
        case F_HEAD: set = GS_LETTERS, s = 2; break;
        case F_TITLE: set = GS_MEDIUM; break;
        case F_LABEL: set = GS_SLIM, s = 2; break;   // THEME MANIA's options, as the game's OPTIONS menu
        case F_BANNER: set = GS_MEDIUM, s = 2; break; // THEME MANIA's heading
        case F_INFO: s = 2; break;                    // THEME MANIA's info label
        default: break;
    }
    unsigned char u = (unsigned char)c;
    if (set != GS_SMALLFONT)
        u = (unsigned char)toupper(u);
    if (u < GLYPH_FIRST || u >= GLYPH_FIRST + GLYPH_COUNT)
        u = '?';
    while (!sGame[set][u - GLYPH_FIRST].has && set != GS_SMALLFONT) {
        // the medium capitals lack the digits: the small ones twice as large; the small capitals lack some signs
        if (set == GS_MEDIUM || set == GS_SLIM)
            set = GS_LETTERS, s *= 2;
        else
            set = GS_SMALLFONT;
    }
    const GameGlyph *g = &sGame[set][u - GLYPH_FIRST];
    if (!g->has)
        g = &sGame[GS_SMALLFONT]['?' - GLYPH_FIRST];
    return { g, s, set == GS_MEDIUM ? -1 : 0, u == ' ' };
}
// A space 4 pixels wide at every size (the capitals' own are wider than their letters)
int32 GameAdv(const GameRef &r) { return r.g->pix && !r.space ? (r.g->w + r.gap) * r.s : 4 * r.s; }

// TXT_CROSS / TXT_CIRCLE in a text: that face button's icon in its place (OPTIONS > ACCEPT BUTTON's values), the game's
// own when its art was copied (DrawInlineBtn, below)
#define TXT_CROSS  "\x01"
#define TXT_CIRCLE "\x02"
enum { INLINE_BTN_W = 26 };
inline bool InlineBtn(char c) { return c == 1 || c == 2; }
void DrawInlineBtn(char c, int32 x, int32 cy);

int32 TextW(const char *s, int font = F_BODY, int32 n = -1)
{
    int32 w = 0;
    if (GameText()) {
        for (int32 i = 0; s[i] && (n < 0 || i < n); ++i) w += InlineBtn(s[i]) ? INLINE_BTN_W : GameAdv(GameGlyphOf(font, s[i]));
        return w;
    }
    for (int32 i = 0; s[i] && (n < 0 || i < n); ++i) w += InlineBtn(s[i]) ? INLINE_BTN_W : GlyphOf(font, s[i]).adv;
    return w;
}

// A game letter centred (by its pivot) on cy, its left edge at x; the light pixels (the letter, not its edge) tinted
void GameGlyphAt(int32 x, int32 cy, const GameRef &r, uint32 c)
{
    const GameGlyph &g = *r.g;
    if (!g.pix)
        return;
    const int32 s = r.s, top = cy + g.py * s;
    for (int32 j = 0; j < g.h; ++j)
        for (int32 i = 0; i < g.w; ++i) {
            uint32 p = g.pix[j * g.w + i];
            if (!p)
                continue;
            const int lum = R(p) > G(p) ? (R(p) > B(p) ? R(p) : B(p)) : (G(p) > B(p) ? G(p) : B(p));
            if (lum > 128)
                p = Rgba(R(p) * R(c) / 255, G(p) * G(c) / 255, B(p) * B(c) / 255);
            p = WithAlpha(p, A(c));
            if (s == 1)
                Plot(x + i, top + j, p);
            else
                Fill(x + i * s, top + j * s, s, s, p);
        }
}

void GlyphAt(int32 x, int32 baseline, const Glyph &g, uint32 c)
{
    if (!g.a)
        return;
    const int32 ox = x + g.left, oy = baseline - g.top;
    const int ca   = A(c);
    for (int32 j = 0; j < g.h; ++j) {
        const uint8 *row = g.a + j * g.w;
        for (int32 i = 0; i < g.w; ++i)
            if (row[i])
                Plot(ox + i, oy + j, WithAlpha(c, ca * row[i] / 255));
    }
}

enum { LEFT, CENTER, RIGHT };

// `s` with its capitals centred on cy, from x (or centred on it, or ending at it), at most maxW pixels wide (cut with
// "..."); returns its width.
int32 Text(int32 x, int32 cy, const char *s, uint32 c, int font = F_BODY, int align = LEFT, int32 maxW = 0, bool shadow = true)
{
    char buf[192];
    snprintf(buf, sizeof(buf), "%s", s);
    if (maxW > 0 && TextW(buf, font) > maxW) {
        int32 n = (int32)strlen(buf);
        while (n > 0 && TextW(buf, font, n) + TextW("...", font) > maxW) --n;
        strcpy(buf + n, "...");
    }
    const int32 w = TextW(buf, font);
    ShearElem shear(cy);
    if (align == CENTER)
        x -= w / 2;
    else if (align == RIGHT)
        x -= w;
    if (GameText()) { // the game's letters carry their own edge: no shadow
        Mark(cy - 30, 60);
        int32 at = x;
        for (const char *p = buf; *p; ++p) {
            if (InlineBtn(*p)) {
                DrawInlineBtn(*p, at, cy);
                at += INLINE_BTN_W;
                continue;
            }
            const GameRef r = GameGlyphOf(font, *p);
            if (!r.space)
                GameGlyphAt(at, cy, r, c);
            at += GameAdv(r);
        }
        return w;
    }
    const int32 cap = sFont[font].cap, baseline = cy + cap / 2;
    Mark(baseline - cap * 2, cap * 3);
    const int32 sh = font == F_TITLE ? 2 : 1;
    if (shadow) {
        int32 at = x;
        for (const char *p = buf; *p; ++p) {
            if (InlineBtn(*p)) {
                at += INLINE_BTN_W;
                continue;
            }
            const Glyph &g = GlyphOf(font, *p);
            GlyphAt(at + sh, baseline + sh, g, Rgba(0, 0, 0, 160));
            at += g.adv;
        }
    }
    int32 at = x;
    for (const char *p = buf; *p; ++p) {
        if (InlineBtn(*p)) {
            DrawInlineBtn(*p, at, cy);
            at += INLINE_BTN_W;
            continue;
        }
        const Glyph &g = GlyphOf(font, *p);
        GlyphAt(at, baseline, g, c);
        at += g.adv;
    }
    return w;
}

// Words over lines `width` pixels wide, the first line's capitals centred on cy, at most `maxLines`; the lines used.
// measureOnly: nothing drawn.
int32 Wrapped(int32 x, int32 cy, const char *s, uint32 c, int32 width, int32 maxLines, int32 lineH, int font = F_BODY, int align = LEFT,
              bool measureOnly = false)
{
    int32 lines = 0;
    while (*s && lines < maxLines) {
        while (*s == ' ') ++s;
        if (!*s)
            break;
        int32 n = 0, lastSpace = -1;
        while (s[n] && TextW(s, font, n + 1) <= width) {
            if (s[n] == ' ')
                lastSpace = n;
            ++n;
        }
        if (s[n] && lastSpace > 0)
            n = lastSpace;
        if (!n)
            n = 1;
        char line[192];
        snprintf(line, sizeof(line), "%.*s", (int)n, s);
        if (!measureOnly)
            Text(align == CENTER ? x + width / 2 : x, cy + lines * lineH, line, c, font, align);
        s += n;
        ++lines;
    }
    return lines;
}

// ---- the 3DS screen's shapes

int32 CutOf(int32 h) { return h * 2 / 5 < 18 ? h * 2 / 5 : 18; }

// A cut panel: a rectangle without its top-right corner (Panel on the 3DS)
void CutShape(int32 x, int32 y, int32 w, int32 h, int32 c, uint32 col)
{
    Fill(x, y, w - c, h, col);
    Fill(x + w - c, y + c, c, h - c, col);
    Tri((float)(x + w - c), (float)y, (float)(x + w - c), (float)(y + c), (float)(x + w), (float)(y + c), col);
}

// ---- the game's menu shapes (THEME MANIA and PAUSE): UIWidgets_DrawParallelogram's slanted boxes, a black one over one
// in colour put a little up and to the left (UIButton_Draw), the chosen one's colour the pink of UIWidgets->buttonColor

bool Styled() { return Port::tvTheme != THEME_CLASSIC; }
const uint32 kPulse = Hex(0xD07CA0); // UIWidgets->buttonColors, half way through their cycle
// As the game's UIWidgets_DrawParallelogram for its buttons, choices, info labels and the pause menu: 45 degrees (the
// edge as wide as the shape is tall)
int32 LeanOf(int32 h) { return h; }

// A parallelogram leaning right: its top edge from x + lean to x + w, its bottom from x to x + w - lean
void Slant(int32 x, int32 y, int32 w, int32 h, int32 lean, uint32 col)
{
    if (h <= 0)
        return;
    ShearNone still;
    for (int32 j = 0; j < h; ++j) {
        const int32 off = h > 1 ? lean * (h - 1 - j) / (h - 1) : 0;
        Fill(x + off, y + j, w - lean, 1, col);
    }
}

// A slanted button: its colour behind, the black body in front; lean -1: 45 degrees. Returns the lean.
int32 SlantBox(int32 x, int32 y, int32 w, int32 h, uint32 col, int32 o = 4, int32 lean = -1, uint32 body = Rgba(0, 0, 0))
{
    const int32 l = lean >= 0 ? lean : LeanOf(h - o);
    Slant(x, y, w - o, h - o, l, col);
    Slant(x + o, y + o, w - o, h - o, l, body);
    return l;
}

// The info label (UIInfoLabel): a black slanted box in a white one. Returns the lean.
int32 SlantFrame(int32 x, int32 y, int32 w, int32 h, uint32 edge = Hex(0xF0F0F0))
{
    const int32 l = LeanOf(h);
    Slant(x, y, w, h, l, edge);
    Slant(x + 4, y + 3, w - 8, h - 6, l * (h - 6) / h, Rgba(0, 0, 0));
    return l;
}

// A cut panel with a shadow under it and a light top edge. THEME MANIA and PAUSE: a slanted box, its contents sheared
// to follow it (ShearBox; the caller ends it), which must fit lean / 2 in from each side (lean -1: 45 degrees). Returns
// the lean (0 in CLASSIC).
int32 Panel(int32 x, int32 y, int32 w, int32 h, uint32 edge, uint32 fill, int inset = 1, bool shadow = true, int32 lean = -1)
{
    if (Styled()) {
        const int32 l = SlantBox(x, y, w, h, edge, 4, lean);
        ShearBox(y, h, l);
        return l;
    }
    const int32 c      = CutOf(h);
    const uint32 solid = Mix(edge, fill, inset > 1 ? 0.75f : 0.45f);
    if (shadow)
        CutShape(x + 4, y + 4, w, h, c, Rgba(0, 0, 0, 110));
    CutShape(x, y, w, h, c, solid);
    Fill(x, y, w - c, 2, Mix(solid, Hex(0xFFFFFF), 0.45f));
    return 0;
}

// The outline of a cut panel, `t` pixels thick (the chosen cell, a question's box)
void Outline(int32 x, int32 y, int32 w, int32 h, uint32 col, int32 t = 2)
{
    const int32 c = CutOf(h);
    Fill(x, y, w - c, t, col);
    Fill(x, y, t, h, col);
    Fill(x, y + h - t, w, t, col);
    Fill(x + w - t, y + c, t, h - c, col);
    Line(x + w - c - 0.5f + t / 2.0f, y + t / 2.0f, x + w - t / 2.0f, y + c + 0.5f - t / 2.0f, (float)t + 0.4f, col);
}

// A cell: in its colour, the chosen one brighter with a white outline
void Cell(int32 x, int32 y, int32 w, int32 h, int i, bool on, bool lit = true)
{
    if (Styled()) {
        x += ShearAt(y + h / 2); // a button in a sheared box
        SlantBox(x, y, w, h, on ? kPulse : lit ? CellEdge(i) : kTabOffE, on ? 6 : 4);
        return;
    }
    if (on) {
        Panel(x, y, w, h, CellEdge(i), Mix(CellEdge(i), kBg, 0.25f));
        Outline(x, y, w, h, kText, 3);
    }
    else if (lit)
        Panel(x, y, w, h, CellEdge(i), CellFill(i));
    else
        Panel(x, y, w, h, kTabOffE, kTabOffF);
}

// A box that asks or tells: the navy of the menus with a gold outline. THEME MANIA and PAUSE: a slanted frame half its
// height wider each side, so that what is laid out in (x, w) fits; its contents sheared (the caller ends it).
void PopBox(int32 x, int32 y, int32 w, int32 h)
{
    if (Styled()) {
        ShearBox(y, h, SlantFrame(x - h / 2, y, w + h, h));
        return;
    }
    Panel(x, y, w, h, kPopFill, kPopFill, 2);
    Outline(x, y, w, h, kPopEdge, 3);
}

// A panel that tells (the loading box, the toasts): as PopBox, wider in THEME MANIA and PAUSE so its layout stays;
// body: its colour there (black: the game's buttons')
int32 WidePanel(int32 x, int32 y, int32 w, int32 h, uint32 edge, uint32 fill, uint32 body = Rgba(0, 0, 0))
{
    if (Styled()) {
        const int32 l = SlantBox(x - h / 2, y, w + h, h, edge, 4, -1, body);
        ShearBox(y, h, l);
        return l;
    }
    return Panel(x, y, w, h, edge, fill, 1);
}

// The navy of the game's menus over the whole canvas, with its diagonal stripes a shade lighter from top to bottom
void Backdrop(int32 top, int32 bottom, int alpha)
{
    // drawn once for each (top, bottom, alpha) and copied after that
    static uint32 *cache[2];
    static int32 cacheKey[2] = { -1, -1 };
    const int32 key = (top << 20) | (bottom << 8) | alpha, slot = cacheKey[0] == key ? 0 : cacheKey[1] == key ? 1 : -1;
    Mark(0, H);
    if (slot >= 0 && cache[slot]) {
        memcpy(sCanvas, cache[slot], (size_t)W * H * 4);
        return;
    }
    const uint32 bg = WithAlpha(kBg, alpha), stripe = WithAlpha(Mix(kBg, Hex(0x2A6CF0), 0.14f), alpha);
    for (int32 y = 0; y < H; ++y) {
        uint32 *row = sCanvas + y * W;
        if (y < top || y >= bottom) {
            for (int32 x = 0; x < W; ++x) row[x] = bg;
            continue;
        }
        int32 k = (H * 132 - y) % 132; // the stripes rise to the right, 60 pixels wide, every 132
        for (int32 x = 0; x < W; ++x, k = k == 131 ? 0 : k + 1) row[x] = k < 60 ? stripe : bg;
    }
    static int32 next;
    if (!cache[next])
        cache[next] = (uint32 *)malloc((size_t)W * H * 4);
    if (cache[next]) {
        memcpy(cache[next], sCanvas, (size_t)W * H * 4);
        cacheKey[next] = key;
        next ^= 1;
    }
}

// Rows of '.' / 'X', centred on (cx, cy), each pixel s x s
void Bitmap(const char *const *rows, int32 n, int32 cx, int32 cy, uint32 col, int32 s = 2)
{
    const int32 w = (int32)strlen(rows[0]);
    for (int32 r = 0; r < n; ++r)
        for (int32 c = 0; c < w; ++c)
            if (rows[r][c] == 'X')
                Fill(cx - w * s / 2 + c * s, cy - n * s / 2 + r * s, s, s, col);
}

// ---- the controller's buttons: the Wii U's (A accepts and B goes back, as in the game's menus here)

enum Btn { BTN_OK, BTN_BACK, BTN_X, BTN_Y, BTN_UPDOWN, BTN_LEFTRIGHT, BTN_DPAD, BTN_L, BTN_R, BTN_SELECT, BTN_START };
enum { BTN_R_PX = 11 }; // a face button's radius

int32 BtnW(Btn b)
{
    switch (b) {
        case BTN_L:
        case BTN_R: return 32;
        case BTN_SELECT:
        case BTN_START: return 26;
        default: return 2 * BTN_R_PX + 1;
    }
}

bool DrawGameButton(int i, int32 cx, int32 cy); // the game's own Nintendo button (below, with the game's art)

// The button `b` with its left edge at x, centred on cy; returns its width.
int32 DrawBtn(int32 x, int32 cy, Btn b)
{
    ShearElem shear(cy);
    const float r = BTN_R_PX, cx = x + r + 0.5f, fy = (float)cy;
    const uint32 disc = Rgba(28, 30, 40), rim = Rgba(150, 156, 172);
    switch (b) {
        case BTN_OK:
        case BTN_BACK:
        case BTN_X:
        case BTN_Y: {
            if (Styled() && DrawGameButton(b - BTN_OK, (int32)cx, cy))
                return BtnW(b);
            static const char *const kLetter[4] = { "A", "B", "X", "Y" };
            Ring(cx, fy, r, 0, rim);
            Ring(cx, fy, r - 1.5f, 0, disc);
            Text((int32)cx, cy, kLetter[b - BTN_OK], kText, F_BOLD, CENTER, 0, false);
            return BtnW(b);
        }
        case BTN_UPDOWN:
        case BTN_LEFTRIGHT:
        case BTN_DPAD: { // the d-pad, the arms in use lit
            const uint32 off = Rgba(90, 96, 112), on = kText;
            const int32 a = 7, len = 2 * BTN_R_PX + 1, ix = (int32)cx;
            Fill(ix - a / 2, cy - len / 2, a, len, b != BTN_LEFTRIGHT ? on : off);
            Fill(ix - len / 2, cy - a / 2, len, a, b != BTN_UPDOWN ? on : off);
            Fill(ix - a / 2, cy - a / 2, a, a, Rgba(60, 64, 78));
            return BtnW(b);
        }
        case BTN_L:
        case BTN_R:
        case BTN_SELECT:
        case BTN_START: {
            const char *s = b == BTN_L ? "L" : b == BTN_R ? "R" : b == BTN_SELECT ? "-" : "+";
            const int32 w = BtnW(b), h = 20;
            Fill(x + 3, cy - h / 2, w - 6, h, rim);
            Fill(x, cy - h / 2 + 3, w, h - 6, rim);
            Fill(x + 4, cy - h / 2 + 2, w - 8, h - 4, disc);
            Fill(x + 2, cy - h / 2 + 4, w - 4, h - 8, disc);
            Text(x + w / 2, cy, s, kText, F_BOLD, CENTER, 0, false);
            return w;
        }
    }
    return 0;
}

struct Hint {
    Btn b, b2; // b2 = b: one button
    const char *label;
};

// Hints in a row, centred on cx: buttons then their label
int32 HintsW(const Hint *h, int32 n)
{
    int32 total = 0;
    for (int32 i = 0; i < n; ++i)
        total += BtnW(h[i].b) + (h[i].b2 != h[i].b ? BtnW(h[i].b2) + 4 : 0) + 8 + TextW(h[i].label, F_BOLD) + (i + 1 < n ? 32 : 0);
    return total;
}

void Hints(int32 cx, int32 cy, const Hint *h, int32 n, uint32 col)
{
    const int32 total = HintsW(h, n);
    int32 x = cx - total / 2;
    for (int32 i = 0; i < n; ++i) {
        x += DrawBtn(x, cy, h[i].b);
        if (h[i].b2 != h[i].b)
            x += 4 + DrawBtn(x + 4, cy, h[i].b2);
        x += 8;
        x += Text(x, cy, h[i].label, col, F_BOLD) + 32;
    }
}

// ---------------------------------------------------------------- the game's art

// Copies of the game's sprite frames (RGBA), made at boot through their palettes: the HUD (Global/HUD.bin: the labels,
// their red frames, the time's marks, the "x", the digits, the heads), the ring, the item boxes' icons, and the save
// select's emeralds (UI/SaveSelect.bin animation 4: the seven, then the empty slot). As BottomUi.cpp's LoadArt.
enum { ITEM_TYPES = 18 };
enum ArtId {
    ART_SCORE, ART_TIME, ART_TIME_RED, ART_RINGS, ART_RINGS_RED, ART_MARKS, ART_X, ART_DIGIT,
    ART_LIFE    = ART_DIGIT + 10,
    ART_STOCK   = ART_LIFE + 5,
    ART_RING    = ART_STOCK + 5,
    ART_ITEM,
    ART_EMERALD = ART_ITEM + ITEM_TYPES, // 8: the seven, then the empty slot
    ART_PADBTN   = ART_EMERALD + 8,       // UI/Buttons.bin's Nintendo set by place: bottom, right, left, top
    ART_ARROW   = ART_PADBTN + 4,         // UI/UIElements.bin's arrows: left, right, up, down
    ART_HEADBAR = ART_ARROW + 4,         // UI/UIElements.bin's heading bar (UIHeading)
    ART_HEADING,                         // UI/HeadingsEN.bin's OPTIONS, EXTRAS
    ART_COUNT   = ART_HEADING + 2,
};
struct Art {
    int16 w, h, px, py;
    uint32 *pix; // w x h, NULL: not there
};
Art sArt[ART_COUNT];
bool sArtReady, sEmeraldReady;

const SpriteFrame *FindFrame(uint16 id, int anim, int frame)
{
    if (id >= SPRFILE_COUNT)
        return NULL;
    const SpriteAnimation &sa = spriteAnimationList[id];
    if (!sa.animations || !sa.frames || anim >= sa.animCount || frame >= sa.animations[anim].frameCount)
        return NULL;
    const SpriteFrame *f   = &sa.frames[sa.animations[anim].frameListOffset + frame];
    const GFXSurface &surf = gfxSurface[f->sheetID];
    if (!surf.pixels || f->sprX + f->width > surf.width || f->sprY + f->height > surf.height || f->width <= 0 || f->height <= 0)
        return NULL;
    return f;
}

// A frame's pixels through a palette (RGB565), index 0 transparent; NULL without memory
uint32 *FramePixels(const SpriteFrame *f, const uint16 *pal)
{
    uint32 *pix = (uint32 *)malloc((size_t)f->width * f->height * 4);
    if (!pix)
        return NULL;
    const GFXSurface &surf = gfxSurface[f->sheetID];
    for (int y = 0; y < f->height; ++y)
        for (int x = 0; x < f->width; ++x) {
            const uint8 index     = surf.pixels[(f->sprY + y) * surf.width + f->sprX + x];
            const uint16 c        = pal[index];
            pix[y * f->width + x] = index ? Rgba(((c >> 11) << 3) | (c >> 13), (((c >> 5) & 63) << 2) | ((c >> 9) & 3), ((c & 31) << 3) | ((c >> 2) & 7)) : 0;
        }
    return pix;
}

bool CopyFrame(int artId, const SpriteFrame *f, const uint16 *pal)
{
    if (!f)
        return false;
    Art &a = sArt[artId];
    a.pix  = FramePixels(f, pal);
    if (!a.pix)
        return false;
    a.w = f->width, a.h = f->height, a.px = f->pivotX, a.py = f->pivotY;
    return true;
}

// The printable ASCII letters of a font animation (each frame names its character)
int32 CopyGlyphs(int set, uint16 id, int anim, const uint16 *pal)
{
    if (id >= SPRFILE_COUNT)
        return 0;
    const SpriteAnimation &sa = spriteAnimationList[id];
    if (!sa.animations || !sa.frames || anim >= sa.animCount)
        return 0;
    const SpriteAnimationEntry &e = sa.animations[anim];
    int32 n                       = 0;
    for (int i = 0; i < e.frameCount; ++i) {
        const uint16 ch = sa.frames[e.frameListOffset + i].unicodeChar;
        if (ch < GLYPH_FIRST || ch >= GLYPH_FIRST + GLYPH_COUNT || sGame[set][ch - GLYPH_FIRST].has)
            continue;
        const SpriteFrame *f = FindFrame(id, anim, i);
        GameGlyph &g         = sGame[set][ch - GLYPH_FIRST];
        if (!f) {
            if (ch == ' ') // a space may have no pixels at all
                g.has = true, g.w = 4;
            continue;
        }
        g.pix = FramePixels(f, pal);
        if (!g.pix)
            continue;
        g.w = f->width, g.h = f->height, g.px = f->pivotX, g.py = f->pivotY, g.has = true;
        ++n;
    }
    return n;
}

// The colours a sprite file's first sheet was drawn with: its GIF's global colour table (RGB565), which does not depend
// on the scene (the menus' sprites use palette rows the game config does not hold).
bool SheetPalette(const char *bin, uint16 *pal)
{
    char path[0x100], sheet[0x100];
    snprintf(path, sizeof(path), "Data/Sprites/%s", bin);
    FileInfo info;
    InitFileInfo(&info);
    if (!LoadFile(&info, path, FMODE_RB))
        return false;
    bool ok = ReadInt32(&info, false) == RSDK_SIGNATURE_SPR;
    if (ok) {
        ReadInt32(&info, false);
        ok = ReadInt8(&info) > 0;
        if (ok)
            ReadString(&info, sheet);
    }
    CloseFile(&info);
    if (!ok)
        return false;
    snprintf(path, sizeof(path), "Data/Sprites/%s", sheet);
    InitFileInfo(&info);
    if (!LoadFile(&info, path, FMODE_RB))
        return false;
    uint8 head[13], rgb[256 * 3];
    ReadBytes(&info, head, sizeof(head));
    const int n = 2 << (head[10] & 7);
    ok          = !memcmp(head, "GIF", 3) && (head[10] & 0x80);
    if (ok)
        ReadBytes(&info, rgb, n * 3);
    CloseFile(&info);
    if (!ok)
        return false;
    for (int i = 0; i < 256; ++i)
        pal[i] = i < n ? (uint16)(((rgb[i * 3] >> 3) << 11) | ((rgb[i * 3 + 1] >> 2) << 5) | (rgb[i * 3 + 2] >> 3)) : 0;
    return true;
}

// Frame `id` drawn as the game does at (x, y): its pivot from there, `s` times its size. grey: its own shading in grey.
void DrawArt(int id, int32 x, int32 y, int32 s, bool grey = false)
{
    const Art &a = sArt[id];
    if (!a.pix)
        return;
    x += a.px * s, y += a.py * s;
    ShearElem shear(y + a.h * s / 2);
    Mark(y, a.h * s);
    for (int32 j = 0; j < a.h; ++j)
        for (int32 i = 0; i < a.w; ++i) {
            uint32 c = a.pix[j * a.w + i];
            if (!c)
                continue;
            if (grey) {
                const int l = (R(c) * 77 + G(c) * 150 + B(c) * 29) >> 8;
                c           = Rgba(l * 210 / 255, l * 215 / 255, l * 225 / 255);
            }
            Fill(x + i * s, y + j * s, s, s, c);
        }
}

// Frame `id` centred on (cx, cy)
void DrawArtCentred(int id, int32 cx, int32 cy, int32 s, bool grey = false)
{
    const Art &a = sArt[id];
    DrawArt(id, cx - a.w * s / 2 - a.px * s, cy - a.h * s / 2 - a.py * s, s, grey);
}

// A, B, X, Y (i 0-3): the Wii U's A is the right one, B the bottom one, X the top one, Y the left one
bool DrawGameButton(int i, int32 cx, int32 cy)
{
    static const int kPlace[4] = { 1, 0, 3, 2 };
    const int id               = ART_PADBTN + kPlace[i & 3];
    if (!sArt[id].pix)
        return false;
    DrawArtCentred(id, cx, cy, 1);
    return true;
}

// A text's TXT_CROSS / TXT_CIRCLE: the game's own icon (its colours, whatever the theme), else the drawn one
void DrawInlineBtn(char c, int32 x, int32 cy)
{
    const int32 cx = x + INLINE_BTN_W / 2;
    if (!DrawGameButton(c == 1 ? 0 : 1, cx, cy))
        DrawBtn(cx - BTN_R_PX, cy, c == 1 ? BTN_OK : BTN_BACK);
}

// HUD_DrawNumbersBase10:the digits from the right, 8 px apart, the last one at (x, y); digits 0: as many as needed
void DrawNumber(int value, int digits, int32 x, int32 y, int32 s)
{
    if (value < 0)
        value = 0;
    if (!digits)
        for (int v = value; v > 0 || !digits; v /= 10) ++digits;
    for (int d = 1; digits--; d *= 10, x -= 8 * s) DrawArt(ART_DIGIT + value / d % 10, x, y, s);
}

// Where a number's last digit goes for its right edge at `right` and its bottom at `bottom`
void NumberAnchor(int32 right, int32 bottom, int32 s, int32 *x, int32 *y)
{
    const Art &d = sArt[ART_DIGIT];
    *x           = right - (d.px + d.w) * s;
    *y           = bottom - (d.py + d.h) * s;
}


// ---------------------------------------------------------------- input

// The buttons of every controller (the GamePad, the Pro Controllers, the Wii Remotes' Classic Controllers), as SDL's game
// controllers name them by their labels: A accepts, B goes back, L / R change the tab, - (SELECT) opens and closes the
// menu, the d-pad or the left stick choose. No touch here: the GamePad's touch screen is its own screen's.
uint32 sHeld, sPressed;
int32 sRepeatFrames;
bool sTouchDown, sTouchWas;
int32 sTouchX, sTouchY;
uint32 sTestHeld;    // tests: the buttons held (TestHold)
uint32 sHeldPresses; // presses while the menu was being drawn (on the worker)

uint32 PadButtons()
{
    static const struct {
        SDL_GameControllerButton sdl;
        uint32 pad;
    } kMap[] = {
        { SDL_CONTROLLER_BUTTON_DPAD_UP, PAD_UP },     { SDL_CONTROLLER_BUTTON_DPAD_DOWN, PAD_DOWN },  { SDL_CONTROLLER_BUTTON_DPAD_LEFT, PAD_LEFT },
        { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PAD_RIGHT }, { SDL_CONTROLLER_BUTTON_A, PAD_OK },          { SDL_CONTROLLER_BUTTON_B, PAD_BACK },
        { SDL_CONTROLLER_BUTTON_X, PAD_X },            { SDL_CONTROLLER_BUTTON_Y, PAD_Y },             { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_L },
        { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_R }, { SDL_CONTROLLER_BUTTON_BACK, PAD_SELECT },    { SDL_CONTROLLER_BUTTON_START, PAD_START },
    };
    uint32 b = sTestHeld;
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; ++i) {
        SDL_GameController *c = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        if (!c)
            continue;
        for (const auto &m : kMap)
            if (SDL_GameControllerGetButton(c, m.sdl))
                b |= m.pad;
        const int lx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX), ly = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);
        enum { DEAD = 20000 };
        if (lx < -DEAD)
            b |= PAD_LEFT;
        if (lx > DEAD)
            b |= PAD_RIGHT;
        if (ly < -DEAD)
            b |= PAD_UP;
        if (ly > DEAD)
            b |= PAD_DOWN;
    }
    return b;
}

void ReadPad()
{
    const uint32 b      = PadButtons();
    sPressed            = b & ~sHeld;
    sHeld               = b;
    const uint32 arrows = PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT;
    if (b & arrows) {
        if (++sRepeatFrames >= 20 && !(sRepeatFrames % 4))
            sPressed |= b & arrows;
    }
    else
        sRepeatFrames = 0;
}
bool Tapped() { return false; }

// The game's menu sounds for SELECT's menu (UIWidgets' bleep and accept; the woosh going back), when the scene has them
enum { SFX_NONE, SFX_BLEEP, SFX_ACCEPT, SFX_BACK };
int32 sSound;
void MenuSound(int32 kind)
{
    const char *const names[] = { "", "Global/MenuBleep.wav", "Global/MenuAccept.wav", "Global/MenuWoosh.wav" };
    if (kind <= SFX_NONE || kind > SFX_BACK)
        return;
    const uint16 sfx = GetSfx(names[kind]);
    if (sfx < SFX_COUNT)
        PlaySfx(sfx, 0, 0xFF);
}

// What the last redraw put where (for the touch screen)
struct Hit {
    int16 x, y, w, h;
    int32 id;
};
Hit sHits[96];
int32 sHitCount;
void AddHit(int32 x, int32 y, int32 w, int32 h, int32 id)
{
    if (sHitCount < 96)
        sHits[sHitCount++] = { (int16)x, (int16)y, (int16)w, (int16)h, id };
}
int32 HitAt(int32 x, int32 y)
{
    for (int32 i = sHitCount - 1; i >= 0; --i)
        if (x >= sHits[i].x && x < sHits[i].x + sHits[i].w && y >= sHits[i].y && y < sHits[i].y + sHits[i].h)
            return sHits[i].id;
    return -1;
}
enum { HIT_TAB = 100, HIT_ROW = 200, HIT_CLOSE = 500, HIT_YES = 501, HIT_NO = 502 };

// A move on a grid of `n` cells in `cols` columns by the d-pad (each way wraps around)
int32 GridMove(int32 sel, int32 n, int32 cols, uint32 p)
{
    if (n <= 0)
        return 0;
    const int32 rows = (n + cols - 1) / cols;
    int32 r = sel / cols, c = sel % cols;
    const int32 inRow = r == rows - 1 ? n - r * cols : cols; // cells on this row
    if (p & PAD_LEFT)
        c = (c - 1 + inRow) % inRow;
    if (p & PAD_RIGHT)
        c = (c + 1) % inRow;
    if (p & (PAD_UP | PAD_DOWN)) {
        const int32 dir = p & PAD_UP ? -1 : 1;
        do
            r = (r + dir + rows) % rows;
        while (r * cols + c >= n);
    }
    sel = r * cols + c;
    return sel < n ? sel : n - 1;
}

// ---------------------------------------------------------------- achievements: their dates are the GamePad screen's
// (GamepadUi keeps them, plays the sparkle and shows its notice); this menu's notice is on the TV when the GamePad does
// not show its screen (MIRROR, OFF), with ACHIEVEMENTS > NOTICE on

enum { ACH_MAX = 32 };
bool sAchSeen[ACH_MAX], sAchSeeded;
int32 sToastAch = -1;
int64_t sToastUntil;
int32 sAchDetail = -1;

int32 AchCount() { return (int32)achievementList.size() < ACH_MAX ? (int32)achievementList.size() : ACH_MAX; }

void PollAchievements()
{
    const int32 n = AchCount();
    if (!n)
        return;
    if (!sAchSeeded) {
        for (int32 i = 0; i < n; ++i) sAchSeen[i] = achievementList[i].achieved;
        sAchSeeded = true;
        return;
    }
    for (int32 i = 0; i < n; ++i) {
        if (!achievementList[i].achieved || sAchSeen[i])
            continue;
        sAchSeen[i] = true;
        if (Port::achNotice && !GamepadUi::ShowsUi()) {
            sToastAch   = i;
            sToastUntil = NowUs() + 3000000;
            sDirty      = true;
        }
    }
}

void AchDateText(int32 i, char *out, int32 cap) { GamepadUi::AchDate(i, out, (unsigned)cap); }

// The mark of an achievement, `size` px square: the game's ring (grey while locked)
void AchMark(int ach, int32 cx, int32 cy, int32 size, bool unlocked)
{
    (void)ach;
    const int32 s = size >= 64 ? 4 : size >= 40 ? 3 : size >= 28 ? 2 : 1;
    if (sArtReady && sArt[ART_RING].pix)
        DrawArtCentred(ART_RING, cx, cy, s, !unlocked);
    else
        Ring((float)cx, (float)cy, 7.0f * s, 4.0f * s, unlocked ? kGold : Rgba(90, 96, 110));
}

// ---------------------------------------------------------------- item boxes (the row under the emeralds): the GamePad
// screen's row (GamepadUi keeps it: the boxes opened lately, a lasting power as long as the player has it)

enum { ITEM_ROW = 10 };
struct {
    int type;
} sItems[ITEM_ROW];
int32 sItemCount;

void ExpireItems(const PortGameInfo &gi)
{
    (void)gi;
    int types[ITEM_ROW];
    sItemCount = GamepadUi::RecentItems(types, ITEM_ROW);
    for (int32 i = 0; i < sItemCount; ++i) sItems[i].type = types[i];
}
// ---------------------------------------------------------------- the menu

enum Tab { TAB_GAME, TAB_ACH, TAB_OPTIONS, TAB_EXTRAS, TAB_COUNT };
const char *const kTabName[TAB_COUNT] = { "GAME", "ACHIEVEMENTS", "OPTIONS", "EXTRAS" };

bool sOpen;
int32 sTab;
int32 sRow[TAB_COUNT];
int32 sScroll[TAB_COUNT];
uint32 sClosing; // the button that closes the menu once released (the game must not see it pressed)
bool sClosingTouch;
int32 sPick; // EXTRAS > STAGES: 0 closed, 1 categories, 2 the scenes of sPickCat
int32 sPickCat, sPickRow, sPickScroll;
bool sPausedChannel[CHANNEL_COUNT];
int64_t sLastRedraw;

enum Pending { PENDING_NONE, PENDING_SCENE, PENDING_INTRO };
Pending sPending;
int32 sPendingCat, sPendingScene;

int32 sFps, sFpsFrames; // the pictures shown a second
int64_t sFpsSince;

// EXTRAS when turned on
bool TabShown(int32 tab) { return tab != TAB_EXTRAS || Port::extras; }

void NextTab(int32 dir)
{
    int32 t = sTab;
    do
        t = (t + dir + TAB_COUNT) % TAB_COUNT;
    while (!TabShown(t));
    sTab = t;
}

// OPTIONS: the menu's look, the GamePad, the game, the counter, then INTRO VIDEO (the settings are saved by name)
enum { OPT_THEME, OPT_FONT, OPT_GAMEPAD, OPT_PADFILTER, OPT_CAMERA, OPT_EXTRAS, OPT_FPS, OPT_INTRO, OPT_COUNT };
enum { EXT_IMMORTAL, EXT_AIRJUMP, EXT_STAGES, EXT_COUNT };

int32 RowCount(int32 tab)
{
    switch (tab) {
        case TAB_OPTIONS: return OPT_COUNT;
        case TAB_ACH: return AchCount();
        case TAB_EXTRAS: return EXT_COUNT;
        default: return 0;
    }
}

// The grids' columns
enum { GRID_COLS = 3, ACH_COLS = 2, PICK_COLS = 3 };
// THEME MANIA, PAUSE and MAIN MENU show every tab but GAME, and the stage picker, as a list
bool ListTheme() { return Port::tvTheme != THEME_CLASSIC; }
bool ListTab(int32 tab) { return ListTheme() && tab != TAB_GAME; }
int32 ColsOf(int32 tab) { return ListTab(tab) ? 1 : tab == TAB_ACH ? ACH_COLS : GRID_COLS; }
int32 PickCols() { return ListTheme() ? 1 : PICK_COLS; }
// Where the tabs' contents start (THEME MANIA: under its heading and tabs)
int32 ContentTop() { return Port::tvTheme == THEME_MANIA ? 112 : Port::tvTheme == THEME_MENU ? 124 : HEADER_H; }

const char *const kFpsName[5]               = { "OFF", "TOP LEFT", "TOP RIGHT", "BOTTOM LEFT", "BOTTOM RIGHT" };
const char *const kThemeName[THEME_COUNT]   = { "CLASSIC", "MANIA", "PAUSE" };
const char *const kGamepadName[3]           = { "SECOND SCREEN", "MIRROR", "OFF" };
const char *const kPadFilterName[5]         = { "AS THE TV", "NONE", "CLEAN", "CRT-SHARP", "CRT-SOFT" };

struct CellText {
    const char *name, *help;
    char value[48];
    int32 index, count; // the value's place among `count` (A goes to the next); count 0: an action
};

void RowText(int32 tab, int32 row, CellText *t)
{
    t->help     = "";
    t->name     = "";
    t->value[0] = 0;
    t->index = 0, t->count = 2;
    const int32 cap = sizeof(t->value);
    auto onOff      = [&](bool v) {
        snprintf(t->value, cap, "%s", v ? "ON" : "OFF");
        t->index = v ? 1 : 0;
    };
    switch (tab) {
        case TAB_OPTIONS:
            switch (row) {
                case OPT_THEME:
                    t->name = "THEME";
                    snprintf(t->value, cap, "%s", kThemeName[Port::tvTheme]);
                    t->index = Port::tvTheme, t->count = THEME_COUNT;
                    t->help  = Port::tvTheme == THEME_CLASSIC ? "This menu as the GamePad's screen: cut panels in the game's four colours."
                               : Port::tvTheme == THEME_MANIA ? "As the game's own OPTIONS menu: its heading, its rings behind, a list of slanted buttons."
                               : Port::tvTheme == THEME_PAUSE ? "As the game's pause menu: the game dimmed behind, a list of slanted buttons."
                                                              : "As the game's main menu: its yellow, the game in a slanted window, the buttons down a diagonal.";
                    break;
                case OPT_FONT:
                    t->name = "FONT";
                    snprintf(t->value, cap, "%s", Port::gameFont ? (sGameFont ? "GAME" : "GAME (NOT FOUND)") : "SYSTEM");
                    t->index = Port::gameFont;
                    t->help  = "The letters of this menu and of the GamePad's screen: the game's own, or the console's.";
                    break;
                case OPT_GAMEPAD:
                    t->name = "GAMEPAD";
                    snprintf(t->value, cap, "%s", kGamepadName[Port::gamepad >= 0 && Port::gamepad < 3 ? Port::gamepad : 0]);
                    t->index = Port::gamepad, t->count = 3;
                    t->help  = Port::gamepad == 0   ? "The GamePad shows its own screen: the HUD, achievements, options. R3 switches to MIRROR."
                               : Port::gamepad == 1 ? "The game on the GamePad too, to play off the TV. R3 or a finger held on it for a second goes back."
                                                    : "The GamePad's screen off, to save its battery. R3 or a finger held on it for a second turns it back on.";
                    break;
                case OPT_PADFILTER:
                    t->name = "GAMEPAD FILTER";
                    snprintf(t->value, cap, "%s", kPadFilterName[Port::padFilter >= 0 && Port::padFilter < 5 ? Port::padFilter : 0]);
                    t->index = Port::padFilter, t->count = 5;
                    t->help  = "The screen filter of the game on the GamePad (MIRROR): the TV's (the game's OPTIONS > VIDEO), or one of its own.";
                    break;
                case OPT_CAMERA:
                    t->name = "CAMERA";
                    snprintf(t->value, cap, "%s", Port::cameraAhead ? "AHEAD" : "CLASSIC");
                    t->index = Port::cameraAhead;
                    t->help  = "AHEAD moves the view ahead of the player at high speed, and back when slowing down. CLASSIC is the game's own.";
                    break;
                case OPT_EXTRAS:
                    t->name = "EXTRAS";
                    onOff(Port::extras);
                    t->help = "Shows the EXTRAS tab: immortal, air jump and a stage select.";
                    break;
                case OPT_FPS:
                    t->name = "SHOW FPS";
                    snprintf(t->value, cap, "%s", kFpsName[Port::fps]);
                    t->index = Port::fps, t->count = 5;
                    t->help  = "Frames shown a second, in a corner of the TV.";
                    break;
                case OPT_INTRO:
                    t->name  = "INTRO VIDEO";
                    t->count = 0;
                    snprintf(t->value, cap, "PLAY");
                    t->help = "The opening video, as the title screen plays it.";
                    break;
            }
            break;
        case TAB_EXTRAS:
            switch (row) {
                case EXT_IMMORTAL:
                    t->name = "IMMORTAL";
                    onOff(Port::immortal);
                    t->help = "Player 1 stays invincible: enemies and spikes do not hurt. Pits still kill.";
                    break;
                case EXT_AIRJUMP:
                    t->name = "AIR JUMP";
                    onOff(Port::airJump);
                    t->help = "Hold the jump button the game calls X in the air to keep rising.";
                    break;
                case EXT_STAGES:
                    t->name  = "STAGES";
                    t->count = 0;
                    snprintf(t->value, cap, "OPEN");
                    t->help = "Go straight to any stage of the game.";
                    break;
            }
            break;
    }
}

// A (or left / right in the lists): the next value, or the action
void ActivateRow(int32 tab, int32 row)
{
    sSound = SFX_ACCEPT;
    switch (tab) {
        case TAB_OPTIONS:
            switch (row) {
                case OPT_THEME: Port::tvTheme = (Port::tvTheme + 1) % THEME_COUNT; break;
                case OPT_FONT: Port::gameFont = !Port::gameFont; break;
                case OPT_GAMEPAD: GamepadUi::SetMode((Port::gamepad + 1) % 3); break;
                case OPT_PADFILTER: Port::padFilter = (Port::padFilter + 1) % 5; break;
                case OPT_CAMERA: Port::cameraAhead = !Port::cameraAhead; break;
                case OPT_EXTRAS: Port::SetExtras(!Port::extras); break;
                case OPT_FPS: Port::fps = (Port::fps + 1) % 5; break;
                case OPT_INTRO:
                    if (sceneInfo.listData) {
                        sPending = PENDING_INTRO;
                        sClosing = PAD_OK;
                    }
                    return;
            }
            Port::Save();
            GamepadUi::Changed();
            break;
        case TAB_EXTRAS:
            switch (row) {
                case EXT_IMMORTAL: Port::immortal = !Port::immortal; break;
                case EXT_AIRJUMP: Port::airJump = !Port::airJump; break;
                case EXT_STAGES:
                    if (sceneInfo.listData && sceneInfo.categoryCount) {
                        sPick       = 1;
                        sPickRow    = sceneInfo.activeCategory;
                        sPickScroll = 0;
                    }
                    return;
            }
            Port::Save();
            GamepadUi::Changed();
            break;
    }
}
// Playing (a stage, a Special Stage, the bonus games, a cutscene): not the title, the menus, the credits
bool InGame()
{
    for (int32 c = 0; c < sceneInfo.categoryCount; ++c)
        if (sceneInfo.listPos >= sceneInfo.listCategory[c].sceneOffsetStart && sceneInfo.listPos <= sceneInfo.listCategory[c].sceneOffsetEnd)
            return strcmp(sceneInfo.listCategory[c].name, "Presentation") != 0;
    return false;
}

void OpenMenu()
{
    sOpen         = true;
    sClosing      = 0;
    sClosingTouch = false;
    sPick         = 0;
    sAchDetail    = -1;
    sPending      = PENDING_NONE;
    if (!TabShown(sTab))
        sTab = TAB_GAME;
    // as the game's own pause: playing, everything stands still (the menu's own sounds still play); in the game's
    // menus the music goes on and only the sound effects stop
    const bool all = InGame();
    for (int32 c = 0; c < CHANNEL_COUNT; ++c) {
        sPausedChannel[c] = false;
        if (all ? channels[c].state != CHANNEL_IDLE && !(channels[c].state & CHANNEL_PAUSED) : channels[c].state == CHANNEL_SFX) {
            PauseChannel(c);
            sPausedChannel[c] = true;
        }
    }
    sDirty = true;
}

void CloseMenu()
{
    sOpen          = false;
    sDirty         = true;
    for (int32 c = 0; c < CHANNEL_COUNT; ++c)
        if (sPausedChannel[c])
            ResumeChannel(c);
    switch (sPending) {
        case PENDING_SCENE: Port::LoadScene(sPendingCat, sPendingScene); break;
        case PENDING_INTRO: Port::PlayIntro(false); break;
        default: break;
    }
    sPending = PENDING_NONE;
}

// ---- drawing: the tab bar

// Icons as the 3DS tabs (pixels of 2): a ring, a cup, sliders, a star, a bug
void TabIcon(int32 tab, int32 cx, int32 cy, uint32 col)
{
    auto F = [&](int32 x, int32 y, int32 w, int32 h) { Fill(cx + x * 2, cy + y * 2, w * 2, h * 2, col); };
    switch (tab) {
        case TAB_GAME: {
            static const char *const kRing[12] = { "....XXXX....", "..XXXXXXXX..", ".XXX....XXX.", ".XX......XX.", "XX........XX", "XX........XX",
                                                   "XX........XX", "XX........XX", ".XX......XX.", ".XXX....XXX.", "..XXXXXXXX..", "....XXXX...." };
            Bitmap(kRing, 12, cx, cy, col);
            break;
        }
        case TAB_OPTIONS:
            for (int32 i = 0; i < 3; ++i) {
                F(-7, -5 + i * 5, 14, 1);
                F(-5 + ((i * 5) % 9), -6 + i * 5, 3, 3);
            }
            break;
        case TAB_ACH:
            F(-4, -7, 9, 7);
            F(-3, 0, 7, 1);
            F(-7, -6, 2, 4);
            F(6, -6, 2, 4);
            F(-1, 1, 3, 3);
            F(-4, 4, 9, 2);
            break;
        case TAB_EXTRAS: {
            static const char *const kStar[13] = { "......X......", "......X......", ".....XXX.....", ".....XXX.....", "XXXXXXXXXXXXX",
                                                   ".XXXXXXXXXXX.", "..XXXXXXXXX..", "...XXXXXXX...", "...XXXXXXX...", "..XXXX.XXXX..",
                                                   "..XXX...XXX..", ".XXX.....XXX.", ".X.........X." };
            Bitmap(kStar, 13, cx, cy, col);
            break;
        }
        default: break;
    }
}

void DrawStatus(int32 cy);

void DrawTabBar()
{
    Fill(0, 0, W, HEADER_H, kBg);
    for (int32 i = 0; i < 4; ++i) Fill(i * W / 4, HEADER_H - 3, W / 4, 3, Hex(kMania[i]));
    const int32 cy = (HEADER_H - 3) / 2;
    int32 x        = M;
    x += DrawBtn(x, cy, BTN_L) + 10;
    int32 n = 0;
    for (int32 t = 0; t < TAB_COUNT; ++t) {
        if (!TabShown(t))
            continue;
        const bool on  = t == sTab;
        const int32 w  = on ? 56 + TextW(kTabName[t], F_HEAD) + 18 : 60;
        const uint32 e = on ? Hex(kMania[n & 3]) : Mix(Hex(kMania[n & 3]), kBg, 0.55f);
        const uint32 f = Mix(Hex(kMania[n & 3]), kBg, on ? 0.45f : 0.85f);
        Panel(x, 8, w, HEADER_H - 19, e, f, 1, false);
        TabIcon(t, x + 30, cy, on ? kText : kTabIcon);
        if (on)
            Text(x + 56, cy, kTabName[t], kText, F_HEAD);
        AddHit(x, 0, w, HEADER_H, HIT_TAB + t);
        x += w + 6;
        ++n;
    }
    DrawBtn(x + 4, cy, BTN_R);
    DrawStatus(cy);
}

// The clock at the right end of the top, centred on cy
void DrawStatus(int32 cy)
{
    char clock[8]    = "--:--";
    const time_t now = time(NULL);
#if RETRO_PLATFORM == RETRO_WIIU
    const struct tm *tm = gmtime(&now); // the console's clock is local time already
#else
    const struct tm *tm = localtime(&now);
#endif
    if (tm)
        snprintf(clock, sizeof(clock), "%02d:%02d", tm->tm_hour, tm->tm_min);
    Text(W - M, cy, clock, kDim, F_HEAD, RIGHT);
}

// ---- GAME tab

const char *CharName(int id)
{
    switch (id) {
        case 1: return "SONIC";
        case 2: return "TAILS";
        case 4: return "KNUCKLES";
        case 8: return "MIGHTY";
        case 16: return "RAY";
        default: return NULL;
    }
}

enum { ART_S = 3, LABEL_S = 2 }; // the HUD's numbers, heads and icons at three times their size, its labels at two

int32 BoxFrame(int i, int32 x, int32 y, int32 w, int32 h) { return Panel(x, y, w, h, CellEdge(i), CellFill(i)) / 2; } // returns the inset
// A HUD label's top left at (x, y)
void LabelAt(int id, int32 x, int32 y) { DrawArt(id, x - sArt[id].px * LABEL_S, y - sArt[id].py * LABEL_S, LABEL_S); }

// A line of text; THEME MAIN MENU: over the yellow, on a black slanted tail from the side of the screen it is on
int32 TailText(int32 x, int32 cy, const char *s, uint32 c, int font, int align, int32 maxW = 0)
{
    if (Port::tvTheme == THEME_MENU && s[0]) {
        const int32 tw = maxW && TextW(s, font) > maxW ? maxW : TextW(s, font), h = font == F_TITLE ? 34 : 26;
        if (align == RIGHT)
            Slant(x - tw - 24, cy - h / 2, W - (x - tw - 24) + h, h, h, Rgba(0, 0, 0));
        else
            Slant(-h, cy - h / 2, x + tw + 24 + h, h, h, Rgba(0, 0, 0));
    }
    return Text(x, cy, s, c, font, align, maxW);
}

void DrawGameTab()
{
    PortGameInfo gi;
    PortGame_GetInfo(&gi);
    char line[64];

    // Where (only where one plays: the scene lists' categories 1-6), and the mode
    int32 cy           = ContentTop() + 30;
    const bool playing = sceneInfo.activeCategory >= 1 && sceneInfo.activeCategory <= 6;
    snprintf(line, sizeof(line), "%s", sceneInfo.listData && playing ? sceneInfo.listData[sceneInfo.listPos].name : "");
    for (char *c = line; *c; ++c) *c = (char)toupper((unsigned char)*c);
    TailText(M, cy, line, kAccent, F_TITLE, LEFT, 600);
    static const char *const kModes[] = { "MANIA MODE", "ENCORE MODE", "TIME ATTACK", "COMPETITION" };
    TailText(W - M, cy, gi.gameMode >= 0 && gi.gameMode < 4 ? kModes[gi.gameMode] : "", kDim, F_BOLD, RIGHT);

    // Who
    cy += 32;
    const char *lead = CharName(gi.character), *side = CharName(gi.sidekick);
    if (lead && side)
        snprintf(line, sizeof(line), "%s & %s", lead, side);
    else
        snprintf(line, sizeof(line), "%s", lead ? lead : ""); // nobody (the title screen): nothing
    TailText(M, cy, line, kCyan, F_BOLD, LEFT);
    if (gi.saveSlot >= 0)
        snprintf(line, sizeof(line), "SAVE %d", gi.saveSlot + 1);
    else
        snprintf(line, sizeof(line), "NO SAVE");
    TailText(W - M, cy, line, kDim, F_BODY, RIGHT);

    // TIME, RINGS, SCORE, LIVES with the game's HUD art
    const bool inStage = gi.playerValid;
    // THEME MANIA and PAUSE: the slanted boxes side by side along their slanted edges, GAP apart, and the contents PAD in
    enum { GAP = 12, PAD = 32 };
    const bool st = Styled();
    const int32 bh = st ? 100 : 96, s = ART_S, lx = M, gl = st ? LeanOf(bh - 4) : 0, pad = st ? PAD : 18, gap = st ? GAP : 16;
    const int32 bw = (W - 2 * M - gap + gl) / 2, rx = lx + bw - gl + gap, vgap = st ? GAP : 14;
    const int32 top = st ? 4 + pad / 2 : 14, bottom = st ? 2 + pad / 2 : 14; // the labels' top, the numbers' bottom
    int32 y = cy + 22, nx, ny;
    if (sArtReady) {
        // TIME as HUD_Draw lays it out: the marks +52,-2 from the label, the hundredths' last digit +97,+14
        int32 in = BoxFrame(0, lx, y, bw, bh); // (THEME MANIA and PAUSE: the contents in from the slanted sides)
        LabelAt(sceneInfo.minutes == 9 && Flash() ? ART_TIME_RED : ART_TIME, lx + pad + in, y + top);
        if (inStage) {
            int32 ox, oy;
            NumberAnchor(lx + bw - pad - 4 - in, y + bh - bottom, s, &ox, &oy);
            ox -= 97 * s, oy -= 14 * s;
            DrawArt(ART_MARKS, ox + 52 * s, oy - 2 * s, s);
            DrawNumber(sceneInfo.milliseconds, 2, ox + 97 * s, oy + 14 * s, s);
            DrawNumber(sceneInfo.seconds, 2, ox + (97 - 25) * s, oy + 14 * s, s);
            DrawNumber(sceneInfo.minutes, sceneInfo.minutes > 9 ? 2 : 1, ox + (97 - 50) * s, oy + 14 * s, s);
        }
        // RINGS: a ring, the label (red, blinking, at none), the count
        in = BoxFrame(2, rx, y, bw, bh);
        DrawArtCentred(ART_RING, rx + pad + in + sArt[ART_RING].w * s / 2, y + bh / 2, s);
        LabelAt(inStage && !gi.rings && Flash() ? ART_RINGS_RED : ART_RINGS, rx + 2 * pad + in + sArt[ART_RING].w * s, y + top);
        NumberAnchor(rx + bw - pad - 4 - in, y + bh - bottom, s, &nx, &ny);
        if (inStage)
            DrawNumber(gi.rings, 0, nx, ny, s);
        y += bh + vgap;
        // SCORE
        in = BoxFrame(1, lx, y, bw, bh);
        LabelAt(ART_SCORE, lx + pad + in, y + top);
        NumberAnchor(lx + bw - pad - 4 - in, y + bh - bottom, s, &nx, &ny);
        if (inStage)
            DrawNumber(gi.score, 0, nx, ny, s);
        // LIVES: the head and the "x" as the HUD places them; Encore: the team's heads, the stock as small letters
        in = BoxFrame(3, rx, y, bw, bh);
        auto headOf = [](int id) {
            int h = -1;
            for (int c = id; c > 0; c >>= 1) ++h;
            return h < 0 || h >= 5 ? 0 : h;
        };
        if (gi.teamCount > 0) {
            int32 hx = rx + pad + in;
            for (int i = 0; i < gi.teamCount; ++i) {
                const int hd  = headOf(gi.team[i]);
                const int id  = i >= 2 && sArt[ART_STOCK + hd].pix ? ART_STOCK + hd : ART_LIFE + hd;
                const Art &hf = sArt[id];
                DrawArt(id, hx - hf.px * s, y + (bh - hf.h * s) / 2 - hf.py * s, s);
                hx += hf.w * s + 8;
            }
        }
        else {
            const int hd   = headOf(gi.character);
            const Art &hf  = sArt[ART_LIFE + hd];
            const int32 hx = rx + pad + in - hf.px * s, hy = y + (bh - hf.h * s) / 2 - hf.py * s;
            DrawArt(ART_LIFE + hd, hx, hy, s);
            DrawArt(ART_X, hx, hy, s);
            NumberAnchor(rx + bw - pad - 4 - in, y + bh - bottom, s, &nx, &ny);
            if (inStage)
                DrawNumber(gi.lives, 0, nx, ny, s);
        }
        y += bh + vgap;
    }
    else { // without the art (it could not be copied): in text
        static const char *const kLabel[4] = { "TIME", "RINGS", "SCORE", "LIVES" };
        static const int kTint[4]          = { 0, 2, 1, 3 };
        for (int32 i = 0; i < 4; ++i) {
            const int32 bx = (i & 1) ? rx : lx, by = y + (i >> 1) * (bh + vgap);
            const int32 in = BoxFrame(kTint[i], bx, by, bw, bh);
            Text(bx + pad + in, by + 24, kLabel[i], kDim, F_HEAD);
            switch (i) {
                case 0: snprintf(line, sizeof(line), "%d'%02d\"%02d", sceneInfo.minutes, sceneInfo.seconds, sceneInfo.milliseconds); break;
                case 1: snprintf(line, sizeof(line), "%d", gi.rings); break;
                case 2: snprintf(line, sizeof(line), "%d", gi.score); break;
                default: snprintf(line, sizeof(line), "%d", gi.lives); break;
            }
            Text(bx + bw - pad - 4 - in, by + bh - 30, inStage ? line : "-", kText, F_TITLE, RIGHT);
        }
        y += 2 * (bh + vgap);
    }

    // The save's chaos emeralds, the save select's icons, and the item boxes picked lately, on one row
    const int32 rowCy = y + 34;
    static const uint32 kEmerald[7] = { Rgba(60, 200, 90),   Rgba(240, 210, 60), Rgba(70, 120, 240), Rgba(170, 90, 220),
                                        Rgba(190, 195, 205), Rgba(80, 220, 230), Rgba(235, 70, 70) };
    const int32 el = st ? LeanOf(68 - 4) : 0, ew = (W - 2 * M - gap + el) / 2, erx = lx + ew - el + gap;
    int32 in        = Panel(lx, y, ew, 68, kNoteEdge, kNoteFill, 2) / 2;
    const int32 ex0 = lx + pad + in + Text(lx + pad + in, rowCy, "EMERALDS", kDim, F_BOLD) + 40, ex1 = lx + ew - (st ? pad + 16 : 34) - in;
    for (int32 i = 0; i < 7; ++i) {
        const int32 ex = ex0 + i * (ex1 - ex0) / 6, ey = rowCy;
        const bool got = gi.emeralds > 0 && (gi.emeralds & (1 << i));
        if (sEmeraldReady) {
            DrawArtCentred(ART_EMERALD + (got ? i : 7), ex, ey, 2);
            continue;
        }
        const uint32 col = got ? kEmerald[i] : kTabOffE;
        Tri((float)ex, (float)(ey - 12), (float)(ex - 12), (float)ey, (float)(ex + 12), (float)ey, col);
        Tri((float)(ex - 12), (float)ey, (float)(ex + 12), (float)ey, (float)ex, (float)(ey + 12), col);
    }
    in              = Panel(erx, y, ew, 68, kNoteEdge, kNoteFill, 2) / 2;
    const int32 ix0 = erx + pad + in + Text(erx + pad + in, rowCy, "ITEMS", kDim, F_BOLD) + 24;
    ExpireItems(gi);
    if (sArtReady) {
        int32 x = ix0;
        for (int32 i = 0; i < sItemCount; ++i) {
            const Art &a = sArt[ART_ITEM + sItems[i].type];
            if (!a.pix || x + a.w * 2 > erx + ew - (st ? pad : 12) - in)
                continue;
            DrawArt(ART_ITEM + sItems[i].type, x - a.px * 2, rowCy - a.h - a.py * 2, 2);
            x += a.w * 2 + 8;
        }
    }
    ShearEnd();
}

// ---- ACHIEVEMENTS tab: a grid of two columns

enum { ACH_TOP = HEADER_H + 54, ACH_ROW = 64, ACH_CELL_H = 56, ACH_VISIBLE_ROWS = (FOOTER_Y - 6 - ACH_TOP) / ACH_ROW };

void DrawAchDetail();

void DrawAchievementsTab()
{
    const int32 n = AchCount();
    char line[96];
    int32 got = 0;
    for (int32 i = 0; i < n; ++i) got += achievementList[i].achieved ? 1 : 0;
    const int32 cy = HEADER_H + 26;
    snprintf(line, sizeof(line), "%d/%d", got, n);
    const int32 w = Text(M, cy, line, kAccent, F_TITLE);
    Text(M + w + 12, cy, "UNLOCKED", kDim, F_BOLD);
    // the share unlocked as a bar
    Fill(W - M - 320, cy - 7, 320, 14, kTabOffE);
    if (n)
        Fill(W - M - 320, cy - 7, 320 * got / n, 14, kGold);

    int32 &sel = sRow[TAB_ACH], &scroll = sScroll[TAB_ACH]; // scroll: in rows
    if (sel >= n)
        sel = n ? n - 1 : 0;
    const int32 rows = (n + ACH_COLS - 1) / ACH_COLS;
    if (sel / ACH_COLS < scroll)
        scroll = sel / ACH_COLS;
    if (sel / ACH_COLS >= scroll + ACH_VISIBLE_ROWS)
        scroll = sel / ACH_COLS - ACH_VISIBLE_ROWS + 1;
    const int32 cw = (W - 2 * M - 14 - 16) / ACH_COLS;
    for (int32 k = 0; k < ACH_VISIBLE_ROWS * ACH_COLS; ++k) {
        const int32 i = scroll * ACH_COLS + k;
        if (i >= n)
            break;
        const int32 x = M + (k % ACH_COLS) * (cw + 14), y = ACH_TOP + (k / ACH_COLS) * ACH_ROW;
        const AchievementInfo &a = achievementList[i];
        const bool on = i == sel, gotIt = a.achieved;
        Cell(x, y, cw, ACH_CELL_H, i, on, gotIt);
        AchMark(i, x + 32, y + ACH_CELL_H / 2, 48, gotIt);
        AchDateText(i, line, sizeof(line));
        const int32 tx = x + 62, right = x + cw - 18;
        const int32 dw = line[0] ? Text(right, y + 19, line, kDim, F_SMALL, RIGHT) + 12 : 0;
        Text(tx, y + 19, a.name.c_str(), gotIt ? kAccent : kDim, F_BOLD, LEFT, right - dw - tx);
        Text(tx, y + 39, a.description.c_str(), gotIt ? kText : kDim, F_SMALL, LEFT, right - tx);
        AddHit(x, y, cw, ACH_CELL_H, HIT_ROW + i);
    }
    if (rows > ACH_VISIBLE_ROWS) {
        const int32 view = ACH_VISIBLE_ROWS * ACH_ROW - (ACH_ROW - ACH_CELL_H), thumb = view * ACH_VISIBLE_ROWS / rows;
        Fill(W - M - 6, ACH_TOP, 6, view, kTabOffF);
        Fill(W - M - 6, ACH_TOP + (view - thumb) * scroll / (rows - ACH_VISIBLE_ROWS), 6, thumb, CellLine(0));
    }

    DrawAchDetail();
}

// One opened: its picture, name, description, when
void DrawAchDetail()
{
    const int32 n = AchCount();
    char line[96];
    if (sAchDetail >= 0 && sAchDetail < n) {
        const AchievementInfo &a = achievementList[sAchDetail];
        Fill(0, HEADER_H, W, H - HEADER_H, Rgba(0, 0, 0, 150));
        if (Styled()) {
            // THEME MANIA and PAUSE: across the screen, as tall as its text: the ring at the left, the name, the
            // description and when at its right, each line along the slanted sides
            enum { PAD = 22, RING_W = 110, NAME_H = 34, LINE_H = 26, LAST_H = 34 };
            int32 lines = 1, bh = 0, bw = 0;
            for (;; ++lines) {
                bh = 2 * PAD + NAME_H + lines * LINE_H + LAST_H;
                bw = W - 2 * M - bh; // PopBox adds bh
                if (lines >= 4 || Wrapped(0, 0, a.description.c_str(), 0, bw - RING_W - 40, 4, LINE_H, F_BODY, LEFT, true) <= lines)
                    break;
            }
            const int32 bx = M + bh / 2, by = HEADER_H + (H - HEADER_H - bh) / 2, tx = bx + RING_W;
            PopBox(bx, by, bw, bh);
            AchMark(sAchDetail, bx + RING_W / 2, by + bh / 2, 96, a.achieved);
            Text(tx, by + PAD + NAME_H / 2, a.name.c_str(), a.achieved ? kAccent : kDim, F_HEAD, LEFT, bw - RING_W - 20);
            Wrapped(tx, by + PAD + NAME_H + LINE_H / 2, a.description.c_str(), kText, bw - RING_W - 40, lines, LINE_H, F_BODY);
            AchDateText(sAchDetail, line, sizeof(line));
            char status[64];
            snprintf(status, sizeof(status), "%s%s%s", a.achieved ? "UNLOCKED" : "LOCKED", line[0] ? "  " : "", line);
            const int32 ly = by + bh - PAD - LAST_H / 2;
            Text(tx, ly, status, a.achieved ? kGreen : kDim, F_BOLD);
            const Hint h[] = { { BTN_BACK, BTN_BACK, "CLOSE" } };
            Hints(bx + bw - 20 - HintsW(h, 1) / 2, ly, h, 1, kText);
            ShearEnd();
            AddHit(0, 0, W, H, HIT_CLOSE);
            return;
        }
        const int32 bw = 620, bh = 330, bx = (W - bw) / 2, by = HEADER_H + (H - HEADER_H - bh) / 2;
        PopBox(bx, by, bw, bh);
        AchMark(sAchDetail, W / 2, by + 64, 96, a.achieved);
        Text(W / 2, by + 132, a.name.c_str(), a.achieved ? kAccent : kDim, F_HEAD, CENTER, bw - 40);
        Wrapped(bx + 40, by + 172, a.description.c_str(), kText, bw - 80, 3, 24, F_BODY, CENTER);
        AchDateText(sAchDetail, line, sizeof(line));
        char status[64];
        snprintf(status, sizeof(status), "%s%s%s", a.achieved ? "UNLOCKED" : "LOCKED", line[0] ? "  " : "", line);
        Text(W / 2, by + bh - 74, status, a.achieved ? kGreen : kDim, F_BOLD, CENTER);
        const Hint h[] = { { BTN_BACK, BTN_BACK, "CLOSE" } };
        Hints(W / 2, by + bh - 34, h, 1, kText);
        AddHit(0, 0, W, H, HIT_CLOSE);
    }
}

// ---- OPTIONS / EXTRAS / DEBUG: a grid of cells as the 3DS screen's OPTIONS, cross changes the chosen one

enum { CELL_H = 80, CELL_GAP = 14 };
// Four rows of cells (OPTIONS) are shorter, to leave room for the help under them
int32 GridRows(int32 tab) { return (RowCount(tab) + ColsOf(tab) - 1) / ColsOf(tab); }
int32 CellH(int32 tab) { return GridRows(tab) > 3 ? 66 : CELL_H; }
int32 CellGap(int32 tab) { return GridRows(tab) > 3 ? 12 : CELL_GAP; }

int32 GridBottom(int32 tab, int32 y0) { return y0 + GridRows(tab) * (CellH(tab) + CellGap(tab)) - CellGap(tab); }

void DrawGrid(int32 tab, int32 y0, bool infoBox)
{
    const int32 count = RowCount(tab), cols = ColsOf(tab), cw = (W - 2 * M - (cols - 1) * CELL_GAP) / cols;
    const int32 ch = CellH(tab), mid = ch / 2;
    CellText chosen;
    chosen.help = "";
    chosen.name = "";
    for (int32 r = 0; r < count; ++r) {
        CellText t;
        RowText(tab, r, &t);
        const int32 x = M + (r % cols) * (cw + CELL_GAP), y = y0 + (r / cols) * (ch + CellGap(tab));
        const bool on = r == sRow[tab];
        Cell(x, y, cw, ch, r, on);
        if (Styled()) { // as the game's menus: the option's name large, its value small
            Text(x + 24, y + mid - 12, t.name, on ? kText : kLabel, F_HEAD, LEFT, cw - 44);
            Text(x + 24, y + mid + 16, t.value, kAccent, F_BOLD, LEFT, cw - 100);
        }
        else {
            Text(x + 20, y + mid - 14, t.name, on ? kText : kLabel, F_BOLD, LEFT, cw - 40);
            Text(x + 20, y + mid + 14, t.value, kAccent, F_HEAD, LEFT, cw - 80);
        }
        // where the value is among its choices, as dots; an action: the button that does it
        if (t.count >= 2) {
            for (int32 k = 0; k < t.count; ++k) {
                const float dx = (float)(x + cw - 24 - (t.count - 1 - k) * 16), dy = (float)(y + ch - 20);
                if (k == t.index)
                    Ring(dx, dy, 5.0f, 0, kAccent);
                else
                    Ring(dx, dy, 4.5f, 2.5f, Mix(kDim, kBg, 0.3f));
            }
        }
        if (on && t.count == 0)
            DrawBtn(x + cw - 24 - 2 * BTN_R_PX, y + mid + 14, BTN_OK);
        if (on)
            chosen = t;
        AddHit(x, y, cw, ch, HIT_ROW + r);
    }
    if (infoBox && chosen.help[0]) {
        const int32 by = GridBottom(tab, y0) + 18, room = FOOTER_Y - 12 - by;
        const int32 lines = Wrapped(0, 0, chosen.help, 0, W - 2 * M - 44, 4, 26, F_BODY, LEFT, true);
        const int32 bh    = 84 + (lines - 1) * 26 < room ? 84 + (lines - 1) * 26 : room;
        if (bh > 50) {
            Panel(M, by, W - 2 * M, bh, kNoteEdge, kNoteFill, 2);
            Text(M + 22, by + 26, chosen.name, kAccent, F_BOLD);
            Wrapped(M + 22, by + 58, chosen.help, kDim, W - 2 * M - 44, (bh - 40) / 26, 26, F_BODY);
        }
    }
}

// ---- EXTRAS > STAGES: a grid of three columns

enum { PICK_TOP = HEADER_H + 54, PICK_ROW = 52, PICK_CELL_H = 44, PICK_VISIBLE_ROWS = (FOOTER_Y - 6 - PICK_TOP) / PICK_ROW };

int32 PickCount() { return sPick == 1 ? sceneInfo.categoryCount : sceneInfo.listCategory[sPickCat].sceneCount; }

void DrawPicker()
{
    const int32 count = PickCount();
    Text(M, HEADER_H + 26, sPick == 1 ? "STAGES" : sceneInfo.listCategory[sPickCat].name, kAccent, F_TITLE);
    const int32 rows = (count + PICK_COLS - 1) / PICK_COLS;
    if (sPickRow / PICK_COLS < sPickScroll)
        sPickScroll = sPickRow / PICK_COLS;
    if (sPickRow / PICK_COLS >= sPickScroll + PICK_VISIBLE_ROWS)
        sPickScroll = sPickRow / PICK_COLS - PICK_VISIBLE_ROWS + 1;
    const int32 cw = (W - 2 * M - 14 - 2 * 12) / PICK_COLS;
    for (int32 k = 0; k < PICK_VISIBLE_ROWS * PICK_COLS; ++k) {
        const int32 r = sPickScroll * PICK_COLS + k;
        if (r >= count)
            break;
        const int32 x = M + (k % PICK_COLS) * (cw + 12), y = PICK_TOP + (k / PICK_COLS) * PICK_ROW;
        const bool on = r == sPickRow;
        Cell(x, y, cw, PICK_CELL_H, r, on);
        const char *name = sPick == 1 ? sceneInfo.listCategory[r].name : sceneInfo.listData[sceneInfo.listCategory[sPickCat].sceneOffsetStart + r].name;
        Text(x + 18, y + PICK_CELL_H / 2, name, on ? kText : kLabel, F_BOLD, LEFT, cw - 36);
        AddHit(x, y, cw, PICK_CELL_H, HIT_ROW + r);
    }
    if (rows > PICK_VISIBLE_ROWS) {
        const int32 view = PICK_VISIBLE_ROWS * PICK_ROW - (PICK_ROW - PICK_CELL_H), thumb = view * PICK_VISIBLE_ROWS / rows;
        Fill(W - M - 6, PICK_TOP, 6, view, kTabOffF);
        Fill(W - M - 6, PICK_TOP + (view - thumb) * sPickScroll / (rows - PICK_VISIBLE_ROWS), 6, thumb, CellLine(0));
    }
}

// ---- THEME MANIA and PAUSE: every tab but GAME as a list of the game's slanted buttons (UIButton / UIChoice), the
// chosen one's help in an info label (UIInfoLabel). MANIA: the game's OPTIONS menu (UIBackground's rings, UIHeading's
// bar, wide rows, the hints at the top); PAUSE: the game's pause menu (the game dimmed behind, the name in PauseMenu's
// red band, a staircase of rows down the right, the yellow corner under the hints).

const uint32 kPauseRed    = Hex(0xE82858);
const uint32 kPauseYellow = Hex(0xF0C818);
const uint32 kManiaBg     = Hex(0x183090);
const uint32 kManiaRing1  = Hex(0x2444B0);
const uint32 kManiaRing2  = Hex(0x203CA4);
const uint32 kMenuBg      = Hex(0xF0C800); // the main menu's UIBackground
const uint32 kMenuRing1   = Hex(0xF08C18);
const uint32 kMenuRing2   = Hex(0x80A0B0);

// THEME MAIN MENU is THEME MANIA's layout in the main menu's colours, its lists down a diagonal
bool ManiaTheme() { return Port::tvTheme == THEME_MANIA || Port::tvTheme == THEME_MENU; }
bool MenuTheme() { return Port::tvTheme == THEME_MENU; }

int32 TabStep(int32 dir)
{
    int32 t = sTab;
    do
        t = (t + dir + TAB_COUNT) % TAB_COUNT;
    while (!TabShown(t));
    return t;
}

int32 AchUnlocked()
{
    int32 got = 0;
    for (int32 i = 0; i < AchCount(); ++i) got += achievementList[i].achieved ? 1 : 0;
    return got;
}

// The name of what is shown: the tab, or the stage picker's list
const char *ShownName() { return sPick == 1 ? "STAGES" : sPick == 2 ? sceneInfo.listCategory[sPickCat].name : kTabName[sTab]; }

// The hints of the tab shown (withTab: with L / R)
const Hint *MenuHints(int32 *n, bool withTab)
{
    static const Hint kPick[] = { { BTN_DPAD, BTN_DPAD, "CHOOSE" }, { BTN_OK, BTN_OK, "GO" }, { BTN_BACK, BTN_BACK, "BACK" } };
    static const Hint kGame[] = { { BTN_L, BTN_R, "TAB" }, { BTN_BACK, BTN_BACK, "RESUME" } };
    static const Hint kAch[]  = { { BTN_L, BTN_R, "TAB" }, { BTN_DPAD, BTN_DPAD, "CHOOSE" }, { BTN_OK, BTN_OK, "OPEN" }, { BTN_BACK, BTN_BACK, "RESUME" } };
    static const Hint kRest[] = { { BTN_L, BTN_R, "TAB" }, { BTN_DPAD, BTN_DPAD, "CHOOSE" }, { BTN_OK, BTN_OK, "CHANGE" }, { BTN_BACK, BTN_BACK, "RESUME" } };
    const Hint *h = sPick ? kPick : sTab == TAB_GAME ? kGame : sTab == TAB_ACH ? kAch : kRest;
    *n            = sPick ? 3 : sTab == TAB_GAME ? 2 : 4;
    if (!withTab && h[0].b == BTN_L)
        ++h, --*n;
    return h;
}

void DrawPauseHeader()
{
    char title[64];
    if (!sPick && sTab == TAB_ACH)
        snprintf(title, sizeof(title), "%s %d/%d", kTabName[sTab], (int)AchUnlocked(), (int)AchCount());
    else
        snprintf(title, sizeof(title), "%s", ShownName());
    const int32 tw = TextW(title, F_TITLE), top = 6, h = 50, cy = top + h / 2;
    // the red band, its right end slanted back, and the black slanted box behind the name
    const int32 bandW = M + tw + 120;
    for (int32 j = 0; j < h; ++j) Fill(0, top + j, bandW - j, 1, kPauseRed);
    Slant(M, top + 9, tw + 52 + (h - 18) / 2, h - 18, h - 18, Rgba(0, 0, 0));
    Text(M + 26, cy, title, kText, F_TITLE);
    // the tabs either side
    int32 x = bandW + 14;
    if (!sPick) {
        for (int32 side = 0; side < 2; ++side) {
            const int32 t = TabStep(side ? 1 : -1), x0 = x;
            x += DrawBtn(x, cy, side ? BTN_R : BTN_L) + 8;
            x += Text(x, cy, kTabName[t], kDim, F_BOLD) + 22;
            AddHit(x0, 0, x - x0, HEADER_H, HIT_TAB + t);
        }
    }
    DrawStatus(cy);
}

// UIBackground: the navy, two rings and the discs on them (still)
// (drawn once, about 50 ms of rings, then copied: a redraw must keep up with the d-pad)
void DrawManiaBackdrop()
{
    static uint32 *caches[2]; // THEME MANIA's blue, MAIN MENU's yellow
    uint32 *&cache = caches[MenuTheme() ? 1 : 0];
    Mark(0, H);
    if (cache) {
        memcpy(sCanvas, cache, (size_t)W * H * 4);
        return;
    }
    const uint32 bg = MenuTheme() ? kMenuBg : kManiaBg, r1 = MenuTheme() ? kMenuRing1 : kManiaRing1, r2 = MenuTheme() ? kMenuRing2 : kManiaRing2;
    for (int32 i = 0; i < W * H; ++i) sCanvas[i] = bg;
    const float cx = W / 2.0f, cy = H / 2.0f;
    Ring(cx, cy, 232, 216, r1);
    Ring(cx, cy, 296, 280, r2);
    Ring(cx + 160, cy - 160, 64, 0, r1);
    Ring(cx - 160, cy + 160, 32, 0, r1);
    Ring(cx - 280, cy - 60, 64, 0, r2);
    cache = (uint32 *)malloc((size_t)W * H * 4);
    if (cache)
        memcpy(cache, sCanvas, (size_t)W * H * 4);
}

// Draws the backdrop once, off screen (the canvas kept as it was), so that the first SELECT does not wait for the rings
void WarmManiaBackdrop()
{
    const int32 lo = sDrawnLo, hi = sDrawnHi;
    uint32 *keep   = (uint32 *)malloc((size_t)W * H * 4);
    if (!keep)
        return;
    memcpy(keep, sCanvas, (size_t)W * H * 4);
    DrawManiaBackdrop();
    memcpy(sCanvas, keep, (size_t)W * H * 4);
    free(keep);
    sDrawnLo = lo, sDrawnHi = hi;
}

const char *const kTabShort[TAB_COUNT] = { "GAME", "ACH.", "OPT.", "EXTRAS" };
enum { MANIA_TABS_Y = 88, MANIA_TOP = 138, MENU_TABS_Y = 104, MENU_TOP = 152 };

// UIButtonPrompt (THEME MAIN MENU): the button, its word on a black slanted tail. Returns its width.
int32 MenuPromptW(Btn b, const char *label) { return BtnW(b) + 6 + TextW(label, F_HEAD) + 30; }
void MenuPrompt(int32 x, int32 cy, Btn b, const char *label)
{
    const int32 w = MenuPromptW(b, label);
    Slant(x + BTN_R_PX, cy - 11, w - BTN_R_PX, 22, 22, Rgba(0, 0, 0));
    const int32 bw = DrawBtn(x, cy, b);
    Text(x + bw + 6, cy, label, kText, F_HEAD);
}

// UIHeading: the game's bar with the name (the game's own OPTIONS / EXTRAS heading when the game's letters are on);
// the hints at the right, the tabs under them
void DrawManiaHeader()
{
    const bool menu = MenuTheme(); // MAIN MENU: the bar in the middle, the prompts in the corners, the tabs under it
    const int32 bx = menu ? (W - 428) / 2 : 12, by = 10, bcx = bx + 214, bcy = by + 32, tabsY = menu ? MENU_TABS_Y : MANIA_TABS_Y;
    if (sArt[ART_HEADBAR].pix)
        DrawArt(ART_HEADBAR, bx - sArt[ART_HEADBAR].px * 2, by - sArt[ART_HEADBAR].py * 2, 2);
    else
        SlantBox(bx, by, 428, 64, Hex(0x2A6CF0));
    const int heading = sPick ? -1 : sTab == TAB_OPTIONS ? 0 : sTab == TAB_EXTRAS ? 1 : -1;
    if (heading >= 0 && GameText() && sArt[ART_HEADING + heading].pix)
        DrawArtCentred(ART_HEADING + heading, bcx, bcy - 2, 2);
    else
        Text(bcx, bcy - 2, ShownName(), kAccent, F_BANNER, CENTER, 400);

    int32 n;
    const Hint *h = MenuHints(&n, false);
    if (menu) { // BACK at the left, CONFIRM at the right
        for (int32 i = 0; i < n; ++i) {
            if (h[i].b == BTN_BACK)
                MenuPrompt(M, 34, BTN_BACK, h[i].label);
            else if (h[i].b == BTN_OK)
                MenuPrompt(W - M - MenuPromptW(BTN_OK, h[i].label), 34, BTN_OK, h[i].label);
        }
    }
    else
        Hints(W - M - HintsW(h, n) / 2, 34, h, n, kText);

    if (sPick)
        return;
    if (sTab == TAB_ACH) {
        char line[32];
        snprintf(line, sizeof(line), "%d/%d UNLOCKED", (int)AchUnlocked(), (int)AchCount());
        if (menu) { // at the right of the tabs, on a tail from the side
            const int32 tw = TextW(line, F_BOLD);
            Slant(W - M - tw - 24, tabsY - 13, M + tw + 24 + 26, 26, 26, Rgba(0, 0, 0));
            Text(W - M, tabsY, line, kAccent, F_BOLD, RIGHT);
        }
        else
            Text(M, tabsY, line, kAccent, F_HEAD);
    }
    // the tabs, the one shown in white, from the right (MAIN MENU: in the middle, on a black band)
    int32 w = BtnW(BTN_L) + BtnW(BTN_R) + 24;
    for (int32 t = 0; t < TAB_COUNT; ++t)
        if (TabShown(t))
            w += TextW(kTabShort[t], F_HEAD) + 14;
    int32 x = menu ? (W - w) / 2 : W - M - w;
    if (menu)
        Slant(x - 34, tabsY - 17, w + 68, 34, 34, Rgba(0, 0, 0));
    x += DrawBtn(x, tabsY, BTN_L) + 12;
    for (int32 t = 0; t < TAB_COUNT; ++t) {
        if (!TabShown(t))
            continue;
        const int32 tw = Text(x, tabsY, kTabShort[t], t == sTab ? kText : Hex(0x8C96C8), F_HEAD);
        AddHit(x - 6, tabsY - 18, tw + 12, 36, HIT_TAB + t);
        x += tw + 14;
    }
    DrawBtn(x, tabsY, BTN_R);
}

// ---- THEME MAIN MENU: the chosen button's bounce and the pulsing colour behind it (UIButton_State_HandleButtonEnter /
// Leave, UIWidgets->buttonColors), the list gliding to the chosen one. In the game's pixels, drawn twice as big.
struct MenuAnim {
    int32 src = -1, cur = -1, prev = -1;
    float off = 0, vel = 0, text = 0, tvel = 0; // the chosen one: its button and its text (UIButton's bounce offsets)
    bool moving = false, tmoving = false;       // a velocity can pass through exactly 0 on its way down
    float prevOff = 0, prevText = 0;            // the one left: back a pixel a frame
    float pos = 0;                              // the list's place, in rows
    int64_t last = 0;
} sMenuAnim;

void MenuAnimStep(int32 src, int32 sel)
{
    MenuAnim &a        = sMenuAnim;
    const int64_t now = NowUs();
    if (a.src != src) {
        a      = MenuAnim();
        a.src  = src;
        a.pos  = (float)sel;
        a.last = now;
    }
    if (a.cur != sel) {
        a.prev = a.cur, a.prevOff = a.off, a.prevText = a.text;
        a.cur = sel, a.off = 0, a.vel = -2, a.text = 0, a.tvel = -2;
        a.moving = a.tmoving = true;
    }
    int32 steps = (int32)((now - a.last) / 16667);
    a.last += (int64_t)steps * 16667;
    if (steps > 30)
        steps = 30;
    for (; steps > 0; --steps) {
        if (a.tmoving) {
            a.tvel += 0.25f, a.text += a.tvel;
            if (a.text >= 0 && a.tvel > 0)
                a.text = 0, a.tvel = 0, a.tmoving = false;
        }
        if (a.moving) {
            a.vel += 0.28125f, a.off += a.vel;
            if (a.off >= -2 && a.vel > 0)
                a.off = -2, a.vel = 0, a.moving = false;
        }
        a.prevOff  = a.prevOff < -1 ? a.prevOff + 1 : a.prevOff > 1 ? a.prevOff - 1 : 0;
        a.prevText = a.prevText < -1 ? a.prevText + 1 : a.prevText > 1 ? a.prevText - 1 : 0;
        a.pos += (sel - a.pos) * 0.25f;
        if (fabsf(sel - a.pos) < 0.01f)
            a.pos = (float)sel;
    }
}

// UIWidgets->buttonColors, a step every two frames
uint32 MenuPulse()
{
    static const uint32 k[16] = { 0xB00000, 0xB81820, 0xBC3440, 0xC44C60, 0xCC6480, 0xD07CA0, 0xD898C0, 0xE0B0E0,
                                  0xE0B0E0, 0xD898C0, 0xD07CA0, 0xCC6480, 0xC44C60, 0xBC3440, 0xB81820, 0xB00000 };
    return Hex(k[(NowUs() / 16667 >> 1) & 15]);
}

// A row's bounce (game pixels) and its text's
void MenuRowBounce(int32 r, float *off, float *text)
{
    const MenuAnim &a = sMenuAnim;
    *off              = r == a.cur ? a.off : r == a.prev ? a.prevOff : 0;
    *text             = r == a.cur ? a.text : r == a.prev ? a.prevText : 0;
}

// UIButton_Draw: the colour behind moved down-right by the bounce, the black body up-left by as much
void MenuButton(int32 x, int32 y, int32 w, int32 h, float off, uint32 col)
{
    const int32 d = (int32)lroundf(-off * 2), lean = LeanOf(h);
    if (d)
        Slant(x + d, y + d, w, h, lean, col);
    Slant(x - d, y - d, w, h, lean, Rgba(0, 0, 0));
}

// A row of a list: an option (OPTIONS, EXTRAS), an achievement or a stage picker's entry
struct ListItem {
    const char *name, *help;
    char value[48];
    int32 index, count; // count >= 2: a choice (arrows on the chosen one); 0: an action (cross); 1: a state
    int32 mark;         // an achievement's picture: -1 none, 0 locked, 1 unlocked
    int32 ach;          // which
};
enum { SRC_PICK = TAB_COUNT };

int32 ItemCount(int32 src) { return src == SRC_PICK ? PickCount() : RowCount(src); }

void GetItem(int32 src, int32 r, ListItem *it)
{
    it->help = "", it->value[0] = 0, it->index = 0, it->count = 1, it->mark = -1, it->ach = -1;
    if (src == SRC_PICK) {
        it->name  = sPick == 1 ? sceneInfo.listCategory[r].name : sceneInfo.listData[sceneInfo.listCategory[sPickCat].sceneOffsetStart + r].name;
        it->count = 0;
        return;
    }
    if (src == TAB_ACH) {
        const AchievementInfo &a = achievementList[r];
        it->name                 = a.name.c_str();
        it->help                 = a.description.c_str();
        it->mark                 = a.achieved ? 1 : 0;
        it->ach                  = r;
        AchDateText(r, it->value, sizeof(it->value));
        if (!it->value[0])
            snprintf(it->value, sizeof(it->value), "%s", a.achieved ? "UNLOCKED" : "LOCKED");
        return;
    }
    CellText t;
    RowText(src, r, &t);
    it->name = t.name, it->help = t.help, it->index = t.index, it->count = t.count;
    snprintf(it->value, sizeof(it->value), "%s", t.value);
}

struct ListLook {
    int32 top, rowH, step, visible;
    int32 x, w; // the rows' left (PAUSE: the first row's, the rest a staircase to the left) and width
};
ListLook LookOf(int32 src)
{
    if (ManiaTheme())
        return { MenuTheme() ? MENU_TOP : MANIA_TOP, 44, 62, 5, 100, 740 };
    return { HEADER_H + 14, 30, 38, src == TAB_ACH ? 8 : 9, W - M - 600, 600 };
}

// The rows from `scroll`, the chosen one kept in sight; returns the rows' bottom
enum { ARROW_GAP = 9 }; // the list's arrows from the rows, and from what is next to them

int32 DrawListRows(int32 src, int32 &sel, int32 &scroll, int32 maxBottom = H)
{
    const int32 n = ItemCount(src);
    ListLook L    = LookOf(src);
    // as many rows as fit above maxBottom (the info label's place), the arrow under them included
    const int32 as = ManiaTheme() ? 2 : 1, fit = (maxBottom - (ARROW_GAP * 2 + 8 * as) - L.top + (L.step - L.rowH)) / L.step;
    if (fit < L.visible)
        L.visible = fit < 1 ? 1 : fit;
    const bool mania = ManiaTheme();
    if (sel >= n)
        sel = n ? n - 1 : 0;
    if (sel < scroll)
        scroll = sel;
    if (sel >= scroll + L.visible)
        scroll = sel - L.visible + 1;
    if (scroll > n - L.visible)
        scroll = n > L.visible ? n - L.visible : 0;
    const int32 lean = LeanOf(L.rowH), shown = n - scroll < L.visible ? n - scroll : L.visible;
    const bool menu  = MenuTheme();
    if (menu)
        MenuAnimStep(src, sel);
    for (int32 k = 0; k < shown; ++k) {
        const int32 r = scroll + k;
        ListItem it;
        GetItem(src, r, &it);
        const bool on = r == sel;
        const int32 w = L.w, bx = mania ? L.x : L.x - k * 8, by = L.top + k * L.step;
        int32 d = 0, td = 0; // MAIN MENU: the bounce, the text's
        if (menu) {
            float off, text;
            MenuRowBounce(r, &off, &text);
            MenuButton(bx, by, w, L.rowH, off, MenuPulse());
            d = (int32)lroundf(off * 2), td = (int32)lroundf(text * 2);
        }
        else {
            if (on)
                Slant(bx - 4, by - 4, w, L.rowH, lean, kPulse);
            Slant(bx, by, w, L.rowH, lean, Rgba(0, 0, 0));
        }
        const int32 x = bx + d, y = by + d, cy = y + L.rowH / 2 + td;
        int32 tx = x + lean + 12;
        if (it.mark >= 0) {
            AchMark(it.ach, tx + (mania ? 16 : 12), cy, mania ? 32 : 24, it.mark != 0);
            tx += mania ? 42 : 30;
        }
        // the narrow rows beside UPDATES' notes: a smaller name, the value at the right and the name in what it leaves
        const bool side     = false;
        const int nameFont  = mania && src != TAB_ACH && src != SRC_PICK ? (side ? F_TITLE : F_LABEL) : F_HEAD;
        const int valueFont = mania && !side ? F_HEAD : F_BOLD;
        const int32 right = x + w - lean - 14, end = right - (on && it.count == 0 ? 2 * BTN_R_PX + 8 : 0);
        int32 room = it.value[0] ? (right - tx) * 11 / 20 : right - tx;
        if (side && it.value[0]) {
            const int32 want = TextW(it.value, valueFont) + 44 + (end < right ? 2 * BTN_R_PX + 8 : 0);
            room             = right - tx - want;
            if (room < (right - tx) * 2 / 5)
                room = (right - tx) * 2 / 5;
        }
        Text(tx, cy, it.name, on ? kText : kDim, nameFont, LEFT, room);
        if (it.value[0]) {
            // the value at the right (MANIA: centred in its column), between the game's arrows when it can change,
            // the cross after it when it is an action: the value stays where it is when chosen
            const int32 vroom = right - tx - room - 44, vw = TextW(it.value, valueFont) < vroom ? TextW(it.value, valueFont) : vroom;
            const int32 vcx   = mania && !side ? x + w * 3 / 4 : (side ? end : right) - 22 - vw / 2;
            const uint32 col  = on || it.mark > 0 ? kAccent : Mix(kAccent, kBg, 0.25f);
            Text(vcx, cy, it.value, col, valueFont, CENTER, vroom);
            if (on && it.count == 0)
                DrawBtn(vcx + vw / 2 + 8, cy, BTN_OK);
            else if (on && it.count >= 2 && sArt[ART_ARROW].pix && sArt[ART_ARROW + 1].pix) {
                DrawArtCentred(ART_ARROW, vcx - vw / 2 - 14, cy, mania ? 2 : 1);
                DrawArtCentred(ART_ARROW + 1, vcx + vw / 2 + 14, cy, mania ? 2 : 1);
            }
        }
        else if (on && it.count == 0)
            DrawBtn(mania ? x + w * 3 / 4 - BTN_R_PX : right - 22 - BTN_R_PX, cy, BTN_OK);
        AddHit(bx, by, w, L.rowH, HIT_ROW + r);
    }
    // more above or below: the game's arrows
    const int32 ax = mania ? L.x + L.w / 2 : L.x + L.w / 2 - 12, s = mania ? 2 : 1, bottom = L.top + shown * L.step - (L.step - L.rowH);
    if (scroll > 0 && sArt[ART_ARROW + 2].pix)
        DrawArtCentred(ART_ARROW + 2, ax, L.top - ARROW_GAP - 4 * s, s);
    if (scroll + shown < n && sArt[ART_ARROW + 3].pix)
        DrawArtCentred(ART_ARROW + 3, ax, bottom + ARROW_GAP + 4 * s, s);
    return bottom;
}

// UIInfoLabel: PAUSE: under the rows from y, returns its bottom (y: none); MANIA: at the bottom of the screen (in its
// middle unless maxW is given), returns its top (H: none). The lines centred, each moved along the slanted sides.
enum { LABEL_PAD_X = 34, LABEL_PAD_Y = 14, LABEL_LINE_H = 20, LABEL_TOP = 2 * ARROW_GAP + 8 }; // PAUSE's: under the rows' arrow

// measureOnly: the label's height (0: none), nothing drawn
int32 DrawInfoLabel(const char *text, int32 y, int32 x = M, int32 maxW = 0, bool measureOnly = false)
{
    const bool mania = ManiaTheme();
    if (!text || !text[0])
        return measureOnly ? 0 : mania ? H : y;
    const bool centred = mania && !maxW;
    if (!maxW)
        maxW = W - 2 * M - (mania ? 0 : 200);
    // the small letters of the game's own info label (UIInfoLabel's SmallFont), in every theme
    const int font = F_BODY, lineH = LABEL_LINE_H, maxLines = 4;
    enum { PAD_X = LABEL_PAD_X, PAD_Y = LABEL_PAD_Y };
    // the fewest lines that fit: the box leans as far as it is tall, which takes from the lines' width
    int32 lines = 1, bh = 0, room = 0;
    for (;; ++lines) {
        bh   = 2 * PAD_Y + lines * lineH;
        room = maxW - bh - 2 * PAD_X;
        if (lines >= maxLines || Wrapped(0, 0, text, 0, room, maxLines, lineH, font, LEFT, true) <= lines)
            break;
    }
    if (measureOnly)
        return bh;
    const int32 tw = lines == 1 && TextW(text, font) < room ? TextW(text, font) : room, bw = tw + bh + 2 * PAD_X;
    if (centred)
        x = (W - bw) / 2;
    if (mania)
        y = H - 14 - bh;
    const int32 lean = SlantFrame(x, y, bw, bh);
    ShearBox(y, bh, lean);
    Wrapped(x + lean / 2 + PAD_X, y + PAD_Y + lineH / 2, text, kText, tw, lines, lineH, font, CENTER);
    ShearEnd();
    return mania ? y : y + bh;
}

// THEME MAIN MENU's lists: the rows down a diagonal (each a row lower and as far to the left, their slanted ends in a
// line), the chosen one always at the same place, the list gliding to it; at their left a window onto the game, its
// slanted side along theirs (MainMenu's diorama).
enum { DG_H = 50, DG_STEP = 76, DG_W = 660, DG_X = 290, DG_Y = 270, DG_GAP = 50, DG_WIN_TOP = 150, DG_WIN_BOTTOM = 446 };

// The window: what the game shows, a black edge round it; edge: x + y along its slanted right side
void DrawDiorama(int32 top, int32 bottom, int32 edge)
{
    enum { B = 6 };
    Mark(top - B, bottom - top + 2 * B);
    for (int32 y = top - B; y < bottom + B; ++y) {
        if (y < 0 || y >= H)
            continue;
        uint32 *row   = sCanvas + y * W;
        const int32 e = edge - y;
        const bool in = y >= top && y < bottom;
        // the window (clear: the game shows through), then its black edge
        const int32 clear = in ? (e < 0 ? 0 : e > W ? W : e) : 0, end = e + B < 0 ? 0 : e + B > W ? W : e + B;
        if (clear)
            memset(row, 0, (size_t)clear * 4);
        for (int32 x = clear; x < end; ++x) row[x] = 0xFF000000u;
    }
}

void DrawDiagList(int32 src, int32 &sel, int32 clipBottom)
{
    const int32 n = ItemCount(src);
    if (sel >= n)
        sel = n ? n - 1 : 0;
    MenuAnimStep(src, sel);
    const MenuAnim &a  = sMenuAnim;
    const uint32 pulse = MenuPulse();
    const int32 lean = LeanOf(DG_H), clipTop = MENU_TABS_Y + 17; // (under the tabs' band, drawn after)
    const int nameFont = src == TAB_ACH || src == SRC_PICK ? F_HEAD : F_LABEL;
    sClipTop = clipTop, sClipBot = clipBottom;
    for (int32 r = (int32)floorf(a.pos) - 4; r <= (int32)ceilf(a.pos) + 4; ++r) {
        if (r < 0 || r >= n)
            continue;
        const int32 k = (int32)lroundf((r - a.pos) * DG_STEP), bx = DG_X - k, by = DG_Y + k;
        if (by + DG_H + 16 < clipTop || by - 16 > clipBottom)
            continue;
        ListItem it;
        GetItem(src, r, &it);
        const bool on = r == sel;
        float off, text;
        MenuRowBounce(r, &off, &text);
        MenuButton(bx, by, DG_W, DG_H, off, pulse);
        const int32 d = (int32)lroundf(off * 2), x = bx + d, cy = by + d + DG_H / 2 + (int32)lroundf(text * 2);
        int32 tx = x + lean + 10;
        if (it.mark >= 0) {
            AchMark(it.ach, tx + 16, cy, 32, it.mark != 0);
            tx += 42;
        }
        const int32 right = x + DG_W - lean - 14;
        // the value in a column at the right (as wide as it needs, 160 at least), the name in what it leaves (half at least)
        int32 col = it.value[0] ? TextW(it.value, F_HEAD) + 64 : 0;
        if (it.value[0] && col < 160)
            col = 160;
        if (col > (right - tx) / 2)
            col = (right - tx) / 2;
        const int32 room = right - tx - col;
        Text(tx, cy, it.name, kText, nameFont, LEFT, room);
        if (it.value[0]) {
            const int32 vroom = col - 44, vw = TextW(it.value, F_HEAD) < vroom ? TextW(it.value, F_HEAD) : vroom;
            const int32 vcx   = right - col / 2;
            Text(vcx, cy, it.value, on || it.mark > 0 ? kAccent : Mix(kAccent, kBg, 0.25f), F_HEAD, CENTER, vroom);
            if (on && it.count == 0)
                DrawBtn(vcx + vw / 2 + 8, cy, BTN_OK);
            else if (on && it.count >= 2 && sArt[ART_ARROW].pix && sArt[ART_ARROW + 1].pix) {
                DrawArtCentred(ART_ARROW, vcx - vw / 2 - 14, cy, 2);
                DrawArtCentred(ART_ARROW + 1, vcx + vw / 2 + 14, cy, 2);
            }
        }
        else if (on && it.count == 0)
            DrawBtn(right - 22 - BTN_R_PX, cy, BTN_OK);
        const int32 hy = by < clipTop ? clipTop : by, hb = by + DG_H > clipBottom ? clipBottom : by + DG_H;
        if (hb > hy)
            AddHit(bx, hy, DG_W, hb - hy, HIT_ROW + r);
    }
    sClipTop = 0, sClipBot = H;
}

void DrawListTab()
{
    const int32 src = sPick ? SRC_PICK : sTab;
    int32 &sel = sPick ? sPickRow : sRow[sTab], &scroll = sPick ? sPickScroll : sScroll[sTab];
    if (MenuTheme()) { // the diagonal beside the window onto the game
        ListItem it;
        it.help = "";
        if (ItemCount(src) > 0)
            GetItem(src, sel < ItemCount(src) ? sel : ItemCount(src) - 1, &it);
        const int32 lh = DrawInfoLabel(it.help, 0, M, 0, true);
        DrawDiorama(DG_WIN_TOP, DG_WIN_BOTTOM, DG_X + DG_Y + DG_H - DG_GAP);
        DrawDiagList(src, sel, lh ? H - 14 - lh + 2 : H); // (they slide under the label)
        DrawInfoLabel(it.help, 0);
        if (src == TAB_ACH && sAchDetail >= 0)
            DrawAchDetail();
        return;
    }
    // the chosen row's help first: the rows give it room (fewer of them shown), so it never covers them
    ListItem it;
    it.help = "";
    if (ItemCount(src) > 0)
        GetItem(src, sel, &it);
    const bool mania = ManiaTheme();
    const int32 lh   = DrawInfoLabel(it.help, 0, M, 0, true);
    // MANIA: the label at the bottom of the screen; PAUSE: under the rows, above the hints
    const int32 maxBottom = lh ? (mania ? H - 14 - lh : FOOTER_Y - 10 - lh) : H; // (the rows' arrow kept above it)
    const int32 sel0      = sel;
    const int32 bottom    = DrawListRows(src, sel, scroll, maxBottom);
    if (sel != sel0 && ItemCount(src) > 0)
        GetItem(src, sel, &it);
    DrawInfoLabel(it.help, bottom + LABEL_TOP);
    if (src == TAB_ACH && sAchDetail >= 0)
        DrawAchDetail();
}
void DrawFooter()
{
    const bool pause = Port::tvTheme == THEME_PAUSE;
    if (!pause) {
        Fill(0, FOOTER_Y, W, H - FOOTER_Y, Mix(kBg, Rgba(0, 0, 0), 0.3f));
        for (int32 i = 0; i < 4; ++i) Fill(i * W / 4, FOOTER_Y, W / 4, 2, Hex(kMania[i]));
    }
    const int32 cy = FOOTER_Y + (H - FOOTER_Y) / 2 + 1;
    int32 n;
    const Hint *h = MenuHints(&n, !pause); // the pause menu's: at the right, over the corner; L / R are at the top
    Hints(pause ? W - M - HintsW(h, n) / 2 : W / 2, cy, h, n, pause ? kText : kFooter);
}

void DrawMenu()
{
    sHitCount = 0;
    if (Port::tvTheme == THEME_PAUSE) { // the game stays in sight, dimmed
        Mark(0, H);
        for (int32 i = 0; i < W * H; ++i) sCanvas[i] = Rgba(0, 0, 0, 165);
        for (int32 j = 0; j < 200; ++j) Fill(W - j * 260 / 200, H - 200 + j, j * 260 / 200, 1, kPauseYellow); // its yellow corner
        DrawPauseHeader();
    }
    else if (ManiaTheme()) {
        DrawManiaBackdrop();
        if (!MenuTheme()) // MAIN MENU: after the lists, which slide under its tabs
            DrawManiaHeader();
    }
    else {
        Backdrop(HEADER_H, FOOTER_Y, 238);
        DrawTabBar();
    }
    if (ListTheme() && (sPick || sTab != TAB_GAME))
        DrawListTab();
    else if (sPick)
        DrawPicker();
    else
        switch (sTab) {
            case TAB_GAME: DrawGameTab(); break;
            case TAB_ACH: DrawAchievementsTab(); break;
            case TAB_OPTIONS: DrawGrid(TAB_OPTIONS, HEADER_H + 18, true); break;
            case TAB_EXTRAS: DrawGrid(TAB_EXTRAS, HEADER_H + 18, true); break;
        }
    if (MenuTheme())
        DrawManiaHeader();
    if (!ManiaTheme() && !(sTab == TAB_ACH && sAchDetail >= 0 && !sPick))
        DrawFooter();
}

// ---- the worker: the open menu is drawn on another core (the Wii U's CPU took ~30 ms for MAIN MENU, which held the
// whole loop back), the loop going on at 60 meanwhile. While it draws, nothing it reads changes: the menu's input waits
// (Frame keeps the presses) and the canvas reaches the textures only through sShown, under sLock.
SDL_Thread *sWorker;
SDL_sem *sWake;
SDL_mutex *sLock;
SDL_atomic_t sBusy;
bool sQuit;

void Redraw();

int Worker(void *)
{
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    while (true) {
        SDL_SemWait(sWake);
        if (sQuit)
            break;
        Redraw();
        SDL_AtomicSet(&sBusy, 0);
    }
    return 0;
}

bool Drawing() { return SDL_AtomicGet(&sBusy) != 0; }

// A redraw now: on the worker while the menu is open (when there is one), here otherwise
void StartRedraw()
{
    if (Drawing())
        return;
    sDirty = false;
    if (sOpen && !sWorker && !sQuit) {
        sLock = SDL_CreateMutex();
        sWake = SDL_CreateSemaphore(0);
        if (sLock && sWake)
            sWorker = SDL_CreateThread(Worker, "TvMenu", NULL);
        if (!sWorker)
            sQuit = true; // (no thread: drawn here)
    }
    if (sOpen && sWorker) {
        SDL_AtomicSet(&sBusy, 1);
        SDL_SemPost(sWake);
    }
    else
        Redraw();
}

// ---- the counter, the notice

int32 sRedrawUs; // the last redraw's time (on the counter while the menu is open)

void DrawFps()
{
    if (!Port::fps)
        return;
    char line[32];
    if (sOpen)
        snprintf(line, sizeof(line), "%d FPS  MENU %d.%d MS", sFps, (int)(sRedrawUs / 1000), (int)(sRedrawUs / 100 % 10));
    else
        snprintf(line, sizeof(line), "%d FPS", sFps);
    const int32 w = TextW(line, F_BOLD) + 20, h = 28;
    const int32 x = (Port::fps == 1 || Port::fps == 3) ? 8 : W - w - 8, y = Port::fps <= 2 ? 8 : H - h - 8;
    Fill(x, y, w, h, Rgba(0, 0, 0, 150));
    Text(x + 10, y + h / 2, line, sFps >= 58 ? kGreen : sFps >= 40 ? kGold : kRed, F_BOLD);
}

// An achievement unlocked while the GamePad does not show its screen: said for a few seconds at the top
void DrawToast()
{
    if (sToastAch < 0)
        return;
    const int32 w = 560, h = 80, x = (W - w) / 2, y = 12;
    WidePanel(x, y, w, h, kAccent, kPopFill);
    AchMark(sToastAch, x + 44, y + h / 2, 48, true);
    Text(x + 88, y + 26, "ACHIEVEMENT!", kAccent, F_HEAD);
    Text(x + 88, y + 56, achievementList[sToastAch].name.c_str(), kText, F_BOLD, LEFT, w - 104);
    ShearEnd();
}

void Redraw()
{
    ShearEnd();
    const int64_t redrawStart = NowUs();
    const int32 oldLo = sDrawnLo, oldHi = sDrawnHi;
    if (oldLo < oldHi && !sOpen) // (the menu's backdrop covers the whole canvas in every theme)
        memset(sCanvas + oldLo * W, 0, (size_t)(oldHi - oldLo) * W * 4);
    sDrawnLo = H, sDrawnHi = 0;
    if (sOpen) {
        DrawMenu();
        ShearEnd();
        DrawFps();
    }
    else {
        DrawFps();
        DrawToast();
    }
    if (sOpen) {
        const int64_t took = NowUs() - redrawStart;
        sRedrawUs          = (int32)took;
        if (took > 40000) // a redraw that holds the menu back
            DEV_LOG("TV menu redraw: %d ms (theme %d, tab %d)", (int)(took / 1000), Port::tvTheme, (int)sTab);
    }
    int32 lo = oldLo < sDrawnLo ? oldLo : sDrawnLo, hi = oldHi > sDrawnHi ? oldHi : sDrawnHi;
    if (sLock)
        SDL_LockMutex(sLock);
    sVisible = sDrawnLo < sDrawnHi;
    // of the rows drawn on, only those that changed (MAIN MENU's pulse and bounces change a few rows of the list)
    while (lo < hi && !memcmp(sCanvas + lo * W, sShown + lo * W, W * 4)) ++lo;
    while (hi > lo && !memcmp(sCanvas + (hi - 1) * W, sShown + (hi - 1) * W, W * 4)) --hi;
    if (lo < hi)
        memcpy(sShown + lo * W, sCanvas + lo * W, (size_t)(hi - lo) * W * 4);
    for (Copy &c : sCopy)
        for (int k = 0; k < 2; ++k) {
            if (lo < c.lo[k])
                c.lo[k] = lo;
            if (hi > c.hi[k])
                c.hi[k] = hi;
        }
    if (sLock)
        SDL_UnlockMutex(sLock);
    sLastRedraw = NowUs();
}
// ---- input on the open menu

void MenuInput()
{
    const uint32 p  = sPressed;
    const int32 tap = Tapped() ? HitAt(sTouchX, sTouchY) : -1;
    if (p || Tapped())
        sDirty = true;

    if (sTab == TAB_ACH && sAchDetail >= 0 && !sPick) {
        if ((p & (PAD_BACK | PAD_OK)) || tap == HIT_CLOSE)
            sAchDetail = -1;
        return;
    }

    if (sPick) {
        const int32 count = PickCount();
        bool go           = (p & PAD_OK) != 0;
        sPickRow          = GridMove(sPickRow, count, PickCols(), p);
        if (tap >= HIT_ROW && tap < HIT_ROW + 100) {
            go       = tap - HIT_ROW == sPickRow;
            sPickRow = tap - HIT_ROW;
        }
        if (p & PAD_BACK) {
            if (sPick == 2) {
                sPick    = 1;
                sPickRow = sPickCat;
            }
            else
                sPick = 0;
            sPickScroll = 0;
        }
        else if (go) {
            if (sPick == 1) {
                sPickCat    = sPickRow;
                sPick       = 2;
                sPickRow    = 0;
                sPickScroll = 0;
            }
            else {
                sPending      = PENDING_SCENE;
                sPendingCat   = sPickCat;
                sPendingScene = sPickRow;
                if (p & PAD_OK)
                    sClosing = PAD_OK;
                else
                    sClosingTouch = true;
            }
        }
        return;
    }

    if (p & (PAD_BACK | PAD_SELECT | PAD_START)) {
        sClosing = p & (PAD_BACK | PAD_SELECT | PAD_START);
        return;
    }
    if (p & PAD_L)
        NextTab(-1);
    if (p & PAD_R)
        NextTab(1);
    if (tap >= HIT_TAB && tap < HIT_TAB + TAB_COUNT) {
        sTab = tap - HIT_TAB;
        return;
    }
    const int32 count = RowCount(sTab);
    if (count) {
        int32 &row = sRow[sTab];
        if (row >= count)
            row = count - 1;
        row = GridMove(row, count, ColsOf(sTab), p);
        if (sTab == TAB_ACH) {
            if (p & PAD_OK)
                sAchDetail = row;
            if (tap >= HIT_ROW && tap < HIT_ROW + 100)
                row = sAchDetail = tap - HIT_ROW;
        }
        else {
            if (ListTab(sTab) && (p & (PAD_LEFT | PAD_RIGHT))) {
                CellText t;
                RowText(sTab, row, &t);
                for (int32 k = p & PAD_RIGHT ? 1 : t.count - 1; t.count >= 2 && k > 0; --k) ActivateRow(sTab, row);
            }
            if (p & PAD_OK)
                ActivateRow(sTab, row);
            else if (tap >= HIT_ROW && tap < HIT_ROW + 100) {
                if (tap - HIT_ROW == row) {
                    ActivateRow(sTab, row);
                    if (sClosing) // INTRO VIDEO by touch: once the finger is lifted
                        sClosing = 0, sClosingTouch = true;
                }
                row = tap - HIT_ROW;
            }
        }
    }
    if (!TabShown(sTab))
        sTab = TAB_OPTIONS;
}

} // namespace

// ---------------------------------------------------------------- public

bool TvMenu::Init(const void *ttf, unsigned ttfSize)
{
    InitFonts(ttf, ttfSize);
    memset(sCanvas, 0, sizeof(sCanvas));
    memset(sShown, 0, sizeof(sShown));
    for (Copy &c : sCopy) c = Copy{ NULL, { NULL, NULL }, { 0, 0 }, { H, H }, 0 };
    sReady = true;
    sDirty = true;
    DEV_LOG("TV menu: up (%s)", sTtf ? "the system font" : "the debug glyphs");
    return true;
}

bool TvMenu::Init()
{
    const void *ttf = NULL;
    unsigned size   = 0;
#if RETRO_PLATFORM == RETRO_WIIU
    void *font     = NULL;
    uint32_t bytes = 0;
    if (OSGetSharedData(OS_SHAREDDATATYPE_FONT_STANDARD, 0, &font, &bytes) && font && bytes) {
        ttf  = font;
        size = bytes;
    }
#endif
    return Init(ttf, size);
}

void TvMenu::Shutdown()
{
    if (sWorker) {
        sQuit = true;
        SDL_SemPost(sWake);
        SDL_WaitThread(sWorker, NULL);
        sWorker = NULL;
    }
    for (Copy &c : sCopy) {
        for (SDL_Texture *t : c.tex)
            if (t)
                SDL_DestroyTexture(t);
        c = Copy{ NULL, { NULL, NULL }, { 0, 0 }, { H, H }, 0 };
    }
    sReady = false;
}

void TvMenu::LoadArtAtBoot()
{
    // The HUD's, the ring's and the item boxes' sprite files for the whole game (global scope), copied through the game
    // config's global palette rows, where the HUD's colours are
    const uint16 hud  = LoadSpriteAnimation("Global/HUD.bin", SCOPE_GLOBAL);
    const uint16 ring = LoadSpriteAnimation("Global/Ring.bin", SCOPE_GLOBAL);
    const uint16 item = LoadSpriteAnimation("Global/ItemBox.bin", SCOPE_GLOBAL);
    const uint16 *pal = globalPalette[0];
    static const int kElements[ART_DIGIT] = { 0, 1, 2, 3, 4, 12, 14 }; // HUD.bin animation 0 (HUD_Draw)
    bool ok = true;
    for (int i = 0; i < ART_DIGIT; ++i) ok &= CopyFrame(i, FindFrame(hud, 0, kElements[i]), pal);
    for (int i = 0; i < 10; ++i) ok &= CopyFrame(ART_DIGIT + i, FindFrame(hud, 1, i), pal);
    for (int i = 0; i < 5; ++i) ok &= CopyFrame(ART_LIFE + i, FindFrame(hud, 2, i), pal);
    for (int i = 0; i < 5; ++i) CopyFrame(ART_STOCK + i, FindFrame(hud, 12, i), pal); // Plus data only
    ok &= CopyFrame(ART_RING, FindFrame(ring, 0, 0), pal);
    for (int i = 0; i < ITEM_TYPES; ++i) CopyFrame(ART_ITEM + i, FindFrame(item, 2, i), pal);
    sArtReady = ok;

    // The save select's emeralds through their own sheet's colours
    static uint16 emPal[256];
    const uint16 ss = LoadSpriteAnimation("UI/SaveSelect.bin", SCOPE_STAGE);
    if (SheetPalette("UI/SaveSelect.bin", emPal)) {
        bool em = true;
        for (int i = 0; i < 8; ++i) em &= CopyFrame(ART_EMERALD + i, FindFrame(ss, 4, i), emPal);
        sEmeraldReady = em;
    }

    // The menus' letters, arrows and buttons (OPTIONS > FONT and THEME), each through its sheet's colours
    static uint16 uiPal[256];
    int32 letters[GS_COUNT] = {};
    const uint16 font = LoadSpriteAnimation("UI/SmallFont.bin", SCOPE_STAGE);
    if (SheetPalette("UI/SmallFont.bin", uiPal))
        letters[GS_SMALLFONT] = CopyGlyphs(GS_SMALLFONT, font, 0, uiPal);
    const uint16 elements = LoadSpriteAnimation("UI/UIElements.bin", SCOPE_STAGE);
    if (SheetPalette("UI/UIElements.bin", uiPal)) {
        letters[GS_LETTERS] = CopyGlyphs(GS_LETTERS, elements, 4, uiPal);
        letters[GS_MEDIUM]  = CopyGlyphs(GS_MEDIUM, elements, 3, uiPal);
        letters[GS_SLIM]    = CopyGlyphs(GS_SLIM, elements, 5, uiPal);
        for (int i = 0; i < 4; ++i) CopyFrame(ART_ARROW + i, FindFrame(elements, 2, i), uiPal);
        CopyFrame(ART_HEADBAR, FindFrame(elements, 0, 0), uiPal);
    }
    const uint16 headings = LoadSpriteAnimation("UI/HeadingsEN.bin", SCOPE_STAGE);
    if (SheetPalette("UI/HeadingsEN.bin", uiPal))
        for (int i = 0; i < 2; ++i) CopyFrame(ART_HEADING + i, FindFrame(headings, 5 + i, 0), uiPal);
    // the Nintendo set (UIButtonPrompt's SWITCH): the face buttons by place, as the game's own prompts here
    const uint16 buttons = LoadSpriteAnimation("UI/Buttons.bin", SCOPE_STAGE);
    if (SheetPalette("UI/Buttons.bin", uiPal))
        for (int i = 0; i < 4; ++i) CopyFrame(ART_PADBTN + i, FindFrame(buttons, 4, i), uiPal);
    sGameFont = letters[GS_SMALLFONT] > 60;
    if (ManiaTheme())
        WarmManiaBackdrop();
    DEV_LOG("TV menu art: hud %s, emeralds %s, game letters %d/%d/%d/%d, buttons %s, heading %s", sArtReady ? "ready" : "NOT READY",
            sEmeraldReady ? "ready" : "NOT READY", (int)letters[0], (int)letters[1], (int)letters[2], (int)letters[3],
            sArt[ART_PADBTN].pix ? "ready" : "NOT READY", sArt[ART_HEADBAR].pix ? "ready" : "NOT READY");
}

bool TvMenu::IsOpen() { return sOpen; }

bool TvMenu::Frame()
{
    ReadPad();
    if (!sReady)
        return false;
    if (!sOpen) {
        if (sceneInfo.state != ENGINESTATE_LOAD)
            PollAchievements();
        if (sToastAch >= 0 && NowUs() >= sToastUntil) {
            sToastAch = -1;
            sDirty    = true;
        }
        const bool open = (sPressed & PAD_SELECT) != 0;
        if (open && sceneInfo.state != ENGINESTATE_LOAD && videoSettings.screenCount != 0) {
            OpenMenu();
            MenuSound(SFX_ACCEPT);
        }
        return sOpen;
    }

    if (Drawing()) { // the menu being drawn: its input waits, the presses kept
        sHeldPresses |= sPressed;
        return true;
    }
    sPressed |= sHeldPresses;
    sHeldPresses = 0;
    if (sClosing || sClosingTouch) { // waiting for the button to be let go
        if (!(sHeld & sClosing))
            CloseMenu();
        return true;
    }
    const int32 tab = sTab, row = sRow[sTab], pick = sPick, pickRow = sPickRow, detail = sAchDetail;
    sSound = SFX_NONE;
    MenuInput();
    if (sOpen) {
        int32 sound = sSound;
        if (sound == SFX_ACCEPT && (sPressed & (PAD_LEFT | PAD_RIGHT)))
            sound = SFX_BLEEP; // a value changed by left / right
        if ((sClosing || sClosingTouch) && sPending == PENDING_NONE && sound != SFX_ACCEPT)
            sound = SFX_BACK;
        else if (sClosing || sClosingTouch || sPick > pick || (detail < 0 && sAchDetail >= 0))
            sound = SFX_ACCEPT;
        else if (sPick < pick || (detail >= 0 && sAchDetail < 0))
            sound = SFX_BACK;
        else if (!sound && (sTab != tab || sRow[sTab] != row || (sPick && sPickRow != pickRow)))
            sound = SFX_BLEEP;
        MenuSound(sound);
    }
    // the HUD's blinking labels on the GAME tab; the clock elsewhere
    // THEME MAIN MENU: the pulsing colour (a step every two frames) and the bounces
    // (the list gliding and the buttons bouncing: every frame, at 60 as the game's menus; still, the pulse every two)
    const bool pulse  = MenuTheme() && (sPick || sTab != TAB_GAME);
    const bool moving = sMenuAnim.moving || sMenuAnim.tmoving || sMenuAnim.prevOff != 0 || sMenuAnim.prevText != 0 || sMenuAnim.pos != (float)sMenuAnim.cur;
    if (pulse && moving)
        sDirty = true;
    else if (NowUs() - sLastRedraw > (pulse ? 30000 : sTab == TAB_GAME && !sPick ? 125000 : 1000000))
        sDirty = true;
    if (sDirty && sOpen)
        StartRedraw();
    return true;
}

void TvMenu::FrameShown()
{
    const int64_t now = NowUs();
    if (!sFpsSince)
        sFpsSince = now;
    ++sFpsFrames;
    if (now - sFpsSince >= 1000000) {
        const int32 fps = (int32)(sFpsFrames * 1000000.0 / (double)(now - sFpsSince) + 0.5);
        if (fps != sFps && Port::fps)
            sDirty = true;
        sFps       = fps;
        sFpsFrames = 0;
        sFpsSince  = now;
    }
}

void TvMenu::DrawOverlay(SDL_Renderer *renderer)
{
    if (!sReady || !renderer)
        return;
    static int32 lastFps = -1, lastTheme = -1;
    if (lastFps != Port::fps || lastTheme != Port::tvTheme) {
        lastFps = Port::fps, lastTheme = Port::tvTheme;
        sDirty = true;
    }
    if (sDirty)
        StartRedraw();
    Copy *c = NULL;
    for (Copy &k : sCopy)
        if (k.renderer == renderer)
            c = &k;
    if (!c) {
        if (!sVisible) // nothing to show there yet: no texture needed
            return;
        for (Copy &k : sCopy)
            if (!k.renderer && !c)
                c = &k;
        if (!c)
            return;
        c->renderer = renderer;
        for (int k = 0; k < 2; ++k) {
            c->tex[k] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, W, H);
            if (!c->tex[k]) {
                DEV_LOG("TV menu: no texture (%s)", SDL_GetError());
                return;
            }
            SDL_SetTextureBlendMode(c->tex[k], SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(c->tex[k], SDL_ScaleModeLinear);
            c->lo[k] = 0, c->hi[k] = H;
        }
        c->cur = 1; // the first update goes to texture 0
    }
    if (!c->tex[0] || !c->tex[1])
        return;
    if (sLock)
        SDL_LockMutex(sLock);
    if (c->lo[c->cur] < c->hi[c->cur]) { // a change: to the other texture, with the rows it lacks
        c->cur = 1 - c->cur;
        const int k = c->cur;
        const SDL_Rect rows = { 0, c->lo[k], W, c->hi[k] - c->lo[k] };
        SDL_UpdateTexture(c->tex[k], &rows, sShown + c->lo[k] * W, W * 4);
        c->lo[k] = H, c->hi[k] = 0;
    }
    if (sLock)
        SDL_UnlockMutex(sLock);
    if (sVisible)
        SDL_RenderCopy(renderer, c->tex[c->cur], NULL, NULL); // over the game's picture (the logical size: the same shape)
}

void TvMenu::TestHold(unsigned buttons) { sTestHeld = buttons; }

bool TvMenu::GameLetter(int c, const uint32_t **pix, int *w, int *h, int *py)
{
    if (!sGameFont || c < GLYPH_FIRST || c >= GLYPH_FIRST + GLYPH_COUNT)
        return false;
    const GameGlyph &g = sGame[GS_SMALLFONT][c - GLYPH_FIRST];
    if (!g.has)
        return false;
    *pix = g.pix, *w = g.w, *h = g.h, *py = g.py;
    return true;
}

int TvMenu::TestRedrawUs()
{
    const int64_t t = NowUs();
    Redraw();
    return (int)(NowUs() - t);
}

const uint32_t *TvMenu::TestCanvas(int *w, int *h)
{
    if (sDirty) {
        sDirty = false;
        Redraw();
    }
    *w = W, *h = H;
    return sCanvas;
}

#endif

#include "RSDK/Core/RetroEngine.hpp"
#include "RSDK/Dev/WiiU/GamepadUi.hpp"

#if RETRO_USE_GAMEPAD_UI

// The GamePad screen. The layout, the themes, the tabs and their behaviour are the bottom screen of tinaut1986's
// Sonic Mania 3DS port (RSDKv5/RSDK/Dev/CTR/BottomUi.cpp in tinaut1986/RSDKv5-Decompilation), kept as close to it as
// the Wii U allows: the drawing goes through UiDraw (SDL_Renderer) in place of citro2d, the touches come from SDL, and
// what only the 3DS has (the updater, the dev tools, the top-screen overlays, the 3D and frame options) is left out.

#include "RSDK/Dev/WiiU/GameInfo.h"
#include "RSDK/Dev/WiiU/Port.hpp"
#include "RSDK/Dev/WiiU/PortText.hpp"
#include "RSDK/Dev/WiiU/UiDraw.hpp"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#if RETRO_PLATFORM == RETRO_WIIU
#include <coreinit/memory.h>
#include <proc_ui/procui.h>
#include <vpad/input.h>
#endif

// Read by the Wii U renderer of the SDL fork (dependencies/wiiu/SDL, SDL_rpresent_wiiu.c)
#ifndef SDL_HINT_WIIU_DRC_WINDOW
#define SDL_HINT_WIIU_DRC_WINDOW "SDL_WIIU_DRC_WINDOW"
#endif

using namespace RSDK;
using Port::Tr;

namespace GamepadUi
{

typedef uint32_t u32;
typedef uint64_t u64;

enum { W = UiDraw::W, H = UiDraw::H };
enum { KEY_TOUCH = 1 };
struct touchPosition {
    int px, py;
};

static SDL_Window *sWindow;
static SDL_Renderer *sRenderer;
static bool sReady;
static bool sDirty = true;

static u64 Now() { return SDL_GetTicks64(); } // ms

// ---------------------------------------------------------------- citro2d, as UiDraw draws it

static inline u32 C2D_Color32(int r, int g, int b, int a) { return UiDraw::UiColor32(r, g, b, a); }
static inline void C2D_DrawRectSolid(float x, float y, float, float w, float h, u32 c) { UiDraw::Rect(x, y, w, h, c); }
static inline void C2D_DrawTriangle(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2, float)
{
    UiDraw::Triangle(x0, y0, c0, x1, y1, c1, x2, y2, c2);
}
enum { C2D_AlignCenter = UiDraw::ALIGN_CENTER, C2D_AlignRight = UiDraw::ALIGN_RIGHT, C2D_WordWrap = UiDraw::WORD_WRAP };

static inline u32 Rgb(int r, int g, int b) { return C2D_Color32(r, g, b, 255); }

// Draws `s` at x and returns the x after it (for a line in several colours).
static float TextRun(const char *s, float x, float y, float scale, u32 color)
{
    UiDraw::Text(s, x, y, scale, color);
    float w = 0;
    UiDraw::TextSize(s, scale, &w, NULL);
    return x + w;
}

// `wrapW`: the line width for C2D_WordWrap.
static void Text(const char *s, float x, float y, float scale, u32 color, u32 flags = 0, float z = 0.5f, float wrapW = 0)
{
    (void)z;
    UiDraw::Text(s, x, y, scale, color, flags, wrapW);
}

// ---------------------------------------------------------------- themes (as on the 3DS)

struct Theme {
    const char *name;
    bool multi, cut; // cut: filled panels with the top-right corner cut (Panel)
    u32 bg, barLine, tabOnEdge, tabOnFill, tabOffEdge, tabOffFill, tabIcon;
    u32 cellEdge, cellFill, cellLine, pressEdge, pressFill, boxEdge, boxFill, noteEdge, noteFill, popEdge, popFill;
    u32 text, label, dim, footer, accent, clock, battery, loadBg;
};
static inline u32 Hex(u32 rgb) { return C2D_Color32(rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF, 255); }
#define THEME(n, mu, cu, a, b, c, d, e, f, g, h, i, j, k, l, m, o, p, q, r, s, t, u, v, w, x, y, z, aa)                                          \
    { n, mu, cu, Hex(a), Hex(b), Hex(c), Hex(d), Hex(e), Hex(f), Hex(g), Hex(h), Hex(i), Hex(j), Hex(k), Hex(l), Hex(m),                              \
      Hex(o), Hex(p), Hex(q), Hex(r), Hex(s), Hex(t), Hex(u), Hex(v), Hex(w), Hex(x), Hex(y), Hex(z), Hex(aa) }
static const Theme kThemes[] = {
    //     name          multi  cut    bg        barLine   tabOnE    tabOnF    tabOffE   tabOffF   tabIcon   cellE     cellF     cellLine  pressE
    //                    pressF    boxE      boxF      noteE     noteF     popE      popF      text      label     dim       footer
    //                    accent    clock     battery   loadBg
    THEME("MANIA",       true, true, 0x0A1438, 0x2A6CF0, 0x2A6CF0, 0x1A3C8C, 0x2A3C78, 0x101C48, 0xB4C0E6, 0x2A6CF0, 0x12245C, 0x7AA8FF, 0xFFFFFF,
                                0x3C78F0, 0xF8C820, 0x0E1A48, 0x2A6CF0, 0x070E28, 0xF8C820, 0x12245C, 0xFFFFFF, 0xE6ECFF, 0xC8D2F0, 0x8CA0D8,
                                0xFFE45C, 0xE0E8FF, 0x9AAAD8, 0x0A1438),
    THEME("MANIA OUTLINE", true, false, 0x0A1438, 0x2A6CF0, 0x2A6CF0, 0x1A3C8C, 0x2A3C78, 0x101C48, 0x9AAAD8, 0x2A6CF0, 0x12245C, 0x7AA8FF, 0xFFFFFF,
                                0x3C78F0, 0xF8C820, 0x0E1A48, 0x2A6CF0, 0x070E28, 0xF8C820, 0x12245C, 0xF0F4FF, 0xC0CCF0, 0x9AAAD8, 0x7088C8,
                                0xF8C820, 0xE0E8FF, 0x9AAAD8, 0x0A1438),
    THEME("CLASSIC",     false, false,0x0E1218, 0x2C3440, 0x2D96F0, 0x124682, 0x32384B, 0x1A1E2A, 0x8C96AF, 0x325082, 0x182032, 0x5A82B4, 0xD2EBFF,
                         0x5A96DC, 0x3A4268, 0x181C30, 0x284678, 0x0A0E18, 0x5A78AA, 0x18202E, 0xE6E8F0, 0xAAB2C8, 0x8C94AA, 0x5A7391,
                         0xFFD700, 0xD2DCEB, 0x96A0B4, 0x0E101C),
    THEME("SONIC",       false, false,0x0A1440, 0x2850B4, 0x3CA0FF, 0x1450B4, 0x28407C, 0x101E4C, 0x8CA0D2, 0x2E64D2, 0x10225C, 0x6EAAFF, 0xD2EBFF,
                         0x468CF0, 0x2C50A8, 0x0E1C50, 0x2C50A8, 0x08102E, 0x6EAAFF, 0x10225C, 0xEBF0FF, 0xB4C3EB, 0x96AAD7, 0x6482C8,
                         0xFFD700, 0xD2DCF5, 0x96AAD7, 0x0A1440),
    THEME("KNUCKLES",    false, false,0x2C080C, 0x8C1E28, 0xF04646, 0xA0141E, 0x6E282D, 0x3C0E14, 0xD29696, 0xBE2D37, 0x4A0E16, 0xF06E6E, 0xFFDCDC,
                         0xDC3C46, 0x962832, 0x3C0C12, 0x962832, 0x1E0608, 0xF06E6E, 0x4A0E16, 0xFAEBEB, 0xE6BEBE, 0xCD9696, 0xBE6E6E,
                         0xFFD700, 0xF5DCDC, 0xCD9696, 0x2C080C),
    THEME("SUPER SONIC", false, false,0x2A2004, 0xA08014, 0xFFDC3C, 0xB4880A, 0x786020, 0x3E2E08, 0xDCC88C, 0xDCAF1E, 0x4A3808, 0xFFE16E, 0xFFFAD2,
                         0xEBBE28, 0xAA8214, 0x3C2C06, 0xAA8214, 0x1C1402, 0xFFE16E, 0x4A3808, 0xFFFAE6, 0xF0E1B4, 0xD7C38C, 0xC8AA5A,
                         0xFFFFFF, 0xFFF5D2, 0xD7C38C, 0x2A2004),
    THEME("GREEN HILL",  false, false,0x082A10, 0x1E8C32, 0x5ADC64, 0x1E8C32, 0x2D6437, 0x0E3216, 0x96C8A0, 0x3CAA46, 0x103C1A, 0x82E68C, 0xDCFFDC,
                         0x46BE50, 0x328C3C, 0x0C3214, 0x328C3C, 0x06180A, 0x82E68C, 0x103C1A, 0xEBFAEB, 0xBEE6C3, 0x96C89B, 0x6EAA78,
                         0xFFD700, 0xDCF5DC, 0x96C89B, 0x082A10),
};
#undef THEME
enum { THEME_COUNT = sizeof(kThemes) / sizeof(kThemes[0]) };
static const Theme &T() { return kThemes[Port::theme >= 0 && Port::theme < THEME_COUNT ? Port::theme : 0]; }

// MANIA's four colours, in the order tabs and cells take them: blue, red, yellow, green.
static const u32 kMania[4] = { 0x2A6CF0, 0xE8333C, 0xF8C820, 0x34B24A };
static u32 Mix(u32 a, u32 b, float t) // 0xRRGGBB, t of the way from a to b
{
    u32 out = 0;
    for (int sh = 0; sh <= 16; sh += 8)
        out |= (u32)(((a >> sh) & 0xFF) * (1 - t) + ((b >> sh) & 0xFF) * t) << sh;
    return out;
}
static u32 CellEdge(int i) { return T().multi ? Hex(kMania[i & 3]) : T().cellEdge; }
static u32 CellFill(int i) { return T().multi ? Hex(Mix(kMania[i & 3], 0x0A1438, 0.8f)) : T().cellFill; }
static u32 CellLine(int i) { return T().multi ? Hex(Mix(kMania[i & 3], 0xFFFFFF, 0.4f)) : T().cellLine; }

// A colour t of the way to another
static u32 MixC(u32 a, u32 b, float t)
{
    u32 out = 0xFF000000;
    for (int sh = 0; sh <= 16; sh += 8)
        out |= (u32)(((a >> sh) & 0xFF) * (1 - t) + ((b >> sh) & 0xFF) * t) << sh;
    return out;
}

// The shape of a cut panel: a rectangle without its top-right corner (c pixels along each side).
static void CutShape(float x, float y, float w, float h, float c, u32 col, float z)
{
    C2D_DrawRectSolid(x, y, z, w - c, h, col);
    C2D_DrawRectSolid(x + w - c, y + c, z, c, h - c, col);
    C2D_DrawTriangle(x + w - c, y, col, x + w - c, y + c, col, x + w, y + c, col, z);
}

// Every box of the screen: framed (an edge, the fill `inset` pixels in), or under a cut theme filled with a colour
// between its edge and fill colours, its top-right corner cut and a shadow under it, after the game's notices.
static void Panel(float x, float y, float z, float w, float h, u32 edge, u32 fill, int inset)
{
    if (!T().cut) {
        C2D_DrawRectSolid(x, y, z, w, h, edge);
        C2D_DrawRectSolid(x + inset, y + inset, z + 0.01f, w - 2 * inset, h - 2 * inset, fill);
        return;
    }
    const float c   = h * 0.4f < 10 ? h * 0.4f : 10;
    const u32 solid = MixC(edge, fill, inset > 1 ? 0.75f : 0.45f); // the big boxes (inset 2: prompts, details) darker, for text
    CutShape(x + 2, y + 2, w, h, c, C2D_Color32(0, 0, 0, 110), z - 0.005f);
    CutShape(x, y, w, h, c, solid, z);
    C2D_DrawRectSolid(x, y, z + 0.005f, w - c, 1, MixC(solid, 0xFFFFFFFF, 0.45f)); // a light top edge
}

// The background: the theme's colour across the whole GamePad and, under MANIA, the diagonal stripes of the game's
// menus, a shade lighter than the navy, from edge to edge.
static void DrawBackdrop(float top)
{
    UiDraw::SetOrigin(0);
    const float width = UiDraw::OUT_W / (float)UiDraw::K;
    C2D_DrawRectSolid(0, 0, 0, width, H, T().bg);
    if (T().multi) {
        const u32 c   = Hex(Mix(0x0A1438, 0x2A6CF0, 0.14f));
        const float h = H - top;
        for (float k = -h; k < width; k += 44) { // one band at 45 degrees, two triangles
            C2D_DrawTriangle(k, H, c, k + 20, H, c, k + h, top, c, 0.05f);
            C2D_DrawTriangle(k + 20, H, c, k + h + 20, top, c, k + h, top, c, 0.05f);
        }
    }
    UiDraw::ResetOrigin();
}

// Text that ends with "..." where it would run past `maxW` pixels: measured once, cut to the share of it that fits (on a
// UTF-8 character boundary), measured again until it fits.
static void TextFit(const char *s, float x, float y, float scale, u32 color, float maxW, float z)
{
    float w = 0;
    UiDraw::TextSize(s, scale, &w, NULL);
    if (w <= maxW) {
        Text(s, x, y, scale, color, 0, z);
        return;
    }
    char cut[192];
    size_t len = strlen(s) < sizeof(cut) - 4 ? strlen(s) : sizeof(cut) - 4;
    for (int tries = 0; tries < 4 && len > 0; ++tries) {
        len = (size_t)(len * (maxW / w)) - 1; // its share, a little less for the dots
        if ((int)len < 1)
            len = 1;
        while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80) // not inside a multi-byte character
            --len;
        memcpy(cut, s, len);
        strcpy(cut + len, "...");
        UiDraw::TextSize(cut, scale, &w, NULL);
        if (w <= maxW)
            break;
    }
    Text(cut, x, y, scale, color, 0, z);
}

static u64 sLastDraw;
static int sPressed = -1;

// The press ripple: a white disc that grows from where the touch landed until it covers the element (~220 ms), kept
// to the element's shape (a cut theme's corner too), fading out once released (~180 ms).
static struct {
    bool on;
    int hit;
    float x, y, w, h; // the element
    float tx, ty;     // the touch
    u64 start, released;
} sRipple;

static bool PressedLook(int hit) { return sPressed == hit && !(sRipple.on && sRipple.hit == hit); }

static void SaveAll() { Port::Save(); }

static int sPick; // EXTRAS > STAGES: 0 closed, 1 the scene list's categories, 2 the scenes of one (sPickCat)

// Tabs, in the bar at the top. Values are saved, and are the 3DS port's (DEBUG 2 and UPDATES 3 are not here). kTabs is
// the order they show in: EXTRAS only with OPTIONS > EXTRAS on.
enum Tab { TAB_GAME, TAB_OPTIONS, TAB_DEBUG, TAB_UPDATES, TAB_ACH, TAB_EXTRAS };
static const int kTabs[] = { TAB_GAME, TAB_ACH, TAB_OPTIONS, TAB_EXTRAS };
enum { TAB_MAX = sizeof(kTabs) / sizeof(kTabs[0]) };

static bool TabShown(int tab)
{
    if (tab == TAB_EXTRAS)
        return Port::extras;
    return tab == TAB_GAME || tab == TAB_ACH || tab == TAB_OPTIONS;
}

static int ShownTabs(int out[TAB_MAX])
{
    int n = 0;
    for (int i = 0; i < TAB_MAX; ++i)
        if (TabShown(kTabs[i]))
            out[n++] = kTabs[i];
    return n;
}

enum {
    HEADER_H  = 26,
    TAB_W     = 30,
    TAB_H     = 21,
    TAB_PITCH = 34,
};

static bool Inside(int px, int py, float x, float y, float w, float h) { return px >= x && px < x + w && py >= y && py < y + h; }

// ---------------------------------------------------------------- tab bar

static void TabRect(int i, float *x, float *y)
{
    *x = 4 + i * TAB_PITCH;
    *y = 2;
}

// Runs of a pixel picture ('X' set), one rectangle a run
static void DrawRuns(const char *const *rows, int n, float x, float y, u32 col)
{
    for (int r = 0; r < n; ++r)
        for (int c = 0; rows[r][c];) {
            if (rows[r][c] != 'X') {
                ++c;
                continue;
            }
            int e = c;
            while (rows[r][e] == 'X')
                ++e;
            C2D_DrawRectSolid(x + c, y + r, 0, e - c, 1, col);
            c = e;
        }
}

// 14x14 icons made of rectangles: a ring (GAME), sliders (OPTIONS), a cup (ACHIEVEMENTS), a star (EXTRAS).
static void DrawTabIcon(int tab, float cx, float cy, u32 col, float z)
{
    switch (tab) {
        case TAB_GAME: {
            static const char *const kRing[12] = { "....XXXX....", "..XXXXXXXX..", ".XXX....XXX.", ".XX......XX.", "XX........XX", "XX........XX",
                                                   "XX........XX", "XX........XX", ".XX......XX.", ".XXX....XXX.", "..XXXXXXXX..", "....XXXX...." };
            DrawRuns(kRing, 12, cx - 6, cy - 6, col);
            break;
        }
        case TAB_OPTIONS:
            for (int i = 0; i < 3; ++i) {
                C2D_DrawRectSolid(cx - 7, cy - 5 + i * 5, z, 14, 1, col);
                C2D_DrawRectSolid(cx - 5 + ((i * 5) % 9), cy - 6 + i * 5, z, 3, 3, col);
            }
            break;
        case TAB_ACH: // a cup: bowl, handles, stem, base
            C2D_DrawRectSolid(cx - 4, cy - 7, z, 9, 7, col);
            C2D_DrawRectSolid(cx - 3, cy, z, 7, 1, col);
            C2D_DrawRectSolid(cx - 7, cy - 6, z, 2, 4, col);
            C2D_DrawRectSolid(cx + 6, cy - 6, z, 2, 4, col);
            C2D_DrawRectSolid(cx - 1, cy + 1, z, 3, 3, col);
            C2D_DrawRectSolid(cx - 4, cy + 4, z, 9, 2, col);
            break;
        default: { // TAB_EXTRAS: a star
            static const char *const kStar[13] = { "......X......", "......X......", ".....XXX.....", ".....XXX.....", "XXXXXXXXXXXXX",
                                                   ".XXXXXXXXXXX.", "..XXXXXXXXX..", "...XXXXXXX...", "...XXXXXXX...", "..XXXX.XXXX..",
                                                   "..XXX...XXX..", ".XXX.....XXX.", ".X.........X." };
            DrawRuns(kStar, 13, cx - 6, cy - 7, col);
            break;
        }
    }
}

static void DrawTabBar()
{
    C2D_DrawRectSolid(0, 0, 0.7f, W, HEADER_H, T().bg);
    if (T().multi) // the four colours in a band under the tabs
        for (int i = 0; i < 4; ++i)
            C2D_DrawRectSolid(i * W / 4.0f, HEADER_H - 2, 0.71f, W / 4.0f, 2, Hex(kMania[i]));
    else
        C2D_DrawRectSolid(0, HEADER_H - 1, 0.71f, W, 1, T().barLine);
    int tabs[TAB_MAX];
    const int tabCount = ShownTabs(tabs);
    for (int i = 0; i < tabCount; ++i) {
        float x, y;
        TabRect(i, &x, &y);
        const bool on = tabs[i] == Port::tab;
        u32 edge = on ? T().tabOnEdge : T().tabOffEdge, fill = on ? T().tabOnFill : T().tabOffFill;
        if (T().multi) { // each tab its colour; the closed ones dimmed
            edge = Hex(on ? kMania[i & 3] : Mix(kMania[i & 3], 0x0A1438, 0.55f));
            fill = Hex(Mix(kMania[i & 3], 0x0A1438, on ? 0.45f : 0.85f));
        }
        Panel(x, y, 0.72f, TAB_W, TAB_H, edge, fill, 1);
        DrawTabIcon(tabs[i], x + TAB_W / 2.0f, y + TAB_H / 2.0f, on ? Rgb(255, 255, 255) : T().tabIcon, 0.74f);
    }

    // The clock at the right end. The console's clock is local time already (OSGetTime), which wut gives as UTC.
    char clock[8];
    const time_t now = time(NULL);
#if RETRO_PLATFORM == RETRO_WIIU
    const struct tm *tm = gmtime(&now);
#else
    const struct tm *tm = localtime(&now);
#endif
    snprintf(clock, sizeof(clock), "%02d:%02d", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0);
    Text(clock, W - 6, 2.2f, 0.63f, T().clock, C2D_AlignRight, 0.75f);
}

// ---------------------------------------------------------------- GAME tab

static const char *CharName(int id)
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

// ---------------------------------------------------------------- the game's HUD art
// The GAME tab draws TIME, SCORE, RINGS and LIVES with the game's own HUD sprites, as the TV shows them:
// Global/HUD.bin (the labels SCORE / TIME / RINGS and their red flashing frames, the time's marks, the digits, the "x"
// and the characters' heads) and a ring from Global/Ring.bin. Those sheets are 8-bit and drawn through the palette:
// the frames are copied through the palette into a texture of ours, which then outlives the stage. The item boxes'
// icons (Global/ItemBox.bin) come with them, for the row of picked items. Until then the boxes use plain text.

enum { ITEM_TYPES = 18 }; // ITEMBOX_RING .. ITEMBOX_STOCK (Plus)
enum ArtId {
    ART_SCORE, ART_TIME, ART_TIME_RED, ART_RINGS, ART_RINGS_RED, ART_MARKS, ART_X, ART_DIGIT,
    ART_LIFE  = ART_DIGIT + 10, // Sonic, Tails, Knuckles, Mighty, Ray (HUD_CharacterIndexFromID)
    ART_STOCK = ART_LIFE + 5,   // Encore's stock letters (HUD.bin animation 12), the same order; absent from data without Plus
    ART_RING  = ART_STOCK + 5,
    ART_ITEM, // the item boxes' contents icons, by ITEMBOX_* (ItemBox.bin animation 2)
    ART_COUNT = ART_ITEM + ITEM_TYPES,
};
enum { ART_W = 256, ART_H = 128 };
struct ArtFrame {
    UiDraw::Image img;
    int16 w, h, px, py;
};
static ArtFrame sArt[ART_COUNT];
static ArtFrame sRingGrey; // the ring in grey: a locked achievement
static bool sArtReady, sArtFailed;

// RGB565 to a UiColor32, opaque
static u32 From565(uint16 c)
{
    const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return C2D_Color32((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255);
}

static const SpriteFrame *FindFrame(const char *file, int anim, int frame)
{
    RETRO_HASH_MD5(hash);
    GEN_HASH_MD5(file, hash);
    for (int32 i = 0; i < SPRFILE_COUNT; ++i) {
        const SpriteAnimation &sa = spriteAnimationList[i];
        if (sa.scope == SCOPE_NONE || !HASH_MATCH_MD5(sa.hash, hash))
            continue;
        if (!sa.animations || !sa.frames || anim >= sa.animCount || frame >= sa.animations[anim].frameCount)
            return NULL;
        const SpriteFrame *f   = &sa.frames[sa.animations[anim].frameListOffset + frame];
        const GFXSurface &surf = gfxSurface[f->sheetID];
        if (!surf.pixels || f->sprX + f->width > surf.width || f->sprY + f->height > surf.height || f->width <= 0 || f->height <= 0)
            return NULL;
        return f;
    }
    return NULL;
}

// Copies a frame of a sheet through `pal` into `dst` (dstW wide) at (dx, dy).
static void CopyFrame(const SpriteFrame &f, const uint16 *pal, u32 *dst, int dstW, int dx, int dy)
{
    const GFXSurface &surf = gfxSurface[f.sheetID];
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x) {
            const uint8 index = surf.pixels[(f.sprY + y) * surf.width + f.sprX + x];
            if (index)
                dst[(dy + y) * dstW + dx + x] = From565(pal[index]);
        }
}

// Once, when the sheets are loaded: false until then (and for good if they do not fit). `pal`: the colours to copy
// through (default: the top lines' bank of the scene on screen).
static bool LoadArt(const uint16 *pal = NULL)
{
    if (sArtReady || sArtFailed)
        return sArtReady;
    struct Src {
        const char *file;
        int anim, frame;
    };
    Src src[ART_COUNT];
    static const int kElements[ART_DIGIT] = { 0, 1, 2, 3, 4, 12, 14 }; // HUD.bin animation 0 (HUD_Draw)
    for (int i = 0; i < ART_DIGIT; ++i)
        src[i] = { "Global/HUD.bin", 0, kElements[i] };
    for (int i = 0; i < 10; ++i)
        src[ART_DIGIT + i] = { "Global/HUD.bin", 1, i };
    for (int i = 0; i < 5; ++i)
        src[ART_LIFE + i] = { "Global/HUD.bin", 2, i };
    for (int i = 0; i < 5; ++i)
        src[ART_STOCK + i] = { "Global/HUD.bin", 12, i };
    src[ART_RING] = { "Global/Ring.bin", 0, 0 };
    for (int i = 0; i < ITEM_TYPES; ++i)
        src[ART_ITEM + i] = { "Global/ItemBox.bin", 2, i };
    const SpriteFrame *frames[ART_COUNT];
    for (int i = 0; i < ART_COUNT; ++i)
        if (!(frames[i] = FindFrame(src[i].file, src[i].anim, src[i].frame)) && i < ART_ITEM && (i < ART_STOCK || i >= ART_RING))
            return false; // not in this scene (menus, the title): next time
    if (!frames[ART_ITEM])
        return false; // a stage without item boxes loaded: wait for one that has them

    // Shelves, left to right, a pixel apart; the grey ring after the rest
    int sx = 0, sy = 0, shelfH = 0, at[ART_COUNT + 1][2];
    for (int i = 0; i <= ART_COUNT; ++i) {
        const SpriteFrame *f = frames[i < ART_COUNT ? i : ART_RING];
        if (!f) // an item icon this version lacks
            continue;
        const int w = f->width, h = f->height;
        if (sx + w > ART_W)
            sx = 0, sy += shelfH + 1, shelfH = 0;
        if (w > ART_W || sy + h > ART_H) {
            sArtFailed = true;
            PrintLog(PRINT_NORMAL, "GamePad UI: the HUD art does not fit %dx%d", ART_W, ART_H);
            return false;
        }
        at[i][0] = sx, at[i][1] = sy;
        sx += w + 1;
        shelfH = h > shelfH ? h : shelfH;
    }
    static u32 pixels[ART_W * ART_H];
    memset(pixels, 0, sizeof(pixels));
    if (!pal)
        pal = fullPalette[gfxLineBuffer[0]]; // the top lines' bank: the HUD's colours
    for (int i = 0; i < ART_COUNT; ++i)
        if (frames[i])
            CopyFrame(*frames[i], pal, pixels, ART_W, at[i][0], at[i][1]);
    // The grey ring: the ring's luminance times a light grey (citro2d's luma tint on the 3DS)
    {
        const SpriteFrame &f = *frames[ART_RING];
        for (int y = 0; y < f.height; ++y)
            for (int x = 0; x < f.width; ++x) {
                const u32 c = pixels[(at[ART_RING][1] + y) * ART_W + at[ART_RING][0] + x];
                if (!c)
                    continue;
                const float l = ((c & 0xFF) * 0.299f + ((c >> 8) & 0xFF) * 0.587f + ((c >> 16) & 0xFF) * 0.114f) / 255.0f;
                pixels[(at[ART_COUNT][1] + y) * ART_W + at[ART_COUNT][0] + x] = C2D_Color32((int)(210 * l), (int)(215 * l), (int)(225 * l), 255);
            }
    }
    const int tex = UiDraw::MakeTexture(pixels, ART_W, ART_H);
    if (tex < 0) {
        sArtFailed = true;
        return false;
    }
    for (int i = 0; i <= ART_COUNT; ++i) {
        const SpriteFrame *f = frames[i < ART_COUNT ? i : ART_RING];
        if (!f)
            continue;
        ArtFrame &a = i < ART_COUNT ? sArt[i] : sRingGrey;
        a.w = f->width, a.h = f->height, a.px = f->pivotX, a.py = f->pivotY;
        a.img = { tex, at[i][0], at[i][1], f->width, f->height };
    }
    sArtReady = true;
    return true;
}

// The colours a sprite file's first sheet was drawn with: the global colour table of its GIF (RGB565 out). Its frames
// index that table as they index the game's palette, and unlike the palette it does not depend on the scene.
static bool SheetPalette(const char *bin, uint16 *pal)
{
    char path[0x100], sheet[0x100];
    snprintf(path, sizeof(path), "Data/Sprites/%s", bin);
    FileInfo info;
    InitFileInfo(&info);
    if (!LoadFile(&info, path, FMODE_RB))
        return false;
    bool ok = ReadInt32(&info, false) == RSDK_SIGNATURE_SPR;
    if (ok) {
        ReadInt32(&info, false); // frame count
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

// The chaos emeralds as the save select draws them (UI/SaveSelect.bin animation 4: the seven, then the empty slot),
// copied at boot through their sheet's colours into a texture of ours.
enum { EMERALD_FRAMES = 8, EM_TEX_W = 128, EM_TEX_H = 32 };
static ArtFrame sEmerald[EMERALD_FRAMES];
static bool sEmeraldReady;

static void LoadEmeraldArt()
{
    const uint16 id = LoadSpriteAnimation("UI/SaveSelect.bin", SCOPE_STAGE);
    static uint16 pal[256];
    if (id >= SPRFILE_COUNT || !SheetPalette("UI/SaveSelect.bin", pal))
        return;
    const SpriteAnimation &sa = spriteAnimationList[id];
    if (!sa.animations || !sa.frames || sa.animCount <= 4 || sa.animations[4].frameCount < EMERALD_FRAMES)
        return;
    static u32 pixels[EM_TEX_W * EM_TEX_H];
    memset(pixels, 0, sizeof(pixels));
    int sx = 0, at[EMERALD_FRAMES];
    for (int i = 0; i < EMERALD_FRAMES; ++i) {
        const SpriteFrame &f   = sa.frames[sa.animations[4].frameListOffset + i];
        const GFXSurface &surf = gfxSurface[f.sheetID];
        if (!surf.pixels || f.width <= 0 || f.height <= 0 || f.height > EM_TEX_H || sx + f.width > EM_TEX_W || f.sprX + f.width > surf.width
            || f.sprY + f.height > surf.height)
            return;
        CopyFrame(f, pal, pixels, EM_TEX_W, sx, 0);
        at[i] = sx;
        sx += f.width + 1;
    }
    const int tex = UiDraw::MakeTexture(pixels, EM_TEX_W, EM_TEX_H);
    if (tex < 0)
        return;
    for (int i = 0; i < EMERALD_FRAMES; ++i) {
        const SpriteFrame &f = sa.frames[sa.animations[4].frameListOffset + i];
        ArtFrame &a          = sEmerald[i];
        a.w = f.width, a.h = f.height, a.px = f.pivotX, a.py = f.pivotY;
        a.img = { tex, at[i], 0, f.width, f.height };
    }
    sEmeraldReady = true;
}

void LoadArtAtBoot()
{
    // Once the game config (and with it the global palette rows the HUD uses) is loaded and before the first scene:
    // the three sprite files, kept for the whole game (global scope; the stages that load them get the same entry),
    // so the GAME tab has the game's art on the title screen and in the menus too.
    LoadSpriteAnimation("Global/HUD.bin", SCOPE_GLOBAL);
    LoadSpriteAnimation("Global/Ring.bin", SCOPE_GLOBAL);
    LoadSpriteAnimation("Global/ItemBox.bin", SCOPE_GLOBAL);
    LoadArt(globalPalette[0]); // no scene has set the palette yet: the game config's global rows, where the HUD's are
    LoadEmeraldArt();
    PrintLog(PRINT_NORMAL, "GamePad UI: HUD art %s, emeralds %s", sArtReady ? "ready" : "not ready", sEmeraldReady ? "ready" : "not ready");
}

// Frame `id` drawn as the game does at (x, y): its pivot from there, `s` times its size.
static void DrawArtFrame(const ArtFrame &a, float x, float y, float s) { UiDraw::DrawImage(a.img, x + a.px * s, y + a.py * s, s, s); }
static void DrawArt(int id, float x, float y, float s, float z)
{
    (void)z;
    DrawArtFrame(sArt[id], x, y, s);
}

// HUD_DrawNumbersBase10: the digits from the right, 8 px apart, the last one at (x, y); `digits` 0: as many as needed.
static void DrawNumber(int value, int digits, float x, float y, float s, float z)
{
    if (value < 0)
        value = 0;
    if (!digits)
        for (int v = value; v > 0 || !digits; v /= 10)
            ++digits;
    for (int d = 1; digits--; d *= 10, x -= 8 * s)
        DrawArt(ART_DIGIT + value / d % 10, x, y, s, z);
}

// Where a number's last digit goes for its right edge at `right` and its bottom at `bottom`.
static void NumberAnchor(float right, float bottom, float s, float *x, float *y)
{
    const ArtFrame &d = sArt[ART_DIGIT];
    *x                = right - (d.px + d.w) * s;
    *y                = bottom - (d.py + d.h) * s;
}

// ---- the row of picked item boxes (under the emeralds)
// Each box opened shows its icon for ITEM_SHOW_MS; a power that lasts (a shield, invincibility, speed shoes, the hyper
// ring, super) keeps it as long as the player has it. Oldest on the left; a full row drops its oldest.
enum { ITEM_ROW = 8, ITEM_SHOW_MS = 2000 };
enum { IT_RING, IT_BLUE, IT_BUBBLE, IT_FIRE, IT_LIGHTNING, IT_INVINCIBLE, IT_SNEAKERS, IT_HYPERRING = 11, IT_SUPER = 14 }; // ITEMBOX_*
static struct {
    int type;
    u64 since;
} sItems[ITEM_ROW];
static int sItemCount;
static bool sItemsReset = true; // after a scene load: the boxes already open are not news

static bool ItemIsShield(int t) { return t >= IT_BLUE && t <= IT_LIGHTNING; }
static bool ItemLasts(int t) { return ItemIsShield(t) || t == IT_INVINCIBLE || t == IT_SNEAKERS || t == IT_HYPERRING || t == IT_SUPER; }

static void ItemRemove(int i)
{
    for (; i + 1 < sItemCount; ++i)
        sItems[i] = sItems[i + 1];
    --sItemCount;
}

// Every frame: the boxes opened since the last frame join the row (a lasting power replaces its older icon).
static void PollItems()
{
    if (sceneInfo.state == ENGINESTATE_LOAD)
        sItemsReset = true;
    int got[4];
    const int n = PortGame_PollItems(got, 4, sItemsReset);
    sItemsReset = false;
    for (int k = 0; k < n; ++k) {
        const int t = got[k];
        if (t < 0 || t >= ITEM_TYPES)
            continue;
        if (ItemLasts(t))
            for (int i = sItemCount - 1; i >= 0; --i)
                if (sItems[i].type == t || (ItemIsShield(t) && ItemIsShield(sItems[i].type)))
                    ItemRemove(i);
        if (sItemCount == ITEM_ROW)
            ItemRemove(0);
        sItems[sItemCount].type    = t;
        sItems[sItemCount++].since = Now();
        sDirty                     = true;
    }
}

// Drops the icons whose time is over: ITEM_SHOW_MS for all, longer for a power the player still has.
static void ExpireItems(const PortGameInfo &gi)
{
    const u64 now = Now();
    for (int i = sItemCount - 1; i >= 0; --i) {
        const int t = sItems[i].type;
        bool active = false;
        if (ItemIsShield(t))
            active = gi.shield == t; // SHIELD_BLUE..SHIELD_LIGHTNING follow ITEMBOX_BLUESHIELD..LIGHTNINGSHIELD
        else if (t == IT_INVINCIBLE)
            active = gi.invincible > 0;
        else if (t == IT_SNEAKERS)
            active = gi.speedShoes > 0;
        else if (t == IT_HYPERRING)
            active = gi.hyperRing;
        else if (t == IT_SUPER)
            active = gi.super;
        if (!gi.playerValid || (!active && now - sItems[i].since >= ITEM_SHOW_MS))
            ItemRemove(i);
    }
}

static bool Flash() { return (Now() * 60 / 1000 / 8) & 1; } // the HUD's 8-frame blink

// A stat box's frame, in its colour (MANIA: tint i).
static void BoxFrame(int i, float x, float y, float w, float h)
{
    Panel(x, y, 0.3f, w, h, T().multi ? CellEdge(i) : T().boxEdge, T().multi ? CellFill(i) : T().boxFill, 1);
}

// The game's label sprite at the box's top left (1x).
static void BoxLabel(int id, float x, float y) { DrawArt(id, x + 7 - sArt[id].px, y + 5 - sArt[id].py, 1, 0.33f); }

enum { ART_SCALE = 2 };

// TIME as the HUD lays it out (HUD_Draw): the marks at +52,-2 from the label, the hundredths' last digit at +97,+14,
// the seconds 9 px left of the hundredths, the minutes 9 px left of the seconds.
static void DrawTimeBox(int i, float x, float y, float w, float h, bool inStage)
{
    BoxFrame(i, x, y, w, h);
    BoxLabel(sceneInfo.minutes == 9 && Flash() ? ART_TIME_RED : ART_TIME, x, y);
    if (!inStage)
        return;
    const float s = ART_SCALE;
    float ox, oy; // the HUD's time position
    NumberAnchor(x + w - 8, y + h - 5, s, &ox, &oy);
    ox -= 97 * s, oy -= 14 * s;
    DrawArt(ART_MARKS, ox + 52 * s, oy - 2 * s, s, 0.33f);
    DrawNumber(sceneInfo.milliseconds, 2, ox + 97 * s, oy + 14 * s, s, 0.33f);
    DrawNumber(sceneInfo.seconds, 2, ox + (97 - 25) * s, oy + 14 * s, s, 0.33f);
    DrawNumber(sceneInfo.minutes, sceneInfo.minutes > 9 ? 2 : 1, ox + (97 - 50) * s, oy + 14 * s, s, 0.33f);
}

// RINGS: a ring, the label (red every other 8 frames at none, as the HUD), the count.
static void DrawRingsBox(float x, float y, float w, float h, bool inStage, int rings)
{
    const float s = ART_SCALE;
    float nx, ny;
    BoxFrame(2, x, y, w, h);
    DrawArt(ART_RING, x + 8 - sArt[ART_RING].px * s, y + (h - sArt[ART_RING].h * s) / 2 - sArt[ART_RING].py * s, s, 0.33f);
    DrawArt(inStage && !rings && Flash() ? ART_RINGS_RED : ART_RINGS, x + 50 - sArt[ART_RINGS].px, y + 5 - sArt[ART_RINGS].py, 1, 0.33f);
    NumberAnchor(x + w - 8, y + h - 5, s, &nx, &ny);
    if (inStage)
        DrawNumber(rings, 0, nx, ny, s, 0.33f);
}

static void StatBox(int i, float x, float y, float w, float h, const char *label, const char *value, u32 valueCol)
{
    Panel(x, y, 0.3f, w, h, T().multi ? CellEdge(i) : T().boxEdge, T().multi ? CellFill(i) : T().boxFill, 1);
    Text(Tr(label), x + 7, y + 4, 0.42f, T().dim, 0, 0.32f);
    Text(value, x + w - 8, y + 15, 0.85f, valueCol, C2D_AlignRight, 0.32f);
}

static void DrawGameTab()
{
    PortGameInfo gi;
    PortGame_GetInfo(&gi);
    char line[64];
    float y = HEADER_H + 6;

    // Where: the scene's name from the scene list, and the mode. Only where one plays (stages, the Special Stages, the
    // bonus games, the extras): the scene list's categories 1-6; 0 is Presentation (logos, title, menus), 7 the
    // cutscenes and 8 the videos.
    const bool playing = sceneInfo.activeCategory >= 1 && sceneInfo.activeCategory <= 6;
    const char *scene  = sceneInfo.listData && playing ? sceneInfo.listData[sceneInfo.listPos].name : "";
    snprintf(line, sizeof(line), "%s", scene);
    for (char *c = line; *c; ++c)
        *c = (char)toupper((unsigned char)*c);
    Text(line, 10, y, 0.62f, T().accent);
    static const char *const kModes[] = { "MANIA MODE", "ENCORE MODE", "TIME ATTACK", "COMPETITION" };
    Text(gi.gameMode >= 0 && gi.gameMode < 4 ? Tr(kModes[gi.gameMode]) : "", W - 10, y + 3, 0.45f, T().dim, C2D_AlignRight);
    y += 20;

    // Who
    const char *lead = CharName(gi.character), *side = CharName(gi.sidekick);
    if (lead && side)
        snprintf(line, sizeof(line), "%s & %s", lead, side);
    else
        snprintf(line, sizeof(line), "%s", lead ? lead : "-");
    Text(line, 10, y, 0.5f, Rgb(100, 220, 255));
    if (gi.saveSlot >= 0)
        snprintf(line, sizeof(line), "%s %d", Tr("SAVE"), gi.saveSlot + 1);
    else
        snprintf(line, sizeof(line), "%s", Tr("NO SAVE"));
    Text(line, W - 10, y + 1, 0.45f, T().dim, C2D_AlignRight);
    y += 20;

    // Time, rings, score, lives: with the game's HUD art once a stage has loaded it, else in plain text
    const bool inStage = gi.playerValid;
    if (LoadArt()) {
        const float bw = (W - 24) / 2.0f, bh = 50, s = ART_SCALE;
        float nx, ny;
        DrawTimeBox(0, 8, y, bw, bh, inStage);
        const float rx = 16 + bw;
        DrawRingsBox(rx, y, bw, bh, inStage, gi.rings);
        y += bh + 6;
        BoxFrame(1, 8, y, bw, bh);
        BoxLabel(ART_SCORE, 8, y);
        NumberAnchor(8 + bw - 8, y + bh - 5, s, &nx, &ny);
        if (inStage)
            DrawNumber(gi.score, 0, nx, ny, s, 0.33f);
        // LIVES: the head (Sonic's until a character is known) and the "x" as the HUD places them; the count
        // right-aligned like the rings above it
        BoxFrame(3, rx, y, bw, bh);
        auto headOf = [](int id) {
            int h = -1;
            for (int c = id; c > 0; c >>= 1)
                ++h;
            return h < 0 || h >= 5 ? 0 : h;
        };
        if (gi.teamCount > 0) {
            // Encore: what the HUD shows in place of the lives: the leader's and the buddy's heads, then the stock as
            // small letters; in a row, shrunk to fit the box when there are too many for it at full size
            const float gap = 4, avail = bw - 16;
            auto frameOf    = [&](int i) {
                const int h = headOf(gi.team[i]);
                return i >= 2 && sArt[ART_STOCK + h].w > 0 ? ART_STOCK + h : ART_LIFE + h;
            };
            float total = 0;
            for (int i = 0; i < gi.teamCount; ++i)
                total += sArt[frameOf(i)].w * s + (i ? gap : 0);
            const float k  = total > avail ? avail / total : 1.0f;
            const float hs = s * k;
            float hx       = rx + 8;
            for (int i = 0; i < gi.teamCount; ++i) {
                const int id       = frameOf(i);
                const ArtFrame &hf = sArt[id];
                DrawArt(id, hx - hf.px * hs, y + (bh - hf.h * hs) / 2 - hf.py * hs, hs, 0.33f);
                hx += hf.w * hs + gap * k;
            }
        }
        else {
            const int head     = headOf(gi.character);
            const ArtFrame &hf = sArt[ART_LIFE + head];
            const float lx = rx + 10 - hf.px * s, ly = y + (bh - hf.h * s) / 2 - hf.py * s;
            DrawArt(ART_LIFE + head, lx, ly, s, 0.33f);
            DrawArt(ART_X, lx, ly, s, 0.33f);
            NumberAnchor(rx + bw - 8, y + bh - 5, s, &nx, &ny);
            if (inStage)
                DrawNumber(gi.lives, 0, nx, ny, s, 0.33f);
        }
        y += bh + 8;
    }
    else {
        const float bw = (W - 24) / 2.0f, bh = 40;
        snprintf(line, sizeof(line), "%d'%02d\"%02d", sceneInfo.minutes, sceneInfo.seconds, sceneInfo.milliseconds);
        StatBox(0, 8, y, bw, bh, "TIME", inStage ? line : "-", T().text);
        snprintf(line, sizeof(line), "%d", gi.rings);
        StatBox(2, 16 + bw, y, bw, bh, "RINGS", inStage ? line : "-", inStage && !gi.rings ? Rgb(240, 100, 100) : Rgb(255, 215, 0));
        y += bh + 6;
        snprintf(line, sizeof(line), "%d", gi.score);
        StatBox(1, 8, y, bw, bh, "SCORE", inStage ? line : "-", T().text);
        snprintf(line, sizeof(line), "%d", gi.teamCount > 0 ? gi.teamCount : gi.lives);
        StatBox(3, 16 + bw, y, bw, bh, gi.teamCount > 0 ? "TEAM" : "LIVES", inStage ? line : "-", Rgb(110, 220, 130));
        y += bh + 8;
    }

    // Chaos emeralds of the save, in the game's order
    Text(Tr("EMERALDS"), 10, y + 3, 0.42f, T().dim);
    static const u32 kEmerald[7] = { Rgb(60, 200, 90),   Rgb(240, 210, 60), Rgb(70, 120, 240), Rgb(170, 90, 220),
                                     Rgb(190, 195, 205), Rgb(80, 220, 230), Rgb(235, 70, 70) };
    for (int i = 0; i < 7; ++i) {
        // Right-aligned with the boxes above; the save select's icons are 24 px wide at twice their size
        const float ex = W - 8 - 12 - (6 - i) * 26, ey = y + 8;
        const bool got = gi.emeralds > 0 && (gi.emeralds & (1 << i));
        if (sEmeraldReady) { // the save select's: each one, or the empty slot, centred on its place
            const ArtFrame &a = sEmerald[got ? i : 7];
            UiDraw::DrawImage(a.img, ex - a.w, ey - a.h, 2, 2);
            continue;
        }
        const u32 col = got ? kEmerald[i] : T().tabOffEdge;
        C2D_DrawTriangle(ex, ey - 7, col, ex - 7, ey, col, ex + 7, ey, col, 0.3f);
        C2D_DrawTriangle(ex - 7, ey, col, ex + 7, ey, col, ex, ey + 7, col, 0.3f);
    }
    y += 20;

    // The item boxes picked (PollItems), their icons in a row at twice their size
    ExpireItems(gi);
    if (sArtReady) {
        float x = 10;
        for (int i = 0; i < sItemCount; ++i) {
            const ArtFrame &a = sArt[ART_ITEM + sItems[i].type];
            if (!a.w)
                continue;
            DrawArt(ART_ITEM + sItems[i].type, x - a.px * ART_SCALE, y - a.py * ART_SCALE, ART_SCALE, 0.33f);
            x += a.w * ART_SCALE + 6;
        }
    }
}

// ---------------------------------------------------------------- the information box
// Over the screen while the game goes on: a title, a few lines, OK. It takes every touch while it is up.

enum { PBOX_X = 16, PBOX_Y = HEADER_H + 10, PBOX_W = W - 32, PBOX_H = H - HEADER_H - 20 };
static const float kPromptBy = PBOX_Y + PBOX_H - 32;

// The buttons along its bottom (OK alone, or up to three choices): hits 0, 1, 2.
enum { INFO_MAX_BUTTONS = 3 };
static struct {
    bool open;
    char title[64];
    const char *lines[3];
    int count;
    int buttons;                         // how many
    const char *labels[INFO_MAX_BUTTONS]; // English, through Tr
    void (*actions[INFO_MAX_BUTTONS])(); // what each does besides closing the box (NULL: nothing)
} sInfo;
enum { INFO_OK = 0 };

static void ShowInfo(const char *title, const char *const *lines, int count, void (*onOk)() = NULL)
{
    snprintf(sInfo.title, sizeof(sInfo.title), "%s", title);
    sInfo.count = count > 3 ? 3 : count;
    for (int i = 0; i < sInfo.count; ++i)
        sInfo.lines[i] = lines[i];
    sInfo.buttons    = 1;
    sInfo.labels[0]  = "OK";
    sInfo.actions[0] = onOk;
    sInfo.open       = true;
    sDirty           = true;
}

// The same box with choices in place of OK
static void ShowChoice(const char *title, const char *line, int buttons, const char *const *labels, void (*const *actions)())
{
    ShowInfo(title, &line, 1);
    sInfo.buttons = buttons < 1 ? 1 : buttons > INFO_MAX_BUTTONS ? INFO_MAX_BUTTONS : buttons;
    for (int i = 0; i < sInfo.buttons; ++i) {
        sInfo.labels[i]  = labels[i];
        sInfo.actions[i] = actions[i];
    }
}

static void Button(float x, float y, float w, float h, const char *label, bool pressed, u32 edge, u32 textCol, float z)
{
    Panel(x, y, z, w, h, pressed ? T().pressEdge : edge, pressed ? T().pressFill : T().cellFill, 1);
    Text(Tr(label), x + w / 2, y + h / 2 - 7, 0.5f, textCol, C2D_AlignCenter, z + 0.02f);
}

// Button i of the box: 120 wide alone, the row split in equal parts with more
static void InfoButtonRect(int i, float *x, float *y, float *w, float *h)
{
    const int n = sInfo.buttons;
    const float gap = 8;
    *h              = 24;
    *y              = kPromptBy;
    *w              = n <= 1 ? 120 : (PBOX_W - 24 - gap * (n - 1)) / n;
    *x              = W / 2.0f - (n * *w + (n - 1) * gap) / 2 + i * (*w + gap);
}

static int InfoHit(int px, int py)
{
    for (int i = 0; i < sInfo.buttons; ++i) {
        float x, y, w, h;
        InfoButtonRect(i, &x, &y, &w, &h);
        if (Inside(px, py, x, y, w, h))
            return i;
    }
    return -1;
}

static void DrawInfoBox()
{
    if (!sInfo.open)
        return;
    const float bx = PBOX_X, by = PBOX_Y, bw = PBOX_W;
    C2D_DrawRectSolid(0, 0, 0.8f, W, H, C2D_Color32(0, 0, 0, 170));
    Panel(bx - 2, by - 2, 0.82f, bw + 4, PBOX_H + 4, T().popEdge, T().popFill, 2);
    Text(sInfo.title, W / 2.0f, by + 10, 0.6f, T().accent, C2D_AlignCenter, 0.95f);
    // Each line below the one before, as tall as it wraps
    float ly = by + 38;
    for (int i = 0; i < sInfo.count; ++i) {
        Text(sInfo.lines[i], bx + 12, ly, 0.45f, i == sInfo.count - 1 && sInfo.count > 1 ? T().dim : T().text, C2D_WordWrap, 0.95f, bw - 24);
        float th = 0;
        UiDraw::TextSize(sInfo.lines[i], 0.45f, NULL, &th, C2D_WordWrap, bw - 24);
        ly += th + 8 > 34 ? th + 8 : 34;
    }
    for (int i = 0; i < sInfo.buttons; ++i) {
        float x, y, w, h;
        InfoButtonRect(i, &x, &y, &w, &h);
        Button(x, y, w, h, sInfo.labels[i], PressedLook(i), T().cellEdge, T().text, 0.9f);
    }
}

// ---------------------------------------------------------------- OPTIONS tab

enum { OPT_GAMEPAD, OPT_HUD, OPT_THEME, OPT_CAMERA, OPT_EXTRAS, OPT_COUNT };
enum { OPT_W = 150, OPT_H = 30, OPT_PITCH = 34 };
// THEME opens a list over the page (the dropdown); its rows are hits OPT_LIST + i, a touch elsewhere OPT_LIST_OUT.
enum { OPT_LIST = 100, OPT_LIST_OUT = 99, LIST_ROW_H = 22 };
static bool sThemeOpen;

static void OptRect(int i, float *x, float *y)
{
    *x = 8 + (i % 2) * 154;
    *y = HEADER_H + 8 + (i / 2) * OPT_PITCH;
}

// Every cell's i (what the option does, in the information box) at its right end: hits OPT_INFO + i
enum { OPT_INFO = 200, INFO_W = 24 };

// The option whose i is under (px, py), or -1
static int InfoUnder(int px, int py)
{
    for (int i = 0; i < OPT_COUNT; ++i) {
        float x, y;
        OptRect(i, &x, &y);
        if (px >= x + OPT_W - INFO_W && px < x + OPT_W && py >= y && py < y + OPT_H)
            return i;
    }
    return -1;
}

// The i in the manner of the cells it sits on, white while pressed: a dot, a stem with a tab at the top and a foot.
static void DrawInfoSign(float cx, float cy, int tint, bool pressed, float z)
{
    const u32 c      = pressed ? Rgb(255, 255, 255) : T().cut ? MixC(MixC(CellEdge(tint), CellFill(tint), 0.45f), 0xFFFFFFFF, 0.55f) : CellLine(tint);
    const u32 shadow = C2D_Color32(0, 0, 0, 110);
    struct Piece {
        float x, y, w, h;
    };
    const Piece p[] = {
        { cx - 1, cy - 8, 3, 3 },           // dot
        { cx - 3.5f, cy - 3.5f, 2.5f, 2 }, // tab
        { cx - 1, cy - 3.5f, 3, 8.5f },    // stem
        { cx - 4, cy + 5, 9, 2 },           // foot
    };
    for (const Piece &q : p)
        C2D_DrawRectSolid(q.x + 1, q.y + 1, z, q.w, q.h, shadow);
    for (const Piece &q : p)
        C2D_DrawRectSolid(q.x, q.y, z + 0.001f, q.w, q.h, c);
}

static const char *const kOptName[OPT_COUNT] = { "GAMEPAD", "TV HUD", "THEME", "CAMERA", "EXTRAS" };
static const char *const kOptHelp[OPT_COUNT] = {
    "MIRROR SHOWS THE GAME ON THE GAMEPAD, OFF TURNS ITS SCREEN OFF. THE RIGHT STICK (PRESS IT) SWITCHES BETWEEN THIS SCREEN, MIRROR AND OFF; HOLDING THE TOUCH SCREEN FOR A SECOND ALSO BRINGS THIS SCREEN BACK",
    "AUTO HIDES THE GAME'S HUD ON THE TV WHILE THE GAME TAB SHOWS IT",
    "THE COLOURS OF THIS SCREEN",
    "AHEAD MOVES THE VIEW AHEAD OF THE PLAYER AT HIGH SPEED AND BACK WHEN SLOWING DOWN",
    "A TAB WITH IMMORTAL, AIR JUMP AND A STAGE SELECT",
};

static void OptValue(int i, char *o, unsigned cap, u32 *col)
{
    const u32 good = Rgb(110, 220, 130), dim = T().dim, warn = Rgb(240, 200, 80);
    switch (i) {
        case OPT_GAMEPAD:
            snprintf(o, cap, "%s", Tr(Port::gamepad == 1 ? "MIRROR" : Port::gamepad == 2 ? "OFF" : "SECOND SCREEN"));
            *col = good;
            break;
        case OPT_HUD: {
            static const char *const k[] = { "SHOWN", "AUTO", "HIDDEN" };
            snprintf(o, cap, "%s", Tr(k[Port::hud]));
            *col = Port::hud == 2 ? warn : good;
            break;
        }
        case OPT_THEME:
            snprintf(o, cap, "%s", Tr(T().name));
            *col = T().accent;
            break;
        case OPT_CAMERA:
            snprintf(o, cap, "%s", Tr(Port::cameraAhead ? "AHEAD" : "CLASSIC"));
            *col = Port::cameraAhead ? good : dim;
            break;
        default: // OPT_EXTRAS
            snprintf(o, cap, "%s", Tr(Port::extras ? "ON" : "OFF"));
            *col = Port::extras ? good : dim;
            break;
    }
}

// The dropdown's box: over the THEME cell, moved up when it would run off the screen.
static void ThemeListRect(float *x, float *y, float *w, float *h)
{
    OptRect(OPT_THEME, x, y);
    *w = 150;
    *h = THEME_COUNT * LIST_ROW_H + 4;
    if (*y + *h > H - 4)
        *y = H - 4 - *h;
}

static int ThemeListHit(int px, int py)
{
    float x, y, w, h;
    ThemeListRect(&x, &y, &w, &h);
    if (px < x || px >= x + w || py < y + 2 || py >= y + h - 2)
        return OPT_LIST_OUT;
    return OPT_LIST + (int)((py - y - 2) / LIST_ROW_H);
}

static void DrawThemeList()
{
    float x, y, w, h;
    ThemeListRect(&x, &y, &w, &h);
    C2D_DrawRectSolid(0, HEADER_H, 0.6f, W, H - HEADER_H, C2D_Color32(0, 0, 0, 120));
    Panel(x - 1, y - 1, 0.61f, w + 2, h + 2, T().popEdge, T().popFill, 1);
    for (int i = 0; i < THEME_COUNT; ++i) {
        const Theme &t     = kThemes[i];
        const float ry     = y + 2 + i * LIST_ROW_H;
        const bool current = i == Port::theme, pressed = sPressed == OPT_LIST + i;
        if (pressed || current)
            C2D_DrawRectSolid(x + 2, ry, 0.63f, w - 4, LIST_ROW_H, pressed ? T().pressFill : T().cellFill);
        // The theme's own colours: its tab, its cells, its titles
        if (t.multi) // its four colours
            for (int k = 0; k < 4; ++k)
                C2D_DrawRectSolid(x + 6 + (k & 1) * 7, ry + 4 + (k >> 1) * 7, 0.64f, 7, 7, Hex(kMania[k]));
        else {
            C2D_DrawRectSolid(x + 6, ry + 4, 0.64f, 14, 14, t.tabOnEdge);
            C2D_DrawRectSolid(x + 8, ry + 6, 0.65f, 10, 10, t.cellFill);
            C2D_DrawRectSolid(x + 10, ry + 8, 0.66f, 6, 6, t.accent);
        }
        Text(Tr(t.name), x + 27, ry + 4, 0.48f, current ? T().accent : T().text, 0, 0.67f);
    }
}

void SetMode(int mode);
static void GoMirror() { SetMode(1); }
static void GoOff() { SetMode(2); }

static void TapOption(int i)
{
    if (sThemeOpen) { // a row picks its theme; any touch closes the list
        if (i >= OPT_LIST && i < OPT_LIST + THEME_COUNT)
            Port::theme = i - OPT_LIST;
        sThemeOpen = false;
        return;
    }
    if (i >= OPT_INFO && i < OPT_INFO + OPT_COUNT) { // an i: what the option does
        const char *lines[] = { Tr(kOptHelp[i - OPT_INFO]) };
        ShowInfo(Tr(kOptName[i - OPT_INFO]), lines, 1);
        return;
    }
    switch (i) {
        case OPT_GAMEPAD: { // MIRROR or OFF, after saying how to come back
            static const char *const labels[] = { "MIRROR", "OFF", "BACK" };
            static void (*const actions[])()  = { GoMirror, GoOff, NULL };
            ShowChoice(Tr("GAMEPAD"), Tr(kOptHelp[OPT_GAMEPAD]), 3, labels, actions);
            break;
        }
        case OPT_HUD: Port::hud = (Port::hud + 1) % 3; break;
        case OPT_THEME: sThemeOpen = true; break;
        case OPT_CAMERA: Port::cameraAhead = !Port::cameraAhead; break;
        case OPT_EXTRAS:
            Port::SetExtras(!Port::extras);
            if (!Port::extras)
                sPick = 0;
            break;
        default: break;
    }
}

static void DrawOptionsTab()
{
    char val[48];
    for (int i = 0; i < OPT_COUNT; ++i) {
        float x, y;
        OptRect(i, &x, &y);
        const bool pressed = PressedLook(i);
        // MANIA: the colours run along the rows and shift by one each row, so no two neighbours match
        const int tint = i + i / 2;
        Panel(x, y, 0.3f, OPT_W, OPT_H, pressed ? T().pressEdge : CellEdge(tint), pressed ? T().pressFill : CellFill(tint), 1);
        if (!T().cut)
            C2D_DrawRectSolid(x + 1, y + 1, 0.32f, 148, 1, CellLine(tint));
        u32 col;
        OptValue(i, val, sizeof(val), &col);
        TextFit(Tr(kOptName[i]), x + 7, y + 3, 0.42f, T().text, OPT_W - INFO_W - 8, 0.33f);
        TextFit(val, x + 7, y + 15, 0.5f, col, OPT_W - INFO_W - 8, 0.33f);
        DrawInfoSign(x + OPT_W - INFO_W / 2.0f, y + OPT_H / 2.0f, tint, sPressed == OPT_INFO + i, 0.34f);
    }
    // What an option does is behind its i (the information box); the name under the options
    Text("SONIC MANIA", W / 2.0f, H - 30, 0.45f, T().footer, C2D_AlignCenter);
    Text("WII U", W / 2.0f, H - 17, 0.4f, T().footer, C2D_AlignCenter);
    if (sThemeOpen)
        DrawThemeList();
}

// ---------------------------------------------------------------- ACHIEVEMENTS tab
// The PC game's 18 achievements, which the dummy core keeps on the SD card (UserCore.cpp registers them with their names
// and descriptions, Achievements.bin holds which are unlocked). The tab: the count, NOTICE (an unlock shown over the tab
// bar, since the game's own notice is off on the Wii U) and its sound, then the list, which scrolls (drag it, or the bar
// on the right); a tap opens one. The game's ring stands for each, grey while locked. Unlock times are ours
// (achievement-dates.txt): the dummy core keeps no date.

enum { ACH_MAX = 32, ACH_ROW = 32, ACH_TOP = HEADER_H + 34, ACH_CELL_W = 92 };
static bool sAchSeen[ACH_MAX], sAchSeeded;
static time_t sAchDate[ACH_MAX]; // 0: unknown (unlocked before this build)
static float sAchScroll;
static int sAchTouchY = -1, sAchTouchStart;
static bool sAchDragging, sAchBar;
static int sAchDetail = -1; // the one opened, -1: the list
static int sToastAch  = -1; // NOTICE: the one being announced
static u64 sToastUntil;

static int AchCount() { return (int)achievementList.size() < ACH_MAX ? (int)achievementList.size() : ACH_MAX; }

static void AchDatesPath(char *out, size_t cap) { snprintf(out, cap, "%sachievement-dates.txt", SKU::userFileDir); }

static void LoadAchDates()
{
    char path[0x200];
    AchDatesPath(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char id[48];
    long long when;
    while (fscanf(f, " %47s %lld", id, &when) == 2)
        for (int i = 0; i < AchCount(); ++i)
            if (achievementList[i].identifier == id)
                sAchDate[i] = (time_t)when;
    fclose(f);
}

static void SaveAchDates()
{
    char path[0x200];
    AchDatesPath(path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    for (int i = 0; i < AchCount(); ++i)
        if (sAchDate[i])
            fprintf(f, "%s %lld\n", achievementList[i].identifier.c_str(), (long long)sAchDate[i]);
    fclose(f);
}

// Every frame: an achievement unlocked since the last one gets its date, the sound and our notice.
static void PollAchievements()
{
    const int n = AchCount();
    if (!n)
        return;
    if (!sAchSeeded) { // the ones unlocked before this start are not news
        LoadAchDates();
        for (int i = 0; i < n; ++i)
            sAchSeen[i] = achievementList[i].achieved;
        sAchSeeded = true;
        return;
    }
    for (int i = 0; i < n; ++i) {
        if (!achievementList[i].achieved || sAchSeen[i])
            continue;
        sAchSeen[i] = true;
        sAchDate[i] = time(NULL);
        SaveAchDates();
        const uint16 sfx = GetSfx("Global/Twinkle.wav"); // a sparkle of the game's own (loaded for the whole game)
        if (Port::achSound && sfx < SFX_COUNT)
            PlaySfx(sfx, 0, 0xFF);
        if (Port::achNotice) {
            sToastAch   = i;
            sToastUntil = Now() + 3000;
        }
        sDirty = true;
    }
}

// The achievement's mark: the game's ring (grey while locked) once a stage has loaded it, else the tab's ring.
static void DrawAchMark(float cx, float cy, float s, bool unlocked, float z)
{
    if (sArtReady) {
        const ArtFrame &a = unlocked ? sArt[ART_RING] : sRingGrey;
        UiDraw::DrawImage(a.img, cx - a.w * s / 2, cy - a.h * s / 2, s, s);
    }
    else
        DrawTabIcon(TAB_GAME, cx, cy, unlocked ? Rgb(255, 215, 0) : Rgb(90, 96, 110), z);
}

static void AchDateText(int i, char *out, unsigned cap)
{
    if (!sAchDate[i]) {
        out[0] = 0;
        return;
    }
#if RETRO_PLATFORM == RETRO_WIIU
    const struct tm *tm = gmtime(&sAchDate[i]); // the console's clock is local time already
#else
    const struct tm *tm = localtime(&sAchDate[i]);
#endif
    if (tm)
        snprintf(out, cap, "%02d/%02d/%04d", tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900);
    else
        out[0] = 0;
}

static float AchMaxScroll()
{
    const float h = (float)AchCount() * ACH_ROW + 4, view = H - ACH_TOP;
    return h > view ? h - view : 0;
}

static void AchCellRect(int c, float *x) { *x = W - 8 - (2 - c) * (ACH_CELL_W + 4) + 4; } // 0 NOTICE, 1 SOUND

static void DrawAchievementsTab()
{
    const int n = AchCount();
    char line[96];
    if (sAchScroll > AchMaxScroll())
        sAchScroll = AchMaxScroll();
    if (sAchScroll < 0)
        sAchScroll = 0;

    // The list, under the header row (which covers what scrolls up past it)
    for (int i = 0; i < n; ++i) {
        const float y = ACH_TOP + 2 + i * ACH_ROW - sAchScroll;
        if (y + ACH_ROW < ACH_TOP || y > H)
            continue;
        const AchievementInfo &a = achievementList[i];
        const bool got           = a.achieved;
        Panel(6, y, 0.3f, W - 20, ACH_ROW - 3, got ? CellEdge(i) : T().tabOffEdge, got ? CellFill(i) : T().tabOffFill, 1);
        DrawAchMark(22, y + (ACH_ROW - 3) / 2.0f, 1, got, 0.32f);
        AchDateText(i, line, sizeof(line));
        // Within the row: the name stops short of the date, the description at the row's edge
        TextFit(a.name.c_str(), 38, y + 2, 0.45f, got ? T().accent : T().dim, (line[0] ? W - 92 : W - 20) - 38 - 4, 0.33f);
        if (line[0])
            Text(line, W - 20, y + 3, 0.36f, T().dim, C2D_AlignRight, 0.33f);
        TextFit(Tr(a.description.c_str()), 38, y + 16, 0.36f, got ? T().text : T().dim, W - 20 - 38 - 4, 0.33f);
    }
    // Scroll bar
    if (AchMaxScroll() > 0) {
        const float view = H - ACH_TOP, total = view + AchMaxScroll(), thumb = view * view / total;
        C2D_DrawRectSolid(W - 8, ACH_TOP, 0.4f, 4, view, T().tabOffFill);
        C2D_DrawRectSolid(W - 8, ACH_TOP + (view - thumb) * sAchScroll / AchMaxScroll(), 0.41f, 4, thumb,
                          sAchBar || sAchDragging ? T().pressFill : T().cellLine);
    }

    // Header row: the count, NOTICE and SOUND
    C2D_DrawRectSolid(0, HEADER_H, 0.5f, W, ACH_TOP - HEADER_H, T().bg);
    int got = 0;
    for (int i = 0; i < n; ++i)
        got += achievementList[i].achieved ? 1 : 0;
    snprintf(line, sizeof(line), "%d/%d", got, n);
    Text(line, 10, HEADER_H + 5, 0.7f, T().accent, 0, 0.55f);
    Text(Tr("UNLOCKED"), 10, HEADER_H + 22, 0.36f, T().dim, 0, 0.55f);
    const char *names[2] = { "NOTICE", "SOUND" };
    const char *vals[2]  = { Port::achNotice ? "GAMEPAD" : "OFF", Port::achSound ? "ON" : "OFF" };
    for (int c = 0; c < 2; ++c) {
        float x;
        AchCellRect(c, &x);
        const bool pressed = sPressed == 100 + c;
        Panel(x, HEADER_H + 4, 0.55f, ACH_CELL_W, 26, pressed ? T().pressEdge : CellEdge(c + 1), pressed ? T().pressFill : CellFill(c + 1), 1);
        Text(Tr(names[c]), x + 5, HEADER_H + 5, 0.34f, T().label, 0, 0.57f);
        Text(Tr(vals[c]), x + 5, HEADER_H + 15, 0.42f, T().text, 0, 0.57f);
    }

    // One opened: its ring at three times, name, description, when
    if (sAchDetail >= 0 && sAchDetail < n) {
        const AchievementInfo &a = achievementList[sAchDetail];
        C2D_DrawRectSolid(0, HEADER_H, 0.8f, W, H - HEADER_H, C2D_Color32(0, 0, 0, 150));
        Panel(PBOX_X - 2, PBOX_Y - 2, 0.82f, PBOX_W + 4, PBOX_H + 4, T().popEdge, T().popFill, 2);
        DrawAchMark(W / 2.0f, PBOX_Y + 30, 3, a.achieved, 0.86f);
        Text(a.name.c_str(), W / 2.0f, PBOX_Y + 60, 0.55f, a.achieved ? T().accent : T().dim, C2D_AlignCenter, 0.9f);
        Text(Tr(a.description.c_str()), W / 2.0f, PBOX_Y + 82, 0.45f, T().text, C2D_AlignCenter | C2D_WordWrap, 0.9f, PBOX_W - 24);
        AchDateText(sAchDetail, line, sizeof(line));
        char status[96];
        if (!a.achieved)
            snprintf(status, sizeof(status), "%s", Tr("LOCKED"));
        else if (line[0])
            snprintf(status, sizeof(status), "%s %s", Tr("UNLOCKED"), line);
        else
            snprintf(status, sizeof(status), "%s", Tr("UNLOCKED"));
        Text(status, W / 2.0f, PBOX_Y + PBOX_H - 58, 0.42f, a.achieved ? Rgb(110, 220, 130) : T().dim, C2D_AlignCenter, 0.9f);
        Button(W / 2.0f - 60, PBOX_Y + PBOX_H - 32, 120, 24, "CLOSE", sPressed == 102, T().cellEdge, T().text, 0.9f);
    }
}

// Touch on the tab: the cells act on touch, the list scrolls by dragging and opens a row on a release without a drag.
// Returns what is pressed (100, 101 cells, 102 the detail's CLOSE) for the highlight.
static int AchInput(u32 held, u32 down, const touchPosition &t)
{
    if (sAchDetail >= 0) {
        const bool onClose = Inside(t.px, t.py, W / 2.0f - 60, PBOX_Y + PBOX_H - 32, 120, 24);
        if (down & KEY_TOUCH) {
            sAchDetail = -1; // CLOSE, or anywhere
            sDirty     = true;
        }
        return (held & KEY_TOUCH) && onClose ? 102 : -1;
    }
    if (down & KEY_TOUCH) {
        if (t.py < ACH_TOP) {
            for (int c = 0; c < 2; ++c) {
                float x;
                AchCellRect(c, &x);
                if (!Inside(t.px, t.py, x, HEADER_H + 4, ACH_CELL_W, 26))
                    continue;
                if (c == 0)
                    Port::achNotice = Port::achNotice ? 0 : 2;
                else
                    Port::achSound = !Port::achSound;
                SaveAll();
                sDirty = true;
                return 100 + c;
            }
            return -1;
        }
        sAchTouchY = sAchTouchStart = t.py;
        sAchDragging                = false;
        sAchBar                     = t.px >= W - 20 && AchMaxScroll() > 0;
    }
    if ((held & KEY_TOUCH) && sAchTouchY >= 0) {
        if (sAchBar)
            sAchScroll = (t.py - ACH_TOP) * AchMaxScroll() / (H - ACH_TOP);
        else {
            if (t.py - sAchTouchStart > 4 || sAchTouchStart - t.py > 4)
                sAchDragging = true;
            if (sAchDragging)
                sAchScroll += sAchTouchY - t.py;
        }
        sAchTouchY = t.py;
        sDirty     = true;
    }
    else if (!(held & KEY_TOUCH) && sAchTouchY >= 0) { // released
        if (!sAchDragging && !sAchBar) {
            const int row = (int)((sAchTouchStart - ACH_TOP - 2 + sAchScroll) / ACH_ROW);
            if (row >= 0 && row < AchCount())
                sAchDetail = row;
        }
        sAchTouchY   = -1;
        sAchDragging = sAchBar = false;
        sDirty                 = true;
    }
    if (held & KEY_TOUCH)
        for (int c = 0; c < 2; ++c) {
            float x;
            AchCellRect(c, &x);
            if (Inside(t.px, t.py, x, HEADER_H + 4, ACH_CELL_W, 26))
                return 100 + c;
        }
    return -1;
}

// NOTICE: the unlock over the tab bar, three seconds, on any tab.
static void DrawAchToast()
{
    if (sToastAch < 0)
        return;
    if (Now() >= sToastUntil || sToastAch >= AchCount()) {
        sToastAch = -1;
        return;
    }
    const float x = 4, y = 2, w = W - 8, h = 40;
    Panel(x - 1, y - 1, 0.9f, w + 2, h + 2, T().accent, T().popFill, 1);
    DrawAchMark(x + 20, y + h / 2, 1.5f, true, 0.92f);
    Text(Tr("ACHIEVEMENT!"), x + 40, y + 4, 0.42f, T().accent, 0, 0.93f);
    Text(achievementList[sToastAch].name.c_str(), x + 40, y + 19, 0.55f, T().text, 0, 0.93f);
}

// ---------------------------------------------------------------- EXTRAS > STAGES
// Over the EXTRAS tab: the scene list's categories (Mania Mode, Encore Mode, Special Stage...), two to a row; one
// tapped shows its scenes, and a scene tapped is loaded (Port::LoadScene). The list scrolls by dragging; a tap is a
// release without a drag, as in ACHIEVEMENTS. Hits: 200 BACK, 201 CLOSE, 300 + i a row.
static int sPickCat;
static float sPickScroll;
static int sPickTouchX, sPickTouchY = -1, sPickTouchStart; // the touch as last held (a release reads no position)
static bool sPickDrag;
enum {
    PICK_TOP   = HEADER_H + 30,
    PICK_ROW   = 26,
    PICK_GAP   = 4,
    PICK_W     = (W - 20 - PICK_GAP) / 2,
    PICK_BTN_W = 70,
};

// The Videos category (the endings) gets two rows after its scenes: the intro, which is not a scene (Port::PlayIntro),
// with either of the two musics the title screen alternates.
static int PickExtraRows(int category)
{
    return category < sceneInfo.categoryCount && !strcasecmp(sceneInfo.listCategory[category].name, "Videos") ? 2 : 0;
}

static int PickCount()
{
    if (sPick == 1)
        return sceneInfo.categoryCount;
    if (sPick == 2 && sPickCat < sceneInfo.categoryCount)
        return sceneInfo.listCategory[sPickCat].sceneCount + PickExtraRows(sPickCat);
    return 0;
}

static float PickMaxScroll()
{
    const float content = ((PickCount() + 1) / 2) * PICK_ROW + 4, view = H - PICK_TOP;
    return content > view ? content - view : 0;
}

static void PickRowRect(int i, float *x, float *y)
{
    *x = 6 + (i % 2) * (PICK_W + PICK_GAP);
    *y = PICK_TOP + 2 + (i / 2) * PICK_ROW - sPickScroll;
}

// A row's text: the category and its scene count, or the scene's name. The scene list names a zone's later acts
// by the act alone ("2", "2M", "1K"): those get the name of the zone above them.
static void PickLabel(int i, char *out, unsigned cap)
{
    if (sPick == 1) {
        snprintf(out, cap, "%s (%d)", sceneInfo.listCategory[i].name, (int)sceneInfo.listCategory[i].sceneCount + PickExtraRows(i));
        return;
    }
    const int scenes = sceneInfo.listCategory[sPickCat].sceneCount;
    if (i >= scenes) {
        snprintf(out, cap, "%s", Tr(i == scenes ? "INTRO" : "INTRO (ALT. MUSIC)"));
        return;
    }
    const int first  = sceneInfo.listCategory[sPickCat].sceneOffsetStart;
    const char *name = sceneInfo.listData[first + i].name;
    if (!strchr(name, ' '))
        for (int k = i - 1; k >= 0; --k) {
            const char *zone = sceneInfo.listData[first + k].name;
            const char *act  = strrchr(zone, ' ');
            if (act) {
                snprintf(out, cap, "%.*s %s", (int)(act - zone), zone, name);
                return;
            }
        }
    snprintf(out, cap, "%s", name);
}

static void DrawStagePicker()
{
    char line[96];
    if (sPickScroll > PickMaxScroll())
        sPickScroll = PickMaxScroll();
    if (sPickScroll < 0)
        sPickScroll = 0;
    const int n = PickCount();
    for (int i = 0; i < n; ++i) {
        float x, y;
        PickRowRect(i, &x, &y);
        if (y + PICK_ROW < PICK_TOP || y > H)
            continue;
        const bool pressed = PressedLook(300 + i);
        const bool here    = sPick == 2 && sceneInfo.activeCategory == sPickCat && sceneInfo.listPos == sceneInfo.listCategory[sPickCat].sceneOffsetStart + i;
        Panel(x, y, 0.3f, PICK_W, PICK_ROW - 4, pressed ? T().pressEdge : CellEdge(i), pressed ? T().pressFill : CellFill(i), 1);
        PickLabel(i, line, sizeof(line));
        TextFit(line, x + 6, y + 3, 0.42f, here ? T().accent : T().text, PICK_W - 10, 0.33f);
    }
    if (PickMaxScroll() > 0) {
        const float view = H - PICK_TOP, total = view + PickMaxScroll(), thumb = view * view / total;
        C2D_DrawRectSolid(W - 7, PICK_TOP, 0.4f, 4, view, T().tabOffFill);
        C2D_DrawRectSolid(W - 7, PICK_TOP + (view - thumb) * sPickScroll / PickMaxScroll(), 0.41f, 4, thumb, sPickDrag ? T().pressFill : T().cellLine);
    }
    // Header row, over what scrolls up past it: the title, BACK (in a category) and CLOSE
    C2D_DrawRectSolid(0, HEADER_H, 0.5f, W, PICK_TOP - HEADER_H, T().bg);
    Text(sPick == 1 ? Tr("STAGES") : sceneInfo.listCategory[sPickCat].name, 10, HEADER_H + 7, 0.5f, T().accent, 0, 0.55f);
    if (sPick == 2)
        Button(W - 2 * PICK_BTN_W - 10, HEADER_H + 3, PICK_BTN_W, 24, "BACK", sPressed == 200, T().cellEdge, T().text, 0.55f);
    Button(W - PICK_BTN_W - 6, HEADER_H + 3, PICK_BTN_W, 24, "CLOSE", sPressed == 201, T().cellEdge, T().text, 0.55f);
}

// Touch on the list; returns what is pressed, for the highlight.
static int PickInput(u32 held, u32 down, const touchPosition &t)
{
    if (down & KEY_TOUCH) {
        if (t.py < PICK_TOP) {
            if (sPick == 2 && Inside(t.px, t.py, W - 2 * PICK_BTN_W - 10, HEADER_H + 3, PICK_BTN_W, 24)) {
                sPick       = 1;
                sPickScroll = 0;
                sDirty      = true;
                return 200;
            }
            if (Inside(t.px, t.py, W - PICK_BTN_W - 6, HEADER_H + 3, PICK_BTN_W, 24)) {
                sPick  = 0;
                sDirty = true;
                return 201;
            }
            return -1;
        }
        sPickTouchX = t.px;
        sPickTouchY = sPickTouchStart = t.py;
        sPickDrag                     = false;
    }
    if ((held & KEY_TOUCH) && sPickTouchY >= 0) {
        if (t.py - sPickTouchStart > 4 || sPickTouchStart - t.py > 4)
            sPickDrag = true;
        if (sPickDrag) {
            sPickScroll += sPickTouchY - t.py;
            sDirty = true;
        }
        sPickTouchX = t.px;
        sPickTouchY = t.py;
    }
    int row = -1;
    if (sPickTouchY >= 0 && !sPickDrag)
        for (int i = 0; i < PickCount() && row < 0; ++i) {
            float x, y;
            PickRowRect(i, &x, &y);
            if (Inside(sPickTouchX, sPickTouchY, x, y, PICK_W, PICK_ROW - 4))
                row = i;
        }
    if (!(held & KEY_TOUCH) && sPickTouchY >= 0) { // released
        if (row >= 0) {
            if (sPick == 1) {
                sPick       = 2;
                sPickCat    = row;
                sPickScroll = 0;
            }
            else {
                const int scenes = sceneInfo.listCategory[sPickCat].sceneCount;
                if (row >= scenes)
                    Port::PlayIntro(row > scenes);
                else
                    Port::LoadScene(sPickCat, row);
                sPick = 0;
            }
        }
        sPickTouchY = -1;
        sPickDrag   = false;
        sDirty      = true;
        return -1;
    }
    return (held & KEY_TOUCH) && row >= 0 ? 300 + row : -1;
}

// ---------------------------------------------------------------- EXTRAS tab
// OPTIONS > EXTRAS on: IMMORTAL and AIR JUMP (switches, saved while EXTRAS is on) and STAGES, which opens the list above
// over this tab. The cells are the OPTIONS tab's; under them, what the last one touched does.
enum { EXT_IMMORTAL, EXT_AIRJUMP, EXT_STAGES, EXT_COUNT };
static const char *const kExtName[EXT_COUNT] = { "IMMORTAL", "AIR JUMP", "STAGES" };
static const char *const kExtHelp[EXT_COUNT] = {
    "ENEMIES AND SPIKES DO NOT HURT, AND THERE IS NO DROWNING OR CRUSHING. PITS STILL KILL",
    "HOLD Y IN THE AIR TO KEEP RISING",
    "GO STRAIGHT TO ANY STAGE OF THE GAME",
};
static int sLastExt = -1;

static void DrawExtrasTab()
{
    const u32 good = Rgb(110, 220, 130), dim = T().dim;
    for (int i = 0; i < EXT_COUNT; ++i) {
        float x, y;
        OptRect(i, &x, &y);
        const bool pressed = PressedLook(i);
        const int tint     = i + i / 2;
        Panel(x, y, 0.3f, OPT_W, OPT_H, pressed ? T().pressEdge : CellEdge(tint), pressed ? T().pressFill : CellFill(tint), 1);
        if (!T().cut)
            C2D_DrawRectSolid(x + 1, y + 1, 0.32f, 148, 1, CellLine(tint));
        const bool on   = i == EXT_IMMORTAL ? Port::immortal : i == EXT_AIRJUMP ? Port::airJump : false;
        const char *val = i == EXT_STAGES ? "OPEN" : on ? "ON" : "OFF";
        Text(Tr(kExtName[i]), x + 7, y + 3, 0.42f, T().text, 0, 0.33f);
        Text(Tr(val), x + 7, y + 15, 0.5f, i == EXT_STAGES ? T().accent : on ? good : dim, 0, 0.33f);
    }
    if (sLastExt >= 0)
        Text(Tr(kExtHelp[sLastExt]), 12, HEADER_H + 8 + (EXT_COUNT + 1) / 2 * OPT_PITCH + 4, 0.4f, Rgb(240, 200, 80), C2D_WordWrap, 0.33f, W - 24);
}

static int ExtrasHit(int px, int py)
{
    for (int i = 0; i < EXT_COUNT; ++i) {
        float x, y;
        OptRect(i, &x, &y);
        if (Inside(px, py, x, y, OPT_W, OPT_H))
            return i;
    }
    return -1;
}

static void ExtrasTap(int i)
{
    switch (i) {
        case EXT_IMMORTAL: Port::immortal = !Port::immortal; break;
        case EXT_AIRJUMP: Port::airJump = !Port::airJump; break;
        case EXT_STAGES:
            sPick       = 1;
            sPickScroll = 0;
            break;
        default: return;
    }
    sLastExt = i;
}

// ---------------------------------------------------------------- the ripple, the frame

// The element a hit stands for, where the ripple has one (cells, the stage list's rows, the information box's OK)
static bool RippleRect(int hit, float *x, float *y, float *w, float *h)
{
    if (hit < 0)
        return false;
    *w = OPT_W, *h = OPT_H;
    if (sInfo.open) {
        if (hit >= sInfo.buttons)
            return false;
        InfoButtonRect(hit, x, y, w, h);
        return true;
    }
    if (Port::tab == TAB_OPTIONS && !sThemeOpen) {
        const int cell = hit >= OPT_INFO && hit < OPT_INFO + OPT_COUNT ? hit - OPT_INFO : hit;
        if (cell < 0 || cell >= OPT_COUNT)
            return false;
        OptRect(cell, x, y);
        return true;
    }
    if (Port::tab == TAB_EXTRAS && !sPick && hit < EXT_COUNT) {
        OptRect(hit, x, y);
        return true;
    }
    if (Port::tab == TAB_EXTRAS && sPick && hit >= 300 && hit < 300 + PickCount()) {
        PickRowRect(hit - 300, x, y);
        *w = PICK_W, *h = PICK_ROW - 4;
        return true;
    }
    return false;
}

static void StartRipple(int hit, int tx, int ty)
{
    float x, y, w, h;
    if (!RippleRect(hit, &x, &y, &w, &h))
        return;
    sRipple = { true, hit, x, y, w, h, (float)tx, (float)ty, Now(), 0 };
}

static void DrawRipple()
{
    if (!sRipple.on)
        return;
    const u64 now = Now();
    const float t = (float)(now - sRipple.start) / 220.0f;
    const float g = t >= 1 ? 1 : 1 - (1 - t) * (1 - t) * (1 - t); // fast, then easing in
    float fade    = 1;
    if (sRipple.released) {
        fade = 1 - (float)(now - sRipple.released) / 180.0f;
        if (fade <= 0) {
            sRipple.on = false;
            return;
        }
    }
    const float x = sRipple.x, y = sRipple.y, w = sRipple.w, h = sRipple.h, tx = sRipple.tx, ty = sRipple.ty;
    // As far as the farthest corner, so the disc ends up covering the whole element
    const float fx = tx - x > x + w - tx ? tx - x : x + w - tx, fy = ty - y > y + h - ty ? ty - y : y + h - ty;
    const float r  = sqrtf(fx * fx + fy * fy) * g;
    const u32 col  = C2D_Color32(255, 255, 255, (uint8)(95 * fade));
    const float c  = T().cut ? (h * 0.4f < 10 ? h * 0.4f : 10) : 0; // the cut corner (Panel)
    for (float yy = y; yy < y + h; yy += 0.5f) { // half-pixel rows: the GamePad has twice the 3DS's
        const float dy = yy + 0.25f - ty;
        if (dy > r || dy < -r)
            continue;
        const float half = sqrtf(r * r - dy * dy);
        float x0 = tx - half, x1 = tx + half;
        const float right = c > 0 && yy < y + c ? x + w - c + (yy - y) : x + w;
        if (x0 < x)
            x0 = x;
        if (x1 > right)
            x1 = right;
        if (x1 > x0)
            C2D_DrawRectSolid(x0, yy, 0.97f, x1 - x0, 0.5f, col);
    }
}

static void Draw()
{
    UiDraw::UseGameFont(Port::gameFont);
    if (!UiDraw::Begin(T().bg))
        return;
    DrawBackdrop(HEADER_H);
    switch (Port::tab) {
        case TAB_OPTIONS: DrawOptionsTab(); break;
        case TAB_ACH: DrawAchievementsTab(); break;
        case TAB_EXTRAS:
            if (sPick)
                DrawStagePicker();
            else
                DrawExtrasTab();
            break;
        default: DrawGameTab(); break;
    }
    DrawTabBar();
    DrawInfoBox();
    DrawRipple();
    DrawAchToast();
    UiDraw::End();
}

// ---------------------------------------------------------------- touches

// The finger as SDL last reported it, in the 320x240 screen's pixels
static bool sFingerDown;
static int sFingerX, sFingerY;
static bool sTestTouch; // TestTouch drives the finger: SDL's touches are not read
// The finger as SDL last reported it, whatever the mode, as of the end of a frame's events: some SDL versions send a
// finger up and down again on every poll while the screen is touched, so a touch is told from the next one by frames
static bool sRawDown;
static float sRawX, sRawY; // 0..1 across the GamePad
// MIRROR: the hold that brings this screen back
static u64 sHoldSince;
static float sHoldX, sHoldY;
static bool sHoldSwallow; // the hold switched back: the rest of that touch is ours, until the finger leaves

static void FingerTo(float nx, float ny)
{
    sFingerX = (int)(nx * (UiDraw::OUT_W / (float)UiDraw::K) - UiDraw::UI_OX);
    sFingerY = (int)(ny * H);
}

bool TakeEvent(const SDL_Event &e)
{
    if (!sReady || sTestTouch)
        return false;
    switch (e.type) {
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP: {
            const bool down = e.type != SDL_FINGERUP;
            sRawDown        = down;
            sRawX = e.tfinger.x, sRawY = e.tfinger.y;
            if (Port::gamepad == 1) // MIRROR: the game's touch (Update watches for the hold)
                return false;
            if (Port::gamepad == 2) // OFF: nobody's but the hold's
                return true;
            if (sHoldSwallow) // Update lets go once a frame ends with the finger up
                return true;
            sFingerDown = down;
            FingerTo(e.tfinger.x, e.tfinger.y);
            return true;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEMOTION:
            // The touch screen's own mouse events: the game's touch input on this screen goes to the UI
            return Port::gamepad != 1 && (e.type == SDL_MOUSEMOTION ? e.motion.which : e.button.which) == SDL_TOUCH_MOUSEID;
        case SDL_CONTROLLERBUTTONDOWN:
            // The right stick pressed (the game has no use for it): this screen <-> MIRROR (from OFF: this screen). OFF only
            // from the menus (players asked for it: R3 reaching OFF got in the way)
            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_RIGHTSTICK)
                SetMode(Port::gamepad == 0 ? 1 : 0);
            return false;
        default: return false;
    }
}

void TestTouch(int x, int y, bool held)
{
    sTestTouch  = true;
    sFingerDown = held;
    if (held)
        sFingerX = x, sFingerY = y;
}

void TestSetTab(int tab)
{
    Port::tab = tab;
    sDirty    = true;
}

// ---------------------------------------------------------------- the frame

bool ShowsUi() { return sReady && Port::gamepad == 0; }

static void Update()
{
    PollItems(); // every frame, whatever the tab: a box opened while another tab is open still shows
    PollAchievements();
    if (!TabShown(Port::tab)) { // EXTRAS turned off: back to GAME
        Port::tab = TAB_GAME;
        sPick     = 0;
        sDirty    = true;
    }

    // MIRROR and OFF: only the hold that switches back: the finger down at the end of every frame for a second, without
    // moving
    if (sHoldSwallow && !sRawDown)
        sHoldSwallow = false;
    if (Port::gamepad != 0) {
        if (!sRawDown)
            sHoldSince = 0;
        else if (!sHoldSince || fabsf(sRawX - sHoldX) > 0.03f || fabsf(sRawY - sHoldY) > 0.05f) {
            sHoldSince = Now();
            sHoldX = sRawX, sHoldY = sRawY;
        }
        if (sHoldSince && Now() - sHoldSince >= 1000) {
            sHoldSince   = 0;
            sHoldSwallow = true;
            sFingerDown  = false;
            SetMode(0);
        }
        return;
    }

    static bool wasDown;
    u32 held = sFingerDown ? KEY_TOUCH : 0, down = sFingerDown && !wasDown ? KEY_TOUCH : 0;
    wasDown = sFingerDown;
    touchPosition t = { sFingerX, sFingerY };

    // ACHIEVEMENTS handles its own touches (a drag scrolls, a release opens), except on the tab bar and under the box
    const bool achTab = Port::tab == TAB_ACH && !sInfo.open && !((down & KEY_TOUCH) && t.py < HEADER_H);
    const int achHit  = achTab ? AchInput(held, down, t) : -1;
    // The STAGES list, the same way (its own touches but the tab bar's)
    const bool pickOpen = Port::tab == TAB_EXTRAS && sPick && !sInfo.open && !((down & KEY_TOUCH) && t.py < HEADER_H);
    const int pickHit   = pickOpen ? PickInput(held, down, t) : -1;
    int hit             = -1;
    if (held & KEY_TOUCH) {
        if (sInfo.open)
            hit = InfoHit(t.px, t.py); // the information box takes every touch
        else if ((down & KEY_TOUCH) && t.py < HEADER_H) {
            // The tab bar
            int tabs[TAB_MAX];
            const int tabCount = ShownTabs(tabs);
            for (int i = 0; i < tabCount; ++i) {
                float x, y;
                TabRect(i, &x, &y);
                if (t.px >= x && t.px < x + TAB_W && t.py >= y && t.py < y + TAB_H && Port::tab != tabs[i]) {
                    Port::tab  = tabs[i];
                    sLastExt   = -1;
                    sThemeOpen = false;
                    SaveAll();
                    sDirty = true;
                }
            }
        }
        else if (pickOpen)
            ; // PickInput took it
        else if (Port::tab == TAB_OPTIONS && sThemeOpen)
            hit = ThemeListHit(t.px, t.py);
        else if (Port::tab == TAB_OPTIONS) {
            for (int i = 0; i < OPT_COUNT; ++i) {
                float x, y;
                OptRect(i, &x, &y);
                if (t.px >= x && t.px < x + OPT_W && t.py >= y && t.py < y + OPT_H)
                    hit = i;
            }
            if (InfoUnder(t.px, t.py) >= 0)
                hit = OPT_INFO + InfoUnder(t.px, t.py);
        }
        else if (Port::tab == TAB_EXTRAS)
            hit = ExtrasHit(t.px, t.py);
    }
    if ((down & KEY_TOUCH) && hit >= 0) {
        if (sInfo.open) { // a button: OK or a choice
            sInfo.open = false;
            if (sInfo.actions[hit])
                sInfo.actions[hit]();
        }
        else if (achTab)
            ; // AchInput acted already
        else if (Port::tab == TAB_EXTRAS)
            ExtrasTap(hit);
        else if (Port::tab == TAB_OPTIONS)
            TapOption(hit);
        SaveAll();
        sDirty = true;
    }
    if (achTab)
        hit = achHit;
    if (pickOpen)
        hit = pickHit;
    if (hit >= 0 && hit != sPressed && (held & KEY_TOUCH))
        StartRipple(hit, t.px, t.py);
    if (sRipple.on && !sRipple.released && (hit != sRipple.hit || !(held & KEY_TOUCH)))
        sRipple.released = Now();
    if (hit != sPressed) {
        sPressed = hit;
        sDirty   = true;
    }
    if (sRipple.on)
        sDirty = true; // a frame of the animation each pass while it runs
}

// SDL_HINT_WIIU_DRC_WINDOW as last set: on, the TV's window neither draws on the GamePad nor swaps, and this one does
static bool sDrcHint;

static void SetDrcHint(bool on)
{
    SDL_SetHint(SDL_HINT_WIIU_DRC_WINDOW, on ? "1" : "0");
    sDrcHint = on;
}

// OFF turns the GamePad's display off (VPAD_LCD_OFF), which stays off until told otherwise: it is turned back on for
// the other modes, for the HOME menu and the system (the app in the background) and when the game ends.
static bool sLcdOff, sInBackground;

static void ApplyLcd()
{
    const bool off = sReady && Port::gamepad == 2 && !sInBackground;
    // The GamePad's speaker only while it mirrors the game (or without this screen): its own screen shows the status
    // and the sound stays on the TV, which saves the GamePad's battery (SDL_HINT_WIIU_DRC_AUDIO)
    const bool sound = !sReady || Port::gamepad == 1 || sInBackground;
    static int sSound = -1;
    if ((int)sound != sSound) {
        SDL_SetHint("SDL_WIIU_DRC_AUDIO", sound ? "1" : "0");
        sSound = sound;
    }
    if (off == sLcdOff)
        return;
#if RETRO_PLATFORM == RETRO_WIIU
    VPADSetLcdMode(VPAD_CHAN_0, off ? VPAD_LCD_OFF : VPAD_LCD_ON);
#endif
    sLcdOff = off;
}

#if RETRO_PLATFORM == RETRO_WIIU
static uint32_t OnForegroundRelease(void *)
{
    sInBackground = true;
    ApplyLcd();
    return 0;
}

static uint32_t OnForegroundAcquire(void *)
{
    sInBackground = false;
    ApplyLcd();
    return 0;
}
#endif

// OPTIONS > GAMEPAD, the right stick and the hold: 0 this screen, 1 MIRROR, 2 OFF
void SetMode(int mode)
{
    if (mode < 0 || mode > 2 || mode == Port::gamepad)
        return;
    Port::gamepad = mode;
    sInfo.open    = false;
    sThemeOpen    = false;
    SaveAll();
    ApplyLcd();
    sDirty = true;
}

// For SELECT's menu on the TV (TvMenu.cpp), which shows what this screen keeps
void AchDate(int i, char *out, unsigned cap)
{
    if (i < 0 || i >= AchCount()) {
        if (cap)
            out[0] = 0;
        return;
    }
    AchDateText(i, out, cap);
}

int RecentItems(int *types, int max)
{
    PortGameInfo gi;
    PortGame_GetInfo(&gi);
    ExpireItems(gi);
    int n = 0;
    for (; n < sItemCount && n < max; ++n)
        types[n] = sItems[n].type;
    return n;
}

void Changed() { sDirty = true; }

void Frame()
{
    if (!sReady)
        return;
    Port::ApplyExtras();
    Update();
    ApplyLcd();
    const int mode = Port::gamepad;
    if (mode != 1) {
        // The touch screen is not the game's: the game must see no touch. A touch the game saw before (MIRROR, or the
        // hold that left it) ends with a release this screen takes, so the game's touch stayed down, and the game's
        // menus, which ignore the buttons while a touch is down, stopped answering them.
        for (int32 t = 0; t < 0x10; ++t)
            touchInfo.down[t] = false;
        touchInfo.count = 0;
    }
    if (sDrcHint) { // the TV's present of this frame left the GamePad and the swap to this window
        if (mode == 0) {
            // GAME in a stage: every frame (the time's hundredths); otherwise on a change and four times a second
            const u64 now     = Now();
            const bool moving = Port::tab == TAB_GAME && (sceneInfo.state & 3) == ENGINESTATE_REGULAR;
            if (sDirty || moving || sToastAch >= 0 || now - sLastDraw >= 250) {
                Draw();
                sLastDraw = now;
                sDirty    = false;
            }
            UiDraw::Present();
        }
        else if (mode == 1 && RenderDevice::DrawGameOn(sRenderer)) // MIRROR: the game, drawn for the GamePad's 854x480
            SDL_RenderPresent(sRenderer);
        else { // OFF (the display is off; black if it cannot be), or a frame MIRROR could not draw
            SDL_SetRenderDrawColor(sRenderer, 0, 0, 0, 0xFF);
            SDL_RenderClear(sRenderer);
            SDL_RenderPresent(sRenderer);
        }
    }
    // From the next frame on. MIRROR draws the game's screens itself; a video or a picture (no screens) it leaves to the
    // TV's window, which then draws on both screens and swaps them, as before this screen.
    const bool drc = mode != 1 || videoSettings.screenCount >= 1;
    if (drc != sDrcHint) {
        SetDrcHint(drc);
        sDirty = true;
    }
}

// ---------------------------------------------------------------- setup

bool MakeWindow()
{
#if RETRO_PLATFORM == RETRO_WIIU
    sWindow = SDL_CreateWindow("GamePad", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, UiDraw::OUT_W, UiDraw::OUT_H,
                               SDL_WINDOW_WIIU_GAMEPAD_ONLY | SDL_WINDOW_SHOWN);
    if (!sWindow)
        PrintLog(PRINT_NORMAL, "GamePad UI: no window (%s)", SDL_GetError());
    return sWindow != NULL;
#else
    return false;
#endif
}

bool InitWith(SDL_Renderer *renderer, const void *ttf, unsigned ttfSize)
{
    Port::Load();
    if (!UiDraw::Init(renderer, ttf, ttfSize))
        return false;
    sReady = true;
    sDirty = true;
    return true;
}

bool Init()
{
    if (!sWindow)
        return false;
    // The same V-sync as the TV's renderer (SDL_HINT_RENDER_VSYNC, set by RenderDevice::Init): the Wii U's swap
    // interval is one for the whole console, and the renderer made last sets it.
    sRenderer = SDL_CreateRenderer(sWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE);
    if (!sRenderer) {
        PrintLog(PRINT_NORMAL, "GamePad UI: no renderer (%s)", SDL_GetError());
        SDL_DestroyWindow(sWindow);
        sWindow = NULL;
        return false;
    }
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
    if (!InitWith(sRenderer, ttf, size)) {
        Shutdown();
        return false;
    }
#if RETRO_PLATFORM == RETRO_WIIU
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, OnForegroundRelease, NULL, 101);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, OnForegroundAcquire, NULL, 101);
#endif
    ApplyLcd();
    PrintLog(PRINT_NORMAL, "GamePad UI: up");
    return true;
}

void Shutdown()
{
    SetDrcHint(false);
    sReady = false;
    ApplyLcd(); // the display back on
    UiDraw::Shutdown();
    if (sRenderer)
        SDL_DestroyRenderer(sRenderer);
    if (sWindow)
        SDL_DestroyWindow(sWindow);
    sRenderer = NULL;
    sWindow   = NULL;
}

} // namespace GamepadUi

#endif

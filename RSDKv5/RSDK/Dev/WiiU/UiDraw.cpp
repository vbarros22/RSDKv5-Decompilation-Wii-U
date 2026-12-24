#include "RSDK/Core/RetroEngine.hpp"
#include "RSDK/Dev/WiiU/UiDraw.hpp"

#if RETRO_USE_GAMEPAD_UI

#include "RSDK/Dev/WiiU/UiFont.hpp"
#include "RSDK/Dev/WiiU/TvMenu.hpp"

#include <math.h>
#include <string.h>
#include <unordered_map>
#include <vector>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_vorbis/stb_truetype.h"

namespace UiDraw
{

// ---------------------------------------------------------------- state

static SDL_Renderer *sRenderer;
static SDL_Texture *sTarget;   // the UI's picture (OUT_W x OUT_H)
static bool sHaveFrame;        // the target holds a finished picture
static float sOriginX = UI_OX; // UI pixels added to every x

// Our textures (MakeTexture): the pixels are kept, so a texture is made again if it has to be
struct OwnTexture {
    SDL_Texture *tex;
    std::vector<uint32_t> pixels; // SDL_PIXELFORMAT_RGBA8888, made from UiColor32
    int w, h;
};
static std::vector<OwnTexture> sTextures;

// ---------------------------------------------------------------- the glyph atlas
// The font's glyphs, rasterised at the size they are drawn at (texture pixels), on shelves in one texture; a white
// block at its top left is what the solid shapes sample, so shapes and text share one batch. Full: it starts over.

enum { ATLAS_W = 1024, ATLAS_H = 512, WHITE = 4 };
static SDL_Texture *sAtlas;
static std::vector<uint32_t> sAtlasPixels;
static int sShelfX, sShelfY, sShelfH;
static int sDirtyY0 = ATLAS_H, sDirtyY1; // rows to send to the texture
static stbtt_fontinfo sFont;
static bool sHaveFont;

struct Glyph {
    int16_t x, y, w, h;   // in the atlas
    int16_t ox, oy;       // from the pen on the baseline to the bitmap's top left
    float advance;        // texture pixels
};
static std::unordered_map<uint32_t, Glyph> sGlyphs; // key: codepoint << 8 | pixel size

static void Flush();

static void AtlasReset()
{
    sGlyphs.clear();
    std::fill(sAtlasPixels.begin(), sAtlasPixels.end(), 0u);
    for (int y = 0; y < WHITE; ++y)
        for (int x = 0; x < WHITE; ++x)
            sAtlasPixels[y * ATLAS_W + x] = 0xFFFFFFFFu;
    sShelfX  = WHITE + 1;
    sShelfY  = 0;
    sShelfH  = WHITE;
    sDirtyY0 = 0;
    sDirtyY1 = ATLAS_H;
}

static uint32_t Utf8Next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c             = *p++;
    int extra              = 0;
    if (c >= 0xF0)
        c &= 0x07, extra = 3;
    else if (c >= 0xE0)
        c &= 0x0F, extra = 2;
    else if (c >= 0xC0)
        c &= 0x1F, extra = 1;
    for (; extra > 0 && (*p & 0xC0) == 0x80; --extra)
        c = (c << 6) | (*p++ & 0x3F);
    *s = (const char *)p;
    return c;
}

// The glyph of `cp` at `px` texture pixels to the em, rasterised now if it is new.
static const Glyph &GetGlyph(uint32_t cp, int px)
{
    const uint32_t key = (cp << 8) | (uint32_t)(px & 0xFF);
    auto it            = sGlyphs.find(key);
    if (it != sGlyphs.end())
        return it->second;

    Glyph g = {};
    const float scale = stbtt_ScaleForMappingEmToPixels(&sFont, (float)px);
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&sFont, (int)cp, &adv, &lsb);
    g.advance = adv * scale;
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&sFont, (int)cp, scale, scale, &x0, &y0, &x1, &y1);
    const int w = x1 - x0, h = y1 - y0;
    if (w > 0 && h > 0 && w < ATLAS_W && h < ATLAS_H) {
        if (sShelfX + w + 1 > ATLAS_W) { // the next shelf
            sShelfX = 0;
            sShelfY += sShelfH + 1;
            sShelfH = 0;
        }
        if (sShelfY + h > ATLAS_H) { // full: what is queued is drawn with the old glyphs, then it starts over
            Flush();
            AtlasReset();
            return GetGlyph(cp, px);
        }
        static std::vector<unsigned char> bits;
        bits.resize((size_t)w * h);
        stbtt_MakeCodepointBitmap(&sFont, bits.data(), w, h, w, scale, scale, (int)cp);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const unsigned a = bits[y * w + x];
                sAtlasPixels[(sShelfY + y) * ATLAS_W + sShelfX + x] = a ? (0xFFFFFF00u | a) : 0;
            }
        g.x = (int16_t)sShelfX, g.y = (int16_t)sShelfY, g.w = (int16_t)w, g.h = (int16_t)h;
        g.ox = (int16_t)x0, g.oy = (int16_t)y0;
        if (sShelfY < sDirtyY0)
            sDirtyY0 = sShelfY;
        if (sShelfY + h > sDirtyY1)
            sDirtyY1 = sShelfY + h;
        sShelfX += w + 1;
        if (h > sShelfH)
            sShelfH = h;
    }
    return sGlyphs.emplace(key, g).first->second;
}

static void AtlasUpload()
{
    if (!sAtlas || sDirtyY1 <= sDirtyY0)
        return;
    SDL_Rect r = { 0, sDirtyY0, ATLAS_W, sDirtyY1 - sDirtyY0 };
    SDL_UpdateTexture(sAtlas, &r, &sAtlasPixels[(size_t)sDirtyY0 * ATLAS_W], ATLAS_W * 4);
    sDirtyY0 = ATLAS_H;
    sDirtyY1 = 0;
}

// ---------------------------------------------------------------- the batch

static std::vector<SDL_Vertex> sVerts;
static SDL_Texture *sBatchTex;

static void Flush()
{
    if (sVerts.empty())
        return;
    if (sBatchTex == sAtlas)
        AtlasUpload();
    SDL_RenderGeometry(sRenderer, sBatchTex, sVerts.data(), (int)sVerts.size(), NULL, 0);
    sVerts.clear();
}

static void UseTexture(SDL_Texture *tex)
{
    if (tex != sBatchTex) {
        Flush();
        sBatchTex = tex;
    }
}

static inline SDL_Color Col(uint32_t c) { return SDL_Color{ (Uint8)(c & 0xFF), (Uint8)((c >> 8) & 0xFF), (Uint8)((c >> 16) & 0xFF), (Uint8)(c >> 24) }; }

static inline void Vert(float x, float y, SDL_Color c, float u, float v)
{
    SDL_Vertex vx;
    vx.position.x  = x;
    vx.position.y  = y;
    vx.color       = c;
    vx.tex_coord.x = u;
    vx.tex_coord.y = v;
    sVerts.push_back(vx);
}

// A quad in texture pixels, its texture coordinates (0..1) and one colour
static void Quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, SDL_Color c)
{
    Vert(x0, y0, c, u0, v0);
    Vert(x1, y0, c, u1, v0);
    Vert(x1, y1, c, u1, v1);
    Vert(x0, y0, c, u0, v0);
    Vert(x1, y1, c, u1, v1);
    Vert(x0, y1, c, u0, v1);
}

static const float kWhiteU = (WHITE / 2.0f) / ATLAS_W, kWhiteV = (WHITE / 2.0f) / ATLAS_H;

static inline float TX(float x) { return (sOriginX + x) * K; }
static inline float TY(float y) { return y * K; }

// ---------------------------------------------------------------- setup, frames

bool Init(SDL_Renderer *renderer, const void *ttf, unsigned ttfSize)
{
    sRenderer = renderer;
    sTarget   = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, OUT_W, OUT_H);
    sAtlas    = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, ATLAS_W, ATLAS_H);
    if (!sTarget || !sAtlas) {
        RSDK::PrintLog(RSDK::PRINT_NORMAL, "GamePad UI: no texture (%s)", SDL_GetError());
        Shutdown();
        return false;
    }
    SDL_SetTextureBlendMode(sAtlas, SDL_BLENDMODE_BLEND);
    SDL_SetTextureBlendMode(sTarget, SDL_BLENDMODE_NONE);
    sAtlasPixels.assign((size_t)ATLAS_W * ATLAS_H, 0u);
    AtlasReset();
    sHaveFont = ttf && stbtt_InitFont(&sFont, (const unsigned char *)ttf, stbtt_GetFontOffsetForIndex((const unsigned char *)ttf, 0));
    RSDK::PrintLog(RSDK::PRINT_NORMAL, "GamePad UI: font %s (%u bytes)", sHaveFont ? "ready" : "MISSING, bitmap font", ttfSize);
    for (OwnTexture &t : sTextures)
        if (!t.tex) {
            t.tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, t.w, t.h);
            if (t.tex) {
                SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_BLEND);
                SDL_UpdateTexture(t.tex, NULL, t.pixels.data(), t.w * 4);
            }
        }
    return true;
}

void Shutdown()
{
    for (OwnTexture &t : sTextures)
        if (t.tex) {
            SDL_DestroyTexture(t.tex);
            t.tex = NULL;
        }
    if (sAtlas)
        SDL_DestroyTexture(sAtlas);
    if (sTarget)
        SDL_DestroyTexture(sTarget);
    sAtlas = sTarget = NULL;
    sRenderer        = NULL;
    sHaveFrame       = false;
}

bool Begin(uint32_t clear)
{
    if (!sRenderer || !sTarget)
        return false;
    if (SDL_SetRenderTarget(sRenderer, sTarget) != 0)
        return false;
    const SDL_Color c = Col(clear);
    SDL_SetRenderDrawColor(sRenderer, c.r, c.g, c.b, 0xFF);
    SDL_RenderClear(sRenderer);
    sVerts.clear();
    sBatchTex = NULL;
    sOriginX  = UI_OX;
    return true;
}

void End()
{
    Flush();
    SDL_SetRenderTarget(sRenderer, NULL);
    sHaveFrame = true;
}

void Present()
{
    if (!sRenderer)
        return;
    SDL_SetRenderDrawColor(sRenderer, 0, 0, 0, 0xFF);
    SDL_RenderClear(sRenderer);
    if (sHaveFrame)
        SDL_RenderCopy(sRenderer, sTarget, NULL, NULL);
    SDL_RenderPresent(sRenderer);
}

void SetOrigin(float x) { sOriginX = x; }
void ResetOrigin() { sOriginX = UI_OX; }

// ---------------------------------------------------------------- shapes

void Rect(float x, float y, float w, float h, uint32_t color)
{
    if (w <= 0 || h <= 0 || !(color >> 24))
        return;
    UseTexture(sAtlas);
    Quad(TX(x), TY(y), TX(x + w), TY(y + h), kWhiteU, kWhiteV, kWhiteU, kWhiteV, Col(color));
}

void Triangle(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2, uint32_t c2)
{
    UseTexture(sAtlas);
    Vert(TX(x0), TY(y0), Col(c0), kWhiteU, kWhiteV);
    Vert(TX(x1), TY(y1), Col(c1), kWhiteU, kWhiteV);
    Vert(TX(x2), TY(y2), Col(c2), kWhiteU, kWhiteV);
}

// ---------------------------------------------------------------- pictures

int MakeTexture(const uint32_t *pixels, int w, int h)
{
    OwnTexture t;
    t.tex = NULL;
    t.w = w, t.h = h;
    t.pixels.resize((size_t)w * h);
    for (size_t i = 0; i < t.pixels.size(); ++i) { // UiColor32 -> RGBA8888 (a number, so the same on either byte order)
        const uint32_t c = pixels[i];
        t.pixels[i]      = ((c & 0xFF) << 24) | (((c >> 8) & 0xFF) << 16) | (((c >> 16) & 0xFF) << 8) | (c >> 24);
    }
    if (sRenderer) {
        t.tex = SDL_CreateTexture(sRenderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (!t.tex)
            return -1;
        SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_BLEND);
        SDL_UpdateTexture(t.tex, NULL, t.pixels.data(), w * 4);
    }
    sTextures.push_back(std::move(t));
    return (int)sTextures.size() - 1;
}

void DrawImage(const Image &img, float x, float y, float sx, float sy)
{
    if (img.tex < 0 || img.tex >= (int)sTextures.size() || !sTextures[img.tex].tex || img.w <= 0 || img.h <= 0)
        return;
    const OwnTexture &t = sTextures[img.tex];
    UseTexture(t.tex);
    Quad(TX(x), TY(y), TX(x + img.w * sx), TY(y + img.h * sy), img.x / (float)t.w, img.y / (float)t.h, (img.x + img.w) / (float)t.w,
         (img.y + img.h) / (float)t.h, SDL_Color{ 255, 255, 255, 255 });
}

// ---------------------------------------------------------------- text
// The 3DS system font at scale 1: a 30 pixel line, the baseline 25 pixels down, capitals ~19 pixels tall. The console's
// font is drawn at an em of 27 pixels for that, which puts its capitals at about the same height.

enum { LINE = 30, BASELINE = 25, EM = 27 };

float LineHeight(float scale) { return LINE * scale; }

static int PixelSize(float scale)
{
    int px = (int)(EM * scale * K + 0.5f);
    return px < 4 ? 4 : px > 255 ? 255 : px;
}

// ---- the game's own letters (OPTIONS > FONT: GAME, shared with the TV menu): UI/SmallFont.bin's, which TvMenu copies at
// boot, in a texture of ours, drawn at whole multiples of their pixels so that they stay sharp. What they lack (accents,
// Japanese) comes from the console's font.
struct GameLetterAt {
    int16_t x, y, w, h, py;
    bool has, ink; // in the set; with pixels (a space has none)
};
static GameLetterAt sGame[95];
static int sGameTex = -1, sGameCap = 8;
static bool sGameOn, sGameTried;

static void BuildGameLetters()
{
    sGameTried = true;
    enum { TW = 512, TH = 128 };
    static std::vector<uint32_t> px;
    px.assign((size_t)TW * TH, 0);
    int x = 0, y = 0, rowH = 0, n = 0;
    for (int c = 32; c < 127; ++c) {
        GameLetterAt &g = sGame[c - 32];
        const uint32_t *pix;
        int w, h, py;
        if (!TvMenu::GameLetter(c, &pix, &w, &h, &py))
            continue;
        g.has = true, g.w = (int16_t)w, g.h = (int16_t)h, g.py = (int16_t)py;
        if (!pix || w <= 0 || h <= 0) {
            if (g.w <= 0)
                g.w = 4;
            continue;
        }
        if (x + w + 1 > TW)
            x = 0, y += rowH + 1, rowH = 0;
        if (y + h > TH)
            break;
        for (int j = 0; j < h; ++j)
            memcpy(&px[(size_t)(y + j) * TW + x], pix + j * w, (size_t)w * 4);
        g.x = (int16_t)x, g.y = (int16_t)y, g.ink = true;
        x += w + 1;
        rowH = h > rowH ? h : rowH;
        ++n;
    }
    if (n < 60)
        return;
    if (sGame['H' - 32].ink)
        sGameCap = sGame['H' - 32].h;
    sGameTex = MakeTexture(px.data(), TW, TH);
    if (sGameTex >= 0 && sTextures[sGameTex].tex)
        SDL_SetTextureScaleMode(sTextures[sGameTex].tex, SDL_ScaleModeNearest);
}

void UseGameFont(bool on)
{
    if (on && !sGameTried && sRenderer)
        BuildGameLetters();
    sGameOn = on && sGameTex >= 0;
}

static const GameLetterAt *GameLetterOf(uint32_t cp) { return sGameOn && cp >= 32 && cp < 127 && sGame[cp - 32].has ? &sGame[cp - 32] : NULL; }
// Texture pixels a letter's pixel takes: its capitals about as tall as the console font's (19 UI pixels at scale 1)
static int GameScale(float scale)
{
    const int s = (int)(19.0f * scale * K / sGameCap + 0.5f);
    return s < 1 ? 1 : s;
}
static float GameAdvance(const GameLetterAt &g, int s) { return (g.ink ? g.w : 4) * (float)s; }

// The width of the codepoints [s, e) at `scale`, in UI pixels
static float RunWidth(const char *s, const char *e, float scale)
{
    if (!sHaveFont) {
        unsigned n = 0;
        while (s < e) {
            Utf8Next(&s);
            ++n;
        }
        return n * UiFont::ADVANCE * (LINE * scale / 9.0f);
    }
    const int px = PixelSize(scale), gs = GameScale(scale);
    float w      = 0;
    while (s < e) {
        const uint32_t cp = Utf8Next(&s);
        if (const GameLetterAt *g = GameLetterOf(cp))
            w += GameAdvance(*g, gs);
        else
            w += GetGlyph(cp, px).advance;
    }
    return w / K;
}

// Splits `s` into lines (at '\n', and with WORD_WRAP at the last space before wrapW): calls line(start, end, width).
template <typename Line> static void Lines(const char *s, float scale, unsigned flags, float wrapW, Line line)
{
    const bool wrap = (flags & WORD_WRAP) && wrapW > 0;
    while (true) {
        const char *end = s;
        while (*end && *end != '\n')
            ++end;
        const char *start = s;
        if (wrap) {
            // Words onto the line while they fit; a word wider than the line goes alone
            const char *cut = start;
            const char *p   = start;
            while (p < end) {
                const char *we = p;
                while (we < end && *we != ' ')
                    ++we;
                if (cut != start && RunWidth(start, we, scale) > wrapW)
                    break;
                cut = we;
                p   = we;
                while (p < end && *p == ' ')
                    ++p;
            }
            if (cut < end && cut != start) {
                line(start, cut, RunWidth(start, cut, scale));
                s = cut;
                while (*s == ' ')
                    ++s;
                continue;
            }
        }
        line(start, end, RunWidth(start, end, scale));
        if (!*end)
            return;
        s = end + 1;
    }
}

static void DrawRun(const char *s, const char *e, float x, float y, float scale, uint32_t color)
{
    const SDL_Color c = Col(color);
    UseTexture(sAtlas);
    if (!sHaveFont) {
        const float px = LINE * scale / 9.0f; // 7 rows of glyph and two of gap to the line
        float cx       = x;
        while (s < e) {
            const uint32_t cp = Utf8Next(&s);
            char one[2]       = { (char)(cp < 128 ? cp : '?'), 0 };
            UiFont::Runs(one, 0, 0, [&](int gx, int gy, int gw) {
                Quad(TX(cx + gx * px), TY(y + (1 + gy) * px), TX(cx + (gx + gw) * px), TY(y + (2 + gy) * px), kWhiteU, kWhiteV, kWhiteU,
                     kWhiteV, c);
            });
            cx += UiFont::ADVANCE * px;
        }
        return;
    }
    const int px = PixelSize(scale), gs = GameScale(scale);
    float pen    = floorf(TX(x) + 0.5f);
    const float base = floorf(TY(y + BASELINE * scale) + 0.5f);
    const float mid  = floorf(TY(y + (BASELINE - 9.5f) * scale) + 0.5f); // the capitals' middle
    while (s < e) {
        const uint32_t cp = Utf8Next(&s);
        if (const GameLetterAt *gl = GameLetterOf(cp)) {
            if (gl->ink) {
                const OwnTexture &t = sTextures[sGameTex];
                UseTexture(t.tex);
                const float top = mid + gl->py * gs;
                Quad(pen, top, pen + gl->w * gs, top + gl->h * gs, gl->x / (float)t.w, gl->y / (float)t.h, (gl->x + gl->w) / (float)t.w,
                     (gl->y + gl->h) / (float)t.h, c);
                UseTexture(sAtlas);
            }
            pen += GameAdvance(*gl, gs);
            continue;
        }
        const Glyph &g = GetGlyph(cp, px);
        if (g.w > 0) {
            const float gx = floorf(pen + g.ox + 0.5f), gy = base + g.oy;
            Quad(gx, gy, gx + g.w, gy + g.h, g.x / (float)ATLAS_W, g.y / (float)ATLAS_H, (g.x + g.w) / (float)ATLAS_W,
                 (g.y + g.h) / (float)ATLAS_H, c);
        }
        pen += g.advance;
    }
}

void Text(const char *s, float x, float y, float scale, uint32_t color, unsigned flags, float wrapW)
{
    if (!s || !*s || !sRenderer)
        return;
    float ly = y;
    Lines(s, scale, flags, wrapW, [&](const char *a, const char *b, float w) {
        float lx = x;
        if (flags & ALIGN_CENTER)
            lx = x - w / 2;
        else if (flags & ALIGN_RIGHT)
            lx = x - w;
        DrawRun(a, b, lx, ly, scale, color);
        ly += LINE * scale;
    });
}

void TextSize(const char *s, float scale, float *w, float *h, unsigned flags, float wrapW)
{
    float mw = 0, th = 0;
    if (s && *s)
        Lines(s, scale, flags, wrapW, [&](const char *, const char *, float lw) {
            if (lw > mw)
                mw = lw;
            th += LINE * scale;
        });
    if (w)
        *w = mw;
    if (h)
        *h = th;
}

} // namespace UiDraw

#endif


SDL_Window *RenderDevice::window     = nullptr;
SDL_Renderer *RenderDevice::renderer = nullptr;
SDL_Texture *RenderDevice::screenTexture[SCREEN_COUNT];

SDL_Texture *RenderDevice::imageTexture = nullptr;

#if RETRO_SDL2_SCREEN_FILTERS
SDL_Texture *RenderDevice::scanlineTexture[2] = { nullptr, nullptr };

// Emulated screen filters. These are NOT the original shaders (SDL_Renderer has no way to run
// them), but approximations built from what it can do on the GPU:
//   0 "None"        -> nearest-neighbour upscale (Sharp)
//   1 "Clean"       -> bilinear upscale (Smooth)
//   2 "CRT-Yeetron" -> bilinear upscale + light scanlines
//   3 "CRT-Yee64"   -> bilinear upscale + strong scanlines
enum SDL2ScreenFilterIDs {
    SDL2_FILTER_NONE,
    SDL2_FILTER_CLEAN,
    SDL2_FILTER_CRT_LIGHT,
    SDL2_FILTER_CRT_STRONG,
    SDL2_FILTER_COUNT,
};

// Each game pixel row is split into this many overlay rows. 3 maps 1:1 onto 720p output.
#define SCANLINE_SUBROWS  (3)
#define SCANLINE_TEXTURE_W (16)

// The CRT filters as the console versions show them (measured on Switch captures at 720p, three rows a game line):
// the top row of each line darker, the middle one brighter than the picture, the bottom one a little darker. CRT-Soft
// keeps the colours and blurs; CRT-Sharp is crisp and takes some green out (its whites are a little pink). SDL_Renderer only multiplies, so these rows (R, G, B, 0-255) multiply the picture and then a copy of
// it is added at CRT_GLOW (+0.2): row x 1 + 0.2 gives the measured levels, saturating only at the end as the shaders
// do. CRT-SOFT adds that copy half a game pixel to the side: softer. (The game's list: NONE, CLEAN, CRT-SHARP, CRT-SOFT;
// measured on the Wii U's captures, where filter 2 came out crisp and filter 3 soft.)
#define CRT_GLOW (51) // the added copy's alpha: +20%
static const uint8 scanlinePatterns[2][SCANLINE_SUBROWS][3] = {
    // filter 2, the game's CRT-SHARP (Switch 2's whites: R 0.76 1.05 0.91, G 0.68 1.00 0.83, B 0.72 1.04 0.88: a little pink)
    { { 0x8F, 0x7A, 0x85 }, { 0xD9, 0xCC, 0xD6 }, { 0xB5, 0xA1, 0xAD } },
    // filter 3, the game's CRT-SOFT, over the picture with its grey added (CRT_GREY): greyer and darker than SHARP
    { { 0x99, 0x99, 0xAD }, { 0xE0, 0xDB, 0xF0 }, { 0xB5, 0xB3, 0xC7 } },
};

// The CRT filters' added copy of the picture: each quad of `starts` with the texture tex[i], added at CRT_GLOW
static void DrawCrtGlow(SDL_Renderer *r, SDL_Texture *const *tex, const RenderVertex *verts, const int32 *starts, int32 count, int32 filter,
                        float texW)
{
#if (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 18))
    if (filter != SDL2_FILTER_CRT_LIGHT || !r) // CRT-SHARP's; CRT-SOFT has its grey
        return;
    (void)texW;
    const float shift = 0.0f;
    for (int32 i = 0; i < count; ++i) {
        if (!tex[i])
            continue;
        RenderVertex v[6];
        memcpy(v, &verts[starts[i]], sizeof(v));
        for (RenderVertex &k : v) {
            k.tex.x += shift;
            ((SDL_Color *)&k.color)->a = CRT_GLOW; // (the colour's bytes as SDL reads them, on either byte order)
        }
        SDL_BlendMode mode = SDL_BLENDMODE_NONE;
        SDL_GetTextureBlendMode(tex[i], &mode);
        SDL_SetTextureBlendMode(tex[i], SDL_BLENDMODE_ADD);
        SDL_RenderGeometryRaw(r, tex[i], &v[0].pos.x, sizeof(RenderVertex), (SDL_Color *)&v[0].color, sizeof(RenderVertex), &v[0].tex.x,
                              sizeof(RenderVertex), 6, NULL, 0, 0);
        SDL_SetTextureBlendMode(tex[i], mode);
    }
#endif
}

// CRT-SOFT's grey: the picture's brightness added before its rows (the Switch 2's CRT-SOFT washes the colours out:
// yellow's blue rises, light blue's red), as an RGB565 grey copy of each screen made once a frame on the CPU
#define CRT_GREY (77) // the grey's alpha: +30%
static uint32 crtFrameNo = 1;
static uint32 crtGreyFrame[SCREEN_COUNT];
static std::vector<uint16> crtGrey[SCREEN_COUNT];
static std::vector<uint16> crtGreyOf; // each RGB565 colour's grey (made once: a lookup a pixel)

// At half the screen's size each way (a quarter of the work, and a soft wash, as CRT-SOFT's is): w x h returned
static const uint16 *GreyFrame(int32 s, int32 *gw, int32 *gh)
{
    const int32 w = screens[s].size.x / 2, h = SCREEN_YSIZE / 2, pitch = screens[s].pitch;
    *gw = w, *gh = h;
    if (crtGreyFrame[s] != crtFrameNo || (int32)crtGrey[s].size() != w * h) {
        if (crtGreyOf.empty()) {
            crtGreyOf.resize(0x10000);
            for (uint32 c = 0; c < 0x10000; ++c) {
                const uint32 l = (((c >> 11) & 31) * 8 * 77 + ((c >> 5) & 63) * 4 * 150 + (c & 31) * 8 * 29) >> 8; // 0-255
                crtGreyOf[c]   = (uint16)(((l >> 3) << 11) | ((l >> 2) << 5) | (l >> 3));
            }
        }
        crtGrey[s].resize((size_t)w * h);
        const uint16 *src = screens[s].frameBuffer;
        const uint16 *lut = crtGreyOf.data();
        uint16 *dst       = crtGrey[s].data();
        for (int32 y = 0; y < h; ++y, src += pitch * 2)
            for (int32 x = 0; x < w; ++x) *dst++ = lut[src[x * 2]];
        crtGreyFrame[s] = crtFrameNo;
    }
    return crtGrey[s].data();
}

// The grey copies added (ADD at CRT_GREY) over the screens' quads; grey[] made at the screens' texture size when missing
// grey[] holds two textures a screen, used in turn: the Wii U renderer waits for the GPU to be done with a texture before
// it is written, and the one drawn last frame may still be in use
static void DrawCrtGrey(SDL_Renderer *r, SDL_Texture **grey, const RenderVertex *verts, const int32 *starts, int32 count, float2 texSize)
{
#if (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 18))
    for (int32 n = 0; n < count && n < SCREEN_COUNT; ++n) {
        const int32 i  = n;
        SDL_Texture *&t = grey[n * 2 + (crtFrameNo & 1)];
        if (!t) {
            // half the screens' texture each way: the same texture coordinates reach the half-size grey
            t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, (int)texSize.x / 2, (int)texSize.y / 2);
            if (!t)
                continue;
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_ADD);
            SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
        }
        int32 w = 0, h = 0;
        const uint16 *src = GreyFrame(i, &w, &h);
        uint16 *pixels    = NULL;
        int pitch         = 0;
        const SDL_Rect rc = { 0, 0, w, h };
        if (SDL_LockTexture(t, &rc, (void **)&pixels, &pitch) == 0) {
            for (int32 y = 0; y < h; ++y) memcpy((uint8 *)pixels + y * pitch, src + y * w, (size_t)w * 2);
            SDL_UnlockTexture(t);
        }
        RenderVertex v[6];
        memcpy(v, &verts[starts[i]], sizeof(v));
        for (RenderVertex &k : v) ((SDL_Color *)&k.color)->a = CRT_GREY;
        SDL_RenderGeometryRaw(r, t, &v[0].pos.x, sizeof(RenderVertex), (SDL_Color *)&v[0].color, sizeof(RenderVertex), &v[0].tex.x,
                              sizeof(RenderVertex), 6, NULL, 0, 0);
    }
#endif
}
static SDL_Texture *crtGreyTexture[SCREEN_COUNT * 2]; // the TV's

// CLEAN as the consoles': the picture scaled by whole pixels into a target (sharp), that target smoothed to the screen
static SDL_Texture *cleanTarget;
static int32 cleanScale;

static bool BeginClean(SDL_Renderer *r, int32 filter, float2 pixSize)
{
    if (filter != SDL2_FILTER_CLEAN || !r)
        return false;
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(r, &ow, &oh);
    int32 k = oh / SCREEN_YSIZE;
    if (k < 1)
        k = 1;
    if (k > 6)
        k = 6;
    if (!cleanTarget || cleanScale != k) {
        if (cleanTarget)
            SDL_DestroyTexture(cleanTarget);
        cleanTarget = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, (int)pixSize.x * k, SCREEN_YSIZE * k);
        cleanScale  = k;
        if (!cleanTarget)
            return false;
        SDL_SetTextureScaleMode(cleanTarget, SDL_ScaleModeLinear);
    }
    if (SDL_SetRenderTarget(r, cleanTarget) != 0)
        return false;
    SDL_RenderSetScale(r, (float)k, (float)k);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0xFF);
    SDL_RenderClear(r);
    return true;
}

static void EndClean(SDL_Renderer *r)
{
    SDL_SetRenderTarget(r, NULL);
    SDL_RenderCopy(r, cleanTarget, NULL, NULL);
}
#endif

uint32 RenderDevice::displayModeIndex = 0;
int32 RenderDevice::displayModeCount  = 0;

unsigned long long RenderDevice::targetFreq = 0;
unsigned long long RenderDevice::curTicks   = 0;
unsigned long long RenderDevice::prevTicks  = 0;

RenderVertex RenderDevice::vertexBuffer[!RETRO_REV02 ? 24 : 60];

uint8 RenderDevice::lastTextureFormat = -1;

#define NORMALIZE(val, minVal, maxVal) ((float)(val) - (float)(minVal)) / ((float)(maxVal) - (float)(minVal))

bool RenderDevice::Init()
{
    const char *gameTitle = gameVerInfo.gameTitle;

    SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);

    uint8 flags = 0;

#if RETRO_PLATFORM == RETRO_ANDROID
    videoSettings.windowed = false;
    SDL_DisplayMode dm;
    SDL_GetDesktopDisplayMode(0, &dm);
    float hdp = 0, vdp = 0;

    bool landscape = dm.h < dm.w;
    int32 h        = landscape ? dm.w : dm.h;
    int32 w        = landscape ? dm.h : dm.w;

    videoSettings.windowWidth = ((float)SCREEN_YSIZE * h / w);

#elif RETRO_PLATFORM == RETRO_SWITCH
    videoSettings.windowed     = false;
    videoSettings.windowWidth  = 1920;
    videoSettings.windowHeight = 1080;
    flags |= SDL_WINDOW_FULLSCREEN;
#elif RETRO_PLATFORM == RETRO_WIIU
    flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, videoSettings.vsync ? "1" : "0");

#if RETRO_USE_GAMEPAD_UI
    GamepadUi::MakeWindow(); // before the TV's window: the window made last gets the focus
#endif

    window = SDL_CreateWindow(gameTitle, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, videoSettings.windowWidth, videoSettings.windowHeight,
                              SDL_WINDOW_ALLOW_HIGHDPI | flags);

    if (!window) {
        PrintLog(PRINT_NORMAL, "ERROR: failed to create window!");
        return false;
    }

    if (!videoSettings.windowed) {
        SDL_RestoreWindow(window);
        SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
        SDL_ShowCursor(SDL_FALSE);
    }

    if (!videoSettings.bordered) {
        SDL_RestoreWindow(window);
        SDL_SetWindowBordered(window, SDL_FALSE);
    }

    PrintLog(PRINT_NORMAL, "w: %d h: %d windowed: %d", videoSettings.windowWidth, videoSettings.windowHeight, videoSettings.windowed);

    if (!SetupRendering() || !AudioDevice::Init())
        return false;

#if RETRO_USE_GAMEPAD_UI
    GamepadUi::Init(); // the GamePad's screen; without it the GamePad shows the game as before
    TvMenu::Init();    // SELECT's menu on the TV
#endif

    InitInputDevices();
    return true;
}

void RenderDevice::CopyFrameBuffer()
{
#if RETRO_SDL2_SCREEN_FILTERS
    ++crtFrameNo; // CRT-SOFT's grey copies are made again for this frame
#endif
    int32 pitch    = 0;
    uint16 *pixels = NULL;

    for (int32 s = 0; s < videoSettings.screenCount; ++s) {
        SDL_LockTexture(screenTexture[s], NULL, (void **)&pixels, &pitch);

        uint16 *frameBuffer = screens[s].frameBuffer;
        for (int32 y = 0; y < SCREEN_YSIZE; ++y) {
            memcpy(pixels, frameBuffer, screens[s].size.x * sizeof(uint16));
            frameBuffer += screens[s].pitch;
            pixels += pitch / sizeof(uint16);
        }

        SDL_UnlockTexture(screenTexture[s]);
    }
}

#if RETRO_USE_GAMEPAD_UI
// MIRROR's copies of the screens' textures, which belong to the GamePad's renderer
static SDL_Renderer *mirrorRenderer;
static SDL_Texture *mirrorTexture[SCREEN_COUNT];
static float2 mirrorSize;
#if RETRO_SDL2_SCREEN_FILTERS
static SDL_Texture *mirrorScanlines[2]; // the CRT filters' overlays, as the TV's
static bool BuildScanlineTextures(SDL_Renderer *target, SDL_Texture *scanlineTexture[2], float textureHeight);
#endif

bool RenderDevice::DrawGameOn(SDL_Renderer *target)
{
    const int32 count = videoSettings.screenCount;
    if (!target || count < 1 || count > SCREEN_COUNT)
        return false;

    // The textures at the TV's textures' size, made again when that or the renderer changes
    if (target != mirrorRenderer || mirrorSize.x != textureSize.x || mirrorSize.y != textureSize.y) {
        if (target == mirrorRenderer) {
            for (int32 s = 0; s < SCREEN_COUNT; ++s)
                if (mirrorTexture[s])
                    SDL_DestroyTexture(mirrorTexture[s]);
#if RETRO_SDL2_SCREEN_FILTERS
            for (int32 t = 0; t < 2; ++t)
                if (mirrorScanlines[t])
                    SDL_DestroyTexture(mirrorScanlines[t]);
#endif
        }
        // nearest: the game's pixels at whole sizes (424x240 twice over on the GamePad's 854x480)
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
        for (int32 s = 0; s < SCREEN_COUNT; ++s)
            mirrorTexture[s] = SDL_CreateTexture(target, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, textureSize.x, textureSize.y);
#if RETRO_SDL2_SCREEN_FILTERS
        mirrorScanlines[0] = mirrorScanlines[1] = NULL;
        BuildScanlineTextures(target, mirrorScanlines, textureSize.y);
#endif
        mirrorRenderer = target;
        mirrorSize     = textureSize;
    }

    // The frames, as CopyFrameBuffer copies them to the TV's textures
    for (int32 s = 0; s < count; ++s) {
        if (!mirrorTexture[s])
            return false;
        int32 pitch    = 0;
        uint16 *pixels = NULL;
        if (SDL_LockTexture(mirrorTexture[s], NULL, (void **)&pixels, &pitch) != 0)
            return false;
        uint16 *frameBuffer = screens[s].frameBuffer;
        for (int32 y = 0; y < SCREEN_YSIZE; ++y) {
            memcpy(pixels, frameBuffer, screens[s].size.x * sizeof(uint16));
            frameBuffer += screens[s].pitch;
            pixels += pitch / sizeof(uint16);
        }
        SDL_UnlockTexture(mirrorTexture[s]);
    }

    // The TV's layout: the same vertices, in the same logical size (the game's pixels), which SDL scales to the window
    SDL_RenderSetLogicalSize(target, videoSettings.pixWidth, SCREEN_YSIZE);
    SDL_SetRenderDrawColor(target, 0, 0, 0, 0xFF);
    SDL_RenderClear(target);
    // Each screen's quad, as FlipScreen draws them
    int32 starts[SCREEN_COUNT] = { 0 };
    switch (count) {
        default:
        case 1: starts[0] = 0; break;
#if RETRO_REV02
        case 2: starts[0] = startVertex_2P[0], starts[1] = startVertex_2P[1]; break;
        case 3: starts[0] = startVertex_3P[0], starts[1] = startVertex_3P[1], starts[2] = startVertex_3P[2]; break;
        case 4: starts[0] = 30, starts[1] = 36, starts[2] = 42, starts[3] = 48; break;
#else
        case 2: starts[0] = 6, starts[1] = 12; break;
#endif
    }
    const int32 quads = count;
#if RETRO_SDL2_SCREEN_FILTERS
    // OPTIONS > VIDEO's filter, as on the TV, or the GamePad's own (the TV menu's GAMEPAD FILTER): smooth sampling for
    // the linear ones, scanlines for the CRT ones
    const int32 filter = Port::padFilter > 0 ? Port::padFilter - 1 : videoSettings.shaderID;
#if (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 12))
    const SDL_ScaleMode scale =
        (filter > SDL2_FILTER_NONE && filter < shaderCount && shaderList[filter].linear) ? SDL_ScaleModeLinear : SDL_ScaleModeNearest;
#endif
#endif
    for (int32 s = 0; s < quads && s < count; ++s) {
#if RETRO_SDL2_SCREEN_FILTERS && (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 12))
        SDL_SetTextureScaleMode(mirrorTexture[s], scale);
#endif
        const RenderVertex *v = &vertexBuffer[starts[s]];
        SDL_RenderGeometryRaw(target, mirrorTexture[s], &v->pos.x, sizeof(RenderVertex), (SDL_Color *)&v->color, sizeof(RenderVertex), &v->tex.x,
                              sizeof(RenderVertex), 6, NULL, 0, 0);
    }
#if RETRO_SDL2_SCREEN_FILTERS
    static SDL_Texture *mirrorGrey[SCREEN_COUNT * 2];
    static SDL_Renderer *mirrorGreyFor;
    if (mirrorGreyFor != target) { // (made again for another renderer)
        memset(mirrorGrey, 0, sizeof(mirrorGrey));
        mirrorGreyFor = target;
    }
    if (filter == SDL2_FILTER_CRT_STRONG)
        DrawCrtGrey(target, mirrorGrey, vertexBuffer, starts, quads, textureSize);
    SDL_Texture *overlay = filter == SDL2_FILTER_CRT_LIGHT ? mirrorScanlines[0] : filter == SDL2_FILTER_CRT_STRONG ? mirrorScanlines[1] : NULL;
    for (int32 s = 0; overlay && s < quads; ++s) {
        const RenderVertex *v = &vertexBuffer[starts[s]];
        SDL_RenderGeometryRaw(target, overlay, &v->pos.x, sizeof(RenderVertex), (SDL_Color *)&v->color, sizeof(RenderVertex), &v->tex.x,
                              sizeof(RenderVertex), 6, NULL, 0, 0);
    }
    DrawCrtGlow(target, mirrorTexture, vertexBuffer, starts, quads, filter, textureSize.x);
#endif
    const float dimAmount = videoSettings.dimMax * videoSettings.dimPercent;
    if (dimAmount < 1.0f) {
        SDL_SetRenderDrawBlendMode(target, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(target, 0, 0, 0, 0xFF - (dimAmount * 0xFF));
        SDL_RenderFillRect(target, NULL);
    }
    TvMenu::DrawOverlay(target); // SELECT's menu on the GamePad too, over the game as on the TV
    SDL_RenderSetLogicalSize(target, 0, 0); // the GamePad screen's own drawing is in the window's pixels
    return true;
}
#endif

void RenderDevice::FlipScreen()
{
    if (windowRefreshDelay > 0) {
        windowRefreshDelay--;
        if (!windowRefreshDelay)
            UpdateGameWindow();
#if RETRO_USE_GAMEPAD_UI
        GamepadUi::Frame();
#endif
        return;
    }

    float dimAmount = videoSettings.dimMax * videoSettings.dimPercent;

    // Clear the screen. This is needed to keep the
    // pillarboxes in fullscreen from displaying garbage data.
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0xFF);
    SDL_RenderClear(renderer);

#if RETRO_SDL2_SCREEN_FILTERS
    if (lastShaderID != videoSettings.shaderID) {
        lastShaderID = videoSettings.shaderID;
        ApplyScreenFilter();
    }
#endif

#if RETRO_SDL2_SCREEN_FILTERS
    const bool clean = videoSettings.screenCount > 0 && BeginClean(renderer, videoSettings.shaderID, pixelSize);
#endif
#if (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 18))
    int32 startVert = 0;
    switch (videoSettings.screenCount) {
        default:
        case 0:
#if RETRO_REV02
            startVert = 54;
#else
            startVert = 18;
#endif
            SDL_RenderGeometryRaw(renderer, imageTexture, &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);
            break;

        case 1:
            startVert = 0;
            SDL_RenderGeometryRaw(renderer, screenTexture[0], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);
            break;

        case 2:
#if RETRO_REV02
            startVert = startVertex_2P[0];
#else
            startVert = 6;
#endif
            SDL_RenderGeometryRaw(renderer, screenTexture[0], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);

#if RETRO_REV02
            startVert = startVertex_2P[1];
#else
            startVert = 12;
#endif
            SDL_RenderGeometryRaw(renderer, screenTexture[1], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);
            break;

#if RETRO_REV02
        case 3:
            startVert = startVertex_3P[0];
            SDL_RenderGeometryRaw(renderer, screenTexture[0], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);

            startVert = startVertex_3P[1];
            SDL_RenderGeometryRaw(renderer, screenTexture[1], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);

            startVert = startVertex_3P[2];
            SDL_RenderGeometryRaw(renderer, screenTexture[2], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);
            break;

        case 4:
            startVert = 30;
            SDL_RenderGeometryRaw(renderer, screenTexture[0], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);

            startVert = 36;
            SDL_RenderGeometryRaw(renderer, screenTexture[1], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);

            startVert = 42;
            SDL_RenderGeometryRaw(renderer, screenTexture[2], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);

            startVert = 48;
            SDL_RenderGeometryRaw(renderer, screenTexture[3], &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                                  (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                                  sizeof(RenderVertex), 6, NULL, 0, 0);
            break;
#endif
    }
#else
    int32 startVert = 0;
    SDL_Rect src, dst;

    // some cheating for today
#define _SET_RECTS                                                                                                                                   \
    dst.x = vertexBuffer[startVert].pos.x;                                                                                                           \
    dst.y = vertexBuffer[startVert].pos.y;                                                                                                           \
    dst.w = vertexBuffer[startVert + 2].pos.x - dst.x;                                                                                               \
    dst.h = vertexBuffer[startVert + 2].pos.y - dst.y;                                                                                               \
    src.x = vertexBuffer[startVert].tex.x * textureSize.x;                                                                                           \
    src.y = vertexBuffer[startVert].tex.y * textureSize.y;                                                                                           \
    src.w = vertexBuffer[startVert + 2].tex.x * textureSize.x - src.x;                                                                               \
    src.h = vertexBuffer[startVert + 2].tex.y * textureSize.y - src.y;

    switch (videoSettings.screenCount) {
        default:
        case 0:
#if RETRO_REV02
            startVert = 54;
#else
            startVert = 18;
#endif
            _SET_RECTS;
            src.w = vertexBuffer[startVert + 2].tex.x * 1024 - src.x;
            src.h = vertexBuffer[startVert + 2].tex.y * 512 - src.y;
            SDL_RenderCopy(renderer, imageTexture, &src, &dst);
            break;

        case 1:
            startVert = 0;
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[0], &src, &dst);
            break;

        case 2:
#if RETRO_REV02
            startVert = startVertex_2P[0];
#else
            startVert = 6;
#endif
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[0], &src, &dst);

#if RETRO_REV02
            startVert = startVertex_2P[1];
#else
            startVert = 12;
#endif
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[1], &src, &dst);
            break;

#if RETRO_REV02
        case 3:
            startVert = startVertex_3P[0];
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[0], &src, &dst);

            startVert = startVertex_3P[1];
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[1], &src, &dst);

            startVert = startVertex_3P[2];
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[2], &src, &dst);

            break;

        case 4:
            startVert = 30;
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[0], &src, &dst);

            startVert = 36;
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[1], &src, &dst);

            startVert = 42;
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[2], &src, &dst);

            startVert = 48;
            _SET_RECTS;

            SDL_RenderCopy(renderer, screenTexture[3], &src, &dst);

            break;
#endif
    }
#endif
#if RETRO_SDL2_SCREEN_FILTERS
    if (clean)
        EndClean(renderer);
    DrawScanlines();
#endif

    if (dimAmount < 1.0f) {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0xFF - (dimAmount * 0xFF));
        SDL_RenderFillRect(renderer, NULL);
    }
#if RETRO_USE_GAMEPAD_UI
    TvMenu::DrawOverlay(renderer); // SELECT's menu, the FPS counter, the notices: over the picture, never dimmed
    TvMenu::FrameShown();
#endif
    // no change here
    SDL_RenderPresent(renderer);

#if RETRO_USE_GAMEPAD_UI
    // The GamePad's screen, presented after the TV's: while it is up, its present swaps both screens
    GamepadUi::Frame();
#endif
}

void RenderDevice::Release(bool32 isRefresh)
{
    for (int32 s = 0; s < SCREEN_COUNT; ++s) {
        if (screenTexture[s])
            SDL_DestroyTexture(screenTexture[s]);
        screenTexture[s] = NULL;
    }

    if (imageTexture)
        SDL_DestroyTexture(imageTexture);
    imageTexture = NULL;

#if RETRO_SDL2_SCREEN_FILTERS
    for (int32 t = 0; t < 2; ++t) {
        if (scanlineTexture[t])
            SDL_DestroyTexture(scanlineTexture[t]);
        scanlineTexture[t] = NULL;
    }
#endif

    if (!isRefresh) {
        if (displayInfo.displays)
            free(displayInfo.displays);
        displayInfo.displays = NULL;
    }

#if RETRO_USE_GAMEPAD_UI
    if (!isRefresh)
        TvMenu::Shutdown();
        GamepadUi::Shutdown();
#endif

    if (!isRefresh && renderer)
        SDL_DestroyRenderer(renderer);

    if (!isRefresh && window)
        SDL_DestroyWindow(window);

    if (!isRefresh)
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);

    if (!isRefresh) {
        if (scanlines)
            free(scanlines);
        scanlines = NULL;
    }
}

void RenderDevice::RefreshWindow()
{
    videoSettings.windowState = WINDOWSTATE_UNINITIALIZED;

    Release(true);

    SDL_HideWindow(window);

    if (videoSettings.windowed && videoSettings.bordered)
        SDL_SetWindowBordered(window, SDL_TRUE);
    else
        SDL_SetWindowBordered(window, SDL_FALSE);

    GetDisplays();

    SDL_Rect winRect;
    winRect.x = SDL_WINDOWPOS_CENTERED;
    winRect.y = SDL_WINDOWPOS_CENTERED;
    if (videoSettings.windowed || !videoSettings.exclusiveFS) {
        int32 currentWindowDisplay = SDL_GetWindowDisplayIndex(window);
        SDL_DisplayMode displayMode;
        SDL_GetCurrentDisplayMode(currentWindowDisplay, &displayMode);

        if (videoSettings.windowed) {
            if (videoSettings.windowWidth >= displayMode.w || videoSettings.windowHeight >= displayMode.h) {
                videoSettings.windowWidth  = (displayMode.h / 480 * videoSettings.pixWidth);
                videoSettings.windowHeight = displayMode.h / 480 * videoSettings.pixHeight;
            }

            winRect.w = videoSettings.windowWidth;
            winRect.h = videoSettings.windowHeight;
            SDL_SetWindowFullscreen(window, SDL_FALSE);
            SDL_ShowCursor(SDL_FALSE);
        }
        else {
            winRect.w = displayMode.w;
            winRect.h = displayMode.h;
            SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
            SDL_ShowCursor(SDL_TRUE);
        }

        SDL_SetWindowSize(window, winRect.w, winRect.h);
        SDL_SetWindowPosition(window, winRect.x, winRect.y);
    }

    SDL_ShowWindow(window);

    if (!InitGraphicsAPI() || !InitShaders())
        return;

    videoSettings.windowState = WINDOWSTATE_ACTIVE;
}

void RenderDevice::InitFPSCap()
{
    targetFreq = SDL_GetPerformanceFrequency() / videoSettings.refreshRate;
    curTicks   = 0;
    prevTicks  = 0;
}
bool RenderDevice::CheckFPSCap()
{
    curTicks = SDL_GetPerformanceCounter();
    if (curTicks >= prevTicks + targetFreq)
        return true;

    return false;
}
void RenderDevice::UpdateFPSCap() { prevTicks = curTicks; }

void RenderDevice::InitVertexBuffer()
{
    RenderVertex vertBuffer[sizeof(rsdkVertexBuffer) / sizeof(RenderVertex)];
    memcpy(vertBuffer, rsdkVertexBuffer, sizeof(rsdkVertexBuffer));

    // ignore the last 6 verts, they're scaled to the 1024x512 textures already!
    int32 vertCount = (RETRO_REV02 ? 60 : 24) - 6;

    // Regular in-game screen de-normalization stuff
    for (int32 v = 0; v < vertCount; ++v) {
        RenderVertex *vertex = &vertBuffer[v];
        vertex->pos.x        = NORMALIZE(vertex->pos.x, -1.0, 1.0) * videoSettings.pixWidth;
        vertex->pos.y        = (1.0 - NORMALIZE(vertex->pos.y, -1.0, 1.0)) * SCREEN_YSIZE;

        if (vertex->tex.x)
            vertex->tex.x = screens[0].size.x * (1.0 / textureSize.x);

        if (vertex->tex.y)
            vertex->tex.y = screens[0].size.y * (1.0 / textureSize.y);
    }

    // Fullscreen Image/Video de-normalization stuff
    for (int32 v = 0; v < 6; ++v) {
        RenderVertex *vertex = &vertBuffer[vertCount + v];
        vertex->pos.x        = NORMALIZE(vertex->pos.x, -1.0, 1.0) * videoSettings.pixWidth;
        vertex->pos.y        = (1.0 - NORMALIZE(vertex->pos.y, -1.0, 1.0)) * SCREEN_YSIZE;

        // Set the texture to fill the entire screen with all 1024x512 pixels
        if (vertex->tex.x)
            vertex->tex.x = 1.0f;

        if (vertex->tex.y)
            vertex->tex.y = 1.0f;
    }

    memcpy(vertexBuffer, vertBuffer, sizeof(vertBuffer));
}

bool RenderDevice::InitGraphicsAPI()
{
    videoSettings.shaderSupport = false;

    viewSize.x = 0;
    viewSize.y = 0;

    if (videoSettings.windowed || !videoSettings.exclusiveFS) {
        if (videoSettings.windowed) {
            viewSize.x = videoSettings.windowWidth;
            viewSize.y = videoSettings.windowHeight;
        }
        else {
            viewSize.x = displayWidth[displayModeIndex];
            viewSize.y = displayHeight[displayModeIndex];
        }
    }
    else {
        int32 bufferWidth  = videoSettings.fsWidth;
        int32 bufferHeight = videoSettings.fsHeight;
        if (videoSettings.fsWidth <= 0 || videoSettings.fsHeight <= 0) {
            bufferWidth  = displayWidth[displayModeIndex];
            bufferHeight = displayHeight[displayModeIndex];
        }

        viewSize.x = bufferWidth;
        viewSize.y = bufferHeight;
    }

    SDL_SetWindowSize(window, viewSize.x, viewSize.y);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

    int32 maxPixHeight = 0;
#if !RETRO_USE_ORIGINAL_CODE
    int32 screenWidth = 0;
#endif
    for (int32 s = 0; s < 4; ++s) {
        if (videoSettings.pixHeight > maxPixHeight)
            maxPixHeight = videoSettings.pixHeight;

        screens[s].size.y = videoSettings.pixHeight;

        float viewAspect = viewSize.x / viewSize.y;
#if !RETRO_USE_ORIGINAL_CODE
        screenWidth = (int32)((viewAspect * videoSettings.pixHeight) + 3) & 0xFFFFFFFC;
#else
        int32 screenWidth = (int32)((viewAspect * videoSettings.pixHeight) + 3) & 0xFFFFFFFC;
#endif
        if (screenWidth < videoSettings.pixWidth)
            screenWidth = videoSettings.pixWidth;

#if !RETRO_USE_ORIGINAL_CODE
        if (customSettings.maxPixWidth && screenWidth > customSettings.maxPixWidth)
            screenWidth = customSettings.maxPixWidth;
#else
        if (screenWidth > DEFAULT_PIXWIDTH)
            screenWidth = DEFAULT_PIXWIDTH;
#endif

        memset(&screens[s].frameBuffer, 0, sizeof(screens[s].frameBuffer));
        SetScreenSize(s, screenWidth, screens[s].size.y);
    }

    pixelSize.x = screens[0].size.x;
    pixelSize.y = screens[0].size.y;

    SDL_RenderSetLogicalSize(renderer, videoSettings.pixWidth, SCREEN_YSIZE);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

#if !RETRO_USE_ORIGINAL_CODE
    if (screenWidth <= 512 && maxPixHeight <= 256) {
#else
    if (maxPixHeight <= 256) {
#endif
        textureSize.x = 512.0;
        textureSize.y = 256.0;
    }
    else {
        textureSize.x = 1024.0;
        textureSize.y = 512.0;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    for (int32 s = 0; s < SCREEN_COUNT; ++s) {
        screenTexture[s] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, textureSize.x, textureSize.y);

        if (!screenTexture[s]) {
            PrintLog(PRINT_NORMAL, "ERROR: failed to create screen buffer!\nerror msg: %s", SDL_GetError());
            return 0;
        }
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    imageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, RETRO_VIDEO_TEXTURE_W, RETRO_VIDEO_TEXTURE_H);
    if (!imageTexture)
        return false;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

#if RETRO_SDL2_SCREEN_FILTERS
    // Not fatal: without them the CRT filters just fall back to plain bilinear.
    if (!CreateScanlineTextures())
        PrintLog(PRINT_NORMAL, "WARNING: failed to create scanline textures, CRT filters will look like 'Clean'.");
#endif

    lastShaderID = -1;
    InitVertexBuffer();
    engine.inFocus          = 1;
    videoSettings.viewportX = 0;
    videoSettings.viewportY = 0;
    videoSettings.viewportW = 1.0 / viewSize.x;
    videoSettings.viewportH = 1.0 / viewSize.y;

    return true;
}

#if RETRO_SDL2_SCREEN_FILTERS
// The two scanline overlays on `target` (the TV's renderer, or the GamePad's for MIRROR)
static bool BuildScanlineTextures(SDL_Renderer *target, SDL_Texture *scanlineTexture[2], float textureHeight);

bool RenderDevice::CreateScanlineTextures() { return BuildScanlineTextures(renderer, scanlineTexture, textureSize.y); }

static bool BuildScanlineTextures(SDL_Renderer *renderer, SDL_Texture *scanlineTexture[2], float textureHeight)
{
    // One overlay row group per row of the screen texture, so the overlay can reuse the
    // screen quads' texture coordinates and stays aligned with the game's pixel rows.
    const int32 rows   = (int32)textureHeight;
    const int32 height = rows * SCANLINE_SUBROWS;

    uint32 *pixels = (uint32 *)malloc(SCANLINE_TEXTURE_W * height * sizeof(uint32));
    if (!pixels)
        return false;

    bool success = true;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear"); // soft scanline edges at non-integer scales
    for (int32 t = 0; t < 2 && success; ++t) {
        for (int32 y = 0; y < height; ++y) {
            const uint8 *v     = scanlinePatterns[t][y % SCANLINE_SUBROWS];
            const uint32 pixel = 0xFF000000 | ((uint32)v[0] << 16) | ((uint32)v[1] << 8) | v[2];
            for (int32 x = 0; x < SCANLINE_TEXTURE_W; ++x) pixels[y * SCANLINE_TEXTURE_W + x] = pixel;
        }

        scanlineTexture[t] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, SCANLINE_TEXTURE_W, height);
        success            = scanlineTexture[t] != NULL;
        if (success) {
            SDL_UpdateTexture(scanlineTexture[t], NULL, pixels, SCANLINE_TEXTURE_W * sizeof(uint32));
            // MOD: result = image * overlay, i.e. darkens the image row by row.
            success = SDL_SetTextureBlendMode(scanlineTexture[t], SDL_BLENDMODE_MOD) == 0;
            SDL_SetTextureScaleMode(scanlineTexture[t], SDL_ScaleModeNearest); // the lines kept dark (smoothing blurred them away)
        }
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

    free(pixels);

    if (!success) {
        for (int32 t = 0; t < 2; ++t) {
            if (scanlineTexture[t])
                SDL_DestroyTexture(scanlineTexture[t]);
            scanlineTexture[t] = NULL;
        }
    }

    return success;
}

void RenderDevice::ApplyScreenFilter()
{
#if (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 12))
    const int32 filter      = videoSettings.shaderID;
    const SDL_ScaleMode mode = (filter > SDL2_FILTER_NONE && filter < shaderCount && shaderList[filter].linear) ? SDL_ScaleModeLinear : SDL_ScaleModeNearest;

    for (int32 s = 0; s < SCREEN_COUNT; ++s) {
        if (screenTexture[s])
            SDL_SetTextureScaleMode(screenTexture[s], mode);
    }
#endif
}

int32 RenderDevice::GetScreenStartVerts(int32 *startVerts)
{
    // Must match the quads FlipScreen draws for each screen count.
    switch (videoSettings.screenCount) {
        default: return 0;

        case 1: startVerts[0] = 0; return 1;

        case 2:
#if RETRO_REV02
            startVerts[0] = startVertex_2P[0];
            startVerts[1] = startVertex_2P[1];
#else
            startVerts[0] = 6;
            startVerts[1] = 12;
#endif
            return 2;

#if RETRO_REV02
        case 3:
            startVerts[0] = startVertex_3P[0];
            startVerts[1] = startVertex_3P[1];
            startVerts[2] = startVertex_3P[2];
            return 3;

        case 4:
            startVerts[0] = 30;
            startVerts[1] = 36;
            startVerts[2] = 42;
            startVerts[3] = 48;
            return 4;
#endif
    }
}

void RenderDevice::DrawScanlines()
{
    SDL_Texture *overlay = NULL;
    if (videoSettings.shaderID == SDL2_FILTER_CRT_LIGHT)
        overlay = scanlineTexture[0];
    else if (videoSettings.shaderID == SDL2_FILTER_CRT_STRONG)
        overlay = scanlineTexture[1];

    // No overlay over videos/still images (screenCount 0) or when the textures are missing.
    if (!overlay)
        return;

    int32 startVerts[4];
    const int32 count = GetScreenStartVerts(startVerts);
    if (videoSettings.shaderID == SDL2_FILTER_CRT_STRONG)
        DrawCrtGrey(renderer, crtGreyTexture, vertexBuffer, startVerts, count, textureSize);

    for (int32 i = 0; i < count; ++i) {
        const int32 startVert = startVerts[i];

#if (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(2, 0, 18))
        // Same quad and texture coordinates as the screen itself: the overlay has
        // SCANLINE_SUBROWS rows for each screen texture row, so they line up exactly.
        SDL_RenderGeometryRaw(renderer, overlay, &vertexBuffer[startVert].pos.x, sizeof(RenderVertex),
                              (SDL_Color *)&vertexBuffer[startVert].color, sizeof(RenderVertex), &vertexBuffer[startVert].tex.x,
                              sizeof(RenderVertex), 6, NULL, 0, 0);
#else
        SDL_Rect src, dst;
        dst.x = vertexBuffer[startVert].pos.x;
        dst.y = vertexBuffer[startVert].pos.y;
        dst.w = vertexBuffer[startVert + 2].pos.x - dst.x;
        dst.h = vertexBuffer[startVert + 2].pos.y - dst.y;
        src.x = 0;
        src.w = SCANLINE_TEXTURE_W;
        src.y = vertexBuffer[startVert].tex.y * textureSize.y * SCANLINE_SUBROWS;
        src.h = vertexBuffer[startVert + 2].tex.y * textureSize.y * SCANLINE_SUBROWS - src.y;
        SDL_RenderCopy(renderer, overlay, &src, &dst);
#endif
    }
    DrawCrtGlow(renderer, screenTexture, vertexBuffer, startVerts, count, videoSettings.shaderID, textureSize.x);
}
#endif

void RenderDevice::LoadShader(const char *fileName, bool32 linear) { PrintLog(PRINT_NORMAL, "This render device does not support shaders!"); }

bool RenderDevice::InitShaders()
{
    int32 maxShaders = 0;
#if RETRO_USE_MOD_LOADER
    // who knows maybe SDL3 will have shaders
    shaderCount = 0;
#endif

    if (videoSettings.shaderSupport) {
        LoadShader("None", false);
        LoadShader("Clean", true);
        LoadShader("CRT-Yeetron", true);
        LoadShader("CRT-Yee64", true);

#if RETRO_USE_MOD_LOADER
        // a place for mods to load custom shaders
        RunModCallbacks(MODCB_ONSHADERLOAD, NULL);
        userShaderCount = shaderCount;
#endif

        LoadShader("YUV-420", true);
        LoadShader("YUV-422", true);
        LoadShader("YUV-444", true);
        LoadShader("RGB-Image", true);
        maxShaders = shaderCount;
    }
    else {
#if RETRO_SDL2_SCREEN_FILTERS
        // Expose the emulated filters under the stock names so the game's filter option works.
        static const char *filterNames[SDL2_FILTER_COUNT] = { "None", "Clean", "CRT-Yeetron", "CRT-Yee64" };

        for (int32 s = 0; s < SDL2_FILTER_COUNT; ++s) {
            sprintf_s(shaderList[s].name, sizeof(shaderList[s].name), "%s", filterNames[s]);
            shaderList[s].linear = false; // sharp, as on the consoles: CLEAN smooths its whole-pixel copy (BeginClean), the CRT
                                          // ones' softness is their lines
        }

        shaderCount = SDL2_FILTER_COUNT;
        maxShaders  = SDL2_FILTER_COUNT;
#if RETRO_USE_MOD_LOADER
        userShaderCount = SDL2_FILTER_COUNT;
#endif
#else
        for (int32 s = 0; s < SHADER_COUNT; ++s) shaderList[s].linear = true;

        shaderList[0].linear = videoSettings.windowed ? false : shaderList[0].linear;
        maxShaders           = 1;
        shaderCount          = 1;
#endif
    }

    videoSettings.shaderID = videoSettings.shaderID >= maxShaders ? 0 : videoSettings.shaderID;

    return true;
}

bool RenderDevice::SetupRendering()
{
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);

    if (!renderer) {
        PrintLog(PRINT_NORMAL, "ERROR: failed to create renderer!");
        return false;
    }

    GetDisplays();

    if (!InitGraphicsAPI() || !InitShaders())
        return false;

    int32 size = videoSettings.pixWidth >= SCREEN_YSIZE ? videoSettings.pixWidth : SCREEN_YSIZE;
    scanlines  = (ScanlineInfo *)malloc(size * sizeof(ScanlineInfo));
    memset(scanlines, 0, size * sizeof(ScanlineInfo));

    videoSettings.windowState = WINDOWSTATE_ACTIVE;
    videoSettings.dimMax      = 1.0;
    videoSettings.dimPercent  = 1.0;

    return true;
}

void RenderDevice::GetDisplays()
{
    int32 currentWindowDisplay = SDL_GetWindowDisplayIndex(window);

    int32 dispCount = SDL_GetNumVideoDisplays();

    SDL_DisplayMode currentDisplay;
    SDL_GetCurrentDisplayMode(currentWindowDisplay, &currentDisplay);

    displayModeIndex = 0;
    for (int32 a = 0; a < dispCount; ++a) {
        SDL_DisplayMode displayMode;

        SDL_GetCurrentDisplayMode(currentWindowDisplay, &displayMode);
        displayWidth[a]  = displayMode.w;
        displayHeight[a] = displayMode.h;

        if (memcmp(&currentDisplay, &displayMode, sizeof(displayMode)) == 0) {
            displayModeIndex = a;
        }
    }

    displayCount = SDL_GetNumDisplayModes(currentWindowDisplay);
    if (displayInfo.displays)
        free(displayInfo.displays);

    displayInfo.displays          = (decltype(displayInfo.displays))malloc(sizeof(SDL_DisplayMode) * displayCount);
    int32 newDisplayCount         = 0;
    bool32 foundFullScreenDisplay = false;

    for (int32 d = displayCount - 1; d >= 0; --d) {
        SDL_GetDisplayMode(currentWindowDisplay, d, &displayInfo.displays[newDisplayCount].internal);

        int32 refreshRate = displayInfo.displays[newDisplayCount].refresh_rate;
        if (refreshRate >= 59 && (refreshRate <= 60 || refreshRate >= 120) && displayInfo.displays[newDisplayCount].height >= (SCREEN_YSIZE * 2)) {
            if (newDisplayCount != 0 && refreshRate == 60 && displayInfo.displays[newDisplayCount - 1].refresh_rate == 59) {
                memcpy(&displayInfo.displays[newDisplayCount - 1], &displayInfo.displays[newDisplayCount], sizeof(displayInfo.displays[0]));
                --newDisplayCount;
            }

            if (videoSettings.fsWidth == displayInfo.displays[newDisplayCount].width
                && videoSettings.fsHeight == displayInfo.displays[newDisplayCount].height)
                foundFullScreenDisplay = true;

            ++newDisplayCount;
        }
    }

    displayCount = newDisplayCount;
    if (!foundFullScreenDisplay) {
        videoSettings.fsWidth     = 0;
        videoSettings.fsHeight    = 0;
        videoSettings.refreshRate = 60; // 0;
    }
}

void RenderDevice::GetWindowSize(int32 *width, int32 *height)
{
    if (!videoSettings.windowed) {
        SDL_GetRendererOutputSize(renderer, width, height);
    }
    else {
        int32 currentWindowDisplay = SDL_GetWindowDisplayIndex(window);

        SDL_DisplayMode display;
        SDL_GetCurrentDisplayMode(currentWindowDisplay, &display);

        if (width)
            *width = display.w;

        if (height)
            *height = display.h;
    }
}

void RenderDevice::ProcessEvent(SDL_Event event)
{
#if RETRO_USE_GAMEPAD_UI
    if (GamepadUi::TakeEvent(event)) // a touch on the GamePad's screen
        return;
#endif

    switch (event.type) {
        case SDL_WINDOWEVENT:
#if RETRO_USE_GAMEPAD_UI
            if (window && event.window.windowID != SDL_GetWindowID(window)) // the GamePad's window
                break;
#endif
            switch (event.window.event) {
                case SDL_WINDOWEVENT_MAXIMIZED: {
                    SDL_RestoreWindow(window);
                    SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
                    SDL_ShowCursor(SDL_FALSE);
                    videoSettings.windowed = false;
                    break;
                }

                case SDL_WINDOWEVENT_CLOSE: isRunning = false; break;

                case SDL_WINDOWEVENT_FOCUS_GAINED:
#if RETRO_REV02
                    SKU::userCore->focusState = 0;
#endif
                    break;

                case SDL_WINDOWEVENT_FOCUS_LOST:
#if RETRO_REV02
                    SKU::userCore->focusState = 1;
#endif
                    break;
            }
            break;

        case SDL_CONTROLLERDEVICEADDED: {
            SDL_GameController *game_controller = SDL_GameControllerOpen(event.cdevice.which);

            if (game_controller != NULL) {
                uint32 id;
                char idBuffer[0x20];
                sprintf_s(idBuffer, sizeof(idBuffer), "SDLDevice%d", SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(game_controller)));
                GenerateHashCRC(&id, idBuffer);

                if (SKU::InitSDL2InputDevice(id, game_controller) == NULL)
                    SDL_GameControllerClose(game_controller);
#if RETRO_PLATFORM == RETRO_WIIU
                else {
                    // A controller that drops out for a moment comes back as a new device (a new instance ID), while
                    // the player's slot still names the old one: no input until the game assigns slots again. The
                    // first slot left without its device takes the one that came back.
                    for (int32 slot = 0; slot < PLAYER_COUNT; ++slot) {
                        const int32 bound = inputSlots[slot];
                        if (bound == INPUT_NONE || bound == INPUT_AUTOASSIGN || bound == INPUT_UNASSIGNED || InputDeviceFromID((uint32)bound))
                            continue;
                        inputSlots[slot]       = (int32)id;
                        inputSlotDevices[slot] = InputDeviceFromID(id);
                        break;
                    }
                }
#endif
            }

            break;
        }

        case SDL_CONTROLLERDEVICEREMOVED: {
            uint32 id;
            char idBuffer[0x20];
            sprintf_s(idBuffer, sizeof(idBuffer), "SDLDevice%d", event.cdevice.which);
            GenerateHashCRC(&id, idBuffer);

            RemoveInputDevice(InputDeviceFromID(id));
            break;
        }

        case SDL_APP_WILLENTERFOREGROUND:
#if RETRO_REV02
            SKU::userCore->focusState = 0;
#endif
            break;

        case SDL_APP_WILLENTERBACKGROUND:
#if RETRO_REV02
            SKU::userCore->focusState = 1;
#endif
            break;

        case SDL_APP_TERMINATING: isRunning = false; break;

        case SDL_MOUSEBUTTONDOWN:
            switch (event.button.button) {
                case SDL_BUTTON_LEFT: touchInfo.down[0] = true; touchInfo.count = 1;
#if !RETRO_REV02
                    RSDK::SKU::buttonDownCount++;
#endif
                    break;

                case SDL_BUTTON_RIGHT:
#if !RETRO_REV02 && RETRO_INPUTDEVICE_KEYBOARD
                    RSDK::SKU::specialKeyStates[3] = true;
                    RSDK::SKU::buttonDownCount++;
#endif
                    break;
            }
            break;

        case SDL_MOUSEBUTTONUP:
            switch (event.button.button) {
                case SDL_BUTTON_LEFT: touchInfo.down[0] = false; touchInfo.count = 0;
#if !RETRO_REV02
                    RSDK::SKU::buttonDownCount--;
#endif
                    break;

                case SDL_BUTTON_RIGHT:
#if !RETRO_REV02 && RETRO_INPUTDEVICE_KEYBOARD
                    RSDK::SKU::specialKeyStates[3] = false;
                    RSDK::SKU::buttonDownCount--;
#endif
                    break;
            }
            break;

        case SDL_FINGERMOTION:
        case SDL_FINGERDOWN:
        case SDL_FINGERUP: {
            int32 count     = SDL_GetNumTouchFingers(event.tfinger.touchId);
            touchInfo.count = 0;
            for (int32 i = 0; i < count; i++) {
                SDL_Finger *finger = SDL_GetTouchFinger(event.tfinger.touchId, i);
                if (finger) {
                    touchInfo.down[touchInfo.count] = true;
                    touchInfo.x[touchInfo.count]    = finger->x;
                    touchInfo.y[touchInfo.count]    = finger->y;
                    touchInfo.count++;
                }
            }
            break;
        }

        case SDL_KEYDOWN:
#if !RETRO_REV02
            ++RSDK::SKU::buttonDownCount;
#endif
            switch (event.key.keysym.scancode) {
                case SDL_SCANCODE_RETURN:
                    if (event.key.keysym.mod & KMOD_LALT) {
                        videoSettings.windowed ^= 1;
                        UpdateGameWindow();
                        changedVideoSettings = false;
                        break;
                    }

#if !RETRO_REV02 && RETRO_INPUTDEVICE_KEYBOARD
                    RSDK::SKU::specialKeyStates[1] = true;
#endif
                    // [fallthrough]

                default:
#if RETRO_INPUTDEVICE_KEYBOARD
                    SKU::UpdateKeyState(event.key.keysym.scancode);
#endif
                    break;

                case SDL_SCANCODE_ESCAPE:
                    if (engine.devMenu) {
#if RETRO_REV0U
                        if (sceneInfo.state == ENGINESTATE_DEVMENU || RSDK::Legacy::gameMode == RSDK::Legacy::ENGINE_DEVMENU)
#else
                        if (sceneInfo.state == ENGINESTATE_DEVMENU)
#endif
                            CloseDevMenu();
                        else
                            OpenDevMenu();
                    }
                    else {
#if RETRO_INPUTDEVICE_KEYBOARD
                        SKU::UpdateKeyState(event.key.keysym.scancode);
#endif
                    }

#if !RETRO_REV02 && RETRO_INPUTDEVICE_KEYBOARD
                    RSDK::SKU::specialKeyStates[0] = true;
#endif
                    break;

#if !RETRO_USE_ORIGINAL_CODE
                case SDL_SCANCODE_F1:
                    if (engine.devMenu) {
                        sceneInfo.listPos--;
                        while (sceneInfo.listPos < sceneInfo.listCategory[sceneInfo.activeCategory].sceneOffsetStart
                            || sceneInfo.listPos > sceneInfo.listCategory[sceneInfo.activeCategory].sceneOffsetEnd
                            || !sceneInfo.listCategory[sceneInfo.activeCategory].sceneCount) {
                            sceneInfo.activeCategory--;
                            if (sceneInfo.activeCategory >= sceneInfo.categoryCount) {
                                sceneInfo.activeCategory = sceneInfo.categoryCount - 1;
                            }
                            sceneInfo.listPos = sceneInfo.listCategory[sceneInfo.activeCategory].sceneOffsetEnd - 1;
                        }

#if RETRO_REV0U
                        switch (engine.version) {
                            default: break;
                            case 5: LoadScene(); break;
                            case 4:
                            case 3: RSDK::Legacy::stageMode = RSDK::Legacy::STAGEMODE_LOAD; break;
                        }
#else
                        LoadScene();
#endif
                    }
                    break;

                case SDL_SCANCODE_F2:
                    if (engine.devMenu) {
                        sceneInfo.listPos++;
                        while (sceneInfo.listPos < sceneInfo.listCategory[sceneInfo.activeCategory].sceneOffsetStart
                            || sceneInfo.listPos > sceneInfo.listCategory[sceneInfo.activeCategory].sceneOffsetEnd
                            || !sceneInfo.listCategory[sceneInfo.activeCategory].sceneCount) {
                            sceneInfo.activeCategory++;
                            if (sceneInfo.activeCategory >= sceneInfo.categoryCount) {
                                sceneInfo.activeCategory = 0;
                            }
                            sceneInfo.listPos = sceneInfo.listCategory[sceneInfo.activeCategory].sceneOffsetStart;
                        }

#if RETRO_REV0U
                        switch (engine.version) {
                            default: break;
                            case 5: LoadScene(); break;
                            case 4:
                            case 3: RSDK::Legacy::stageMode = RSDK::Legacy::STAGEMODE_LOAD; break;
                        }
#else
                        LoadScene();
#endif
                    }
                    break;
#endif

                case SDL_SCANCODE_F3:
                    if (userShaderCount)
                        videoSettings.shaderID = (videoSettings.shaderID + 1) % userShaderCount;
                    break;

#if !RETRO_USE_ORIGINAL_CODE
                case SDL_SCANCODE_F4:
                    if (engine.devMenu)
                        engine.showEntityInfo ^= 1;
                    break;

                case SDL_SCANCODE_F5:
                    if (engine.devMenu) {
                        // Quick-Reload
#if RETRO_USE_MOD_LOADER
                        if (event.key.keysym.mod & KMOD_LCTRL)
                            RefreshModFolders();
#endif

#if RETRO_REV0U
                        switch (engine.version) {
                            default: break;
                            case 5: LoadScene(); break;
                            case 4:
                            case 3: RSDK::Legacy::stageMode = RSDK::Legacy::STAGEMODE_LOAD; break;
                        }
#else
                        LoadScene();
#endif
                    }
                    break;

                case SDL_SCANCODE_F6:
                    if (engine.devMenu && videoSettings.screenCount > 1)
                        videoSettings.screenCount--;
                    break;

                case SDL_SCANCODE_F7:
                    if (engine.devMenu && videoSettings.screenCount < SCREEN_COUNT)
                        videoSettings.screenCount++;
                    break;

                case SDL_SCANCODE_F8:
                    if (engine.devMenu)
                        engine.showUpdateRanges ^= 1;
                    break;

                case SDL_SCANCODE_F9:
                    if (engine.devMenu)
                        showHitboxes ^= 1;
                    break;

                case SDL_SCANCODE_F10:
                    if (engine.devMenu)
                        engine.showPaletteOverlay ^= 1;
                    break;
#endif
                case SDL_SCANCODE_BACKSPACE:
                    if (engine.devMenu)
                        engine.gameSpeed = engine.fastForwardSpeed;
                    break;

                case SDL_SCANCODE_F11:
                case SDL_SCANCODE_INSERT:
                    if (engine.devMenu)
                        engine.frameStep = true;
                    break;

                case SDL_SCANCODE_F12:
                case SDL_SCANCODE_PAUSE:
                    if (engine.devMenu) {
#if RETRO_REV0U
                        switch (engine.version) {
                            default: break;
                            case 5:
                                if (sceneInfo.state != ENGINESTATE_NONE)
                                    sceneInfo.state ^= ENGINESTATE_STEPOVER;
                                break;
                            case 4:
                            case 3:
                                if (RSDK::Legacy::stageMode != ENGINESTATE_NONE)
                                    RSDK::Legacy::stageMode ^= RSDK::Legacy::STAGEMODE_STEPOVER;
                                break;
                        }
#else
                        if (sceneInfo.state != ENGINESTATE_NONE)
                            sceneInfo.state ^= ENGINESTATE_STEPOVER;
#endif
                    }
                    break;
            }
            break;

        case SDL_KEYUP:
#if !RETRO_REV02
            --RSDK::SKU::buttonDownCount;
#endif
            switch (event.key.keysym.scancode) {
                default:
#if RETRO_INPUTDEVICE_KEYBOARD
                    SKU::ClearKeyState(event.key.keysym.scancode);
#endif
                    break;

#if !RETRO_REV02 && RETRO_INPUTDEVICE_KEYBOARD
                case SDL_SCANCODE_ESCAPE:
                    RSDK::SKU::specialKeyStates[0] = false;
                    SKU::ClearKeyState(event.key.keysym.scancode);
                    break;

                case SDL_SCANCODE_RETURN:
                    RSDK::SKU::specialKeyStates[1] = false;
                    SKU::ClearKeyState(event.key.keysym.scancode);
                    break;
#endif
                case SDL_SCANCODE_BACKSPACE: engine.gameSpeed = 1; break;
            }
            break;

        case SDL_QUIT: isRunning = false; break;
    }
}

bool RenderDevice::ProcessEvents()
{
    SDL_Event sdlEvent;

    while (SDL_PollEvent(&sdlEvent)) {
        ProcessEvent(sdlEvent);

        if (!isRunning)
            return false;
    }

    return isRunning;
}

void RenderDevice::SetupImageTexture(int32 width, int32 height, uint8 *imagePixels)
{
    if (lastTextureFormat != SHADER_RGB_IMAGE) {
        if (imageTexture)
            SDL_DestroyTexture(imageTexture);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

        imageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

        lastTextureFormat = SHADER_RGB_IMAGE;
    }

    int32 texPitch = 0;
    uint32 *pixels = NULL;
    SDL_LockTexture(imageTexture, NULL, (void **)&pixels, &texPitch);

    int32 pitch           = (texPitch >> 2) - width;
    uint32 *imagePixels32 = (uint32 *)imagePixels;
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            *pixels++ = *imagePixels32++;
        }

        pixels += pitch;
    }

    SDL_UnlockTexture(imageTexture);
}

void RenderDevice::SetupVideoTexture_YUV420(int32 width, int32 height, uint8 *yPlane, uint8 *uPlane, uint8 *vPlane, int32 strideY, int32 strideU,
                                            int32 strideV)
{
    if (lastTextureFormat != SHADER_YUV_420) {
        if (imageTexture)
            SDL_DestroyTexture(imageTexture);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

        imageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_YV12, SDL_TEXTUREACCESS_STREAMING, width, height);

        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
        lastTextureFormat = SHADER_YUV_420;
    }

    SDL_UpdateYUVTexture(imageTexture, NULL, yPlane, strideY, uPlane, strideU, vPlane, strideV);
}
void RenderDevice::SetupVideoTexture_YUV422(int32 width, int32 height, uint8 *yPlane, uint8 *uPlane, uint8 *vPlane, int32 strideY, int32 strideU,
                                            int32 strideV)
{
    if (lastTextureFormat != SHADER_YUV_422) {
        if (imageTexture)
            SDL_DestroyTexture(imageTexture);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

        imageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_YV12, SDL_TEXTUREACCESS_STREAMING, width, height);

        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
        lastTextureFormat = SHADER_YUV_422;
    }

    SDL_UpdateYUVTexture(imageTexture, NULL, yPlane, strideY, uPlane, strideU, vPlane, strideV);
}
void RenderDevice::SetupVideoTexture_YUV444(int32 width, int32 height, uint8 *yPlane, uint8 *uPlane, uint8 *vPlane, int32 strideY, int32 strideU,
                                            int32 strideV)
{
    if (lastTextureFormat != SHADER_YUV_444) {
        if (imageTexture)
            SDL_DestroyTexture(imageTexture);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

        imageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_YV12, SDL_TEXTUREACCESS_STREAMING, width, height);

        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
        lastTextureFormat = SHADER_YUV_444;
    }

    SDL_UpdateYUVTexture(imageTexture, NULL, yPlane, strideY, uPlane, strideU, vPlane, strideV);
}

#include "RSDK/Core/RetroEngine.hpp"
#include "RSDK/Dev/WiiU/Port.hpp"

#if RETRO_USE_GAMEPAD_UI

#include "RSDK/Dev/WiiU/GameInfo.h"
#include "RSDK/Dev/WiiU/GamepadUi.hpp"

#include <stdio.h>
#include <string.h>
#include <strings.h>

using namespace RSDK;

int Port::gamepad      = 0;
int Port::hud          = 0;
int Port::tab          = 0;
int Port::theme        = 0;
int Port::achNotice    = 2;
bool Port::achSound    = true;
bool Port::extras      = false;
bool Port::immortal    = false;
bool Port::airJump     = false;
bool Port::cameraAhead = false;
int Port::tvTheme      = 1;
bool Port::gameFont    = false;
int Port::fps          = 0;
int Port::padFilter    = 0;

static void SettingsPath(char *out, size_t cap) { snprintf(out, cap, "%sgamepad-screen.ini", SKU::userFileDir); }

void Port::Load()
{
    char path[0x200];
    SettingsPath(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char key[32];
    int v;
    while (fscanf(f, " %31[^=]=%d", key, &v) == 2) {
        if (!strcmp(key, "gamepad"))
            gamepad = v >= 0 && v <= 2 ? v : 0;
        else if (!strcmp(key, "hud"))
            hud = v < 0 || v > 2 ? 1 : v;
        else if (!strcmp(key, "tab"))
            tab = v;
        else if (!strcmp(key, "theme"))
            theme = v;
        else if (!strcmp(key, "achnotice"))
            achNotice = v ? 2 : 0;
        else if (!strcmp(key, "achsound"))
            achSound = v != 0;
        else if (!strcmp(key, "extras"))
            extras = v != 0;
        else if (!strcmp(key, "immortal"))
            immortal = v != 0;
        else if (!strcmp(key, "airjump"))
            airJump = v != 0;
        else if (!strcmp(key, "camera"))
            cameraAhead = v != 0;
        else if (!strcmp(key, "tvtheme"))
            tvTheme = v >= 0 && v <= 2 ? v : 1; // (3, MAIN MENU, is gone: MANIA)
        else if (!strcmp(key, "gamefont"))
            gameFont = v != 0;
        else if (!strcmp(key, "padfilter"))
            padFilter = v >= 0 && v <= 4 ? v : 0;
        else if (!strcmp(key, "fps"))
            fps = v >= 0 && v <= 4 ? v : 0;
    }
    fclose(f);
    if (!extras)
        immortal = airJump = false;
}

void Port::Save()
{
    char path[0x200];
    SettingsPath(path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "gamepad=%d\nhud=%d\ntab=%d\ntheme=%d\nachnotice=%d\nachsound=%d\nextras=%d\nimmortal=%d\nairjump=%d\ncamera=%d\n", gamepad, hud,
            tab, theme, achNotice, (int)achSound, (int)extras, (int)(extras && immortal), (int)(extras && airJump), (int)cameraAhead);
    fprintf(f, "tvtheme=%d\ngamefont=%d\nfps=%d\npadfilter=%d\n", tvTheme, (int)gameFont, fps, padFilter);
    fclose(f);
}

void Port::SetExtras(bool on)
{
    extras = on;
    if (!on)
        immortal = airJump = false;
}

void Port::ApplyExtras()
{
    PortGame_Immortal(immortal);
    PortGame_AirJump(airJump);
    PortGame_cameraAhead = cameraAhead; // read by PortGame_Tick
}

void Port::LoadScene(int category, int scene)
{
    if (category < 0 || category >= sceneInfo.categoryCount || scene < 0 || scene >= sceneInfo.listCategory[category].sceneCount)
        return;
    const SceneListInfo *l   = &sceneInfo.listCategory[category];
    sceneInfo.activeCategory = (uint8)category;
    sceneInfo.listPos        = (uint16)(l->sceneOffsetStart + scene);
    sceneInfo.state          = ENGINESTATE_LOAD;
    PortGame_SceneMode(l->name); // the game mode follows the category (Encore Mode -> Encore), as the menus set it
}

// The intro is not a scene: the title screen plays it after waiting (TitleSetup_State_FadeToVideo). This does the same:
// the title scene is loaded again (it runs once the video ends), the music starts and the video plays over it, A, B
// or START skipping it. altMusic is the title's other music, IntroTee.ogg, which starts 1.8 s before the video.
static bool32 IntroSkip()
{
    const ControllerState &c = controller[CONT_ANY];
    if (!c.keyA.press && !c.keyB.press && !c.keyStart.press)
        return false;
    for (int32 ch = 0; ch < CHANNEL_COUNT; ++ch)
        if (channels[ch].state == CHANNEL_STREAM)
            StopChannel(ch);
    return true;
}

void Port::PlayIntro(bool altMusic)
{
    for (int c = 0; c < sceneInfo.categoryCount; ++c) {
        const SceneListInfo *l = &sceneInfo.listCategory[c];
        for (int s = 0; s < l->sceneCount; ++s) {
            if (strcasecmp(sceneInfo.listData[l->sceneOffsetStart + s].name, "Title Screen"))
                continue;
            for (int32 ch = 0; ch < CHANNEL_COUNT; ++ch)
                if (channels[ch].state == CHANNEL_STREAM)
                    StopChannel(ch);
            LoadScene(c, s);
            PlayStream(altMusic ? "IntroTee.ogg" : "IntroHP.ogg", 0, 0, 0, false);
            LoadVideo("Mania.ogv", altMusic ? 1.8 : 0.0, IntroSkip);
            return;
        }
    }
}

bool Port::HideHud(uint16 classID)
{
    // tab 0 is GAME, which shows what the HUD shows; in mirror mode the GamePad shows no tab
    if (hud == 0 || (hud == 1 && (tab != 0 || !GamepadUi::ShowsUi())))
        return false;
    // The HUD's stage class ID, looked up again when the stage's class list changes.
    static uint32 hudHash[4];
    static bool hashed;
    static const void *seenList;
    static int32 seenCount = -1;
    static int hudID       = -1;
    if (!hashed) {
        GEN_HASH_MD5("HUD", hudHash);
        hashed = true;
    }
    if (seenList != (const void *)stageObjectIDs || seenCount != sceneInfo.classCount || sceneInfo.state == ENGINESTATE_LOAD) {
        seenList  = stageObjectIDs;
        seenCount = sceneInfo.classCount;
        hudID     = -1;
        for (int32 i = 0; i < sceneInfo.classCount; ++i)
            if (HASH_MATCH_MD5(objectClassList[stageObjectIDs[i]].hash, hudHash))
                hudID = i;
    }
    return hudID >= 0 && classID == hudID;
}

#endif

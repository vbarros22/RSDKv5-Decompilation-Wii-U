# RSDKv5 for Wii U

The Retro Engine v5 behind [Sonic Mania for Wii U](https://github.com/vbarros22/Sonic-Mania-Decompilation-Wii-U).

This repository holds only the engine. The game, the releases and the issue tracker live in [Sonic-Mania-Decompilation-Wii-U](https://github.com/vbarros22/Sonic-Mania-Decompilation-Wii-U), which includes this repository as a submodule. To build or play, start there.

## What is Wii U specific

| Where | What |
|---|---|
| [`wiiu/CMakeLists.txt`](wiiu/CMakeLists.txt) | The Wii U build: the engine as a library the game links with |
| [`RSDKv5/RSDK/Dev/WiiU`](RSDKv5/RSDK/Dev/WiiU) | The GamePad screen ([how it works](RSDKv5/RSDK/Dev/WiiU/README.md)) |
| `RSDKv5/RSDK/Graphics/SDL2`, `RSDKv5/RSDK/Audio/SDL2` | Rendering and sound through SDL2 (screen filters included) |
| [`dependencies/wiiu`](dependencies/wiiu) | SDL2 for the Wii U ([fork](https://github.com/vbarros22/SDL/tree/wiiu-wut-compat): GX2 rendering, the AX audio driver, the GamePad's window and touch screen) and the libtheora package for the videos |

The rest of the engine code is the decompilation's, kept as it is so updates from it still merge cleanly. That includes the code for other platforms, which the Wii U build leaves out.

## Credits

The decompilation and the original code are not ours: the RSDKv5 decompilation is by **Rubberduckycooly, chuliRMG and the [RSDKModding](https://github.com/RSDKModding/RSDKv5-Decompilation) team**, and the first Wii U port by **[Clownacy](https://github.com/Clownacy/RSDKv5-Decompilation)**. The GamePad screen comes from **[tinaut1986's Sonic Mania 3DS port](https://github.com/tinaut1986/RSDKv5-Decompilation)**. The Retro Engine is by Christian Whitehead (Evening Star).

## License

[RSDKv5 Decompilation license](LICENSE.md): no commercial use, and every copy must keep the license and credit the original authors. You need your own copy of a Retro Engine v5 game to run it.

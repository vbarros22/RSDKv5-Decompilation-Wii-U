# Wii U dependencies

* **SDL** (submodule): SDL2 for the Wii U, from [vbarros22/SDL](https://github.com/vbarros22/SDL/tree/wiiu-wut-compat). It is built with the engine; no `wiiu-sdl2` package is needed.
* **libtheora and libogg**, for the videos. libogg comes with devkitPro (`pacman -S ppc-libogg`). For libtheora, run `makepkg -cirs` in this folder: [`PKGBUILD`](PKGBUILD) builds and installs it, with `config.guess` and `config.sub` for the PowerPC target. The game's [CI workflow](https://github.com/vbarros22/Sonic-Mania-Decompilation-Wii-U/blob/sonic-mania-wiiu-updated/.github/workflows/wiiu.yml) does the same steps.

The engine is built by the game's `wiiu/CMakeLists.txt`, which includes [`../../wiiu/CMakeLists.txt`](../../wiiu/CMakeLists.txt). On the SD card the game runs from `sd:/RSDK/v5/`.
